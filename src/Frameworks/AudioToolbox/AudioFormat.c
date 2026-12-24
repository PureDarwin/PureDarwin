// AudioFormat.c - format and channel layout queries for linear PCM and compressed audio, plus file stream stubs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <AudioToolbox/AudioToolbox.h>
#include "PDAudioCodec.h"
#include <stdlib.h>
#include <string.h>

static UInt32 layoutSize(UInt32 descriptions)
{
    return (UInt32)(offsetof(AudioChannelLayout, mChannelDescriptions) + descriptions * sizeof(AudioChannelDescription));
}

static UInt32 channelsInLayout(const AudioChannelLayout *l)
{
    if (l->mChannelLayoutTag == kAudioChannelLayoutTag_UseChannelDescriptions)
        return l->mNumberChannelDescriptions;
    if (l->mChannelLayoutTag == kAudioChannelLayoutTag_UseChannelBitmap)
        return (UInt32)__builtin_popcount(l->mChannelBitmap);
    return AudioChannelLayoutTag_GetNumberOfChannels(l->mChannelLayoutTag);
}

static OSStatus fillFormatInfo(AudioStreamBasicDescription *f)
{
    if (f->mFormatID == kAudioFormatLinearPCM) {
        if (f->mBitsPerChannel == 0)
            f->mBitsPerChannel = (f->mFormatFlags & kAudioFormatFlagIsFloat) ? 32 : 16;
        UInt32 sample = f->mBitsPerChannel / 8;
        f->mFramesPerPacket = 1;
        if (f->mBytesPerFrame == 0)
            f->mBytesPerFrame = (f->mFormatFlags & kAudioFormatFlagIsNonInterleaved) ? sample : sample * f->mChannelsPerFrame;
        f->mBytesPerPacket = f->mBytesPerFrame;
        return noErr;
    }
    if (pd_is_supported_compressed_format(f->mFormatID)) {
        pd_fill_compressed_asbd(f);
        return noErr;
    }
    return kAudioFormatUnsupportedDataFormatError;
}

// a property's size for its specifier, and its value when out is given
static OSStatus formatProperty(AudioFormatPropertyID id, UInt32 specSize, const void *spec, UInt32 *size, void *out)
{
    switch (id) {
    case kAudioFormatProperty_FormatInfo: {
        *size = sizeof(AudioStreamBasicDescription);
        // Apple's API passes the partial ASBD in out (with spec == NULL, specSize == 0) and updates it in-place;
        // also accept callers that pass the ASBD in spec.
        if (spec != NULL) {
            if (specSize < sizeof(AudioStreamBasicDescription))
                return kAudioFormatBadSpecifierSizeError;
            AudioStreamBasicDescription f = *(const AudioStreamBasicDescription *)spec;
            OSStatus err = fillFormatInfo(&f);
            if (err != noErr)
                return err;
            if (out)
                memcpy(out, &f, sizeof(f));
            return noErr;
        }
        if (specSize != 0)
            return kAudioFormatBadSpecifierSizeError;
        if (out != NULL) {
            AudioStreamBasicDescription f = *(const AudioStreamBasicDescription *)out;
            OSStatus err = fillFormatInfo(&f);
            if (err != noErr)
                return err;
            memcpy(out, &f, sizeof(f));
        }
        return noErr;
    }
    case kAudioFormatProperty_FormatIsVBR: {
        if (spec == NULL || specSize < sizeof(AudioStreamBasicDescription))
            return kAudioFormatBadSpecifierSizeError;
        const AudioStreamBasicDescription *f = spec;
        *size = sizeof(UInt32);
        if (f->mFormatID == kAudioFormatLinearPCM) {
            if (out)
                *(UInt32 *)out = 0;
            return noErr;
        }
        if (pd_is_supported_compressed_format(f->mFormatID)) {
            if (out)
                *(UInt32 *)out = (f->mBytesPerPacket == 0) ? 1 : 0;
            return noErr;
        }
        return kAudioFormatUnsupportedDataFormatError;
    }
    case kAudioFormatProperty_FormatIsExternallyFramed: {
        if (spec == NULL || specSize < sizeof(AudioStreamBasicDescription))
            return kAudioFormatBadSpecifierSizeError;
        const AudioStreamBasicDescription *f = spec;
        *size = sizeof(UInt32);
        if (f->mFormatID == kAudioFormatLinearPCM || f->mFormatID == kAudioFormatMPEGLayer3) {
            if (out)
                *(UInt32 *)out = 0;
            return noErr;
        }
        if (pd_is_supported_compressed_format(f->mFormatID)) {
            if (out)
                *(UInt32 *)out = 1;
            return noErr;
        }
        return kAudioFormatUnsupportedDataFormatError;
    }
    case kAudioFormatProperty_DecodeFormatIDs: {
        static const UInt32 kDecodeIds[] = {
            kAudioFormatLinearPCM,
            kAudioFormatMPEG4AAC,
            kAudioFormatMPEG4AAC_HE,
            kAudioFormatMPEG4AAC_HE_V2,
            kAudioFormatMPEGLayer3,
            kAudioFormatOpus,
            kAudioFormatFLAC,
            kAudioFormatAppleLossless,
            kAudioFormatAC3,
            kAudioFormatEnhancedAC3
        };
        *size = sizeof(kDecodeIds);
        if (out)
            memcpy(out, kDecodeIds, sizeof(kDecodeIds));
        return noErr;
    }
    case kAudioFormatProperty_EncodeFormatIDs:
        *size = sizeof(UInt32);
        if (out)
            *(UInt32 *)out = kAudioFormatLinearPCM;
        return noErr;
    case kAudioFormatProperty_FormatList:
    case kAudioFormatProperty_OutputFormatList: {
        if (spec == NULL || specSize < sizeof(AudioFormatInfo))
            return kAudioFormatBadSpecifierSizeError;
        const AudioFormatInfo *fi = (const AudioFormatInfo *)spec;
        AudioFormatListItem item;
        memset(&item, 0, sizeof(item));
        item.mASBD = fi->mASBD;

        if (item.mASBD.mFormatID == kAudioFormatMPEG4AAC ||
            item.mASBD.mFormatID == kAudioFormatMPEG4AAC_HE ||
            item.mASBD.mFormatID == kAudioFormatMPEG4AAC_HE_V2 ||
            item.mASBD.mFormatID == kAudioFormatMPEG4AAC_LD ||
            item.mASBD.mFormatID == kAudioFormatMPEG4AAC_ELD) {
            pd_aac_info_t aac;
            if (fi->mMagicCookie && fi->mMagicCookieSize >= 2 &&
                pd_parse_aac_cookie((const uint8_t *)fi->mMagicCookie, fi->mMagicCookieSize, &aac)) {
                item.mASBD.mFormatID = aac.formatID;
                item.mASBD.mSampleRate = aac.sampleRate;
                item.mASBD.mChannelsPerFrame = aac.channels;
                item.mASBD.mFramesPerPacket = aac.framesPerPacket;
                item.mASBD.mBytesPerPacket = 0;
                item.mASBD.mBytesPerFrame = 0;
                item.mASBD.mBitsPerChannel = 0;
            } else {
                pd_fill_compressed_asbd(&item.mASBD);
            }
        } else if (pd_is_supported_compressed_format(item.mASBD.mFormatID)) {
            pd_fill_compressed_asbd(&item.mASBD);
        } else if (item.mASBD.mFormatID == kAudioFormatLinearPCM) {
            fillFormatInfo(&item.mASBD);
        } else {
            return kAudioFormatUnsupportedDataFormatError;
        }

        item.mChannelLayoutTag = pd_channel_layout_tag_for_count(item.mASBD.mChannelsPerFrame);
        *size = sizeof(AudioFormatListItem);
        if (out)
            memcpy(out, &item, sizeof(item));
        return noErr;
    }
    case kAudioFormatProperty_ChannelLayoutForTag: {
        if (spec == NULL || specSize < sizeof(AudioChannelLayoutTag))
            return kAudioFormatBadSpecifierSizeError;
        AudioChannelLayoutTag tag = *(const AudioChannelLayoutTag *)spec;
        if (tag == kAudioChannelLayoutTag_UseChannelDescriptions || tag == kAudioChannelLayoutTag_UseChannelBitmap)
            return kAudioFormatUnknownFormatError;
        *size = layoutSize(0);
        if (out) {
            memset(out, 0, *size);
            ((AudioChannelLayout *)out)->mChannelLayoutTag = tag;
        }
        return noErr;
    }
    case kAudioFormatProperty_NumberOfChannelsForLayout:
        if (spec == NULL || specSize < layoutSize(0))
            return kAudioFormatBadSpecifierSizeError;
        *size = sizeof(UInt32);
        if (out)
            *(UInt32 *)out = channelsInLayout(spec);
        return noErr;
    case kAudioFormatProperty_TagForChannelLayout: {
        if (spec == NULL || specSize < layoutSize(0))
            return kAudioFormatBadSpecifierSizeError;
        const AudioChannelLayout *l = spec;
        UInt32 n = channelsInLayout(l);
        AudioChannelLayoutTag tag = l->mChannelLayoutTag;
        if (tag == kAudioChannelLayoutTag_UseChannelDescriptions || tag == kAudioChannelLayoutTag_UseChannelBitmap)
            tag = n == 1 ? kAudioChannelLayoutTag_Mono : n == 2 ? kAudioChannelLayoutTag_Stereo : 0;
        if (tag == 0)
            return kAudioFormatUnknownFormatError;
        *size = sizeof(UInt32);
        if (out)
            *(UInt32 *)out = tag;
        return noErr;
    }
    }
    return kAudioFormatUnsupportedPropertyError;
}

OSStatus AudioFormatGetPropertyInfo(AudioFormatPropertyID id, UInt32 specSize, const void *spec, UInt32 *outSize)
{
    UInt32 size = 0;
    if (outSize == NULL)
        return kAudio_ParamError;
    OSStatus err = formatProperty(id, specSize, spec, &size, NULL);
    if (err == noErr)
        *outSize = size;
    return err;
}

OSStatus AudioFormatGetProperty(AudioFormatPropertyID id, UInt32 specSize, const void *spec, UInt32 *ioSize, void *out)
{
    UInt32 size = 0;
    if (ioSize == NULL)
        return kAudio_ParamError;
    // FormatInfo with spec == NULL is an in-out property: read the caller's ASBD from out and update it in-place
    if (id == kAudioFormatProperty_FormatInfo && spec == NULL && specSize == 0) {
        if (out == NULL || *ioSize < sizeof(AudioStreamBasicDescription))
            return kAudioFormatBadPropertySizeError;
        AudioStreamBasicDescription f = *(const AudioStreamBasicDescription *)out;
        OSStatus err = fillFormatInfo(&f);
        if (err != noErr)
            return err;
        memcpy(out, &f, sizeof(f));
        *ioSize = sizeof(f);
        return noErr;
    }
    OSStatus err = formatProperty(id, specSize, spec, &size, NULL);
    if (err != noErr)
        return err;
    if (out == NULL || *ioSize < size)
        return kAudioFormatBadPropertySizeError;
    void *buffer = calloc(1, size);
    if (buffer == NULL)
        return kAudio_MemFullError;
    err = formatProperty(id, specSize, spec, &size, buffer);
    if (err == noErr) {
        memcpy(out, buffer, size);
        *ioSize = size;
    }
    free(buffer);
    return err;
}

// the parser accepts a stream, then finds no container it can read in the bytes
struct OpaqueAudioFileStreamID {
    void *clientData;
    AudioFileStream_PropertyListenerProc listener;
    AudioFileStream_PacketsProc packets;
    AudioFileTypeID hint;
};

OSStatus AudioFileStreamOpen(void *clientData, AudioFileStream_PropertyListenerProc listener, AudioFileStream_PacketsProc packets,
                             AudioFileTypeID hint, AudioFileStreamID *outStream)
{
    if (listener == NULL || packets == NULL || outStream == NULL)
        return kAudio_ParamError;
    AudioFileStreamID s = calloc(1, sizeof(*s));
    if (s == NULL)
        return kAudio_MemFullError;
    *s = (struct OpaqueAudioFileStreamID){ clientData, listener, packets, hint };
    *outStream = s;
    return noErr;
}

OSStatus AudioFileStreamParseBytes(AudioFileStreamID s, UInt32 size, const void *data, AudioFileStreamParseFlags flags)
{
    (void)flags;
    if (s == NULL || (data == NULL && size))
        return kAudio_ParamError;
    return size ? kAudioFileStreamError_UnsupportedFileType : noErr;
}

OSStatus AudioFileStreamGetPropertyInfo(AudioFileStreamID s, AudioFileStreamPropertyID id, UInt32 *outSize, Boolean *outWritable)
{
    (void)id;
    if (s == NULL)
        return kAudio_ParamError;
    if (outSize)
        *outSize = 0;
    if (outWritable)
        *outWritable = false;
    return kAudioFileStreamError_UnsupportedProperty;
}

OSStatus AudioFileStreamGetProperty(AudioFileStreamID s, AudioFileStreamPropertyID id, UInt32 *ioSize, void *out)
{
    (void)id;
    (void)ioSize;
    (void)out;
    return s ? kAudioFileStreamError_UnsupportedProperty : kAudio_ParamError;
}

OSStatus AudioFileStreamClose(AudioFileStreamID s)
{
    if (s == NULL)
        return kAudio_ParamError;
    free(s);
    return noErr;
}

// audio files: no file type writers, so a file can not be created over callbacks and nothing is ever open
typedef struct OpaqueAudioFileID *AudioFileID;

enum { kAudioFileUnsupportedFileTypeError = 'typ?', kAudioFileNotOpenError = -38 };

OSStatus AudioFileInitializeWithCallbacks(void *clientData, void *readFunc, void *writeFunc, void *getSizeFunc, void *setSizeFunc,
                                          UInt32 fileType, const void *format, UInt32 flags, AudioFileID *fileOut)
{
    if (fileOut)
        *fileOut = NULL;
    return kAudioFileUnsupportedFileTypeError;
}

OSStatus AudioFileClose(AudioFileID file)
{
    return kAudioFileNotOpenError;
}

OSStatus AudioFileSetProperty(AudioFileID file, UInt32 propertyID, UInt32 dataSize, const void *data)
{
    return kAudioFileNotOpenError;
}

OSStatus AudioFileWritePackets(AudioFileID file, Boolean useCache, UInt32 numBytes, const void *packetDescriptions,
                               SInt64 startingPacket, UInt32 *numPackets, const void *buffer)
{
    return kAudioFileNotOpenError;
}

// no readers either, a file opened over callbacks is refused as one of an unknown type
OSStatus AudioFileOpenWithCallbacks(void *clientData, void *readFunc, void *writeFunc, void *getSizeFunc, void *setSizeFunc,
                                    UInt32 fileTypeHint, AudioFileID *fileOut)
{
    if (fileOut)
        *fileOut = NULL;
    return kAudioFileUnsupportedFileTypeError;
}

OSStatus AudioFileGetPropertyInfo(AudioFileID file, UInt32 propertyID, UInt32 *dataSize, UInt32 *isWritable)
{
    return kAudioFileNotOpenError;
}

OSStatus AudioFileGetProperty(AudioFileID file, UInt32 propertyID, UInt32 *dataSize, void *data)
{
    return kAudioFileNotOpenError;
}

OSStatus AudioFileReadPackets(AudioFileID file, Boolean useCache, UInt32 *numBytes, void *packetDescriptions, SInt64 startingPacket,
                              UInt32 *numPackets, void *buffer)
{
    return kAudioFileNotOpenError;
}

OSStatus AudioFileGetGlobalInfo(UInt32 propertyID, UInt32 specifierSize, void *specifier, UInt32 *dataSize, void *data)
{
    return kAudioFileUnsupportedFileTypeError;
}
