// cv_session.c - the ControlVault session rules, from PD's ControlVault protocol notes and the E6530 tests
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Every operation is: drain, handshake, open, one enroll or verify answering every callback, close.
// The device ends the session after enroll and verify, and it resets itself when replies it sent
// are left unread or a command follows on a dead session, so nothing here strays from that order.
//
// What the session protects: the AES key comes from both nonces, and ours goes to the reader under
// its RSA key, so someone who only listens on the USB link can't read the parameters. The MAC key
// is a fixed value from the protocol that anyone can compute, so the MAC only shows that a frame
// was made by someone holding the session's AES key. Against someone who can also send on the
// link, that holds only while the RSA key is the reader's own, so the key is pinned on first use
// and any other key is refused. Before the first use there is no such protection.

#include "cv_session.h"
#include "cv_proto.h"
#include "cv_rsa.h"
#include "fp_crypto.h"

#include <string.h>
#include <sys/mman.h>

#define OPEN_OPTIONS 0x35
#define VERIFY_MATCH_FLAGS 0x08
#define VERIFY_THRESHOLD 0x346dc
#define HANDSHAKE_MS 5000
#define CALL_MS 5000
#define FRAME_GAP_MS 15000      // callbacks keep coming while a command waits for a finger
#define AFTER_CANCEL_MS 10000
#define CLOSE_MS 3000
#define BUSY_RETRIES 30
#define BUSY_WAIT_MS 500

// the protocol's MAC key is SHA-1 of this public label, so it is not a secret
static const char mac_label[] = "CV secure session blob";  // its NUL is part of the input

static uint8_t last_key[CV_KEY_HASH_LEN];
static int have_last_key;

struct session {
	const struct cv_transport *t;
	const struct cv_ids *ids;
	struct cv_keys k;
	uint32_t seq;
	uint32_t handle;
	uint8_t in[CV_MAX_FRAME];
	size_t inlen;
	uint8_t out[CV_MAX_FRAME];
	uint8_t params[CV_MAX_FRAME];
	size_t plen;
	struct cv_params req;
};

static struct session S;
static int locked;

static void
forget(void)
{
	fpc_wipe(&S, sizeof(S));
}

static uint32_t
get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int64_t
now(void)
{
	return S.t->now_ms(S.t->ctx);
}

enum { W_OK = 0, W_DROPPED = -1, W_GONE = -2, W_TIMEOUT = -3 };

// the next frame for cmd; frames for other commands are late replies of the device and are taken off
static int
wait_frame(uint16_t cmd, int64_t deadline, struct cv_hdr *h)
{
	for (;;) {
		int64_t left = deadline - now();
		int kind;

		if (left <= 0)
			return W_TIMEOUT;
		kind = S.t->recv(S.t->ctx, (int)(left > 1000 ? 1000 : left), S.in, sizeof(S.in), &S.inlen);
		switch (kind) {
		case CVT_TIMEOUT:
			continue;
		case CVT_FRAME:
			if (cv_hdr_parse(S.in, S.inlen, h) != 0) {
				S.t->log(S.t->ctx, "cv: malformed frame of %zu bytes", S.inlen);
				return W_DROPPED;
			}
			if (h->cmd != cmd) {
				S.t->log(S.t->ctx, "cv: late frame for 0x%02x, status 0x%x", h->cmd, h->status);
				continue;
			}
			return W_OK;
		case CVT_EVENT:
			if (S.inlen == 8)
				S.t->log(S.t->ctx, "cv: event %u value 0x%x", get32(S.in), get32(S.in + 4));
			continue;
		case CVT_DROPPED:
			S.t->log(S.t->ctx, "cv: a frame was lost");
			return W_DROPPED;
		default:
			return W_GONE;
		}
	}
}

// takes everything off the queue until it has been quiet for quiet_ms
static int
drain(int quiet_ms, int max_ms)
{
	int64_t end = now() + max_ms;
	int n = 0;

	while (now() < end) {
		int kind = S.t->recv(S.t->ctx, quiet_ms, S.in, sizeof(S.in), &S.inlen);
		if (kind == CVT_TIMEOUT)
			break;
		if (kind != CVT_FRAME && kind != CVT_EVENT && kind != CVT_DROPPED)
			return -1;
		n++;
	}
	if (n)
		S.t->log(S.t->ctx, "cv: drained %d", n);
	return 0;
}

static int
send_frame(size_t n)
{
	if (n == 0)
		return -1;
	return S.t->send(S.t->ctx, S.out, n);
}

int
cv_hello(const struct cv_transport *t)
{
	struct cv_hdr h;
	struct cv_params p = { .len = 0 };
	int r = -1;

	S.t = t;
	if (drain(300, 3000) != 0)
		return -1;
	cv_put_u32(&p, 0);
	if (send_frame(cv_plain(CV_CMD_VERSION, CV_FLAG_CHANNEL, 0, p.b, p.len, S.out, sizeof(S.out))) == 0 &&
	    wait_frame(CV_CMD_VERSION, now() + CALL_MS, &h) == W_OK) {
		t->log(t->ctx, "cv: version status 0x%x", h.status);
		r = h.status == 0 ? 0 : -1;
	}
	forget();
	return r;
}

enum { H_OK = 0, H_FAIL = -1, H_WEDGED = -2, H_KEY = -3 };

// 0x23 brings the device's RSA key, a nonce and the first sequence number, 0x24 carries ours
// under that key. AES key: SHA-1 of both nonces, cut to 16 bytes. MAC key: SHA-1 of a public label.
// When a key is pinned, the modulus must hash to it.
static int
handshake(void)
{
	uint8_t body[24], cvn[20], n2[20], mod[256], ct[256], digest[20], key[CV_KEY_HASH_LEN];
	struct cv_hdr h = { 0 };
	const uint8_t *b;
	struct fpc_iov kdf[2] = { { cvn, 20 }, { n2, 20 } }, label = { mac_label, sizeof(mac_label) };
	struct fpc_iov modv = { mod, sizeof(mod) };
	int r = H_FAIL;

	if (fpc_random(body, 20) != 0 || fpc_random(n2, 20) != 0)
		goto out;
	memset(body + 20, 0, 4);
	if (send_frame(cv_plain(CV_CMD_PUBKEY, CV_FLAG_CHANNEL | CV_FLAG_SECURE, 0, body, 24, S.out, sizeof(S.out))) != 0 ||
	    wait_frame(CV_CMD_PUBKEY, now() + HANDSHAKE_MS, &h) != W_OK)
		goto out;
	if (h.status == CV_ST_NO_SECURE) {
		r = H_WEDGED;
		goto out;
	}
	if (h.status != 0 || cv_msg_type(h.flags) != CV_MSG_REPLY || h.plen != 320 || S.inlen != CV_HDR + 320) {
		S.t->log(S.t->ctx, "cv: key exchange refused, status 0x%x", h.status);
		goto out;
	}
	b = S.in + CV_HDR;
	for (int i = 0; i < 256; i++)
		mod[i] = b[255 - i];
	fpc_sha1(&modv, 1, key);
	if (S.ids != NULL && S.ids->key_known && !fpc_equal(key, S.ids->key, CV_KEY_HASH_LEN)) {
		S.t->log(S.t->ctx, "cv: the reader offered an RSA key other than the pinned one, refusing it");
		r = H_KEY;
		goto out;
	}
	memcpy(last_key, key, sizeof(last_key));
	have_last_key = 1;
	memcpy(cvn, b + 0x128, 20);
	S.handle = h.session;
	S.seq = get32(b + 0x13c);
	if (cv_rsa_encrypt(mod, n2, 20, ct) != 0)
		goto out;
	for (int i = 0; i < 256; i++)
		mod[i] = ct[255 - i];
	if (send_frame(cv_plain(CV_CMD_NONCE, CV_FLAG_CHANNEL | CV_FLAG_SECURE, S.handle, mod, 256, S.out, sizeof(S.out))) != 0 ||
	    wait_frame(CV_CMD_NONCE, now() + HANDSHAKE_MS, &h) != W_OK)
		goto out;
	if (h.status != 0 || cv_msg_type(h.flags) != CV_MSG_REPLY) {
		S.t->log(S.t->ctx, "cv: host nonce refused, status 0x%x", h.status);
		r = h.status == CV_ST_NO_SECURE ? H_WEDGED : H_FAIL;
		goto out;
	}
	fpc_sha1(kdf, 2, digest);
	memcpy(S.k.aes, digest, 16);
	fpc_sha1(&label, 1, S.k.mac);
	r = H_OK;
out:
	fpc_wipe(cvn, sizeof(cvn));
	fpc_wipe(n2, sizeof(n2));
	fpc_wipe(digest, sizeof(digest));
	fpc_wipe(mod, sizeof(mod));
	fpc_wipe(ct, sizeof(ct));
	fpc_wipe(body, sizeof(body));
	return r;
}

enum { C_OK = 0, C_REFUSED = 1, C_BAD = -1 };

static int
seal_send(uint32_t seq, uint16_t cmd, uint16_t flags, uint32_t status, const void *params, size_t n)
{
	uint8_t iv[16];

	if (fpc_random(iv, 16) != 0)
		return -1;
	return send_frame(cv_seal(&S.k, seq, cmd, flags, S.handle, status, params, n, iv, S.out, sizeof(S.out)));
}

// A reply under seq: C_OK with its authenticated status and parameters in S.params, C_REFUSED when
// the device answered with a bare header and a failure status (nothing to trust, but no success
// either), C_BAD for anything else.
static int
take_reply(uint32_t seq, struct cv_hdr *h)
{
	int r = cv_unseal(&S.k, seq, S.in, S.inlen, h, S.params, sizeof(S.params), &S.plen);

	if (r == CV_OPEN_OK)
		return C_OK;
	if (r == CV_OPEN_EMPTY && h->status != 0)
		return C_REFUSED;
	S.t->log(S.t->ctx, "cv: reply to 0x%02x failed its check", h->cmd);
	return C_BAD;
}

static int
call(uint16_t cmd, struct cv_hdr *h)
{
	uint32_t seq = S.seq;
	int w;

	if (S.req.err || seal_send(seq, cmd, 0, 0, S.req.b, S.req.len) != 0)
		return C_BAD;
	S.seq++;
	w = wait_frame(cmd, now() + CALL_MS, h);
	if (w != W_OK || cv_msg_type(h->flags) != CV_MSG_REPLY)
		return C_BAD;
	return take_reply(seq, h);
}

static void
params_reset(void)
{
	S.req.len = 0;
	S.req.err = 0;
}

static int
open_session(const struct cv_ids *ids)
{
	struct cv_hdr h = { 0 };
	struct cv_tlv v[4];
	int n;

	params_reset();
	cv_put_u32(&S.req, OPEN_OPTIONS);
	cv_put(&S.req, 1, ids->app, CV_APPID_LEN);
	cv_put(&S.req, 1, ids->user, CV_USERID_LEN);
	cv_put(&S.req, 1, NULL, 0);
	if (call(CV_CMD_OPEN, &h) != C_OK || h.status != 0) {
		S.t->log(S.t->ctx, "cv: open refused, status 0x%x", h.status);
		return h.status == CV_ST_NO_SECURE ? H_WEDGED : H_FAIL;
	}
	n = cv_tlv_parse(S.params, S.plen, v, 4);
	if (n < 1 || v[0].type != 0 || v[0].len != 4)
		return H_FAIL;
	S.handle = get32(v[0].v);
	return H_OK;
}

// after the final reply the session is gone on the device; close it as the host would and take
// off whatever the device still sends, so nothing waits on it when the next command goes out
static void
close_session(void)
{
	struct cv_hdr h;

	params_reset();
	cv_put_u32(&S.req, S.handle);
	if (!S.req.err && seal_send(S.seq, CV_CMD_CLOSE, 0, 0, S.req.b, S.req.len) == 0) {
		S.seq++;
		(void)wait_frame(CV_CMD_CLOSE, now() + CLOSE_MS, &h);
	}
	(void)drain(1000, 4000);
}

struct bio {
	int status;
	int cancelled_for_time;
};

static int
is_bad_swipe(uint32_t st)
{
	return st == CV_ST_MERGE || st == 0x6f || (st >= 0x88 && st <= 0x99);
}

// One callback command: every callback is answered (0 to go on, 0x2F to stop, the only way to stop
// it), the final reply is checked under the command's own sequence number.
static int
run_callbacks(uint16_t cmd, const struct cv_hooks *hooks, int64_t soft, struct bio *out)
{
	uint32_t cmdseq = S.seq;
	int64_t hard = 0;
	struct cv_hdr h;
	int stop_sent = 0;

	if (S.req.err || seal_send(cmdseq, cmd, CV_FLAG_CALLBACK, 0, S.req.b, S.req.len) != 0)
		return C_BAD;
	S.seq++;
	for (;;) {
		int64_t until = stop_sent ? hard : now() + FRAME_GAP_MS;
		int w = wait_frame(cmd, until, &h), type;

		if (w != W_OK)
			return C_BAD;
		type = cv_msg_type(h.flags);
		if (type == CV_MSG_CALLBACK) {
			int stop = 0;
			uint32_t prompt = h.status;

			// prompts come as bare headers; one with a body has to pass its check
			if (S.inlen > CV_HDR && take_reply(cmdseq, &h) != C_OK)
				return C_BAD;
			if (hooks && hooks->prompt) {
				if (prompt == 0x40000)
					hooks->prompt(hooks->ctx, CV_P_SWIPE, 0);
				else if (prompt >= 0x40002 && prompt <= 0x40008 && !(prompt & 1))
					hooks->prompt(hooks->ctx, CV_P_SWIPE, (int)(prompt - 0x40000) / 2);
				else if (prompt == 0x4000a)
					hooks->prompt(hooks->ctx, CV_P_AGAIN, 0);
				else if (prompt == 0x10000)
					hooks->prompt(hooks->ctx, CV_P_TAKEN, 0);
			}
			if (!stop_sent) {
				if (now() >= soft) {
					stop = 1;
					out->cancelled_for_time = 1;
				} else if (hooks && hooks->cancelled && hooks->cancelled(hooks->ctx)) {
					stop = 1;
				}
			}
			if (seal_send(S.seq, cmd, (uint16_t)((h.flags & CV_FLAG_CALLBACK) | 0x0180), stop ? CV_ST_CANCELLED : 0,
			    NULL, 0) != 0)
				return C_BAD;
			S.seq++;
			if (stop) {
				stop_sent = 1;
				hard = now() + AFTER_CANCEL_MS;
			}
			continue;
		}
		if (type != CV_MSG_REPLY)
			return C_BAD;
		int r = take_reply(cmdseq, &h);
		if (r == C_BAD)
			return C_BAD;
		out->status = (int)h.status;
		return r;
	}
}

static enum cv_result
begin(const struct cv_transport *t, const struct cv_ids *ids)
{
	int r;

	if (!locked) {
		// keys never go to swap; where that is refused they still never go to disk by our hand
		locked = mlock(&S, sizeof(S)) == 0;
	}
	forget();
	S.t = t;
	S.ids = ids;
	have_last_key = 0;
	if (drain(300, 3000) != 0)
		return CV_R_DEVICE;
	r = handshake();
	if (r == H_OK) {
		r = open_session(ids);
		// the key exchange made a session on the device: give it back
		if (r == H_FAIL)
			close_session();
	}
	if (r == H_WEDGED)
		return CV_R_WEDGED;
	if (r == H_KEY)
		return CV_R_KEY;
	return r == H_OK ? CV_R_DONE : CV_R_DEVICE;
}

// a busy device gets the same command again after half a second, as long as the session is there
static int
bio_command(uint16_t cmd, const struct cv_hooks *hooks, int64_t soft, struct bio *b, const struct cv_params *req)
{
	for (int i = 0; i <= BUSY_RETRIES; i++) {
		int r;

		S.req = *req;
		memset(b, 0, sizeof(*b));
		r = run_callbacks(cmd, hooks, soft, b);
		if (r == C_BAD)
			return r;
		if (b->status != CV_ST_BUSY)
			return r;
		S.t->sleep_ms(S.t->ctx, BUSY_WAIT_MS);
	}
	return C_REFUSED;
}

static enum cv_result
failure_of(const struct bio *b)
{
	if (b->status == CV_ST_CANCELLED)
		return b->cancelled_for_time ? CV_R_TIMEOUT : CV_R_CANCELLED;
	if (is_bad_swipe((uint32_t)b->status))
		return CV_R_BADSWIPE;
	if (b->status == CV_ST_NO_SECURE)
		return CV_R_WEDGED;
	return CV_R_DEVICE;
}

enum cv_result
cv_enroll(const struct cv_transport *t, const struct cv_ids *ids, const struct cv_hooks *hooks, int limit_ms,
    uint32_t *handle)
{
	static const uint8_t attrs[8] = { 0, 0, 4, 0, 4, 0, 0, 0 };
	uint8_t auth[9 + CV_PASS_LEN];
	struct cv_params req = { .len = 0 };
	struct cv_tlv v[4];
	struct bio b;
	enum cv_result res = begin(t, ids);
	int r, n;
	int64_t soft = now() + limit_ms;

	if (res != CV_R_DONE)
		goto out;
	auth[0] = 1;
	auth[1] = 1;
	auth[2] = 0xff;
	auth[3] = 0;
	auth[4] = 0;
	auth[5] = 0;
	auth[6] = 1 + CV_PASS_LEN;
	auth[7] = 0;
	auth[8] = CV_PASS_LEN;
	memcpy(auth + 9, ids->pass, CV_PASS_LEN);
	cv_put_u32(&req, S.handle);
	cv_put(&req, 2, attrs, sizeof(attrs));
	cv_put(&req, 2, auth, sizeof(auth));
	cv_put_cap(&req, 0);
	fpc_wipe(auth, sizeof(auth));
	r = bio_command(CV_CMD_ENROLL, hooks, soft, &b, &req);
	fpc_wipe(&req, sizeof(req));
	if (r == C_BAD) {
		res = CV_R_DEVICE;
		goto out;
	}
	close_session();
	res = CV_R_DEVICE;
	if (r == C_OK && b.status == 0) {
		// the template's handle is the last 4-byte value
		n = cv_tlv_parse(S.params, S.plen, v, 4);
		for (int i = n - 1; i >= 0; i--) {
			if (v[i].type == 0 && v[i].len == 4) {
				*handle = get32(v[i].v);
				res = CV_R_DONE;
				break;
			}
		}
	} else if (b.status != 0) {
		res = failure_of(&b);
	}
out:
	forget();
	return res;
}

enum cv_result
cv_verify(const struct cv_transport *t, const struct cv_ids *ids, uint32_t handle, const struct cv_hooks *hooks,
    int limit_ms)
{
	struct cv_params req = { .len = 0 };
	struct cv_tlv v[4];
	struct bio b;
	enum cv_result res = begin(t, ids);
	int r, n;
	int64_t soft = now() + limit_ms;

	if (res != CV_R_DONE)
		goto out;
	cv_put_u32(&req, S.handle);
	cv_put_u32(&req, VERIFY_MATCH_FLAGS);
	cv_put_u32(&req, VERIFY_THRESHOLD);
	cv_put(&req, 2, NULL, 0);
	cv_put_u32(&req, 0);
	cv_put(&req, 2, NULL, 0);
	cv_put_u32(&req, handle);
	r = bio_command(CV_CMD_VERIFY, hooks, soft, &b, &req);
	if (r == C_BAD) {
		res = CV_R_DEVICE;
		goto out;
	}
	close_session();
	res = CV_R_DEVICE;
	if (r == C_OK && b.status == 0) {
		// one 4-byte flag: 1 is a match, 0 is none, anything else is not an answer
		n = cv_tlv_parse(S.params, S.plen, v, 4);
		if (n >= 1 && v[0].type == 0 && v[0].len == 4) {
			uint32_t flag = get32(v[0].v);
			if (flag == 1)
				res = CV_R_MATCH;
			else if (flag == 0)
				res = CV_R_NOMATCH;
		}
	} else if (b.status != 0) {
		res = failure_of(&b);
	}
out:
	forget();
	return res;
}

int
cv_session_key(uint8_t out[CV_KEY_HASH_LEN])
{
	if (!have_last_key)
		return 0;
	memcpy(out, last_key, CV_KEY_HASH_LEN);
	return 1;
}
