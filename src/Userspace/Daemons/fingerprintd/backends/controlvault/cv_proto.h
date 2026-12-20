// cv_proto.h - ControlVault frames: the 44-byte header, parameter lists, and the secure session's sealing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef CV_PROTO_H
#define CV_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define CV_HDR 44
#define CV_MAC 20
#define CV_MAX_FRAME 16384
#define CV_MAX_PARAMS 4096

enum {
	CV_CMD_OPEN = 0x02,
	CV_CMD_CLOSE = 0x04,
	CV_CMD_ENROLL = 0x20,
	CV_CMD_VERIFY = 0x21,
	CV_CMD_PUBKEY = 0x23,
	CV_CMD_NONCE = 0x24,
	CV_CMD_VERSION = 0x39,
};

enum {
	CV_FLAG_SECURE = 0x0001,
	CV_FLAG_CALLBACK = 0x0002,
	CV_FLAG_CHANNEL = 0x0040,
};

// message types, (flags >> 7) & 3
enum {
	CV_MSG_REQUEST = 0,
	CV_MSG_CALLBACK = 1,
	CV_MSG_REPLY = 2,
	CV_MSG_ANSWER = 3,
};

enum {
	CV_OK = 0,
	CV_ST_CANCELLED = 0x2f,
	CV_ST_NO_SECURE = 0x50,
	CV_ST_MERGE = 0x59,
	CV_ST_BUSY = 0x77,
};

struct cv_hdr {
	uint32_t len;
	uint16_t cmd;
	uint16_t flags;
	uint32_t session;
	uint32_t status;
	uint8_t iv[16];
	uint32_t plen;
};

static inline int
cv_msg_type(uint16_t flags)
{
	return (flags >> 7) & 3;
}

// 0 when f holds a whole frame: transport type 1, version 2.0, its length field equal to n
int cv_hdr_parse(const uint8_t *f, size_t n, struct cv_hdr *h);
void cv_hdr_write(uint8_t *f, const struct cv_hdr *h);

// a parameter list as it is built: every value padded to 4 bytes, err set once anything overflowed
struct cv_params {
	uint8_t b[CV_MAX_PARAMS];
	size_t len;
	int err;
};

void cv_put(struct cv_params *p, uint32_t type, const void *v, uint32_t n);
void cv_put_u32(struct cv_params *p, uint32_t v);
// an output capacity: type 3, no value
void cv_put_cap(struct cv_params *p, uint32_t cap);

struct cv_tlv {
	uint32_t type;
	uint32_t len;
	const uint8_t *v;
};

// splits a reply's parameters, -1 unless they fill the buffer exactly, else the count
int cv_tlv_parse(const uint8_t *b, size_t n, struct cv_tlv *out, int max);

struct cv_keys {
	uint8_t aes[16];
	uint8_t mac[20];
	uint32_t seq;
};

// a plaintext frame, its size or 0
size_t cv_plain(uint16_t cmd, uint16_t flags, uint32_t session, const void *body, size_t n, uint8_t *out, size_t cap);

// a secure frame under seq, with the IV given, its size or 0
size_t cv_seal(const struct cv_keys *k, uint32_t seq, uint16_t cmd, uint16_t flags, uint32_t session,
    uint32_t status, const void *params, size_t n, const uint8_t iv[16], uint8_t *out, size_t cap);

enum {
	CV_OPEN_OK = 0,
	CV_OPEN_EMPTY = 1,   // a header and nothing else: nothing in it is authenticated
	CV_OPEN_BAD = -1,
};

// Checks a secure frame and gives its parameters. The MAC covers the header as received (IV
// included), the parameters and seq, and is compared before anything of the body is returned.
// The MAC key is public (see cv_session.c), so a good MAC only means the frame was made by
// someone holding the session's AES key, and says nothing more about who sent it.
int cv_unseal(const struct cv_keys *k, uint32_t seq, const uint8_t *f, size_t n, struct cv_hdr *h,
    uint8_t *params, size_t cap, size_t *plen);

#endif
