// DLSSynth.c - the DLS synth music device, a SoundFont synthesizer on TinySoundFont
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A bank is mapped, not read: TinySoundFont (built with TSF_PD_MAPPED_SAMPLES) parses the preset and
// instrument headers and plays the 16-bit samples in place, so only the pages a note touches are read
// from disk, and they stay clean file pages the system can drop. Each bank is mapped once per process
// and shared by every synth playing it.
//
// Creating and initializing a synth loads nothing. The bank is mapped at the first note-on, or earlier
// when a MusicPlayer prerolls. Until then the synth keeps the channel state it is sent (programs,
// controllers, pitch bend) and replays it once the bank is there. A synth that has been silent for
// IDLE_SECONDS lets its bank go, and loads it again at its next note, its channel state kept.
// MIDI events and rendering take the instance's lock, so a player thread can send events while the
// output's IOProc renders. TinySoundFont reads SoundFont 2 banks, a DLS bank is refused.

#include "PDSynth.h"
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define TSF_IMPLEMENTATION
#define TSF_STATIC
#define TSF_PD_MAPPED_SAMPLES
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "TinySoundFont/tsf.h"
#pragma clang diagnostic pop

#define CHANNELS 16
#define DRUM_CHANNEL 9
#define MAX_VOICES 256
#define SCRATCH_FRAMES 4096
// the Fluid bank is mixed hot, a few full-velocity notes together clip at unity gain: the volume
// parameter's 0 dB plays this much quieter
#define HEADROOM_DB 6.0f
#define IDLE_SECONDS 60
// one entry per channel and controller, program and pitch bend
#define STATE_MAX (CHANNELS * 130)

// a mapped bank, shared by every synth in the process playing the same file
struct bank {
    struct bank *next;
    char *path;
    void *map;
    size_t length;
    tsf *master;    // the parsed headers, the synths play copies of it
    int users;
};

static pthread_mutex_t sBankLock = PTHREAD_MUTEX_INITIALIZER;
static struct bank *sBanks;

struct mapStream {
    const UInt8 *base;
    size_t length, pos;
};

static int mapRead(void *data, void *ptr, unsigned int size)
{
    struct mapStream *m = data;
    if (size > m->length - m->pos)
        size = (unsigned int)(m->length - m->pos);
    memcpy(ptr, m->base + m->pos, size);
    m->pos += size;
    return (int)size;
}

static int mapSkip(void *data, unsigned int count)
{
    struct mapStream *m = data;
    if (count > m->length - m->pos)
        return 0;
    m->pos += count;
    return 1;
}

static const void *mapInPlace(void *data, unsigned int size)
{
    struct mapStream *m = data;
    const void *p = m->base + m->pos;
    // samples are 16-bit, RIFF chunks start on even offsets
    if (size > m->length - m->pos || (m->pos & 1))
        return NULL;
    m->pos += size;
    return p;
}

// a copy of the bank at path for one synth, mapping and parsing it if no synth has it yet
static tsf *acquireBank(const char *path, struct bank **outBank)
{
    pthread_mutex_lock(&sBankLock);
    struct bank *b = sBanks;
    while (b && strcmp(b->path, path) != 0)
        b = b->next;
    if (b == NULL) {
        int fd = open(path, O_RDONLY);
        struct stat st;
        void *map = MAP_FAILED;
        if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 12)
            map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
        if (fd >= 0)
            close(fd);
        tsf *master = NULL;
        if (map != MAP_FAILED) {
            struct mapStream m = { map, (size_t)st.st_size, 0 };
            struct tsf_stream stream = { &m, mapRead, mapSkip, mapInPlace };
            master = tsf_load(&stream);
        }
        if (master == NULL || (b = calloc(1, sizeof(*b))) == NULL || (b->path = strdup(path)) == NULL) {
            if (master)
                tsf_close(master);
            if (map != MAP_FAILED)
                munmap(map, (size_t)st.st_size);
            free(b);
            pthread_mutex_unlock(&sBankLock);
            return NULL;
        }
        // read the file ahead into the page cache, so the first notes do not wait on the disk in the IOProc
        madvise(map, (size_t)st.st_size, MADV_WILLNEED);
        b->map = map;
        b->length = (size_t)st.st_size;
        b->master = master;
        b->next = sBanks;
        sBanks = b;
    }
    tsf *f = tsf_copy(b->master);
    if (f)
        b->users++;
    pthread_mutex_unlock(&sBankLock);
    *outBank = b;
    return f;
}

// a synth's copy back, the last one unmaps the bank
static void releaseBank(struct bank *b, tsf *f)
{
    pthread_mutex_lock(&sBankLock);
    tsf_close(f);
    if (--b->users == 0) {
        for (struct bank **p = &sBanks; *p; p = &(*p)->next) {
            if (*p == b) {
                *p = b->next;
                break;
            }
        }
        tsf_close(b->master);
        munmap(b->map, b->length);
        free(b->path);
        free(b);
    }
    pthread_mutex_unlock(&sBankLock);
}

struct midiState {
    UInt8 status, data1, data2;
};

struct pdSynth {
    pthread_mutex_t lock;
    tsf *font;          // NULL until the first note, and again after an idle spell
    struct bank *bank;  // the bank font is a copy of
    CFURLRef url;       // the app's bank, NULL for the default
    char path[1024];
    Float64 rate;
    Float32 volume;     // dB
    Boolean initialized;
    UInt64 idleFrames;
    float *scratch;     // interleaved stereo, for callers that want one buffer per channel
    // the last value of every program, controller and pitch bend sent, oldest first
    struct midiState state[STATE_MAX];
    UInt32 stateCount;
};

// GM power-on state: every channel on program 0, the drum channel on the percussion bank
static void setupChannels(tsf *f, Float64 rate, Float32 volume)
{
    tsf_set_output(f, TSF_STEREO_INTERLEAVED, (int)rate, volume - HEADROOM_DB);
    tsf_set_max_voices(f, MAX_VOICES);
    for (int c = 0; c < CHANNELS; c++) {
        tsf_channel_midi_control(f, c, 121, 0);
        tsf_channel_set_presetnumber(f, c, 0, c == DRUM_CHANNEL);
    }
}

static void apply(tsf *f, UInt8 status, UInt8 data1, UInt8 data2)
{
    int channel = status & 0x0f;

    switch (status & 0xf0) {
    case 0x80:
        tsf_channel_note_off(f, channel, data1);
        break;
    case 0x90:
        if (data2 == 0)
            tsf_channel_note_off(f, channel, data1);
        else
            tsf_channel_note_on(f, channel, data1, (float)data2 / 127.0f);
        break;
    case 0xb0:
        tsf_channel_midi_control(f, channel, data1, data2);
        break;
    case 0xc0:
        tsf_channel_set_presetnumber(f, channel, data1, channel == DRUM_CHANNEL);
        break;
    case 0xe0:
        tsf_channel_set_pitchwheel(f, channel, data2 << 7 | data1);
        break;
    default:
        // key and channel pressure have no generator to drive in TinySoundFont
        break;
    }
}

static void forgetChannel(struct pdSynth *s, int channel)
{
    UInt32 n = 0;
    for (UInt32 i = 0; i < s->stateCount; i++) {
        if (channel >= 0 && (s->state[i].status & 0x0f) != channel)
            s->state[n++] = s->state[i];
    }
    s->stateCount = n;
}

// keeps what a reloaded bank needs to sound the same: programs, controllers and pitch bend, the newest last
static void remember(struct pdSynth *s, UInt8 status, UInt8 data1, UInt8 data2)
{
    UInt8 kind = status & 0xf0;

    if (kind != 0xb0 && kind != 0xc0 && kind != 0xe0)
        return;
    if (kind == 0xb0 && (data1 == 120 || data1 == 123))
        return;
    if (kind == 0xb0 && data1 == 121) {
        forgetChannel(s, status & 0x0f);
        return;
    }
    for (UInt32 i = 0; i < s->stateCount; i++) {
        struct midiState *e = &s->state[i];
        if (e->status == status && (kind != 0xb0 || e->data1 == data1)) {
            memmove(e, e + 1, sizeof(*e) * (s->stateCount - i - 1));
            s->stateCount--;
            break;
        }
    }
    if (s->stateCount < STATE_MAX)
        s->state[s->stateCount++] = (struct midiState){ status, data1, data2 };
}

static void prepare(struct pdSynth *s, tsf *f)
{
    setupChannels(f, s->rate, s->volume);
    for (UInt32 i = 0; i < s->stateCount; i++)
        apply(f, s->state[i].status, s->state[i].data1, s->state[i].data2);
}

// maps the bank if the synth has none, outside the instance's lock so rendering goes on meanwhile
static OSStatus ensureLoaded(struct pdSynth *s)
{
    pthread_mutex_lock(&s->lock);
    Boolean have = s->font != NULL;
    char path[sizeof(s->path)];
    memcpy(path, s->path, sizeof(path));
    pthread_mutex_unlock(&s->lock);
    if (have)
        return noErr;

    struct bank *b = NULL;
    tsf *f = acquireBank(path, &b);
    if (f == NULL)
        return kAudioUnitErr_FailedInitialization;
    pthread_mutex_lock(&s->lock);
    if (s->font == NULL && strcmp(path, s->path) == 0) {
        prepare(s, f);
        s->font = f;
        s->bank = b;
        s->idleFrames = 0;
        f = NULL;
    }
    pthread_mutex_unlock(&s->lock);
    if (f)
        releaseBank(b, f);
    return noErr;
}

// drops the synth's bank, returning what to release once the lock is let go
static void detach(struct pdSynth *s, tsf **outFont, struct bank **outBank)
{
    *outFont = s->font;
    *outBank = s->bank;
    s->font = NULL;
    s->bank = NULL;
}

static void pathOf(CFURLRef url, char *path, size_t size)
{
    if (url == NULL || !CFURLGetFileSystemRepresentation(url, true, (UInt8 *)path, (CFIndex)size))
        strlcpy(path, PD_SYNTH_DEFAULT_BANK, size);
}

struct pdSynth *PDSynthNew(void)
{
    struct pdSynth *s = calloc(1, sizeof(*s));

    if (s == NULL)
        return NULL;
    pthread_mutex_init(&s->lock, NULL);
    s->rate = 44100;
    pathOf(NULL, s->path, sizeof(s->path));
    return s;
}

void PDSynthDispose(struct pdSynth *s)
{
    if (s == NULL)
        return;
    if (s->font)
        releaseBank(s->bank, s->font);
    if (s->url)
        CFRelease(s->url);
    free(s->scratch);
    pthread_mutex_destroy(&s->lock);
    free(s);
}

// cheap: the bank waits for the first note
OSStatus PDSynthInitialize(struct pdSynth *s, Float64 sampleRate)
{
    if (s->scratch == NULL && (s->scratch = malloc(sizeof(float) * 2 * SCRATCH_FRAMES)) == NULL)
        return kAudio_MemFullError;
    if (access(s->path, R_OK) != 0)
        return kAudioUnitErr_FailedInitialization;
    pthread_mutex_lock(&s->lock);
    s->rate = sampleRate > 0 ? sampleRate : 44100;
    if (s->font)
        prepare(s, s->font);
    s->initialized = true;
    pthread_mutex_unlock(&s->lock);
    return noErr;
}

OSStatus PDSynthPreload(struct pdSynth *s)
{
    return s && s->initialized ? ensureLoaded(s) : noErr;
}

// the new bank is parsed (its headers only) before it replaces the current one, a bank TSF cannot read is refused
OSStatus PDSynthSetBank(struct pdSynth *s, CFURLRef url)
{
    char path[sizeof(s->path)];
    struct bank *b = NULL;

    pathOf(url, path, sizeof(path));
    tsf *f = acquireBank(path, &b);
    if (f == NULL)
        return kAudioUnitErr_InvalidPropertyValue;
    tsf *old;
    struct bank *oldBank;
    pthread_mutex_lock(&s->lock);
    detach(s, &old, &oldBank);
    prepare(s, f);
    s->font = f;
    s->bank = b;
    s->idleFrames = 0;
    strlcpy(s->path, path, sizeof(s->path));
    if (url)
        CFRetain(url);
    if (s->url)
        CFRelease(s->url);
    s->url = url;
    pthread_mutex_unlock(&s->lock);
    if (old)
        releaseBank(oldBank, old);
    return noErr;
}

CFURLRef PDSynthCopyBank(struct pdSynth *s)
{
    pthread_mutex_lock(&s->lock);
    CFURLRef url = s->url ? CFRetain(s->url) : NULL;
    pthread_mutex_unlock(&s->lock);
    if (url)
        return url;
    return CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)PD_SYNTH_DEFAULT_BANK, strlen(PD_SYNTH_DEFAULT_BANK), false);
}

UInt32 PDSynthInstrumentCount(struct pdSynth *s)
{
    if (s->initialized)
        ensureLoaded(s);
    pthread_mutex_lock(&s->lock);
    UInt32 n = s->font ? (UInt32)tsf_get_presetcount(s->font) : 0;
    pthread_mutex_unlock(&s->lock);
    return n;
}

void PDSynthSetVolume(struct pdSynth *s, Float32 decibels)
{
    pthread_mutex_lock(&s->lock);
    s->volume = decibels;
    if (s->font)
        tsf_set_volume(s->font, powf(10.0f, (decibels - HEADROOM_DB) / 20.0f));
    pthread_mutex_unlock(&s->lock);
}

Float32 PDSynthVolume(struct pdSynth *s)
{
    return s->volume;
}

OSStatus PDSynthMIDI(struct pdSynth *s, UInt32 status, UInt32 data1, UInt32 data2)
{
    UInt8 st = (UInt8)status, d1 = data1 & 0x7f, d2 = data2 & 0x7f;
    Boolean noteOn = (st & 0xf0) == 0x90 && d2 != 0;

    if (!s->initialized)
        return kAudioUnitErr_Uninitialized;
    // the first note brings the bank in, everything before it is only remembered
    if (noteOn && s->font == NULL) {
        OSStatus err = ensureLoaded(s);
        if (err != noErr)
            return err;
    }
    pthread_mutex_lock(&s->lock);
    remember(s, st, d1, d2);
    if (s->font) {
        apply(s->font, st, d1, d2);
        if (noteOn)
            s->idleFrames = 0;
    }
    pthread_mutex_unlock(&s->lock);
    return noErr;
}

// GM and GS resets put every channel back to its power-on state, other system exclusive messages are ignored
OSStatus PDSynthSysEx(struct pdSynth *s, const UInt8 *data, UInt32 length)
{
    static const UInt8 gmOn[] = { 0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7 };
    static const UInt8 gsReset[] = { 0xf0, 0x41, 0x10, 0x42, 0x12, 0x40, 0x00, 0x7f, 0x00, 0x41, 0xf7 };

    if (data == NULL)
        return kAudio_ParamError;
    if ((length == sizeof(gmOn) && memcmp(data, gmOn, length) == 0) || (length == sizeof(gsReset) && memcmp(data, gsReset, length) == 0))
        PDSynthReset(s);
    return noErr;
}

void PDSynthReset(struct pdSynth *s)
{
    pthread_mutex_lock(&s->lock);
    s->stateCount = 0;
    if (s->font) {
        tsf_note_off_all(s->font);
        setupChannels(s->font, s->rate, s->volume);
    }
    pthread_mutex_unlock(&s->lock);
}

static void silence(UInt32 frames, AudioBufferList *ioData)
{
    for (UInt32 b = 0; b < ioData->mNumberBuffers; b++) {
        UInt32 bytes = ioData->mBuffers[b].mNumberChannels * frames * (UInt32)sizeof(float);
        if (ioData->mBuffers[b].mData)
            memset(ioData->mBuffers[b].mData, 0, bytes < ioData->mBuffers[b].mDataByteSize ? bytes : ioData->mBuffers[b].mDataByteSize);
    }
}

OSStatus PDSynthRender(struct pdSynth *s, AudioUnitRenderActionFlags *flags, UInt32 frames, AudioBufferList *ioData)
{
    pthread_mutex_lock(&s->lock);
    if (!s->initialized) {
        pthread_mutex_unlock(&s->lock);
        return kAudioUnitErr_Uninitialized;
    }
    Boolean silent = s->font == NULL || tsf_active_voice_count(s->font) == 0;
    if (silent) {
        // nothing sounding: no need to run the voices, and after a long quiet the bank can go
        silence(frames, ioData);
        tsf *old = NULL;
        struct bank *oldBank = NULL;
        if (s->font && (s->idleFrames += frames) > (UInt64)(s->rate * IDLE_SECONDS))
            detach(s, &old, &oldBank);
        pthread_mutex_unlock(&s->lock);
        if (old)
            releaseBank(oldBank, old);
        if (flags)
            *flags |= kAudioUnitRenderAction_OutputIsSilence;
        return noErr;
    }
    s->idleFrames = 0;
    UInt32 buffers = ioData->mNumberBuffers;
    if (buffers == 1 && ioData->mBuffers[0].mNumberChannels == 2) {
        if (ioData->mBuffers[0].mDataByteSize < frames * 2 * sizeof(float)) {
            pthread_mutex_unlock(&s->lock);
            return kAudio_ParamError;
        }
        tsf_render_float(s->font, ioData->mBuffers[0].mData, (int)frames, 0);
    } else {
        // mono gets the left channel, separate buffers get left and right, any further ones silence
        for (UInt32 done = 0; done < frames;) {
            UInt32 n = frames - done < SCRATCH_FRAMES ? frames - done : SCRATCH_FRAMES;
            tsf_render_float(s->font, s->scratch, (int)n, 0);
            for (UInt32 b = 0; b < buffers; b++) {
                float *out = (float *)ioData->mBuffers[b].mData + done;
                if (ioData->mBuffers[b].mDataByteSize < (done + n) * sizeof(float))
                    continue;
                for (UInt32 i = 0; i < n; i++)
                    out[i] = b < 2 ? s->scratch[2 * i + b] : 0.0f;
            }
            done += n;
        }
    }
    pthread_mutex_unlock(&s->lock);
    return noErr;
}

OSStatus MusicDeviceMIDIEvent(MusicDeviceComponent unit, UInt32 status, UInt32 data1, UInt32 data2, UInt32 offset)
{
    (void)offset;
    if (unit == NULL)
        return kAudio_ParamError;
    struct pdSynth *s = PDAudioUnitSynth(unit);
    if (s == NULL)
        return kAudioUnitErr_InvalidProperty;
    if ((status & 0xf0) < 0x80 || (status & 0xf0) == 0xf0)
        return kAudio_ParamError;
    return PDSynthMIDI(s, status, data1, data2);
}

OSStatus MusicDeviceSysEx(MusicDeviceComponent unit, const UInt8 *data, UInt32 length)
{
    if (unit == NULL)
        return kAudio_ParamError;
    struct pdSynth *s = PDAudioUnitSynth(unit);
    if (s == NULL)
        return kAudioUnitErr_InvalidProperty;
    return PDSynthSysEx(s, data, length);
}
