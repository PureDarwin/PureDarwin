// AudioConverter.c - PCM conversion and compressed audio decoding (AAC, MP3, Opus, FLAC, ALAC, AC3) via libavcodec
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <AudioToolbox/AudioToolbox.h>
#include "PDAudioCodec.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#ifdef PD_HAVE_LIBAVCODEC_HEADERS
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
#include <libavutil/samplefmt.h>
#endif

#define MAX_CHANNELS 16

#ifdef PD_HAVE_LIBAVCODEC_HEADERS
typedef struct {
    void *libavcodec;
    void *libavutil;
    int initialized;
    int available;
    const AVCodec *(*avcodec_find_decoder_by_name)(const char *name);
    AVCodecContext *(*avcodec_alloc_context3)(const AVCodec *codec);
    void (*avcodec_free_context)(AVCodecContext **avctx);
    int (*avcodec_open2)(AVCodecContext *avctx, const AVCodec *codec, AVDictionary **options);
    int (*avcodec_send_packet)(AVCodecContext *avctx, const AVPacket *avpkt);
    int (*avcodec_receive_frame)(AVCodecContext *avctx, AVFrame *frame);
    void (*avcodec_flush_buffers)(AVCodecContext *avctx);
    AVPacket *(*av_packet_alloc)(void);
    void (*av_packet_free)(AVPacket **pkt);
    int (*av_new_packet)(AVPacket *pkt, int size);
    void (*av_packet_unref)(AVPacket *pkt);
    AVFrame *(*av_frame_alloc)(void);
    void (*av_frame_free)(AVFrame **frame);
    void (*av_frame_unref)(AVFrame *frame);
    void *(*av_mallocz)(size_t size);
} pd_lavc_t;

static pd_lavc_t sLavc;
static pthread_mutex_t sLavcLock = PTHREAD_MUTEX_INITIALIZER;

static int pd_lavc_load(void)
{
    pthread_mutex_lock(&sLavcLock);
    if (sLavc.initialized) {
        int ok = sLavc.available;
        pthread_mutex_unlock(&sLavcLock);
        return ok;
    }
    sLavc.initialized = 1;
    sLavc.libavutil = dlopen("/usr/lib/libavutil.60.dylib", RTLD_LAZY | RTLD_LOCAL);
    if (!sLavc.libavutil)
        sLavc.libavutil = dlopen("libavutil.60.dylib", RTLD_LAZY | RTLD_LOCAL);
    sLavc.libavcodec = dlopen("/usr/lib/libavcodec.62.dylib", RTLD_LAZY | RTLD_LOCAL);
    if (!sLavc.libavcodec)
        sLavc.libavcodec = dlopen("libavcodec.62.dylib", RTLD_LAZY | RTLD_LOCAL);
    if (!sLavc.libavcodec || !sLavc.libavutil) {
        if (sLavc.libavcodec) dlclose(sLavc.libavcodec);
        if (sLavc.libavutil) dlclose(sLavc.libavutil);
        sLavc.libavcodec = NULL;
        sLavc.libavutil = NULL;
        pthread_mutex_unlock(&sLavcLock);
        return 0;
    }
#define LOAD(lib, sym) do { sLavc.sym = dlsym(sLavc.lib, #sym); if (!sLavc.sym) goto fail; } while (0)
    LOAD(libavcodec, avcodec_find_decoder_by_name);
    LOAD(libavcodec, avcodec_alloc_context3);
    LOAD(libavcodec, avcodec_free_context);
    LOAD(libavcodec, avcodec_open2);
    LOAD(libavcodec, avcodec_send_packet);
    LOAD(libavcodec, avcodec_receive_frame);
    LOAD(libavcodec, avcodec_flush_buffers);
    LOAD(libavcodec, av_packet_alloc);
    LOAD(libavcodec, av_packet_free);
    LOAD(libavcodec, av_new_packet);
    LOAD(libavcodec, av_packet_unref);
    LOAD(libavutil, av_frame_alloc);
    LOAD(libavutil, av_frame_free);
    LOAD(libavutil, av_frame_unref);
    LOAD(libavutil, av_mallocz);
#undef LOAD
    sLavc.available = 1;
    pthread_mutex_unlock(&sLavcLock);
    return 1;
fail:
    dlclose(sLavc.libavcodec);
    dlclose(sLavc.libavutil);
    sLavc.libavcodec = NULL;
    sLavc.libavutil = NULL;
    pthread_mutex_unlock(&sLavcLock);
    return 0;
}

static const char *pd_lavc_decoder_name(UInt32 fmt)
{
    switch (fmt) {
    case kAudioFormatMPEG4AAC:
    case kAudioFormatMPEG4AAC_HE:
    case kAudioFormatMPEG4AAC_HE_V2:
    case kAudioFormatMPEG4AAC_LD:
    case kAudioFormatMPEG4AAC_ELD:
        return "aac";
    case kAudioFormatMPEGLayer3:
        return "mp3";
    case kAudioFormatOpus:
        return "opus";
    case kAudioFormatFLAC:
        return "flac";
    case kAudioFormatAppleLossless:
        return "alac";
    case kAudioFormatAC3:
        return "ac3";
    case kAudioFormatEnhancedAC3:
        return "eac3";
    default:
        return NULL;
    }
}
#endif

struct OpaqueAudioConverter {
    AudioStreamBasicDescription in, out;
    Boolean compressed;
    double step;          // input frames per output frame
    double position;      // read position in pending, in input frames
    float *pending;       // converted-to-float input frames, interleaved with in.mChannelsPerFrame
    size_t pendingFrames, pendingCapacity;
    Boolean ended;
    UInt32 quality;
    uint8_t *cookie;
    size_t cookieSize;
#ifdef PD_HAVE_LIBAVCODEC_HEADERS
    AVCodecContext *avctx;
    AVPacket *avpkt;
    AVFrame *avframe;
    Boolean avOpened;
#endif
};

static UInt32 bytesPerSample(const AudioStreamBasicDescription *f)
{
    return f->mBitsPerChannel / 8;
}

static Boolean isNonInterleaved(const AudioStreamBasicDescription *f)
{
    return (f->mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
}

Boolean PDAudioPCMFormatIsSupported(const AudioStreamBasicDescription *f)
{
    if (f == NULL || f->mFormatID != kAudioFormatLinearPCM || f->mSampleRate <= 0)
        return false;
    if (f->mChannelsPerFrame < 1 || f->mChannelsPerFrame > MAX_CHANNELS)
        return false;
    if (f->mFormatFlags & kAudioFormatFlagIsBigEndian)
        return false;
    if (f->mFramesPerPacket != 0 && f->mFramesPerPacket != 1)
        return false;
    if (f->mFormatFlags & kAudioFormatFlagIsFloat)
        return f->mBitsPerChannel == 32 || f->mBitsPerChannel == 64;
    if (!(f->mFormatFlags & kAudioFormatFlagIsSignedInteger))
        return f->mBitsPerChannel == 8;
    return f->mBitsPerChannel == 16 || f->mBitsPerChannel == 24 || f->mBitsPerChannel == 32;
}

// fill in the derived fields a caller may leave zero
static AudioStreamBasicDescription normalize(const AudioStreamBasicDescription *f)
{
    AudioStreamBasicDescription n = *f;
    UInt32 sample = bytesPerSample(f);

    n.mFramesPerPacket = 1;
    if (n.mBytesPerFrame == 0)
        n.mBytesPerFrame = isNonInterleaved(f) ? sample : sample * f->mChannelsPerFrame;
    if (n.mBytesPerPacket == 0)
        n.mBytesPerPacket = n.mBytesPerFrame;
    return n;
}

static float readSample(const AudioStreamBasicDescription *f, const uint8_t *p)
{
    if (f->mFormatFlags & kAudioFormatFlagIsFloat)
        return f->mBitsPerChannel == 32 ? *(const float *)p : (float)*(const double *)p;
    switch (f->mBitsPerChannel) {
    case 8:
        return (f->mFormatFlags & kAudioFormatFlagIsSignedInteger) ? *(const int8_t *)p / 128.0f : (*p - 128) / 128.0f;
    case 16:
        return *(const int16_t *)p / 32768.0f;
    case 24: {
        int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
        return v / 8388608.0f;
    }
    default:
        return *(const int32_t *)p / 2147483648.0f;
    }
}

static void writeSample(const AudioStreamBasicDescription *f, uint8_t *p, float s)
{
    if (f->mFormatFlags & kAudioFormatFlagIsFloat) {
        if (f->mBitsPerChannel == 32)
            *(float *)p = s;
        else
            *(double *)p = s;
        return;
    }
    s = s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
    switch (f->mBitsPerChannel) {
    case 8:
        if (f->mFormatFlags & kAudioFormatFlagIsSignedInteger)
            *(int8_t *)p = (int8_t)(s * 127.0f);
        else
            *p = (uint8_t)(s * 127.0f + 128.0f);
        break;
    case 16:
        *(int16_t *)p = (int16_t)(s * 32767.0f);
        break;
    case 24: {
        int32_t v = (int32_t)(s * 8388607.0f);
        p[0] = (uint8_t)v;
        p[1] = (uint8_t)(v >> 8);
        p[2] = (uint8_t)(v >> 16);
        break;
    }
    default:
        *(int32_t *)p = (int32_t)(s * 2147483647.0);
        break;
    }
}

static uint8_t *sampleAddress(const AudioStreamBasicDescription *f, const AudioBufferList *l, UInt32 frame, UInt32 ch)
{
    UInt32 sample = bytesPerSample(f);
    if (isNonInterleaved(f)) {
        if (ch >= l->mNumberBuffers || l->mBuffers[ch].mData == NULL)
            return NULL;
        return (uint8_t *)l->mBuffers[ch].mData + frame * f->mBytesPerFrame;
    }
    if (l->mNumberBuffers == 0 || l->mBuffers[0].mData == NULL)
        return NULL;
    return (uint8_t *)l->mBuffers[0].mData + frame * f->mBytesPerFrame + ch * sample;
}

static UInt32 framesIn(const AudioStreamBasicDescription *f, const AudioBufferList *l)
{
    if (l->mNumberBuffers == 0 || f->mBytesPerFrame == 0)
        return 0;
    return l->mBuffers[0].mDataByteSize / f->mBytesPerFrame;
}

#ifdef PD_HAVE_LIBAVCODEC_HEADERS
static void closeLavc(AudioConverterRef c)
{
    if (c->avframe)
        sLavc.av_frame_free(&c->avframe);
    if (c->avpkt)
        sLavc.av_packet_free(&c->avpkt);
    if (c->avctx)
        sLavc.avcodec_free_context(&c->avctx);
    c->avOpened = false;
}

static OSStatus ensureLavcOpen(AudioConverterRef c)
{
    if (c->avOpened)
        return noErr;
    if (!pd_lavc_load())
        return kAudioConverterErr_FormatNotSupported;
    const char *name = pd_lavc_decoder_name(c->in.mFormatID);
    if (!name)
        return kAudioConverterErr_FormatNotSupported;
    const AVCodec *codec = sLavc.avcodec_find_decoder_by_name(name);
    if (!codec)
        return kAudioConverterErr_FormatNotSupported;
    c->avctx = sLavc.avcodec_alloc_context3(codec);
    c->avpkt = sLavc.av_packet_alloc();
    c->avframe = sLavc.av_frame_alloc();
    if (!c->avctx || !c->avpkt || !c->avframe) {
        closeLavc(c);
        return kAudio_MemFullError;
    }
    if (c->in.mSampleRate > 0)
        c->avctx->sample_rate = (int)c->in.mSampleRate;
    if (c->in.mChannelsPerFrame > 0)
        c->avctx->ch_layout.nb_channels = (int)c->in.mChannelsPerFrame;

    if (c->cookie && c->cookieSize > 0) {
        const uint8_t *ed = c->cookie;
        size_t edSize = c->cookieSize;
        if (c->in.mFormatID == kAudioFormatMPEG4AAC ||
            c->in.mFormatID == kAudioFormatMPEG4AAC_HE ||
            c->in.mFormatID == kAudioFormatMPEG4AAC_HE_V2 ||
            c->in.mFormatID == kAudioFormatMPEG4AAC_LD ||
            c->in.mFormatID == kAudioFormatMPEG4AAC_ELD) {
            pd_extract_aac_asc(c->cookie, c->cookieSize, &ed, &edSize);
        }
        c->avctx->extradata = sLavc.av_mallocz(edSize + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!c->avctx->extradata) {
            closeLavc(c);
            return kAudio_MemFullError;
        }
        memcpy(c->avctx->extradata, ed, edSize);
        c->avctx->extradata_size = (int)edSize;
    }

    if (sLavc.avcodec_open2(c->avctx, codec, NULL) < 0) {
        closeLavc(c);
        return kAudioConverterErr_FormatNotSupported;
    }
    c->avOpened = true;
    return noErr;
}

static OSStatus appendAvFrame(AudioConverterRef c, const AVFrame *fr)
{
    UInt32 ch = fr->ch_layout.nb_channels > 0 ? (UInt32)fr->ch_layout.nb_channels : c->in.mChannelsPerFrame;
    if (ch == 0)
        ch = 2;
    if (ch > MAX_CHANNELS)
        ch = MAX_CHANNELS;
    if (fr->sample_rate > 0 && (double)fr->sample_rate != c->in.mSampleRate) {
        c->in.mSampleRate = (double)fr->sample_rate;
        c->step = c->in.mSampleRate / c->out.mSampleRate;
    }
    if (ch != c->in.mChannelsPerFrame) {
        c->in.mChannelsPerFrame = ch;
    }

    size_t n = (size_t)fr->nb_samples;
    if (n == 0)
        return noErr;

    if (c->pendingFrames + n > c->pendingCapacity) {
        size_t cap = (c->pendingFrames + n) * 2;
        float *p = realloc(c->pending, cap * ch * sizeof(float));
        if (!p)
            return kAudio_MemFullError;
        c->pending = p;
        c->pendingCapacity = cap;
    }
    float *dst = c->pending + c->pendingFrames * ch;

    for (size_t f = 0; f < n; f++) {
        for (UInt32 k = 0; k < ch; k++) {
            float v = 0.0f;
            switch ((enum AVSampleFormat)fr->format) {
            case AV_SAMPLE_FMT_FLTP:
                v = ((const float *)fr->extended_data[k])[f];
                break;
            case AV_SAMPLE_FMT_FLT:
                v = ((const float *)fr->extended_data[0])[f * ch + k];
                break;
            case AV_SAMPLE_FMT_S16P:
                v = ((const int16_t *)fr->extended_data[k])[f] / 32768.0f;
                break;
            case AV_SAMPLE_FMT_S16:
                v = ((const int16_t *)fr->extended_data[0])[f * ch + k] / 32768.0f;
                break;
            case AV_SAMPLE_FMT_S32P:
                v = (float)(((const int32_t *)fr->extended_data[k])[f] / 2147483648.0);
                break;
            case AV_SAMPLE_FMT_S32:
                v = (float)(((const int32_t *)fr->extended_data[0])[f * ch + k] / 2147483648.0);
                break;
            case AV_SAMPLE_FMT_DBLP:
                v = (float)((const double *)fr->extended_data[k])[f];
                break;
            case AV_SAMPLE_FMT_DBL:
                v = (float)((const double *)fr->extended_data[0])[f * ch + k];
                break;
            case AV_SAMPLE_FMT_U8P:
                v = (((const uint8_t *)fr->extended_data[k])[f] - 128) / 128.0f;
                break;
            case AV_SAMPLE_FMT_U8:
                v = (((const uint8_t *)fr->extended_data[0])[f * ch + k] - 128) / 128.0f;
                break;
            default:
                v = 0.0f;
                break;
            }
            dst[f * ch + k] = v;
        }
    }
    c->pendingFrames += n;
    return noErr;
}

static OSStatus drainLavcFrames(AudioConverterRef c, size_t *gotOut)
{
    size_t got = 0;
    for (;;) {
        int r = sLavc.avcodec_receive_frame(c->avctx, c->avframe);
        if (r == 0) {
            OSStatus err = appendAvFrame(c, c->avframe);
            size_t n = (size_t)c->avframe->nb_samples;
            sLavc.av_frame_unref(c->avframe);
            if (err != noErr)
                return err;
            got += n;
        } else if (r == AVERROR_EOF) {
            c->ended = true;
            break;
        } else {
            break;
        }
    }
    if (gotOut)
        *gotOut = got;
    return noErr;
}

static OSStatus pullCompressed(AudioConverterRef c, AudioConverterComplexInputDataProc proc, void *userData)
{
    OSStatus err = ensureLavcOpen(c);
    if (err != noErr)
        return err;

    size_t got = 0;
    err = drainLavcFrames(c, &got);
    if (err != noErr || got > 0 || c->ended)
        return err;

    // Keep pulling packets until at least one PCM frame is decoded (some codecs prime 1 packet)
    for (int attempt = 0; attempt < 8 && !c->ended; attempt++) {
        AudioBufferList l;
        memset(&l, 0, sizeof(l));
        l.mNumberBuffers = 1;
        l.mBuffers[0].mNumberChannels = c->in.mChannelsPerFrame;
        UInt32 packets = 1;
        AudioStreamPacketDescription *descs = NULL;

        err = proc(c, &packets, &l, &descs, userData);
        if (err != noErr)
            return err;

        if (packets == 0 || l.mBuffers[0].mData == NULL || l.mBuffers[0].mDataByteSize == 0) {
            sLavc.avcodec_send_packet(c->avctx, NULL);
            err = drainLavcFrames(c, &got);
            c->ended = true;
            return err;
        }

        const uint8_t *base = (const uint8_t *)l.mBuffers[0].mData;
        UInt32 totalBytes = l.mBuffers[0].mDataByteSize;

        for (UInt32 i = 0; i < packets; i++) {
            const uint8_t *pktData = base;
            UInt32 pktSize = totalBytes;
            if (descs != NULL) {
                if (descs[i].mStartOffset < 0 || (UInt64)descs[i].mStartOffset + descs[i].mDataByteSize > totalBytes)
                    continue;
                pktData = base + descs[i].mStartOffset;
                pktSize = descs[i].mDataByteSize;
            }
            if (pktSize == 0)
                continue;
            sLavc.av_packet_unref(c->avpkt);
            if (sLavc.av_new_packet(c->avpkt, (int)pktSize) < 0)
                return kAudio_MemFullError;
            memcpy(c->avpkt->data, pktData, pktSize);
            sLavc.avcodec_send_packet(c->avctx, c->avpkt);
            sLavc.av_packet_unref(c->avpkt);

            size_t fg = 0;
            err = drainLavcFrames(c, &fg);
            if (err != noErr)
                return err;
            got += fg;
        }
        if (got > 0)
            return noErr;
    }
    return noErr;
}
#endif

OSStatus AudioConverterNew(const AudioStreamBasicDescription *source, const AudioStreamBasicDescription *destination,
                           AudioConverterRef *outConverter)
{
    if (source == NULL || destination == NULL || outConverter == NULL)
        return kAudio_ParamError;
    *outConverter = NULL;
    if (!PDAudioPCMFormatIsSupported(destination))
        return kAudioConverterErr_FormatNotSupported;

    Boolean compressed = false;
    if (PDAudioPCMFormatIsSupported(source)) {
        compressed = false;
    }
#ifdef PD_HAVE_LIBAVCODEC_HEADERS
    else if (pd_is_supported_compressed_format(source->mFormatID) && pd_lavc_load()) {
        compressed = true;
    }
#endif
    else {
        return kAudioConverterErr_FormatNotSupported;
    }

    AudioConverterRef c = calloc(1, sizeof(*c));
    if (c == NULL)
        return kAudio_MemFullError;
    c->compressed = compressed;
    c->out = normalize(destination);
    if (compressed) {
        c->in = *source;
        pd_fill_compressed_asbd(&c->in);
    } else {
        c->in = normalize(source);
    }
    c->step = c->in.mSampleRate / c->out.mSampleRate;
    *outConverter = c;
    return noErr;
}

// there is one codec for each format, so the list of preferred ones has nothing to choose from
OSStatus AudioConverterNewSpecific(const AudioStreamBasicDescription *source, const AudioStreamBasicDescription *destination,
                                   UInt32 classCount, const AudioClassDescription *classes, AudioConverterRef *outConverter)
{
    if (classCount > 0 && classes == NULL)
        return kAudio_ParamError;
    return AudioConverterNew(source, destination, outConverter);
}

OSStatus AudioConverterDispose(AudioConverterRef c)
{
    if (c == NULL)
        return kAudio_ParamError;
#ifdef PD_HAVE_LIBAVCODEC_HEADERS
    closeLavc(c);
#endif
    free(c->cookie);
    free(c->pending);
    free(c);
    return noErr;
}

OSStatus AudioConverterReset(AudioConverterRef c)
{
    if (c == NULL)
        return kAudio_ParamError;
    c->pendingFrames = 0;
    c->position = 0;
    c->ended = false;
#ifdef PD_HAVE_LIBAVCODEC_HEADERS
    if (c->avOpened && c->avctx)
        sLavc.avcodec_flush_buffers(c->avctx);
#endif
    return noErr;
}

static OSStatus propertySize(AudioConverterRef c, AudioConverterPropertyID id, UInt32 *size, Boolean *writable)
{
    Boolean w = false;

    switch (id) {
    case kAudioConverterCurrentInputStreamDescription:
    case kAudioConverterCurrentOutputStreamDescription:
        *size = sizeof(AudioStreamBasicDescription);
        break;
    case kAudioConverterPropertyMaximumInputPacketSize:
    case kAudioConverterPropertyMaximumOutputPacketSize:
    case kAudioConverterPropertyMinimumInputBufferSize:
    case kAudioConverterPropertyMinimumOutputBufferSize:
        *size = sizeof(UInt32);
        break;
    case kAudioConverterPrimeInfo:
        *size = sizeof(AudioConverterPrimeInfo);
        break;
    case kAudioConverterInputChannelLayout:
    case kAudioConverterOutputChannelLayout:
        *size = (UInt32)offsetof(AudioChannelLayout, mChannelDescriptions);
        break;
    case kAudioConverterDecompressionMagicCookie:
        if (!c->compressed)
            return kAudioConverterErr_PropertyNotSupported;
        *size = (UInt32)c->cookieSize;
        w = true;
        break;
    case kAudioConverterSampleRateConverterQuality:
    case kAudioConverterSampleRateConverterComplexity:
    case kAudioConverterPrimeMethod:
        *size = sizeof(UInt32);
        w = true;
        break;
    default:
        return kAudioConverterErr_PropertyNotSupported;
    }
    if (writable)
        *writable = w;
    return noErr;
}

OSStatus AudioConverterGetPropertyInfo(AudioConverterRef c, AudioConverterPropertyID id, UInt32 *outSize, Boolean *outWritable)
{
    UInt32 size;
    if (c == NULL)
        return kAudio_ParamError;
    OSStatus err = propertySize(c, id, &size, outWritable);
    if (err == noErr && outSize)
        *outSize = size;
    return err;
}

OSStatus AudioConverterGetProperty(AudioConverterRef c, AudioConverterPropertyID id, UInt32 *ioSize, void *out)
{
    UInt32 size, value = 0;

    if (c == NULL || ioSize == NULL || out == NULL)
        return kAudio_ParamError;
    OSStatus err = propertySize(c, id, &size, NULL);
    if (err != noErr)
        return err;
    if (*ioSize < size)
        return kAudioConverterErr_BadPropertySizeError;
    switch (id) {
    case kAudioConverterCurrentInputStreamDescription:
        memcpy(out, &c->in, size);
        break;
    case kAudioConverterCurrentOutputStreamDescription:
        memcpy(out, &c->out, size);
        break;
    case kAudioConverterPropertyMaximumInputPacketSize:
    case kAudioConverterPropertyMinimumInputBufferSize:
        value = c->in.mBytesPerPacket ? c->in.mBytesPerPacket : 8192;
        break;
    case kAudioConverterPropertyMaximumOutputPacketSize:
    case kAudioConverterPropertyMinimumOutputBufferSize:
        value = c->out.mBytesPerPacket;
        break;
    case kAudioConverterPrimeInfo: {
        AudioConverterPrimeInfo pi = { 0, 0 };
        memcpy(out, &pi, sizeof(pi));
        break;
    }
    case kAudioConverterInputChannelLayout:
    case kAudioConverterOutputChannelLayout: {
        AudioChannelLayout cl;
        memset(&cl, 0, sizeof(cl));
        UInt32 ch = (id == kAudioConverterInputChannelLayout) ? c->in.mChannelsPerFrame : c->out.mChannelsPerFrame;
        cl.mChannelLayoutTag = pd_channel_layout_tag_for_count(ch);
        memcpy(out, &cl, size);
        break;
    }
    case kAudioConverterDecompressionMagicCookie:
        if (c->cookie && size > 0)
            memcpy(out, c->cookie, size);
        break;
    case kAudioConverterSampleRateConverterQuality:
    case kAudioConverterSampleRateConverterComplexity:
        value = c->quality;
        break;
    case kAudioConverterPrimeMethod:
        value = 2;
        break;
    }
    if (size == sizeof(UInt32) && id != kAudioConverterDecompressionMagicCookie)
        memcpy(out, &value, sizeof(value));
    *ioSize = size;
    return noErr;
}

OSStatus AudioConverterSetProperty(AudioConverterRef c, AudioConverterPropertyID id, UInt32 inSize, const void *data)
{
    UInt32 size;
    Boolean writable = false;

    if (c == NULL || (data == NULL && inSize > 0))
        return kAudio_ParamError;
    if (id == kAudioConverterDecompressionMagicCookie) {
        if (!c->compressed)
            return kAudioConverterErr_PropertyNotSupported;
        free(c->cookie);
        c->cookie = NULL;
        c->cookieSize = 0;
        if (inSize > 0) {
            c->cookie = malloc(inSize);
            if (!c->cookie)
                return kAudio_MemFullError;
            memcpy(c->cookie, data, inSize);
            c->cookieSize = inSize;
            if (c->in.mFormatID == kAudioFormatMPEG4AAC ||
                c->in.mFormatID == kAudioFormatMPEG4AAC_HE ||
                c->in.mFormatID == kAudioFormatMPEG4AAC_HE_V2 ||
                c->in.mFormatID == kAudioFormatMPEG4AAC_LD ||
                c->in.mFormatID == kAudioFormatMPEG4AAC_ELD) {
                pd_aac_info_t aac;
                if (pd_parse_aac_cookie(c->cookie, c->cookieSize, &aac)) {
                    c->in.mSampleRate = aac.sampleRate;
                    c->in.mChannelsPerFrame = aac.channels;
                    c->in.mFramesPerPacket = aac.framesPerPacket;
                    c->step = c->in.mSampleRate / c->out.mSampleRate;
                }
            }
        }
#ifdef PD_HAVE_LIBAVCODEC_HEADERS
        if (c->avOpened)
            closeLavc(c);
#endif
        return noErr;
    }
    OSStatus err = propertySize(c, id, &size, &writable);
    if (err != noErr)
        return err;
    if (!writable)
        return kAudioConverterErr_PropertyNotSupported;
    if (inSize < size)
        return kAudioConverterErr_BadPropertySizeError;
    if (id != kAudioConverterPrimeMethod)
        c->quality = *(const UInt32 *)data;
    return noErr;
}

// pull more PCM input through the client's proc into the float pending buffer
static OSStatus pullPCM(AudioConverterRef c, AudioConverterComplexInputDataProc proc, void *userData, size_t wanted)
{
    UInt32 channels = c->in.mChannelsPerFrame;
    UInt32 buffers = isNonInterleaved(&c->in) ? channels : 1;
    union {
        AudioBufferList list;
        uint8_t storage[offsetof(AudioBufferList, mBuffers) + MAX_CHANNELS * sizeof(AudioBuffer)];
    } u;
    AudioBufferList *l = &u.list;
    UInt32 packets = (UInt32)wanted;
    AudioStreamPacketDescription *descriptions = NULL;

    memset(&u, 0, sizeof(u));
    l->mNumberBuffers = buffers;
    for (UInt32 i = 0; i < buffers; i++)
        l->mBuffers[i].mNumberChannels = buffers == 1 ? channels : 1;
    OSStatus err = proc(c, &packets, l, &descriptions, userData);
    if (err != noErr)
        return err;
    size_t frames = framesIn(&c->in, l);
    frames = packets < frames ? packets : frames;
    if (frames == 0) {
        c->ended = true;
        return noErr;
    }
    if (c->pendingFrames + frames > c->pendingCapacity) {
        size_t capacity = (c->pendingFrames + frames) * 2;
        float *p = realloc(c->pending, capacity * channels * sizeof(float));
        if (p == NULL)
            return kAudio_MemFullError;
        c->pending = p;
        c->pendingCapacity = capacity;
    }
    float *dst = c->pending + c->pendingFrames * channels;
    for (size_t f = 0; f < frames; f++) {
        for (UInt32 ch = 0; ch < channels; ch++) {
            const uint8_t *p = sampleAddress(&c->in, l, (UInt32)f, ch);
            dst[f * channels + ch] = p ? readSample(&c->in, p) : 0.0f;
        }
    }
    c->pendingFrames += frames;
    return noErr;
}

// the source channel feeding an output channel: copy, spread mono, or fold down to mono
static float mapChannel(AudioConverterRef c, const float *frame, UInt32 outChannel)
{
    UInt32 inChannels = c->in.mChannelsPerFrame, outChannels = c->out.mChannelsPerFrame;

    if (inChannels == 1)
        return frame[0];
    if (outChannels == 1) {
        float sum = 0;
        for (UInt32 i = 0; i < inChannels; i++)
            sum += frame[i];
        return sum / inChannels;
    }
    return outChannel < inChannels ? frame[outChannel] : 0.0f;
}

OSStatus AudioConverterFillComplexBuffer(AudioConverterRef c, AudioConverterComplexInputDataProc proc, void *userData,
                                         UInt32 *ioOutputDataPacketSize, AudioBufferList *outData,
                                         AudioStreamPacketDescription *outPacketDescription)
{
    (void)outPacketDescription;
    if (c == NULL || proc == NULL || ioOutputDataPacketSize == NULL || outData == NULL)
        return kAudio_ParamError;

    size_t room = framesIn(&c->out, outData);
    size_t wanted = *ioOutputDataPacketSize < room ? *ioOutputDataPacketSize : room;
    size_t produced = 0;
    OSStatus err = noErr;

    while (produced < wanted) {
        size_t index = (size_t)c->position;
        Boolean exact1to1 = (c->step == 1.0 && c->position == (double)index);
        Boolean needMore = exact1to1 ? (index >= c->pendingFrames) : (index + 1 >= c->pendingFrames);
        if (needMore && !c->ended) {
#ifdef PD_HAVE_LIBAVCODEC_HEADERS
            if (c->compressed) {
                err = pullCompressed(c, proc, userData);
            } else
#endif
            {
                size_t need = (size_t)((wanted - produced) * c->step) + 2;
                err = pullPCM(c, proc, userData, need);
            }
            if (err != noErr)
                break;
            continue;
        }
        if (index >= c->pendingFrames)
            break;

        UInt32 channels = c->in.mChannelsPerFrame;
        float frac = (float)(c->position - (double)index);
        const float *a = c->pending + index * channels;
        const float *b = index + 1 < c->pendingFrames ? c->pending + (index + 1) * channels : a;
        float frame[MAX_CHANNELS];

        for (UInt32 ch = 0; ch < channels; ch++)
            frame[ch] = a[ch] + (b[ch] - a[ch]) * frac;
        for (UInt32 ch = 0; ch < c->out.mChannelsPerFrame; ch++) {
            uint8_t *p = sampleAddress(&c->out, outData, (UInt32)produced, ch);
            if (p)
                writeSample(&c->out, p, mapChannel(c, frame, ch));
        }
        produced++;
        c->position += c->step;
    }

    UInt32 channels = c->in.mChannelsPerFrame;
    size_t drop = (size_t)c->position;
    if (drop > c->pendingFrames)
        drop = c->pendingFrames;
    if (drop > 0) {
        c->pendingFrames -= drop;
        if (c->pendingFrames > 0)
            memmove(c->pending, c->pending + drop * channels, c->pendingFrames * channels * sizeof(float));
        c->position -= (double)drop;
    }

    *ioOutputDataPacketSize = (UInt32)produced;
    for (UInt32 i = 0; i < outData->mNumberBuffers; i++)
        outData->mBuffers[i].mDataByteSize = (UInt32)(produced * c->out.mBytesPerFrame);
    return produced > 0 ? noErr : err;
}

struct oneShot {
    const uint8_t *data;
    UInt32 size;
    const AudioStreamBasicDescription *format;
};

static OSStatus oneShotInput(AudioConverterRef c, UInt32 *packets, AudioBufferList *l, AudioStreamPacketDescription **d,
                             void *userData)
{
    struct oneShot *s = userData;
    (void)c;
    (void)d;
    l->mBuffers[0].mData = (void *)s->data;
    l->mBuffers[0].mDataByteSize = s->size;
    *packets = s->format->mBytesPerFrame ? s->size / s->format->mBytesPerFrame : 0;
    s->size = 0;
    return noErr;
}

// whole buffers, interleaved and at the same rate
OSStatus AudioConverterConvertBuffer(AudioConverterRef c, UInt32 inSize, const void *in, UInt32 *ioOutSize, void *out)
{
    if (c == NULL || in == NULL || ioOutSize == NULL || out == NULL)
        return kAudio_ParamError;
    if (c->compressed || c->in.mSampleRate != c->out.mSampleRate || isNonInterleaved(&c->in) || isNonInterleaved(&c->out))
        return kAudioConverterErr_OperationNotSupported;
    struct oneShot s = { in, inSize, &c->in };
    AudioBufferList l = { 1, { { c->out.mChannelsPerFrame, *ioOutSize, out } } };
    UInt32 frames = *ioOutSize / c->out.mBytesPerFrame;
    AudioConverterReset(c);
    OSStatus err = AudioConverterFillComplexBuffer(c, oneShotInput, &s, &frames, &l, NULL);
    *ioOutSize = frames * c->out.mBytesPerFrame;
    AudioConverterReset(c);
    return err;
}

struct oneShotList {
    const AudioBufferList *list;
    UInt32 frames;
};

static OSStatus oneShotListInput(AudioConverterRef c, UInt32 *packets, AudioBufferList *l, AudioStreamPacketDescription **d,
                                 void *userData)
{
    struct oneShotList *s = userData;
    (void)c;
    (void)d;
    for (UInt32 i = 0; i < l->mNumberBuffers && i < s->list->mNumberBuffers; i++) {
        l->mBuffers[i].mData = s->frames ? s->list->mBuffers[i].mData : NULL;
        l->mBuffers[i].mDataByteSize = s->frames ? s->list->mBuffers[i].mDataByteSize : 0;
    }
    *packets = s->frames;
    s->frames = 0;
    return noErr;
}

// a whole buffer list of PCM frames, at the same rate on both sides
OSStatus AudioConverterConvertComplexBuffer(AudioConverterRef c, UInt32 numberPCMFrames, const AudioBufferList *in,
                                            AudioBufferList *out)
{
    if (c == NULL || in == NULL || out == NULL)
        return kAudio_ParamError;
    if (c->compressed || c->in.mSampleRate != c->out.mSampleRate)
        return kAudioConverterErr_OperationNotSupported;
    struct oneShotList s = { in, numberPCMFrames };
    UInt32 frames = numberPCMFrames;
    AudioConverterReset(c);
    OSStatus err = AudioConverterFillComplexBuffer(c, oneShotListInput, &s, &frames, out, NULL);
    AudioConverterReset(c);
    return err;
}

// the call from before packets: the input callback hands over plain bytes, the output is one interleaved buffer
typedef OSStatus (*PDAudioConverterInputDataProc)(AudioConverterRef converter, UInt32 *ioDataSize, void **outData, void *userData);

struct pdFillBuffer {
    PDAudioConverterInputDataProc proc;
    void *userData;
    UInt32 bytesPerPacket, channels;
};

static OSStatus fillBufferInput(AudioConverterRef converter, UInt32 *ioPackets, AudioBufferList *data,
                                AudioStreamPacketDescription **descriptions, void *userData)
{
    struct pdFillBuffer *f = userData;
    UInt32 size = *ioPackets * f->bytesPerPacket;
    void *bytes = NULL;
    OSStatus status = f->proc(converter, &size, &bytes, f->userData);

    *ioPackets = status == noErr && bytes ? size / f->bytesPerPacket : 0;
    data->mBuffers[0].mData = bytes;
    data->mBuffers[0].mDataByteSize = *ioPackets * f->bytesPerPacket;
    data->mBuffers[0].mNumberChannels = f->channels;
    return status;
}

OSStatus AudioConverterFillBuffer(AudioConverterRef converter, PDAudioConverterInputDataProc proc, void *userData,
                                  UInt32 *ioOutputDataSize, void *outOutputData)
{
    AudioStreamBasicDescription in = { 0 }, out = { 0 };
    UInt32 size = sizeof(in);
    OSStatus status;

    if (converter == NULL || proc == NULL || ioOutputDataSize == NULL || outOutputData == NULL)
        return kAudio_ParamError;
    if ((status = AudioConverterGetProperty(converter, kAudioConverterCurrentInputStreamDescription, &size, &in)) != noErr)
        return status;
    size = sizeof(out);
    if ((status = AudioConverterGetProperty(converter, kAudioConverterCurrentOutputStreamDescription, &size, &out)) != noErr)
        return status;
    // packets of varying size need descriptions, which this call has no room for
    if (in.mBytesPerPacket == 0 || out.mBytesPerPacket == 0)
        return kAudioConverterErr_FormatNotSupported;
    struct pdFillBuffer f = { proc, userData, in.mBytesPerPacket, in.mChannelsPerFrame };
    UInt32 packets = *ioOutputDataSize / out.mBytesPerPacket;
    AudioBufferList list = { 1, { { out.mChannelsPerFrame, packets * out.mBytesPerPacket, outOutputData } } };
    status = AudioConverterFillComplexBuffer(converter, fillBufferInput, &f, &packets, &list, NULL);
    *ioOutputDataSize = packets * out.mBytesPerPacket;
    return status;
}
