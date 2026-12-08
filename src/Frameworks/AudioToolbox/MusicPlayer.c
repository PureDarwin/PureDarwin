// MusicPlayer.c - MIDI sequences, tracks and a player that plays them on the sequence's synth
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A sequence loads a standard MIDI file into per-track channel events. The graph it hands out is
// the DLS synth connected to the default output. While started, the player's thread sends each
// event whose beat has come to the first music device in that graph, and starting the player
// initializes and starts the graph if the app has not. Moving the clock chases program changes,
// controllers and pitch bends from before the new position, so a seek keeps the instruments.

#include "PDSynth.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct tempoChange {
    MusicTimeStamp beat;
    Float64 bpm;
};

struct midiEvent {
    MusicTimeStamp beat;
    UInt8 status, data1, data2;
};

struct OpaqueMusicTrack {
    MusicTimeStamp length;
    struct midiEvent *events;
    UInt32 eventCount, eventCapacity;
    UInt32 next;        // the player's cursor, the first event not yet sent
};

struct OpaqueMusicSequence {
    MusicTrack *tracks;
    UInt32 count;
    struct OpaqueMusicTrack tempoTrack;
    struct tempoChange *tempos;
    UInt32 tempoCount;
    SInt16 resolution;
    AUGraph graph;
};

struct OpaqueMusicPlayer {
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread;
    Boolean threadStarted, quit;
    MusicSequence sequence;
    Boolean prerolled, playing;
    Boolean seek;               // the track cursors have to be moved to the clock before sending
    MusicTimeStamp time;        // where the clock stood when it was last started or stopped
    struct timespec started;
    Float64 rate;
};

// how often the player's thread looks for events that are due
#define PLAYER_TICK_NS 2000000

static UInt32 be32(const UInt8 *p) { return (UInt32)p[0] << 24 | (UInt32)p[1] << 16 | (UInt32)p[2] << 8 | p[3]; }
static UInt32 be16(const UInt8 *p) { return (UInt32)p[0] << 8 | p[1]; }

OSStatus NewMusicSequence(MusicSequence *outSequence)
{
    if (outSequence == NULL)
        return kAudio_ParamError;
    MusicSequence s = calloc(1, sizeof(*s));
    if (s == NULL)
        return kAudio_MemFullError;
    s->resolution = 480;
    *outSequence = s;
    return noErr;
}

static void freeTrack(MusicTrack t)
{
    if (t)
        free(t->events);
    free(t);
}

static void clearTracks(MusicSequence s)
{
    for (UInt32 i = 0; i < s->count; i++)
        freeTrack(s->tracks[i]);
    free(s->tracks);
    s->tracks = NULL;
    s->count = 0;
    free(s->tempos);
    s->tempos = NULL;
    s->tempoCount = 0;
    s->tempoTrack.length = 0;
    free(s->tempoTrack.events);
    s->tempoTrack.events = NULL;
    s->tempoTrack.eventCount = s->tempoTrack.eventCapacity = s->tempoTrack.next = 0;
}

OSStatus DisposeMusicSequence(MusicSequence inSequence)
{
    if (inSequence == NULL)
        return kAudio_ParamError;
    clearTracks(inSequence);
    if (inSequence->graph != NULL)
        DisposeAUGraph(inSequence->graph);
    free(inSequence);
    return noErr;
}

// reads one variable-length quantity, returns the bytes used or 0 when the track ends first
static int readVarLen(const UInt8 *p, const UInt8 *end, UInt32 *out)
{
    UInt32 v = 0;
    for (int i = 0; i < 4 && p + i < end; i++) {
        v = v << 7 | (p[i] & 0x7f);
        if (!(p[i] & 0x80)) {
            *out = v;
            return i + 1;
        }
    }
    return 0;
}

static OSStatus addTempo(MusicSequence s, MusicTimeStamp beat, UInt32 usPerQuarter)
{
    struct tempoChange *t = realloc(s->tempos, sizeof(*t) * (s->tempoCount + 1));
    if (t == NULL)
        return kAudio_MemFullError;
    s->tempos = t;
    t[s->tempoCount].beat = beat;
    t[s->tempoCount].bpm = usPerQuarter ? 60000000.0 / usPerQuarter : 120.0;
    s->tempoCount++;
    return noErr;
}

static OSStatus addEvent(MusicTrack t, MusicTimeStamp beat, UInt8 status, UInt8 data1, UInt8 data2)
{
    if (t->eventCount == t->eventCapacity) {
        UInt32 cap = t->eventCapacity ? t->eventCapacity * 2 : 256;
        struct midiEvent *e = realloc(t->events, sizeof(*e) * cap);
        if (e == NULL)
            return kAudio_MemFullError;
        t->events = e;
        t->eventCapacity = cap;
    }
    t->events[t->eventCount++] = (struct midiEvent){ beat, status, data1, data2 };
    return noErr;
}

// walks one MTrk chunk for its length in beats, its tempo changes and its channel events
static OSStatus scanTrack(MusicSequence s, MusicTrack track, const UInt8 *p, const UInt8 *end, MusicTimeStamp *outLength)
{
    UInt64 ticks = 0;
    UInt8 running = 0;
    while (p < end) {
        UInt32 delta;
        int n = readVarLen(p, end, &delta);
        if (n == 0)
            return kAudioToolboxErr_InvalidEventType;
        p += n;
        ticks += delta;
        if (p >= end)
            return kAudioToolboxErr_InvalidEventType;
        UInt8 status = *p;
        if (status & 0x80) {
            p++;
            if (status < 0xf0)
                running = status;
        } else if (running) {
            status = running;
        } else {
            return kAudioToolboxErr_InvalidEventType;
        }
        if (status == 0xff) {
            if (p >= end)
                return kAudioToolboxErr_InvalidEventType;
            UInt8 type = *p++;
            UInt32 len;
            n = readVarLen(p, end, &len);
            if (n == 0 || p + n + len > end)
                return kAudioToolboxErr_InvalidEventType;
            p += n;
            if (type == 0x51 && len == 3) {
                OSStatus err = addTempo(s, (MusicTimeStamp)ticks / s->resolution, (UInt32)p[0] << 16 | (UInt32)p[1] << 8 | p[2]);
                if (err != noErr)
                    return err;
            }
            p += len;
        } else if (status == 0xf0 || status == 0xf7) {
            UInt32 len;
            n = readVarLen(p, end, &len);
            if (n == 0 || p + n + len > end)
                return kAudioToolboxErr_InvalidEventType;
            p += n + len;
        } else {
            int data = (status >= 0xc0 && status < 0xe0) ? 1 : 2;
            if (p + data > end)
                return kAudioToolboxErr_InvalidEventType;
            OSStatus err = addEvent(track, (MusicTimeStamp)ticks / s->resolution, status, p[0] & 0x7f, data == 2 ? p[1] & 0x7f : 0);
            if (err != noErr)
                return err;
            p += data;
        }
    }
    *outLength = (MusicTimeStamp)ticks / s->resolution;
    return noErr;
}

static int cmpTempo(const void *a, const void *b)
{
    const struct tempoChange *x = a, *y = b;
    return x->beat < y->beat ? -1 : x->beat > y->beat;
}

OSStatus MusicSequenceFileLoadData(MusicSequence inSequence, CFDataRef inData, MusicSequenceFileTypeID inFileTypeHint,
                                   MusicSequenceLoadFlags inFlags)
{
    (void)inFlags;
    if (inSequence == NULL || inData == NULL)
        return kAudio_ParamError;
    if (inFileTypeHint != 0 && inFileTypeHint != kMusicSequenceFile_MIDIType)
        return kAudioToolboxErr_InvalidSequenceType;
    const UInt8 *p = CFDataGetBytePtr(inData), *end = p + CFDataGetLength(inData);
    if (end - p < 14 || memcmp(p, "MThd", 4) != 0 || be32(p + 4) < 6)
        return kAudioToolboxErr_InvalidSequenceType;
    UInt32 ntrks = be16(p + 10), division = be16(p + 12);
    if (division & 0x8000)
        return kAudioToolboxErr_InvalidSequenceType;    // SMPTE timing, no beat grid
    p += 8 + be32(p + 4);

    struct OpaqueMusicSequence loaded = *inSequence;
    loaded.tracks = NULL;
    loaded.count = 0;
    loaded.tempos = NULL;
    loaded.tempoCount = 0;
    memset(&loaded.tempoTrack, 0, sizeof(loaded.tempoTrack));
    loaded.resolution = division ? (SInt16)division : 480;
    OSStatus err = noErr;
    for (UInt32 i = 0; i < ntrks && err == noErr; i++) {
        if (end - p < 8 || memcmp(p, "MTrk", 4) != 0) {
            err = kAudioToolboxErr_InvalidSequenceType;
            break;
        }
        UInt32 len = be32(p + 4);
        if (len > (UInt32)(end - p - 8))
            len = (UInt32)(end - p - 8);
        MusicTimeStamp length = 0;
        MusicTrack t = calloc(1, sizeof(*t));
        if (t == NULL) {
            err = kAudio_MemFullError;
            break;
        }
        err = scanTrack(&loaded, t, p + 8, p + 8 + len, &length);
        p += 8 + len;
        if (err != noErr) {
            freeTrack(t);
            break;
        }
        MusicTrack *tr = realloc(loaded.tracks, sizeof(*tr) * (loaded.count + 1));
        if (tr == NULL) {
            freeTrack(t);
            err = kAudio_MemFullError;
            break;
        }
        t->length = length;
        tr[loaded.count++] = t;
        loaded.tracks = tr;
    }
    if (err != noErr) {
        clearTracks(&loaded);
        return err;
    }
    // on a format 1 file the first track carries tempo and meta events: it is the tempo track. Channel
    // events some files put there anyway still play
    MusicTimeStamp tempoLen = 0;
    struct OpaqueMusicTrack tempo = { 0 };
    if (ntrks > 1 && loaded.count > 0) {
        tempoLen = loaded.tracks[0]->length;
        tempo = *loaded.tracks[0];
        free(loaded.tracks[0]);
        memmove(loaded.tracks, loaded.tracks + 1, sizeof(MusicTrack) * (loaded.count - 1));
        loaded.count--;
    }
    clearTracks(inSequence);
    loaded.tempoTrack.length = tempoLen;
    if (loaded.tempoCount > 1)
        qsort(loaded.tempos, loaded.tempoCount, sizeof(struct tempoChange), cmpTempo);
    inSequence->tracks = loaded.tracks;
    inSequence->count = loaded.count;
    inSequence->tempos = loaded.tempos;
    inSequence->tempoCount = loaded.tempoCount;
    inSequence->resolution = loaded.resolution;
    inSequence->tempoTrack = tempo;
    inSequence->tempoTrack.length = tempoLen;
    inSequence->tempoTrack.next = 0;
    return noErr;
}

OSStatus MusicSequenceFileLoad(MusicSequence inSequence, CFURLRef inFileRef, MusicSequenceFileTypeID inFileTypeHint,
                               MusicSequenceLoadFlags inFlags)
{
    if (inSequence == NULL || inFileRef == NULL)
        return kAudio_ParamError;
    char path[1024];
    if (!CFURLGetFileSystemRepresentation(inFileRef, true, (UInt8 *)path, sizeof(path)))
        return kAudio_FileNotFoundError;
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return kAudio_FileNotFoundError;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    UInt8 *buf = size > 0 ? malloc((size_t)size) : NULL;
    if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return size > 0 ? kAudio_MemFullError : kAudioToolboxErr_InvalidSequenceType;
    }
    fclose(f);
    CFDataRef data = CFDataCreateWithBytesNoCopy(kCFAllocatorDefault, buf, size, kCFAllocatorMalloc);
    OSStatus err = MusicSequenceFileLoadData(inSequence, data, inFileTypeHint, inFlags);
    CFRelease(data);
    return err;
}

OSStatus MusicSequenceGetTrackCount(MusicSequence inSequence, UInt32 *outNumberOfTracks)
{
    if (inSequence == NULL || outNumberOfTracks == NULL)
        return kAudio_ParamError;
    *outNumberOfTracks = inSequence->count;
    return noErr;
}

OSStatus MusicSequenceGetIndTrack(MusicSequence inSequence, UInt32 inTrackIndex, MusicTrack *outTrack)
{
    if (inSequence == NULL || outTrack == NULL)
        return kAudio_ParamError;
    if (inTrackIndex >= inSequence->count)
        return kAudioToolboxErr_TrackIndexError;
    *outTrack = inSequence->tracks[inTrackIndex];
    return noErr;
}

OSStatus MusicSequenceGetTempoTrack(MusicSequence inSequence, MusicTrack *outTrack)
{
    if (inSequence == NULL || outTrack == NULL)
        return kAudio_ParamError;
    *outTrack = &inSequence->tempoTrack;
    return noErr;
}

// a sequence's own graph: the DLS synth feeding the default output, not yet opened
static OSStatus newSynthGraph(AUGraph *outGraph)
{
    static const AudioComponentDescription synth = { kAudioUnitType_MusicDevice, kAudioUnitSubType_DLSSynth, kAudioUnitManufacturer_Apple, 0, 0 };
    static const AudioComponentDescription output = { kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0 };
    AUGraph g = NULL;
    AUNode synthNode, outputNode;
    OSStatus err = NewAUGraph(&g);

    if (err == noErr)
        err = AUGraphAddNode(g, &synth, &synthNode);
    if (err == noErr)
        err = AUGraphAddNode(g, &output, &outputNode);
    if (err == noErr)
        err = AUGraphConnectNodeInput(g, synthNode, 0, outputNode, 0);
    if (err != noErr) {
        if (g)
            DisposeAUGraph(g);
        return err;
    }
    *outGraph = g;
    return noErr;
}

OSStatus MusicSequenceGetAUGraph(MusicSequence inSequence, AUGraph *outGraph)
{
    if (inSequence == NULL || outGraph == NULL)
        return kAudio_ParamError;
    if (inSequence->graph == NULL) {
        OSStatus err = newSynthGraph(&inSequence->graph);
        if (err != noErr)
            return err;
    }
    *outGraph = inSequence->graph;
    return noErr;
}

// the first music device in the sequence's graph, once the graph is open
static MusicDeviceComponent synthOf(MusicSequence s)
{
    UInt32 count = 0;

    if (s == NULL || s->graph == NULL || AUGraphGetNodeCount(s->graph, &count) != noErr)
        return NULL;
    for (UInt32 i = 0; i < count; i++) {
        AUNode node;
        AudioComponentDescription d;
        AudioUnit unit = NULL;
        if (AUGraphGetIndNode(s->graph, i, &node) == noErr && AUGraphNodeInfo(s->graph, node, &d, &unit) == noErr &&
            d.componentType == kAudioUnitType_MusicDevice && unit)
            return unit;
    }
    return NULL;
}

OSStatus MusicTrackGetProperty(MusicTrack inTrack, UInt32 inPropertyID, void *outData, UInt32 *ioLength)
{
    if (inTrack == NULL || outData == NULL || ioLength == NULL)
        return kAudio_ParamError;
    if (inPropertyID != kSequenceTrackProperty_TrackLength)
        return kAudioToolboxErr_InvalidTrackProperty;
    if (*ioLength < sizeof(MusicTimeStamp))
        return kAudio_ParamError;
    *(MusicTimeStamp *)outData = inTrack->length;
    *ioLength = sizeof(MusicTimeStamp);
    return noErr;
}

OSStatus NewMusicPlayer(MusicPlayer *outPlayer)
{
    if (outPlayer == NULL)
        return kAudio_ParamError;
    MusicPlayer p = calloc(1, sizeof(*p));
    if (p == NULL)
        return kAudio_MemFullError;
    pthread_mutex_init(&p->lock, NULL);
    pthread_cond_init(&p->wake, NULL);
    p->rate = 1.0;
    p->seek = true;
    *outPlayer = p;
    return noErr;
}

static void allNotesOff(MusicDeviceComponent synth)
{
    for (UInt32 c = 0; c < 16; c++) {
        MusicDeviceMIDIEvent(synth, 0xb0 | c, 123, 0, 0);
        MusicDeviceMIDIEvent(synth, 0xb0 | c, 64, 0, 0);
    }
}

OSStatus DisposeMusicPlayer(MusicPlayer inPlayer)
{
    if (inPlayer == NULL)
        return kAudio_ParamError;
    MusicPlayerStop(inPlayer);
    pthread_mutex_lock(&inPlayer->lock);
    inPlayer->quit = true;
    pthread_cond_signal(&inPlayer->wake);
    pthread_mutex_unlock(&inPlayer->lock);
    if (inPlayer->threadStarted)
        pthread_join(inPlayer->thread, NULL);
    pthread_cond_destroy(&inPlayer->wake);
    pthread_mutex_destroy(&inPlayer->lock);
    free(inPlayer);
    return noErr;
}

OSStatus MusicPlayerSetSequence(MusicPlayer inPlayer, MusicSequence inSequence)
{
    if (inPlayer == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&inPlayer->lock);
    if (inPlayer->sequence && inPlayer->sequence != inSequence) {
        MusicDeviceComponent synth = synthOf(inPlayer->sequence);
        if (synth)
            allNotesOff(synth);
    }
    // a new sequence plays from its start: players are reused from song to song without a MusicPlayerSetTime
    inPlayer->sequence = inSequence;
    inPlayer->prerolled = false;
    inPlayer->seek = true;
    inPlayer->time = 0;
    clock_gettime(CLOCK_MONOTONIC, &inPlayer->started);
    pthread_mutex_unlock(&inPlayer->lock);
    return noErr;
}

OSStatus MusicPlayerGetSequence(MusicPlayer inPlayer, MusicSequence *outSequence)
{
    if (inPlayer == NULL || outSequence == NULL)
        return kAudio_ParamError;
    *outSequence = inPlayer->sequence;
    return noErr;
}

// opens and initializes the sequence's graph if the app has not, so the synth has its bank before the first note
static void prepareGraph(MusicSequence s)
{
    AUGraph g = NULL;
    Boolean initialized = false;

    if (MusicSequenceGetAUGraph(s, &g) != noErr)
        return;
    if (AUGraphIsInitialized(g, &initialized) == noErr && !initialized)
        AUGraphInitialize(g);
    // map the bank now rather than at the first note, the clock has not started yet
    PDSynthPreload(PDAudioUnitSynth(synthOf(s)));
}

// starts the graph's output, a graph that cannot start (no output device) leaves the player keeping time only
static void startGraph(MusicSequence s)
{
    Boolean running = false, initialized = false;

    prepareGraph(s);
    if (s->graph && AUGraphIsInitialized(s->graph, &initialized) == noErr && initialized &&
        AUGraphIsRunning(s->graph, &running) == noErr && !running)
        AUGraphStart(s->graph);
}

// the index of the first event at or after beat
static UInt32 firstAt(MusicTrack t, MusicTimeStamp beat)
{
    UInt32 lo = 0, hi = t->eventCount;
    while (lo < hi) {
        UInt32 mid = lo + (hi - lo) / 2;
        if (t->events[mid].beat < beat)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void seekTrack(MusicTrack t, MusicTimeStamp beat, MusicDeviceComponent synth)
{
    t->next = firstAt(t, beat);
    if (synth == NULL)
        return;
    // everything but notes and key pressure from before the new position, so channels are set up as they would be
    for (UInt32 i = 0; i < t->next; i++) {
        struct midiEvent *e = &t->events[i];
        UInt8 kind = e->status & 0xf0;
        if (kind != 0x80 && kind != 0x90 && kind != 0xa0)
            MusicDeviceMIDIEvent(synth, e->status, e->data1, e->data2, 0);
    }
}

static void sendTrack(MusicTrack t, MusicTimeStamp upTo, MusicDeviceComponent synth)
{
    while (t->next < t->eventCount && t->events[t->next].beat < upTo) {
        struct midiEvent *e = &t->events[t->next++];
        if (synth)
            MusicDeviceMIDIEvent(synth, e->status, e->data1, e->data2, 0);
    }
}

static MusicTimeStamp now(MusicPlayer p);

// called with the player locked: move the cursors if the clock jumped, then send what is due
static void deliver(MusicPlayer p)
{
    MusicSequence s = p->sequence;
    MusicDeviceComponent synth = synthOf(s);
    MusicTimeStamp t = now(p);

    if (p->seek) {
        if (synth)
            allNotesOff(synth);
        seekTrack(&s->tempoTrack, p->time, synth);
        for (UInt32 i = 0; i < s->count; i++)
            seekTrack(s->tracks[i], p->time, synth);
        p->seek = false;
    }
    sendTrack(&s->tempoTrack, t, synth);
    for (UInt32 i = 0; i < s->count; i++)
        sendTrack(s->tracks[i], t, synth);
}

static void *playerThread(void *arg)
{
    MusicPlayer p = arg;

    pthread_mutex_lock(&p->lock);
    while (!p->quit) {
        if (p->playing && p->sequence)
            deliver(p);
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += PLAYER_TICK_NS;
        if (until.tv_nsec >= 1000000000) {
            until.tv_sec++;
            until.tv_nsec -= 1000000000;
        }
        pthread_cond_timedwait(&p->wake, &p->lock, &until);
    }
    pthread_mutex_unlock(&p->lock);
    return NULL;
}

OSStatus MusicPlayerPreroll(MusicPlayer inPlayer)
{
    if (inPlayer == NULL)
        return kAudio_ParamError;
    if (inPlayer->sequence == NULL)
        return kAudioToolboxErr_NoSequence;
    prepareGraph(inPlayer->sequence);
    inPlayer->prerolled = true;
    return noErr;
}

// seconds of playback to beats, through the sequence's tempo changes (120 bpm until the first one)
static MusicTimeStamp secondsToBeats(MusicSequence s, Float64 seconds)
{
    MusicTimeStamp beat = 0;
    Float64 bpm = 120.0;
    for (UInt32 i = 0; i < s->tempoCount && seconds > 0; i++) {
        if (s->tempos[i].beat > beat) {
            Float64 span = (s->tempos[i].beat - beat) * 60.0 / bpm;
            if (span >= seconds)
                break;
            seconds -= span;
            beat = s->tempos[i].beat;
        }
        bpm = s->tempos[i].bpm;
    }
    return beat + seconds * bpm / 60.0;
}

static MusicTimeStamp now(MusicPlayer p)
{
    if (!p->playing)
        return p->time;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    Float64 secs = (Float64)(t.tv_sec - p->started.tv_sec) + (Float64)(t.tv_nsec - p->started.tv_nsec) / 1e9;
    return p->time + secondsToBeats(p->sequence, secs * p->rate);
}

OSStatus MusicPlayerStart(MusicPlayer inPlayer)
{
    if (inPlayer == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&inPlayer->lock);
    MusicSequence s = inPlayer->sequence;
    Boolean playing = inPlayer->playing;
    pthread_mutex_unlock(&inPlayer->lock);
    if (s == NULL)
        return kAudioToolboxErr_NoSequence;
    if (playing)
        return noErr;
    // loading the synth's bank can take a moment, the clock starts once the graph is ready
    startGraph(s);

    pthread_mutex_lock(&inPlayer->lock);
    OSStatus err = noErr;
    if (inPlayer->sequence == NULL) {
        err = kAudioToolboxErr_NoSequence;
    } else if (!inPlayer->playing) {
        if (!inPlayer->threadStarted) {
            if (pthread_create(&inPlayer->thread, NULL, playerThread, inPlayer) == 0)
                inPlayer->threadStarted = true;
            else
                err = kAudio_MemFullError;
        }
        if (err == noErr) {
            clock_gettime(CLOCK_MONOTONIC, &inPlayer->started);
            inPlayer->playing = true;
            pthread_cond_signal(&inPlayer->wake);
        }
    }
    pthread_mutex_unlock(&inPlayer->lock);
    return err;
}

OSStatus MusicPlayerStop(MusicPlayer inPlayer)
{
    if (inPlayer == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&inPlayer->lock);
    if (inPlayer->playing) {
        inPlayer->time = now(inPlayer);
        inPlayer->playing = false;
        MusicDeviceComponent synth = synthOf(inPlayer->sequence);
        if (synth)
            allNotesOff(synth);
        inPlayer->seek = true;
    }
    pthread_mutex_unlock(&inPlayer->lock);
    return noErr;
}

OSStatus MusicPlayerIsPlaying(MusicPlayer inPlayer, Boolean *outIsPlaying)
{
    if (inPlayer == NULL || outIsPlaying == NULL)
        return kAudio_ParamError;
    *outIsPlaying = inPlayer->playing;
    return noErr;
}

OSStatus MusicPlayerSetTime(MusicPlayer inPlayer, MusicTimeStamp inTime)
{
    if (inPlayer == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&inPlayer->lock);
    inPlayer->time = inTime;
    inPlayer->seek = true;
    if (inPlayer->playing)
        clock_gettime(CLOCK_MONOTONIC, &inPlayer->started);
    pthread_mutex_unlock(&inPlayer->lock);
    return noErr;
}

OSStatus MusicPlayerGetTime(MusicPlayer inPlayer, MusicTimeStamp *outTime)
{
    if (inPlayer == NULL || outTime == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&inPlayer->lock);
    *outTime = inPlayer->sequence ? now(inPlayer) : inPlayer->time;
    pthread_mutex_unlock(&inPlayer->lock);
    return noErr;
}
