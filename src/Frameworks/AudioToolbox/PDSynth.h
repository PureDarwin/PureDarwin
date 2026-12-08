// PDSynth.h - the DLS synth's engine, private to AudioToolbox: AudioUnit.c keeps one per music device instance
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDSYNTH_H
#define PDSYNTH_H

#include <AudioToolbox/AudioToolbox.h>

// the General MIDI bank the synth plays when the app loads none, from the fluid-soundfont component
#define PD_SYNTH_DEFAULT_BANK "/System/Library/Audio/Sounds/Banks/FluidR3_GM.sf2"

struct pdSynth;

struct pdSynth *PDSynthNew(void);
void PDSynthDispose(struct pdSynth *s);
// sets the output rate and checks the bank is there, it is mapped at the first note or PDSynthPreload
OSStatus PDSynthInitialize(struct pdSynth *s, Float64 sampleRate);
OSStatus PDSynthPreload(struct pdSynth *s);
// a NULL url goes back to the default bank, a bank TSF cannot read is refused and the current one kept
OSStatus PDSynthSetBank(struct pdSynth *s, CFURLRef url);
CFURLRef PDSynthCopyBank(struct pdSynth *s);
UInt32 PDSynthInstrumentCount(struct pdSynth *s);
void PDSynthSetVolume(struct pdSynth *s, Float32 decibels);
Float32 PDSynthVolume(struct pdSynth *s);
OSStatus PDSynthMIDI(struct pdSynth *s, UInt32 status, UInt32 data1, UInt32 data2);
OSStatus PDSynthSysEx(struct pdSynth *s, const UInt8 *data, UInt32 length);
void PDSynthReset(struct pdSynth *s);
// float samples, interleaved into one buffer or one buffer per channel, whatever shape ioData has
OSStatus PDSynthRender(struct pdSynth *s, AudioUnitRenderActionFlags *flags, UInt32 frames, AudioBufferList *ioData);

// the synth behind a music device instance, NULL for every other unit
struct pdSynth *PDAudioUnitSynth(AudioUnit u);

#endif
