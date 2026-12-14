// PDAudioCodec.h - internal helpers for compressed audio format/cookie parsing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDAUDIOCODEC_H
#define PDAUDIOCODEC_H

#include <AudioToolbox/AudioToolbox.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

static inline bool pd_is_supported_compressed_format(UInt32 fmt)
{
    switch (fmt) {
    case kAudioFormatMPEG4AAC:
    case kAudioFormatMPEG4AAC_HE:
    case kAudioFormatMPEG4AAC_HE_V2:
    case kAudioFormatMPEG4AAC_LD:
    case kAudioFormatMPEG4AAC_ELD:
    case kAudioFormatMPEGLayer3:
    case kAudioFormatOpus:
    case kAudioFormatFLAC:
    case kAudioFormatAppleLossless:
    case kAudioFormatAC3:
    case kAudioFormatEnhancedAC3:
        return true;
    default:
        return false;
    }
}

static inline AudioChannelLayoutTag pd_channel_layout_tag_for_count(UInt32 ch)
{
    switch (ch) {
    case 1: return kAudioChannelLayoutTag_Mono;
    case 2: return kAudioChannelLayoutTag_Stereo;
    case 3: return kAudioChannelLayoutTag_MPEG_3_0_A;
    case 4: return kAudioChannelLayoutTag_MPEG_4_0_A;
    case 5: return kAudioChannelLayoutTag_MPEG_5_0_A;
    case 6: return kAudioChannelLayoutTag_MPEG_5_1_A;
    case 8: return kAudioChannelLayoutTag_MPEG_7_1_A;
    default: return kAudioChannelLayoutTag_Unknown | ch;
    }
}

// Read ISO 14496-1 expandable descriptor length (up to 4 bytes, 7 bits each)
static inline bool pd_read_mp4_len(const uint8_t *p, size_t end, size_t *pos, size_t *lenOut)
{
    size_t len = 0;
    for (int i = 0; i < 4; i++) {
        if (*pos >= end)
            return false;
        uint8_t b = p[(*pos)++];
        len = (len << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0) {
            *lenOut = len;
            return true;
        }
    }
    *lenOut = len;
    return true;
}

// Unwrap an MP4 esds box/descriptor into raw AudioSpecificConfig bytes.
// If the input is already raw AudioSpecificConfig (not starting with tag 0x03/0x04/0x05),
// returns the original pointer and size unchanged.
static inline void pd_extract_aac_asc(const uint8_t *cookie, size_t size,
                                      const uint8_t **ascOut, size_t *ascSizeOut)
{
    *ascOut = cookie;
    *ascSizeOut = size;
    if (!cookie || size < 2)
        return;

    size_t pos = 0;
    // Skip optional full-box header if someone passed a full esds atom
    if (size >= 12 && cookie[4] == 'e' && cookie[5] == 's' && cookie[6] == 'd' && cookie[7] == 's')
        pos = 12;

    if (pos >= size)
        return;

    // ES_Descriptor (tag 0x03)
    if (cookie[pos] == 0x03) {
        pos++;
        size_t dlen = 0;
        if (!pd_read_mp4_len(cookie, size, &pos, &dlen) || pos + 3 > size)
            return;
        uint8_t flags = cookie[pos + 2];
        pos += 3;
        if (flags & 0x80u) pos += 2; // streamDependenceFlag
        if (flags & 0x40u) {         // URL_Flag
            if (pos >= size) return;
            pos += 1 + cookie[pos];
        }
        if (flags & 0x20u) pos += 2; // OCRstreamFlag
    }

    // DecoderConfigDescriptor (tag 0x04)
    if (pos < size && cookie[pos] == 0x04) {
        pos++;
        size_t dlen = 0;
        if (!pd_read_mp4_len(cookie, size, &pos, &dlen) || pos + 13 > size)
            return;
        pos += 13; // objectTypeIndication(1) + streamType(1) + bufferSizeDB(3) + maxBitrate(4) + avgBitrate(4)
    }

    // DecoderSpecificInfo (tag 0x05)
    if (pos < size && cookie[pos] == 0x05) {
        pos++;
        size_t dlen = 0;
        if (!pd_read_mp4_len(cookie, size, &pos, &dlen))
            return;
        if (pos + dlen <= size && dlen >= 2) {
            *ascOut = cookie + pos;
            *ascSizeOut = dlen;
        }
    }
}

typedef struct {
    UInt32 formatID;
    double sampleRate;
    UInt32 channels;
    UInt32 framesPerPacket;
} pd_aac_info_t;

static inline uint32_t pd_get_bits(const uint8_t *buf, size_t size, size_t *bitpos, int n)
{
    uint32_t val = 0;
    for (int i = 0; i < n; i++) {
        size_t byteIdx = *bitpos >> 3;
        int bitIdx = 7 - (int)(*bitpos & 7);
        val <<= 1;
        if (byteIdx < size)
            val |= (buf[byteIdx] >> bitIdx) & 1u;
        (*bitpos)++;
    }
    return val;
}

// Parse ISO 14496-3 AudioSpecificConfig (raw or inside esds)
static inline bool pd_parse_aac_cookie(const uint8_t *cookie, size_t size, pd_aac_info_t *info)
{
    static const double kFreqTable[13] = {
        96000, 88200, 64000, 48000, 44100, 32000, 24000,
        22050, 16000, 12000, 11025, 8000, 7350
    };
    static const UInt32 kChanTable[8] = { 0, 1, 2, 3, 4, 5, 6, 8 };

    const uint8_t *asc = NULL;
    size_t ascSize = 0;
    pd_extract_aac_asc(cookie, size, &asc, &ascSize);
    if (!asc || ascSize < 2)
        return false;

    size_t bp = 0;
    uint32_t aot = pd_get_bits(asc, ascSize, &bp, 5);
    if (aot == 31)
        aot = 32 + pd_get_bits(asc, ascSize, &bp, 6);

    uint32_t freqIdx = pd_get_bits(asc, ascSize, &bp, 4);
    double sr = 0;
    if (freqIdx == 15) {
        sr = (double)pd_get_bits(asc, ascSize, &bp, 24);
    } else if (freqIdx < 13) {
        sr = kFreqTable[freqIdx];
    }
    uint32_t chanCfg = pd_get_bits(asc, ascSize, &bp, 4);
    UInt32 ch = chanCfg < 8 ? kChanTable[chanCfg] : 2;

    UInt32 fmt = kAudioFormatMPEG4AAC;
    UInt32 fpp = 1024;

    if (aot == 5 || aot == 29) {
        // Explicit SBR (HE-AAC) or PS (HE-AACv2)
        uint32_t extFreqIdx = pd_get_bits(asc, ascSize, &bp, 4);
        if (extFreqIdx == 15)
            sr = (double)pd_get_bits(asc, ascSize, &bp, 24);
        else if (extFreqIdx < 13)
            sr = kFreqTable[extFreqIdx];
        fmt = (aot == 29) ? kAudioFormatMPEG4AAC_HE_V2 : kAudioFormatMPEG4AAC_HE;
        fpp = 2048;
        if (aot == 29 && ch == 1)
            ch = 2;
    } else if (aot == 23) {
        fmt = kAudioFormatMPEG4AAC_LD;
        fpp = 512;
    } else if (aot == 39) {
        fmt = kAudioFormatMPEG4AAC_ELD;
        fpp = 512;
    }

    if (sr <= 0)
        return false;
    info->formatID = fmt;
    info->sampleRate = sr;
    info->channels = ch ? ch : 2;
    info->framesPerPacket = fpp;
    return true;
}

static inline void pd_fill_compressed_asbd(AudioStreamBasicDescription *f)
{
    if (f->mFramesPerPacket == 0) {
        switch (f->mFormatID) {
        case kAudioFormatMPEG4AAC:
            f->mFramesPerPacket = 1024;
            break;
        case kAudioFormatMPEG4AAC_HE:
        case kAudioFormatMPEG4AAC_HE_V2:
            f->mFramesPerPacket = 2048;
            break;
        case kAudioFormatMPEG4AAC_LD:
        case kAudioFormatMPEG4AAC_ELD:
            f->mFramesPerPacket = 512;
            break;
        case kAudioFormatMPEGLayer3:
            f->mFramesPerPacket = (f->mSampleRate > 0 && f->mSampleRate < 32000) ? 576 : 1152;
            break;
        case kAudioFormatOpus:
            f->mFramesPerPacket = 960;
            if (f->mSampleRate == 0)
                f->mSampleRate = 48000;
            break;
        case kAudioFormatFLAC:
        case kAudioFormatAppleLossless:
            f->mFramesPerPacket = 4096;
            break;
        case kAudioFormatAC3:
        case kAudioFormatEnhancedAC3:
            f->mFramesPerPacket = 1536;
            break;
        default:
            break;
        }
    }
    if (f->mChannelsPerFrame == 0)
        f->mChannelsPerFrame = 2;
    if (f->mSampleRate == 0)
        f->mSampleRate = 48000;
}

#endif
