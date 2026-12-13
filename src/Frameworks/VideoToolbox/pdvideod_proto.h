// pdvideod_proto.h - Unix-socket IPC protocol between VideoToolbox and hardware video decode daemons
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PDVIDEOD_PROTO_H
#define PDVIDEOD_PROTO_H

#include <stdint.h>

#define PDVD_SOCKET_DEFAULT "/var/run/pdvideod.sock"
#define PDVD_MAGIC          0x44564450u /* "PDVD" */
#define PDVD_VERSION        1u
#define PDVD_MAX_PAYLOAD    (64u * 1024u * 1024u)

enum {
	PDVD_OP_QUERY_CAPS      = 1,
	PDVD_OP_CREATE_SESSION  = 2,
	PDVD_OP_DECODE          = 3,
	PDVD_OP_FLUSH           = 4,
	PDVD_OP_DESTROY_SESSION = 5,
};

enum {
	PDVD_CODEC_H264  = 1u << 0,
	PDVD_CODEC_HEVC  = 1u << 1,
	PDVD_CODEC_VP9   = 1u << 2,
	PDVD_CODEC_AV1   = 1u << 3,
	PDVD_CODEC_MPEG2 = 1u << 4,
	PDVD_CODEC_MPEG4 = 1u << 5,
};

enum {
	PDVD_FLAG_EOS = 1u << 0,
};

typedef struct {
	uint32_t magic;
	uint32_t op;
	uint32_t session_id;
	uint32_t payload_len;
} pdvd_req_hdr_t;

typedef struct {
	uint32_t magic;
	int32_t  status;
	uint32_t aux;
	uint32_t payload_len;
} pdvd_resp_hdr_t;

typedef struct {
	uint32_t codec_mask;
	uint32_t max_width;
	uint32_t max_height;
	uint32_t version;
	char     device_name[64];
} pdvd_caps_t;

typedef struct {
	uint32_t fourcc;
	uint32_t width;
	uint32_t height;
	uint32_t extradata_len;
} pdvd_create_req_t;

typedef struct {
	int64_t  pts;
	uint32_t flags;
	uint32_t data_len;
} pdvd_decode_req_t;

typedef struct {
	int64_t  pts;
	uint32_t width;
	uint32_t height;
	uint32_t y_stride;
	uint32_t uv_stride;
	uint32_t data_len;
} pdvd_frame_hdr_t;

#endif /* PDVIDEOD_PROTO_H */
