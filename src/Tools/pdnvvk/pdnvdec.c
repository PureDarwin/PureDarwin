// pdnvdec.c - NVIDIA NVDEC hardware video decoder self-test and Unix-socket daemon under elftrans
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <ffnvcodec/dynlink_loader.h>
#include "pdvideod_proto.h"

// 64x64 H.264 Constrained Baseline IDR frame, solid color (expected NV12: Y=116, U=166, V=95)
static const uint8_t k_test_h264[] = {
	0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x0a, 0xdc, 0x42, 0x6c, 0x04,
	0x40, 0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x0c, 0x83, 0xc4, 0x89,
	0xe0, 0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x06, 0xf2, 0x00, 0x00, 0x01,
	0x65, 0x88, 0x84, 0x3f, 0xff, 0xff, 0xc1, 0x14, 0x50, 0x00, 0x2b, 0xe3,
	0x80, 0x00, 0x83, 0x24, 0x70, 0x00, 0x10, 0x53, 0x93, 0x93, 0x93, 0xae,
	0xba, 0xeb, 0xae, 0xba, 0xeb, 0xae, 0xba, 0xeb, 0xc0,
};

static CudaFunctions *g_cu;
static CuvidFunctions *g_cv;
static CUdevice g_dev;
static CUcontext g_ctx;
static pdvd_caps_t g_caps;

typedef struct {
	CUvideodecoder decoder;
	cudaVideoCodec codec;
	cudaVideoChromaFormat chroma;
	unsigned int bit_depth_minus8;
	uint32_t max_w;
	uint32_t max_h;
	uint32_t coded_w;
	uint32_t coded_h;
	uint32_t target_w;
	uint32_t target_h;
	int in_use;
} cached_decoder_t;

static cached_decoder_t g_dec_pool[16];

typedef struct decoded_frame {
	int64_t  pts;
	uint32_t width;
	uint32_t height;
	uint32_t y_stride;
	uint32_t uv_stride;
	uint32_t data_len;
	uint8_t *data;
	struct decoded_frame *next;
} decoded_frame_t;

typedef struct {
	uint32_t id;
	int active;
	cudaVideoCodec codec;
	CUvideoparser parser;
	CUvideodecoder decoder;
	int pool_idx;
	uint32_t coded_w;
	uint32_t coded_h;
	uint32_t target_w;
	uint32_t target_h;
	decoded_frame_t *head;
	decoded_frame_t *tail;
	uint32_t num_frames;
	int last_err;
} nvdec_session_t;

static void
free_frames(nvdec_session_t *s)
{
	decoded_frame_t *f = s->head;
	while (f != NULL) {
		decoded_frame_t *next = f->next;
		free(f->data);
		free(f);
		f = next;
	}
	s->head = s->tail = NULL;
	s->num_frames = 0;
}

static int
fourcc_to_codec(uint32_t fourcc, cudaVideoCodec *out)
{
	switch (fourcc) {
	case 0x61766331u: /* avc1 */
		*out = cudaVideoCodec_H264;
		return 0;
	case 0x68766331u: /* hvc1 */
	case 0x68657631u: /* hev1 */
		*out = cudaVideoCodec_HEVC;
		return 0;
	case 0x76703039u: /* vp09 */
		*out = cudaVideoCodec_VP9;
		return 0;
	case 0x61763031u: /* av01 */
		*out = cudaVideoCodec_AV1;
		return 0;
	case 0x6d703276u: /* mp2v */
		*out = cudaVideoCodec_MPEG2;
		return 0;
	case 0x6d703476u: /* mp4v */
		*out = cudaVideoCodec_MPEG4;
		return 0;
	default:
		return -EINVAL;
	}
}

static int CUDAAPI
cb_sequence(void *user_data, CUVIDEOFORMAT *fmt)
{
	nvdec_session_t *s = (nvdec_session_t *)user_data;
	unsigned int num_surfaces = fmt->min_num_decode_surfaces;
	if (num_surfaces < 4)
		num_surfaces = 4;
	if (num_surfaces > 32)
		num_surfaces = 32;

	uint32_t disp_w = (uint32_t)(fmt->display_area.right - fmt->display_area.left);
	uint32_t disp_h = (uint32_t)(fmt->display_area.bottom - fmt->display_area.top);
	if (disp_w == 0)
		disp_w = fmt->coded_width;
	if (disp_h == 0)
		disp_h = fmt->coded_height;
	uint32_t target_w = (disp_w + 1u) & ~1u;
	uint32_t target_h = (disp_h + 1u) & ~1u;

	if (s->decoder != NULL && s->coded_w == fmt->coded_width && s->coded_h == fmt->coded_height &&
	    s->target_w == target_w && s->target_h == target_h && s->codec == fmt->codec)
		return (int)num_surfaces;

	// Try to claim or reconfigure an idle cached decoder for the same codec/chroma/bitdepth
	if (s->decoder == NULL) {
		for (int i = 0; i < 16; i++) {
			cached_decoder_t *cd = &g_dec_pool[i];
			if (cd->decoder != NULL && !cd->in_use && cd->codec == fmt->codec &&
			    cd->chroma == fmt->chroma_format && cd->bit_depth_minus8 == fmt->bit_depth_luma_minus8 &&
			    fmt->coded_width <= cd->max_w && fmt->coded_height <= cd->max_h) {
				cd->in_use = 1;
				s->decoder = cd->decoder;
				s->pool_idx = i;
				s->coded_w = cd->coded_w;
				s->coded_h = cd->coded_h;
				s->target_w = cd->target_w;
				s->target_h = cd->target_h;
				break;
			}
		}
	}

	if (s->decoder != NULL) {
		if (s->coded_w == fmt->coded_width && s->coded_h == fmt->coded_height &&
		    s->target_w == target_w && s->target_h == target_h)
			return (int)num_surfaces;
		if (g_cv->cuvidReconfigureDecoder != NULL) {
			CUVIDRECONFIGUREDECODERINFO rci;
			memset(&rci, 0, sizeof(rci));
			rci.ulWidth = fmt->coded_width;
			rci.ulHeight = fmt->coded_height;
			rci.ulTargetWidth = target_w;
			rci.ulTargetHeight = target_h;
			rci.ulNumDecodeSurfaces = num_surfaces;
			rci.display_area.left = (short)fmt->display_area.left;
			rci.display_area.top = (short)fmt->display_area.top;
			rci.display_area.right = (short)(fmt->display_area.left + (int)disp_w);
			rci.display_area.bottom = (short)(fmt->display_area.top + (int)disp_h);
			if (g_cv->cuvidReconfigureDecoder(s->decoder, &rci) == CUDA_SUCCESS) {
				s->coded_w = fmt->coded_width;
				s->coded_h = fmt->coded_height;
				s->target_w = target_w;
				s->target_h = target_h;
				if (s->pool_idx >= 0) {
					g_dec_pool[s->pool_idx].coded_w = s->coded_w;
					g_dec_pool[s->pool_idx].coded_h = s->coded_h;
					g_dec_pool[s->pool_idx].target_w = s->target_w;
					g_dec_pool[s->pool_idx].target_h = s->target_h;
				}
				return (int)num_surfaces;
			}
		}
		if (s->pool_idx >= 0) {
			g_dec_pool[s->pool_idx].in_use = 0;
			s->pool_idx = -1;
		}
		s->decoder = NULL;
	}

	uint32_t max_w = g_caps.max_width > 0 ? g_caps.max_width : 4096;
	uint32_t max_h = g_caps.max_height > 0 ? g_caps.max_height : 4096;
	if (max_w > 4096) max_w = 4096;
	if (max_h > 4096) max_h = 4096;
	if (fmt->coded_width > max_w) max_w = fmt->coded_width;
	if (fmt->coded_height > max_h) max_h = fmt->coded_height;

	CUVIDDECODECREATEINFO dci;
	memset(&dci, 0, sizeof(dci));
	dci.CodecType = fmt->codec;
	dci.ChromaFormat = fmt->chroma_format;
	dci.OutputFormat = cudaVideoSurfaceFormat_NV12;
	dci.bitDepthMinus8 = fmt->bit_depth_luma_minus8;
	dci.DeinterlaceMode = fmt->progressive_sequence ? cudaVideoDeinterlaceMode_Weave : cudaVideoDeinterlaceMode_Adaptive;
	dci.ulNumOutputSurfaces = 2;
	dci.ulCreationFlags = cudaVideoCreate_PreferCUVID;
	dci.ulNumDecodeSurfaces = num_surfaces;
	dci.ulWidth = fmt->coded_width;
	dci.ulHeight = fmt->coded_height;
	dci.ulMaxWidth = max_w;
	dci.ulMaxHeight = max_h;
	dci.ulTargetWidth = target_w;
	dci.ulTargetHeight = target_h;
	dci.display_area.left = (short)fmt->display_area.left;
	dci.display_area.top = (short)fmt->display_area.top;
	dci.display_area.right = (short)(fmt->display_area.left + (int)disp_w);
	dci.display_area.bottom = (short)(fmt->display_area.top + (int)disp_h);

	CUresult r = g_cv->cuvidCreateDecoder(&s->decoder, &dci);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuvidCreateDecoder(%ux%u) failed: %d\n", target_w, target_h, (int)r);
		s->last_err = -EIO;
		return 0;
	}
	s->coded_w = fmt->coded_width;
	s->coded_h = fmt->coded_height;
	s->target_w = target_w;
	s->target_h = target_h;
	s->codec = fmt->codec;
	s->pool_idx = -1;
	for (int i = 0; i < 16; i++) {
		if (g_dec_pool[i].decoder == NULL) {
			g_dec_pool[i].decoder = s->decoder;
			g_dec_pool[i].codec = fmt->codec;
			g_dec_pool[i].chroma = fmt->chroma_format;
			g_dec_pool[i].bit_depth_minus8 = fmt->bit_depth_luma_minus8;
			g_dec_pool[i].max_w = max_w;
			g_dec_pool[i].max_h = max_h;
			g_dec_pool[i].coded_w = s->coded_w;
			g_dec_pool[i].coded_h = s->coded_h;
			g_dec_pool[i].target_w = s->target_w;
			g_dec_pool[i].target_h = s->target_h;
			g_dec_pool[i].in_use = 1;
			s->pool_idx = i;
			break;
		}
	}
	return (int)num_surfaces;
}

static int CUDAAPI
cb_decode(void *user_data, CUVIDPICPARAMS *pic)
{
	nvdec_session_t *s = (nvdec_session_t *)user_data;
	if (s->decoder == NULL) {
		s->last_err = -EINVAL;
		return 0;
	}
	CUresult r = g_cv->cuvidDecodePicture(s->decoder, pic);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuvidDecodePicture failed: %d\n", (int)r);
		s->last_err = -EIO;
		return 0;
	}
	return 1;
}

static int CUDAAPI
cb_display(void *user_data, CUVIDPARSERDISPINFO *disp)
{
	nvdec_session_t *s = (nvdec_session_t *)user_data;
	if (s->decoder == NULL)
		return 0;

	CUVIDPROCPARAMS proc;
	memset(&proc, 0, sizeof(proc));
	proc.progressive_frame = disp->progressive_frame;
	proc.second_field = 0;
	proc.top_field_first = disp->top_field_first;
	proc.unpaired_field = (disp->repeat_first_field < 0);

	CUdeviceptr devptr = 0;
	unsigned int pitch = 0;
	CUresult r = g_cv->cuvidMapVideoFrame(s->decoder, disp->picture_index, &devptr, &pitch, &proc);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuvidMapVideoFrame failed: %d\n", (int)r);
		s->last_err = -EIO;
		return 0;
	}

	uint32_t w = s->target_w;
	uint32_t h = s->target_h;
	size_t y_size = (size_t)w * (size_t)h;
	size_t uv_size = (size_t)w * (size_t)(h / 2);
	size_t total = y_size + uv_size;

	decoded_frame_t *f = calloc(1, sizeof(*f));
	uint8_t *buf = malloc(total);
	if (f == NULL || buf == NULL) {
		free(f);
		free(buf);
		g_cv->cuvidUnmapVideoFrame(s->decoder, devptr);
		s->last_err = -ENOMEM;
		return 0;
	}

	CUDA_MEMCPY2D cp;
	memset(&cp, 0, sizeof(cp));
	cp.srcMemoryType = CU_MEMORYTYPE_DEVICE;
	cp.srcDevice = devptr;
	cp.srcPitch = pitch;
	cp.dstMemoryType = CU_MEMORYTYPE_HOST;
	cp.dstHost = buf;
	cp.dstPitch = w;
	cp.WidthInBytes = w;
	cp.Height = h;
	r = g_cu->cuMemcpy2D(&cp);
	if (r == CUDA_SUCCESS) {
		cp.srcDevice = devptr + (CUdeviceptr)pitch * (CUdeviceptr)h;
		cp.dstHost = buf + y_size;
		cp.Height = h / 2;
		r = g_cu->cuMemcpy2D(&cp);
	}
	g_cv->cuvidUnmapVideoFrame(s->decoder, devptr);

	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuMemcpy2D failed: %d\n", (int)r);
		free(buf);
		free(f);
		s->last_err = -EIO;
		return 0;
	}

	f->pts = (int64_t)disp->timestamp;
	f->width = w;
	f->height = h;
	f->y_stride = w;
	f->uv_stride = w;
	f->data_len = (uint32_t)total;
	f->data = buf;

	if (s->tail != NULL)
		s->tail->next = f;
	else
		s->head = f;
	s->tail = f;
	s->num_frames++;
	return 1;
}

static int
session_open(nvdec_session_t *s, cudaVideoCodec codec, const uint8_t *extradata, uint32_t extradata_len)
{
	memset(s, 0, sizeof(*s));
	s->codec = codec;
	s->pool_idx = -1;

	CUVIDPARSERPARAMS pp;
	memset(&pp, 0, sizeof(pp));
	pp.CodecType = codec;
	pp.ulMaxNumDecodeSurfaces = 8;
	pp.ulMaxDisplayDelay = 0;
	pp.pUserData = s;
	pp.pfnSequenceCallback = cb_sequence;
	pp.pfnDecodePicture = cb_decode;
	pp.pfnDisplayPicture = cb_display;

	CUresult r = g_cv->cuvidCreateVideoParser(&s->parser, &pp);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuvidCreateVideoParser failed: %d\n", (int)r);
		return -EIO;
	}
	s->active = 1;

	if (extradata != NULL && extradata_len > 0) {
		CUVIDSOURCEDATAPACKET pkt;
		memset(&pkt, 0, sizeof(pkt));
		pkt.payload = extradata;
		pkt.payload_size = extradata_len;
		r = g_cv->cuvidParseVideoData(s->parser, &pkt);
		if (r != CUDA_SUCCESS) {
			fprintf(stderr, "pdnvdec: extradata parse failed: %d\n", (int)r);
			g_cv->cuvidDestroyVideoParser(s->parser);
			s->parser = NULL;
			s->active = 0;
			return -EIO;
		}
	}
	return 0;
}

static void
session_close(nvdec_session_t *s)
{
	if (!s->active)
		return;
	if (s->parser != NULL) {
		g_cv->cuvidDestroyVideoParser(s->parser);
		s->parser = NULL;
	}
	if (s->decoder != NULL) {
		if (s->pool_idx >= 0) {
			g_dec_pool[s->pool_idx].in_use = 0;
			s->pool_idx = -1;
		}
		s->decoder = NULL;
	}
	free_frames(s);
	s->active = 0;
}

static int
session_decode(nvdec_session_t *s, const uint8_t *data, uint32_t len, int64_t pts, uint32_t flags)
{
	s->last_err = 0;
	CUVIDSOURCEDATAPACKET pkt;
	memset(&pkt, 0, sizeof(pkt));
	pkt.payload = data;
	pkt.payload_size = len;
	pkt.flags = CUVID_PKT_TIMESTAMP;
	pkt.timestamp = (CUvideotimestamp)pts;
	if (flags & PDVD_FLAG_EOS)
		pkt.flags |= CUVID_PKT_ENDOFSTREAM;

	CUresult r = g_cv->cuvidParseVideoData(s->parser, &pkt);
	if (r != CUDA_SUCCESS)
		return -EIO;
	return s->last_err;
}

static void
probe_codec_cap(cudaVideoCodec codec, uint32_t bit, const char *label, int verbose)
{
	CUVIDDECODECAPS caps;
	memset(&caps, 0, sizeof(caps));
	caps.eCodecType = codec;
	caps.eChromaFormat = cudaVideoChromaFormat_420;
	caps.nBitDepthMinus8 = 0;
	if (g_cv->cuvidGetDecoderCaps(&caps) == CUDA_SUCCESS && caps.bIsSupported) {
		g_caps.codec_mask |= bit;
		if (caps.nMaxWidth > g_caps.max_width)
			g_caps.max_width = caps.nMaxWidth;
		if (caps.nMaxHeight > g_caps.max_height)
			g_caps.max_height = caps.nMaxHeight;
		if (verbose)
			printf("  %-6s supported (max %ux%u, min %ux%u, nvdecs=%u)\n",
			    label, caps.nMaxWidth, caps.nMaxHeight, caps.nMinWidth, caps.nMinHeight,
			    (unsigned)caps.nNumNVDECs);
	} else if (verbose) {
		printf("  %-6s not supported\n", label);
	}
}

static void
wait_for_nvidia_uvm(void)
{
	for (int i = 0; i < 150; i++) {
		if (access("/dev/nvidia0", R_OK | W_OK) == 0 &&
		    access("/dev/nvidia-uvm", R_OK | W_OK) == 0)
			return;
		usleep(200000);
	}
}

static int
nvdec_init(int verbose)
{
	if (cuda_load_functions(&g_cu, NULL) < 0) {
		fprintf(stderr, "pdnvdec: failed to load libcuda.so.1\n");
		return -1;
	}
	if (cuvid_load_functions(&g_cv, NULL) < 0) {
		fprintf(stderr, "pdnvdec: failed to load libnvcuvid.so.1\n");
		return -1;
	}
	CUresult r = g_cu->cuInit(0);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuInit failed: %d\n", (int)r);
		return -1;
	}
	int count = 0;
	r = g_cu->cuDeviceGetCount(&count);
	if (r != CUDA_SUCCESS || count <= 0) {
		fprintf(stderr, "pdnvdec: no CUDA devices (r=%d count=%d)\n", (int)r, count);
		return -1;
	}
	r = g_cu->cuDeviceGet(&g_dev, 0);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuDeviceGet failed: %d\n", (int)r);
		return -1;
	}
	memset(&g_caps, 0, sizeof(g_caps));
	g_caps.version = PDVD_VERSION;
	g_cu->cuDeviceGetName(g_caps.device_name, sizeof(g_caps.device_name), g_dev);

	r = g_cu->cuCtxCreate(&g_ctx, 0, g_dev);
	if (r != CUDA_SUCCESS) {
		fprintf(stderr, "pdnvdec: cuCtxCreate failed: %d\n", (int)r);
		return -1;
	}

	if (verbose)
		printf("pdnvdec: device 0: %s\n", g_caps.device_name);

	probe_codec_cap(cudaVideoCodec_H264, PDVD_CODEC_H264, "H.264", verbose);
	probe_codec_cap(cudaVideoCodec_HEVC, PDVD_CODEC_HEVC, "HEVC", verbose);
	probe_codec_cap(cudaVideoCodec_VP9, PDVD_CODEC_VP9, "VP9", verbose);
	probe_codec_cap(cudaVideoCodec_AV1, PDVD_CODEC_AV1, "AV1", verbose);
	probe_codec_cap(cudaVideoCodec_MPEG2, PDVD_CODEC_MPEG2, "MPEG2", verbose);
	probe_codec_cap(cudaVideoCodec_MPEG4, PDVD_CODEC_MPEG4, "MPEG4", verbose);
	return 0;
}

static int
run_self_test(void)
{
	if (!(g_caps.codec_mask & PDVD_CODEC_H264)) {
		fprintf(stderr, "pdnvdec: GPU does not report H.264 NVDEC support\n");
		return 1;
	}
	nvdec_session_t s;
	if (session_open(&s, cudaVideoCodec_H264, NULL, 0) < 0)
		return 1;

	int err = session_decode(&s, k_test_h264, (uint32_t)sizeof(k_test_h264), 42, PDVD_FLAG_EOS);
	if (err < 0) {
		fprintf(stderr, "pdnvdec: decode failed: %d\n", err);
		session_close(&s);
		return 1;
	}
	if (s.num_frames == 0 || s.head == NULL) {
		fprintf(stderr, "pdnvdec: no decoded frame produced\n");
		session_close(&s);
		return 1;
	}

	decoded_frame_t *f = s.head;
	const uint8_t *y = f->data;
	const uint8_t *uv = f->data + (size_t)f->y_stride * f->height;
	uint8_t y_mid = y[(f->height / 2) * f->y_stride + (f->width / 2)];
	uint8_t u_mid = uv[(f->height / 4) * f->uv_stride + (f->width / 2)];
	uint8_t v_mid = uv[(f->height / 4) * f->uv_stride + (f->width / 2) + 1];

	int bad = 0;
	if (f->width != 64 || f->height != 64)
		bad++;
	if (abs((int)y_mid - 116) > 2 || abs((int)u_mid - 166) > 2 || abs((int)v_mid - 95) > 2)
		bad++;

	printf("pdnvdec: decoded %u frame(s) %ux%u pts=%lld Y=%u U=%u V=%u -> %s\n",
	    s.num_frames, f->width, f->height, (long long)f->pts, y_mid, u_mid, v_mid,
	    bad == 0 ? "PASS" : "FAIL");
	session_close(&s);
	return bad != 0;
}

static int
run_decode_file(const char *path)
{
	FILE *fp = fopen(path, "rb");
	if (fp == NULL) {
		perror(path);
		return 1;
	}
	fseek(fp, 0, SEEK_END);
	long sz = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (sz <= 0) {
		fclose(fp);
		fprintf(stderr, "pdnvdec: empty file %s\n", path);
		return 1;
	}
	uint8_t *buf = malloc((size_t)sz);
	if (buf == NULL || fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
		fclose(fp);
		free(buf);
		return 1;
	}
	fclose(fp);

	nvdec_session_t s;
	if (session_open(&s, cudaVideoCodec_H264, NULL, 0) < 0) {
		free(buf);
		return 1;
	}
	int err = session_decode(&s, buf, (uint32_t)sz, 0, PDVD_FLAG_EOS);
	free(buf);
	if (err < 0) {
		session_close(&s);
		return 1;
	}
	printf("pdnvdec: %s -> decoded %u frames (%ux%u)\n", path, s.num_frames,
	    s.head ? s.head->width : 0, s.head ? s.head->height : 0);
	session_close(&s);
	return s.num_frames == 0;
}

static int
read_full(int fd, void *buf, size_t n)
{
	uint8_t *p = (uint8_t *)buf;
	while (n > 0) {
		ssize_t r = read(fd, p, n);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (r == 0)
			return -1;
		p += r;
		n -= (size_t)r;
	}
	return 0;
}

static int
write_full(int fd, const void *buf, size_t n)
{
	const uint8_t *p = (const uint8_t *)buf;
	while (n > 0) {
		ssize_t w = write(fd, p, n);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

static int
send_resp(int fd, int32_t status, uint32_t aux, const void *payload, uint32_t payload_len)
{
	pdvd_resp_hdr_t h;
	h.magic = PDVD_MAGIC;
	h.status = status;
	h.aux = aux;
	h.payload_len = payload_len;
	if (write_full(fd, &h, sizeof(h)) < 0)
		return -1;
	if (payload_len > 0 && write_full(fd, payload, payload_len) < 0)
		return -1;
	return 0;
}

static int
send_frames_resp(int fd, nvdec_session_t *s, int32_t status)
{
	uint32_t total_payload = 0;
	for (decoded_frame_t *f = s->head; f != NULL; f = f->next)
		total_payload += (uint32_t)sizeof(pdvd_frame_hdr_t) + f->data_len;

	pdvd_resp_hdr_t h;
	h.magic = PDVD_MAGIC;
	h.status = status;
	h.aux = s->num_frames;
	h.payload_len = total_payload;
	if (write_full(fd, &h, sizeof(h)) < 0) {
		free_frames(s);
		return -1;
	}
	for (decoded_frame_t *f = s->head; f != NULL; f = f->next) {
		pdvd_frame_hdr_t fh;
		fh.pts = f->pts;
		fh.width = f->width;
		fh.height = f->height;
		fh.y_stride = f->y_stride;
		fh.uv_stride = f->uv_stride;
		fh.data_len = f->data_len;
		if (write_full(fd, &fh, sizeof(fh)) < 0 || write_full(fd, f->data, f->data_len) < 0) {
			free_frames(s);
			return -1;
		}
	}
	free_frames(s);
	return 0;
}

#define MAX_CLIENTS         32
#define MAX_CLIENT_SESSIONS 8

typedef struct {
	int fd;
	uint32_t next_id;
	nvdec_session_t sessions[MAX_CLIENT_SESSIONS];
} client_state_t;

static void
client_cleanup(client_state_t *c)
{
	for (int i = 0; i < MAX_CLIENT_SESSIONS; i++)
		session_close(&c->sessions[i]);
	if (c->fd >= 0) {
		close(c->fd);
		c->fd = -1;
	}
}

static int
handle_client_request(client_state_t *c)
{
	pdvd_req_hdr_t req;
	if (read_full(c->fd, &req, sizeof(req)) < 0)
		return -1;
	if (req.magic != PDVD_MAGIC || req.payload_len > PDVD_MAX_PAYLOAD) {
		send_resp(c->fd, -EINVAL, 0, NULL, 0);
		return -1;
	}
	uint8_t *payload = NULL;
	if (req.payload_len > 0) {
		payload = malloc(req.payload_len);
		if (payload == NULL || read_full(c->fd, payload, req.payload_len) < 0) {
			free(payload);
			return -1;
		}
	}

	int rc = 0;
	if (req.op == PDVD_OP_QUERY_CAPS) {
		rc = send_resp(c->fd, 0, g_caps.codec_mask, &g_caps, (uint32_t)sizeof(g_caps));
	} else if (req.op == PDVD_OP_CREATE_SESSION) {
		if (req.payload_len < sizeof(pdvd_create_req_t)) {
			rc = send_resp(c->fd, -EINVAL, 0, NULL, 0);
		} else {
			pdvd_create_req_t cr;
			memcpy(&cr, payload, sizeof(cr));
			cudaVideoCodec codec;
			int slot = -1;
			for (int i = 0; i < MAX_CLIENT_SESSIONS; i++) {
				if (!c->sessions[i].active) {
					slot = i;
					break;
				}
			}
			if (slot < 0) {
				rc = send_resp(c->fd, -ENOMEM, 0, NULL, 0);
			} else if (fourcc_to_codec(cr.fourcc, &codec) < 0) {
				rc = send_resp(c->fd, -ENOTSUP, 0, NULL, 0);
			} else if (cr.extradata_len > req.payload_len - sizeof(cr)) {
				rc = send_resp(c->fd, -EINVAL, 0, NULL, 0);
			} else {
				const uint8_t *extra = cr.extradata_len > 0 ? payload + sizeof(cr) : NULL;
				int err = session_open(&c->sessions[slot], codec, extra, cr.extradata_len);
				if (err < 0) {
					rc = send_resp(c->fd, err, 0, NULL, 0);
				} else {
					c->sessions[slot].id = ++c->next_id;
					rc = send_resp(c->fd, 0, c->sessions[slot].id, NULL, 0);
				}
			}
		}
	} else {
		nvdec_session_t *s = NULL;
		for (int i = 0; i < MAX_CLIENT_SESSIONS; i++) {
			if (c->sessions[i].active && c->sessions[i].id == req.session_id) {
				s = &c->sessions[i];
				break;
			}
		}
		if (s == NULL) {
			rc = send_resp(c->fd, -ENOENT, 0, NULL, 0);
		} else if (req.op == PDVD_OP_DECODE) {
			if (req.payload_len < sizeof(pdvd_decode_req_t)) {
				rc = send_resp(c->fd, -EINVAL, 0, NULL, 0);
			} else {
				pdvd_decode_req_t dr;
				memcpy(&dr, payload, sizeof(dr));
				if (dr.data_len > req.payload_len - sizeof(dr)) {
					rc = send_resp(c->fd, -EINVAL, 0, NULL, 0);
				} else {
					const uint8_t *data = dr.data_len > 0 ? payload + sizeof(dr) : NULL;
					int err = session_decode(s, data, dr.data_len, dr.pts, dr.flags);
					rc = send_frames_resp(c->fd, s, err);
				}
			}
		} else if (req.op == PDVD_OP_FLUSH) {
			int err = session_decode(s, NULL, 0, 0, PDVD_FLAG_EOS);
			rc = send_frames_resp(c->fd, s, err);
		} else if (req.op == PDVD_OP_DESTROY_SESSION) {
			session_close(s);
			rc = send_resp(c->fd, 0, 0, NULL, 0);
		} else {
			rc = send_resp(c->fd, -ENOSYS, 0, NULL, 0);
		}
	}

	free(payload);
	return rc;
}

static int
run_daemon(const char *sock_path)
{
	signal(SIGPIPE, SIG_IGN);
	unlink(sock_path);

	int srv = socket(AF_UNIX, SOCK_STREAM, 0);
	if (srv < 0) {
		perror("socket");
		return 1;
	}
	struct sockaddr_un sa;
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	if (strlen(sock_path) >= sizeof(sa.sun_path)) {
		fprintf(stderr, "pdnvdec: socket path too long\n");
		close(srv);
		return 1;
	}
	strcpy(sa.sun_path, sock_path);

	if (bind(srv, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		perror("bind");
		close(srv);
		return 1;
	}
	chmod(sock_path, 0666);
	if (listen(srv, 16) < 0) {
		perror("listen");
		close(srv);
		return 1;
	}
	fprintf(stderr, "pdnvdec: listening on %s (device=%s, codec_mask=0x%x, max=%ux%u)\n",
	    sock_path, g_caps.device_name, g_caps.codec_mask, g_caps.max_width, g_caps.max_height);

	client_state_t clients[MAX_CLIENTS];
	memset(clients, 0, sizeof(clients));
	for (int i = 0; i < MAX_CLIENTS; i++)
		clients[i].fd = -1;

	struct pollfd pfds[1 + MAX_CLIENTS];
	for (;;) {
		pfds[0].fd = srv;
		pfds[0].events = POLLIN;
		pfds[0].revents = 0;
		for (int i = 0; i < MAX_CLIENTS; i++) {
			pfds[1 + i].fd = clients[i].fd;
			pfds[1 + i].events = clients[i].fd >= 0 ? POLLIN : 0;
			pfds[1 + i].revents = 0;
		}
		int n = poll(pfds, 1 + MAX_CLIENTS, -1);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("poll");
			break;
		}
		if (pfds[0].revents & POLLIN) {
			int cfd = accept(srv, NULL, NULL);
			if (cfd >= 0) {
				int slot = -1;
				for (int i = 0; i < MAX_CLIENTS; i++) {
					if (clients[i].fd < 0) {
						slot = i;
						break;
					}
				}
				if (slot >= 0) {
					memset(&clients[slot], 0, sizeof(clients[slot]));
					clients[slot].fd = cfd;
				} else {
					close(cfd);
				}
			}
		}
		for (int i = 0; i < MAX_CLIENTS; i++) {
			if (clients[i].fd < 0)
				continue;
			if (pfds[1 + i].revents & (POLLIN | POLLHUP | POLLERR)) {
				if (handle_client_request(&clients[i]) < 0)
					client_cleanup(&clients[i]);
			}
		}
	}

	for (int i = 0; i < MAX_CLIENTS; i++)
		client_cleanup(&clients[i]);
	close(srv);
	unlink(sock_path);
	return 0;
}

int
main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	int daemon_mode = 0;
	const char *sock_path = PDVD_SOCKET_DEFAULT;
	const char *decode_file = NULL;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--daemon") == 0) {
			daemon_mode = 1;
			if (i + 1 < argc && argv[i + 1][0] != '-')
				sock_path = argv[++i];
		} else if (strcmp(argv[i], "--decode") == 0 && i + 1 < argc) {
			decode_file = argv[++i];
		} else if (strcmp(argv[i], "--self-test") == 0) {
			daemon_mode = 0;
		} else {
			fprintf(stderr, "usage: pdnvdec [--self-test | --decode <file.h264> | --daemon [sock]]\n");
			return 2;
		}
	}

	if (daemon_mode)
		wait_for_nvidia_uvm();

	if (nvdec_init(!daemon_mode) < 0)
		return 1;

	int rc;
	if (daemon_mode)
		rc = run_daemon(sock_path);
	else if (decode_file != NULL)
		rc = run_decode_file(decode_file);
	else
		rc = run_self_test();

	fflush(stdout);
	fflush(stderr);
	_exit(rc);
}
