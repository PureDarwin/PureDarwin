// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <AudioToolbox/AudioToolbox.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <mach/mach.h>
#include "common.h"

// a format 1 file at 96 ticks per beat: a tempo track (120 bpm, 60 bpm from beat 2), then a note track of 8 beats
static const UInt8 smf[] = {
    'M','T','h','d', 0,0,0,6, 0,1, 0,2, 0,96,
    'M','T','r','k', 0,0,0,20,
      0, 0xff,0x51,3, 0x07,0xa1,0x20,
      0x81,0x40, 0xff,0x51,3, 0x0f,0x42,0x40,
      0x81,0x40, 0xff,0x2f,0,
    'M','T','r','k', 0,0,0,13,
      0, 0x90,60,100,
      0x86,0x00, 0x80,60,0,
      0, 0xff,0x2f,0 };

static const AudioComponentDescription dls = { kAudioUnitType_MusicDevice, kAudioUnitSubType_DLSSynth, kAudioUnitManufacturer_Apple, 0, 0 };

// what reached a unit's output: frames, their energy and the loudest sample, from a post-render notification
struct meter {
    volatile double energy, peak;
    volatile UInt32 frames;
};

static void measure(struct meter *m, const AudioBufferList *io, UInt32 frames)
{
    for (UInt32 b = 0; b < io->mNumberBuffers; b++) {
        const float *x = io->mBuffers[b].mData;
        UInt32 n = frames * io->mBuffers[b].mNumberChannels;
        for (UInt32 i = 0; i < n; i++) {
            m->energy += (double)x[i] * x[i];
            if (fabs(x[i]) > m->peak)
                m->peak = fabs(x[i]);
        }
    }
    m->frames += frames;
}

static double rms(const struct meter *m)
{
    return m->frames ? sqrt(m->energy / (2.0 * m->frames)) : 0;
}

static OSStatus postRender(void *ref, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *io)
{
    (void)ts;
    (void)bus;
    if (*flags & kAudioUnitRenderAction_PostRender)
        measure(ref, io, frames);
    return noErr;
}

// renders the synth by hand, as an output would, into float stereo
static void pull(AudioUnit synth, struct meter *m, UInt32 slices)
{
    static float buf[2 * 512];
    AudioBufferList l = { 1, { { 2, sizeof buf, buf } } };
    AudioTimeStamp ts = { 0 };
    ts.mFlags = kAudioTimeStampSampleTimeValid;
    for (UInt32 i = 0; i < slices; i++) {
        AudioUnitRenderActionFlags flags = 0;
        l.mBuffers[0].mDataByteSize = sizeof buf;
        if (AudioUnitRender(synth, &flags, &ts, 0, 512, &l) == noErr)
            measure(m, &l, 512);
        ts.mSampleTime += 512;
    }
}

// this process's resident memory in MB
static double rssMB(void)
{
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) != KERN_SUCCESS)
        return 0;
    return info.resident_size / 1048576.0;
}

// the synth on its own: the default General MIDI bank, a note, its release, a bank it cannot read
static void synthAlone(void)
{
    AudioComponent c = AudioComponentFindNext(NULL, &dls);
    AudioUnit synth = NULL;
    CHECK(c != NULL && AudioComponentInstanceNew(c, &synth) == noErr && synth, "a DLS synth instance");
    if (synth == NULL)
        return;
    double before = rssMB();
    CHECK(AudioUnitInitialize(synth) == noErr, "the synth initializes with the default bank");
    printf("info resident %.1f MB before the synth, %.1f MB with it initialized and idle\n", before, rssMB());
    UInt32 count = 0, size = sizeof count;
    CHECK(AudioUnitGetProperty(synth, kMusicDeviceProperty_InstrumentCount, kAudioUnitScope_Global, 0, &count, &size) == noErr && count >= 128,
          "the default bank has the General MIDI set: %u instruments", (unsigned)count);
    struct meter quiet = { 0 }, note = { 0 }, after = { 0 };
    pull(synth, &quiet, 8);
    CHECK(quiet.peak == 0, "silence before any note: peak %.4f", quiet.peak);
    CHECK(MusicDeviceMIDIEvent(synth, 0xc0, 0, 0, 0) == noErr && MusicDeviceMIDIEvent(synth, 0x90, 60, 100, 0) == noErr, "program 1, note on");
    pull(synth, &note, 40);
    printf("info resident %.1f MB after the first note\n", rssMB());
    CHECK(rms(&note) > 0.01 && note.peak < 1.5, "a piano C4 sounds: rms %.4f peak %.4f", rms(&note), note.peak);
    MusicDeviceMIDIEvent(synth, 0x80, 60, 0, 0);
    pull(synth, &after, 400);
    struct meter tail = { 0 };
    pull(synth, &tail, 8);
    CHECK(tail.peak < 0.001, "the note releases to silence: peak %.5f", tail.peak);
    CHECK(MusicDeviceMIDIEvent(synth, 0x99, 38, 100, 0) == noErr, "a snare on the drum channel");
    struct meter drum = { 0 };
    pull(synth, &drum, 20);
    CHECK(rms(&drum) > 0.005, "the drum kit plays: rms %.4f", rms(&drum));
    CFURLRef bad = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/nonexistent.sf2", 16, false);
    CHECK(AudioUnitSetProperty(synth, kMusicDeviceProperty_SoundBankURL, kAudioUnitScope_Global, 0, &bad, sizeof bad) != noErr,
          "a bank that cannot be read is refused");
    CFRelease(bad);
    CFURLRef url = NULL;
    size = sizeof url;
    CHECK(AudioUnitGetProperty(synth, kMusicDeviceProperty_SoundBankURL, kAudioUnitScope_Global, 0, &url, &size) == noErr && url,
          "the bank's URL reads back");
    if (url)
        CFRelease(url);
    CHECK(AudioComponentInstanceDispose(synth) == noErr, "dispose the synth");
}

// a format 0 file at 480 ticks per beat and 120 bpm: a C major chord on strings for 2 beats, then a drum hit
static const UInt8 song[] = {
    'M','T','h','d', 0,0,0,6, 0,0, 0,1, 0x01,0xe0,
    'M','T','r','k', 0,0,0,48,
      0, 0xff,0x51,3, 0x07,0xa1,0x20,
      0, 0xc0,48,
      0, 0x90,60,100,
      0, 0x90,64,100,
      0, 0x90,67,100,
      0x87,0x40, 0x80,60,0,
      0, 0x80,64,0,
      0, 0x80,67,0,
      0, 0x99,36,120,
      0x83,0x60, 0x89,36,0,
      0, 0xff,0x2f,0 };

// a MIDI file from disk through MusicPlayer and the sequence's own graph, measured where it reaches the output unit
static void playFile(void)
{
    const char *path = "/tmp/music_test.mid";
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(song, 1, sizeof song, f);
        fclose(f);
    }
    MusicSequence seq = NULL;
    MusicPlayer player = NULL;
    AUGraph graph = NULL;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
    CHECK(NewMusicSequence(&seq) == noErr && MusicSequenceFileLoad(seq, url, 0, 0) == noErr, "load %s", path);
    CFRelease(url);
    CHECK(MusicSequenceGetAUGraph(seq, &graph) == noErr && AUGraphOpen(graph) == noErr, "open the sequence's graph");
    AudioUnit synth = NULL, output = NULL;
    UInt32 n = 0;
    AUGraphGetNodeCount(graph, &n);
    for (UInt32 i = 0; i < n; i++) {
        AUNode node;
        AudioComponentDescription d;
        AudioUnit u;
        AUGraphGetIndNode(graph, i, &node);
        AUGraphNodeInfo(graph, node, &d, &u);
        if (d.componentType == kAudioUnitType_MusicDevice)
            synth = u;
        else if (d.componentType == kAudioUnitType_Output)
            output = u;
    }
    CHECK(synth && output, "the graph's synth and output units");
    struct meter out = { 0 };
    CHECK(output && AudioUnitAddRenderNotify(output, postRender, &out) == noErr, "a render notification on the output");
    CHECK(NewMusicPlayer(&player) == noErr && MusicPlayerSetSequence(player, seq) == noErr && MusicPlayerPreroll(player) == noErr &&
          MusicPlayerStart(player) == noErr, "start playing the file");
    Boolean running = false;
    AUGraphIsRunning(graph, &running);
    printf("info the graph is %s\n", running ? "running on the output device" : "not running, no output device: pulling the synth");
    // the chord lasts a second, the drum another half
    if (running) {
        usleep(1300000);
    } else {
        for (int i = 0; i < 130 && synth; i++) {
            pull(synth, &out, 2);
            usleep(10000);
        }
    }
    MusicTimeStamp beat = 0;
    MusicPlayerGetTime(player, &beat);
    CHECK(beat > 2.0, "the clock passed the chord: beat %.2f", beat);
    CHECK(out.frames > 0 && rms(&out) > 0.01, "non-silent PCM reaches the output: %u frames, rms %.4f, peak %.4f", (unsigned)out.frames, rms(&out),
          out.peak);
    printf("info resident %.1f MB while the file plays\n", rssMB());
    CHECK(MusicPlayerStop(player) == noErr, "stop");
    if (output)
        AudioUnitRemoveRenderNotify(output, postRender, &out);
    CHECK(DisposeMusicPlayer(player) == noErr && DisposeMusicSequence(seq) == noErr, "dispose the player and the sequence with its graph");
    unlink(path);
}

int main(void)
{
    synthAlone();
    playFile();

    MusicSequence seq = NULL;
    MusicPlayer player = NULL;
    CHECK(NewMusicSequence(&seq) == noErr && seq, "new sequence");
    CFDataRef data = CFDataCreate(NULL, smf, sizeof smf);
    CHECK(MusicSequenceFileLoadData(seq, data, kMusicSequenceFile_MIDIType, 0) == noErr, "load an SMF");
    UInt32 tracks = 0;
    CHECK(MusicSequenceGetTrackCount(seq, &tracks) == noErr && tracks == 1, "one note track: %u", (unsigned)tracks);
    MusicTrack track = NULL;
    CHECK(MusicSequenceGetIndTrack(seq, 0, &track) == noErr && track, "track 0");
    CHECK(MusicSequenceGetIndTrack(seq, 1, &track) == kAudioToolboxErr_TrackIndexError, "track 1 is out of range");
    MusicSequenceGetIndTrack(seq, 0, &track);
    MusicTimeStamp len = 0;
    UInt32 size = sizeof len;
    CHECK(MusicTrackGetProperty(track, kSequenceTrackProperty_TrackLength, &len, &size) == noErr && len == 8.0, "track length %.2f beats", len);
    CFDataRef bad = CFDataCreate(NULL, (const UInt8 *)"RIFFxxxxxxxxxxxxxxxx", 20);
    CHECK(MusicSequenceFileLoadData(seq, bad, 0, 0) == kAudioToolboxErr_InvalidSequenceType, "not a MIDI file is refused");
    AUGraph graph = NULL;
    UInt32 nodes = 1;
    CHECK(MusicSequenceGetAUGraph(seq, &graph) == noErr && graph && AUGraphGetNodeCount(graph, &nodes) == noErr && nodes == 2,
          "the graph has a synth and an output node: %u", (unsigned)nodes);

    CHECK(NewMusicPlayer(&player) == noErr && player, "new player");
    CHECK(MusicPlayerStart(player) == kAudioToolboxErr_NoSequence, "start without a sequence fails");
    CHECK(MusicPlayerSetSequence(player, seq) == noErr && MusicPlayerPreroll(player) == noErr, "set sequence and preroll");
    CHECK(MusicPlayerStart(player) == noErr, "start");
    usleep(250000);
    MusicTimeStamp now = 0;
    CHECK(MusicPlayerGetTime(player, &now) == noErr && now > 0.4 && now < 0.8, "0.25 s at 120 bpm is half a beat: %.3f", now);
    CHECK(MusicPlayerStop(player) == noErr, "stop");
    MusicTimeStamp stopped = 0, later = 0;
    MusicPlayerGetTime(player, &stopped);
    usleep(100000);
    MusicPlayerGetTime(player, &later);
    CHECK(stopped == later, "the clock holds while stopped");
    MusicTimeStamp reset = -1;
    CHECK(MusicPlayerSetSequence(player, seq) == noErr && MusicPlayerGetTime(player, &reset) == noErr && reset == 0,
          "setting a sequence starts the clock over: %.3f", reset);
    CHECK(DisposeMusicPlayer(player) == noErr && DisposeMusicSequence(seq) == noErr, "dispose");
    DONE("MusicPlayer");
}
