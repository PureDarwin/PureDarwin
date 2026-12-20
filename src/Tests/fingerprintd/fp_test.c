// fp_test.c - fingerprintd's records, policy and backend choice, and the ControlVault backend's frames,
// sealing and session rules against a simulated reader
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The simulated reader follows what was seen on the wire: replies MAC the header with its IV,
// a callback command's final reply uses the command's sequence number, prompts are bare headers,
// and a late frame follows a verify. Every vector here is made up for the test.

#include "fp_crypto.h"
#include "fp_backends.h"
#include "fp_policy.h"
#include "cv_backend.h"
#include "cv_proto.h"
#include "cv_rsa.h"
#include "cv_session.h"
#include "cv_usb.h"
#include "store.h"
#include "PDControlVaultShared.h"

#include <openssl/bn.h>
#include <openssl/rsa.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void
put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t
get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// the real transport needs IOKit; the tests hand the backend the simulated reader instead
int
cv_usb_open(uint32_t service, struct cv_transport *t)
{
	(void)service;
	(void)t;
	return -1;
}

int
cv_usb_lost(void)
{
	return 0;
}

void
cv_usb_close(void)
{
}

// ---- the simulated reader ----

enum mode { M_MATCH, M_NOMATCH, M_BADMAC, M_BUSY_ONCE, M_SILENT, M_WEDGED, M_ENROLL_OK, M_FORGED_PROMPT_ONLY };

struct entry {
	int kind;
	size_t n;
	uint8_t b[CV_MAX_FRAME];
};

static struct sim {
	enum mode mode;
	RSA *rsa;
	struct cv_keys k;
	int keyed;
	uint32_t seq;
	uint32_t session;
	uint32_t cmdseq;
	uint16_t cmd;
	int prompts_left;
	int cancelled;
	int busy_done;
	int closed;
	int sent_forbidden;
	int last_cmd_after_final;
	int final_sent;
	int64_t clock;
	struct entry q[64];
	int qh, qn;
	uint8_t app[CV_APPID_LEN], user[CV_USERID_LEN];
	uint32_t handle;
} sim;

static void
push(int kind, const uint8_t *b, size_t n)
{
	struct entry *e = &sim.q[(sim.qh + sim.qn) % 64];

	if (sim.qn == 64)
		abort();
	e->kind = kind;
	e->n = n;
	memcpy(e->b, b, n);
	sim.qn++;
}

static void
reply_plain(uint16_t cmd, uint32_t session, uint32_t status, const uint8_t *body, size_t n)
{
	uint8_t f[CV_MAX_FRAME];
	size_t len = cv_plain(cmd, 0x0141, session, body, n, f, sizeof(f));

	put32(f + 20, status);
	push(CVT_FRAME, f, len);
}

static void
reply_sealed(uint16_t cmd, uint32_t seq, uint32_t status, const uint8_t *params, size_t n, uint16_t flags)
{
	uint8_t f[CV_MAX_FRAME], iv[16];
	size_t len;

	fpc_random(iv, 16);
	len = cv_seal(&sim.k, seq, cmd, flags, sim.session, status, params, n, iv, f, sizeof(f));
	if (sim.mode == M_BADMAC && cmd != CV_CMD_OPEN)
		f[len - 1] ^= 1;
	push(CVT_FRAME, f, len);
}

static void
header_only(uint16_t cmd, uint16_t flags, uint32_t status)
{
	uint8_t f[CV_HDR];
	struct cv_hdr h = { .len = CV_HDR, .cmd = cmd, .flags = flags, .session = sim.session, .status = status };

	cv_hdr_write(f, &h);
	push(CVT_FRAME, f, CV_HDR);
}

static void
prompt(void)
{
	header_only(sim.cmd, 0x00c3, sim.cmd == CV_CMD_ENROLL ? 0x40002 + 2 * (uint32_t)(4 - sim.prompts_left) : 0x40000);
}

static void
final_reply(void)
{
	struct cv_params p = { .len = 0 };
	uint32_t status = 0;

	if (sim.cancelled) {
		status = CV_ST_CANCELLED;
	} else if (sim.mode == M_BUSY_ONCE && !sim.busy_done) {
		sim.busy_done = 1;
		status = CV_ST_BUSY;
	} else if (sim.cmd == CV_CMD_VERIFY) {
		cv_put_u32(&p, sim.mode == M_NOMATCH ? 0 : 1);
	} else {
		cv_put(&p, 3, NULL, 0);
		cv_put_u32(&p, 0xfd061c);
	}
	reply_sealed(sim.cmd, sim.cmdseq, status, p.b, status ? 0 : p.len, 0x0101);
	sim.final_sent = 1;
	if (sim.cmd == CV_CMD_VERIFY && status != CV_ST_BUSY)
		header_only(CV_CMD_VERIFY, 0x0141, 0xf);       // the late frame the reader sends after a verify
}

static int
sim_send(void *ctx, const uint8_t *f, size_t n)
{
	struct cv_hdr h;
	uint8_t params[CV_MAX_FRAME];
	size_t plen;

	(void)ctx;
	if (!pdcv_frame_allowed(f, (uint32_t)n)) {
		sim.sent_forbidden = 1;
		return -1;
	}
	if (cv_hdr_parse(f, n, &h) != 0)
		abort();
	if (sim.final_sent && h.cmd != CV_CMD_CLOSE && h.cmd != CV_CMD_PUBKEY && h.cmd != CV_CMD_VERSION)
		sim.last_cmd_after_final = h.cmd;
	if (sim.mode == M_SILENT && h.cmd == CV_CMD_VERIFY)
		return 0;
	switch (h.cmd) {
	case CV_CMD_VERSION:
		reply_plain(CV_CMD_VERSION, 0, 0, (const uint8_t *)"USH_TEST:1\n", 11);
		return 0;
	case CV_CMD_PUBKEY: {
		uint8_t body[320], n_be[256];
		const BIGNUM *bn;

		if (sim.mode == M_WEDGED) {
			reply_plain(CV_CMD_PUBKEY, 0, CV_ST_NO_SECURE, NULL, 0);
			return 0;
		}
		if (n != CV_HDR + 24)
			abort();
		RSA_get0_key(sim.rsa, &bn, NULL, NULL);
		BN_bn2binpad(bn, n_be, 256);
		for (int i = 0; i < 256; i++)
			body[i] = n_be[255 - i];
		memset(body + 256, 0x5a, 40);
		fpc_random(body + 0x128, 20);
		sim.seq = 7;
		put32(body + 0x13c, sim.seq);
		sim.session = 0x2400d050;
		memcpy(sim.k.mac, body + 0x128, 20);    // the device's nonce, kept here until 0x24
		reply_plain(CV_CMD_PUBKEY, sim.session, 0, body, sizeof(body));
		return 0;
	}
	case CV_CMD_NONCE: {
		uint8_t ct[256], n2[256], cvn[20], d[20];
		static const char label[] = "CV secure session blob";
		struct fpc_iov kdf[2] = { { cvn, 20 }, { n2, 20 } }, l = { label, sizeof(label) };
		int len;

		memcpy(cvn, sim.k.mac, 20);
		for (int i = 0; i < 256; i++)
			ct[i] = f[CV_HDR + 255 - i];
		len = RSA_private_decrypt(256, ct, n2, sim.rsa, RSA_PKCS1_PADDING);
		if (len != 20)
			abort();
		fpc_sha1(kdf, 2, d);
		memcpy(sim.k.aes, d, 16);
		fpc_sha1(&l, 1, sim.k.mac);
		sim.keyed = 1;
		reply_plain(CV_CMD_NONCE, sim.session, 0, NULL, 0);
		return 0;
	}
	}
	if (!sim.keyed)
		abort();
	// a host frame carries a MAC under the device's own count
	{
		uint8_t want[CV_MAX_FRAME];
		uint32_t seq = sim.seq;

		if (cv_unseal(&sim.k, seq, f, n, &h, want, sizeof(want), &plen) != CV_OPEN_OK) {
			fprintf(stderr, "sim: host frame 0x%02x failed under seq %u\n", h.cmd, seq);
			abort();
		}
		memcpy(params, want, plen);
		sim.seq++;
	}
	if (cv_msg_type(h.flags) == CV_MSG_ANSWER) {
		if (h.status == CV_ST_CANCELLED)
			sim.cancelled = 1;
		if (sim.cancelled || --sim.prompts_left <= 0)
			final_reply();
		else
			prompt();
		return 0;
	}
	switch (h.cmd) {
	case CV_CMD_OPEN: {
		struct cv_tlv v[4];
		struct cv_params p = { .len = 0 };

		CHECK(cv_tlv_parse(params, plen, v, 4) == 4);
		CHECK(get32(v[0].v) == 0x35);
		CHECK(v[1].len == CV_APPID_LEN && v[2].len == CV_USERID_LEN && v[3].len == 0);
		memcpy(sim.app, v[1].v, CV_APPID_LEN);
		memcpy(sim.user, v[2].v, CV_USERID_LEN);
		cv_put_u32(&p, sim.session);
		reply_sealed(CV_CMD_OPEN, sim.seq - 1, 0, p.b, p.len, 0x0101);
		return 0;
	}
	case CV_CMD_VERIFY:
	case CV_CMD_ENROLL:
		CHECK(h.flags & CV_FLAG_CALLBACK);
		sim.cmd = h.cmd;
		sim.cmdseq = sim.seq - 1;
		sim.cancelled = 0;
		sim.final_sent = 0;
		sim.prompts_left = h.cmd == CV_CMD_ENROLL ? 4 : 2;
		if (sim.mode == M_FORGED_PROMPT_ONLY) {
			// a callback with a body that does not authenticate
			uint8_t b[4] = { 1, 2, 3, 4 };
			sim.k.mac[0] ^= 0xff;
			reply_sealed(h.cmd, sim.cmdseq, 0x40000, b, 4, 0x0083);
			sim.k.mac[0] ^= 0xff;
			return 0;
		}
		prompt();
		return 0;
	case CV_CMD_CLOSE:
		sim.closed++;
		header_only(CV_CMD_CLOSE, 0x0141, 0xf);
		return 0;
	}
	return 0;
}

static int
sim_recv(void *ctx, int ms, uint8_t *buf, size_t cap, size_t *n)
{
	struct entry *e;

	(void)ctx;
	if (sim.qn == 0) {
		sim.clock += ms;
		return CVT_TIMEOUT;
	}
	e = &sim.q[sim.qh];
	sim.qh = (sim.qh + 1) % 64;
	sim.qn--;
	if (e->n > cap)
		abort();
	memcpy(buf, e->b, e->n);
	*n = e->n;
	sim.clock += 5;
	return e->kind;
}

static int64_t
sim_now(void *ctx)
{
	(void)ctx;
	return sim.clock;
}

static void
sim_sleep(void *ctx, int ms)
{
	(void)ctx;
	sim.clock += ms;
}

static void
sim_log(void *ctx, const char *fmt, ...)
{
	(void)ctx;
	(void)fmt;
}

static const struct cv_transport T = { NULL, sim_send, sim_recv, sim_now, sim_sleep, sim_log };

static void
sim_reset(enum mode m)
{
	RSA *keep = sim.rsa;

	memset(&sim, 0, sizeof(sim));
	sim.rsa = keep;
	sim.mode = m;
	sim.clock = 1000;
}

static int cancel_now;

static int
cancel_hook(void *ctx)
{
	(void)ctx;
	return cancel_now;
}

static int prompts_seen;

static void
prompt_hook(void *ctx, int what, int detail)
{
	(void)ctx;
	(void)detail;
	if (what == CV_P_SWIPE)
		prompts_seen++;
}

// ---- the tests ----

static void
test_header(void)
{
	// the shape of a close reply as the E6530 sends it: a bare 44-byte header, flags 0x0141
	uint8_t f[CV_HDR] = { 0 };
	struct cv_hdr h;

	put32(f, 1);
	put32(f + 4, 44);
	f[8] = 0x04;
	f[10] = 0x41;
	f[11] = 0x01;
	f[12] = 2;
	put32(f + 16, 0x2400d050);
	CHECK(cv_hdr_parse(f, 44, &h) == 0 && h.cmd == 4 && cv_msg_type(h.flags) == CV_MSG_REPLY && h.plen == 0);
	CHECK(cv_hdr_parse(f, 43, &h) != 0);
	put32(f + 4, 45);
	CHECK(cv_hdr_parse(f, 44, &h) != 0);
	put32(f + 4, 44);
	f[12] = 3;
	CHECK(cv_hdr_parse(f, 44, &h) != 0);
	f[12] = 2;
	put32(f, 2);
	CHECK(cv_hdr_parse(f, 44, &h) != 0);
}

static void
test_tlv(void)
{
	struct cv_params p = { .len = 0 };
	struct cv_tlv v[8];
	uint8_t one = 7;

	cv_put_u32(&p, 0x35);
	cv_put(&p, 0, &one, 1);
	cv_put(&p, 1, "PD", 2);
	cv_put(&p, 2, NULL, 0);
	cv_put_cap(&p, 0x18000);
	// a 1-byte value takes 12 bytes, a capacity only 8; replies carry type 3 with its value, so
	// the request form is parsed without it
	CHECK(p.len == 12 + 12 + 12 + 8 + 8);
	CHECK(cv_tlv_parse(p.b, p.len - 8, v, 8) == 4);
	CHECK(v[1].len == 1 && v[1].v[0] == 7 && v[3].type == 2 && v[3].len == 0);
	// truncations and lengths past the end are refused
	for (size_t n = 1; n < p.len - 8; n++)
		if (n != 12 && n != 24 && n != 36 && n != 44)
			CHECK(cv_tlv_parse(p.b, n, v, 8) < 0);
	{
		uint8_t bad[12] = { 0 };
		put32(bad + 4, 0xfffffff0);
		CHECK(cv_tlv_parse(bad, 12, v, 8) < 0);
		put32(bad, 4);
		put32(bad + 4, 4);
		CHECK(cv_tlv_parse(bad, 12, v, 8) < 0);
	}
	CHECK(cv_tlv_parse(p.b, p.len, v, 2) < 0);
}

static void
test_seal(void)
{
	struct cv_keys k;
	uint8_t iv[16], f[CV_MAX_FRAME], out[CV_MAX_FRAME], params[12] = { 0, 0, 0, 0, 4, 0, 0, 0, 0x50, 0xd0, 0, 0x24 };
	struct cv_hdr h;
	size_t n, plen;

	memset(k.aes, 0x11, 16);
	memset(k.mac, 0x22, 20);
	memset(iv, 0x33, 16);
	n = cv_seal(&k, 5, 0x02, 0x0100, 0x2400d050, 0, params, sizeof(params), iv, f, sizeof(f));
	// 12 bytes, a 20-byte MAC and a whole block of padding: the open reply's size on the wire
	CHECK(n == CV_HDR + 48);
	CHECK(cv_unseal(&k, 5, f, n, &h, out, sizeof(out), &plen) == CV_OPEN_OK && plen == 12 && memcmp(out, params, 12) == 0);
	CHECK(cv_unseal(&k, 6, f, n, &h, out, sizeof(out), &plen) == CV_OPEN_BAD && plen == 0);
	// any changed byte, header or body, is refused
	for (size_t i = 0; i < n; i++) {
		if (i >= 4 && i < 8)
			continue;
		f[i] ^= 0x80;
		CHECK(cv_unseal(&k, 5, f, n, &h, out, sizeof(out), &plen) != CV_OPEN_OK);
		f[i] ^= 0x80;
	}
	// an empty final reply: 20 bytes of MAC and 12 of padding
	n = cv_seal(&k, 9, 0x21, 0x0100, 1, 0x2f, NULL, 0, iv, f, sizeof(f));
	CHECK(n == CV_HDR + 32);
	CHECK(cv_unseal(&k, 9, f, n, &h, out, sizeof(out), &plen) == CV_OPEN_OK && h.status == 0x2f);
	// the MAC covers the header with the IV in it, not zeroed
	{
		uint8_t z[CV_MAX_FRAME];
		memcpy(z, f, n);
		memset(z + 24, 0, 16);
		CHECK(cv_unseal(&k, 9, z, n, &h, out, sizeof(out), &plen) != CV_OPEN_OK);
	}
	// a bare header authenticates nothing
	CHECK(cv_unseal(&k, 9, f, CV_HDR, &h, out, sizeof(out), &plen) == CV_OPEN_BAD);
	put32(f + 4, CV_HDR);
	put32(f + 40, 0);
	CHECK(cv_unseal(&k, 9, f, CV_HDR, &h, out, sizeof(out), &plen) == CV_OPEN_EMPTY);
}

static void
test_allowlist(void)
{
	uint8_t f[CV_HDR];
	struct cv_hdr h = { .len = CV_HDR };
	static const int ok[] = { 0x02, 0x04, 0x07, 0x20, 0x21, 0x23, 0x24, 0x39 };
	int allowed = 0;

	for (int c = 0; c < 0x10000; c++) {
		h.cmd = (uint16_t)c;
		h.flags = 0x41;
		cv_hdr_write(f, &h);
		if (pdcv_frame_allowed(f, CV_HDR))
			allowed++;
	}
	CHECK(allowed == (int)(sizeof(ok) / sizeof(ok[0])));
	for (int c = 0; c < 0x100; c++) {
		h.cmd = (uint16_t)c;
		cv_hdr_write(f, &h);
		if (c == 0x22 || c == 0x36 || c == 0x43 || c == 0x44 || c == 0x4b || c == 0x4c || c == 0x0a || c == 0x5c ||
		    c == 0x66 || c == 0x69 || c == 0x2e || c == 0x68 || c == 0x5d)
			CHECK(!pdcv_frame_allowed(f, CV_HDR));
	}
	h.cmd = 0x21;
	h.flags = 0x0141;   // a reply is not something the host sends
	cv_hdr_write(f, &h);
	CHECK(!pdcv_frame_allowed(f, CV_HDR));
	h.flags = 0x01c3;
	cv_hdr_write(f, &h);
	CHECK(pdcv_frame_allowed(f, CV_HDR));
	CHECK(!pdcv_frame_allowed(f, CV_HDR - 1));
	CHECK(!pdcv_frame_allowed(f, PDCV_MAX_FRAME + 1));
}

// cv_rsa.c against OpenSSL's private key operation, with moduli of several shapes
static void
test_rsa(void)
{
	for (int k = 0; k < 4; k++) {
		RSA *key = RSA_new();
		BIGNUM *e = BN_new();
		const BIGNUM *n;
		uint8_t mod[256], msg[20], ct[256], pt[256];

		BN_set_word(e, 65537);
		CHECK(RSA_generate_key_ex(key, 2048, e, NULL) == 1);
		RSA_get0_key(key, &n, NULL, NULL);
		BN_bn2binpad(n, mod, 256);
		for (int i = 0; i < 8; i++) {
			fpc_random(msg, sizeof(msg));
			CHECK(cv_rsa_encrypt(mod, msg, sizeof(msg), ct) == 0);
			CHECK(RSA_private_decrypt(256, ct, pt, key, RSA_PKCS1_PADDING) == 20 && memcmp(pt, msg, 20) == 0);
		}
		mod[255] &= 0xfe;
		CHECK(cv_rsa_encrypt(mod, msg, sizeof(msg), ct) != 0);
		RSA_free(key);
		BN_free(e);
	}
}

static struct cv_ids ids;

static void
test_session(void)
{
	uint32_t handle = 0;

	memset(ids.app, 'A', CV_APPID_LEN);
	memset(ids.user, 'U', CV_USERID_LEN);
	memset(ids.pass, 'P', CV_PASS_LEN);

	sim_reset(M_MATCH);
	CHECK(cv_hello(&T) == 0);

	sim_reset(M_MATCH);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_MATCH);
	CHECK(sim.closed == 1 && !sim.sent_forbidden && sim.last_cmd_after_final == 0 && sim.qn == 0);
	CHECK(memcmp(sim.app, ids.app, CV_APPID_LEN) == 0 && memcmp(sim.user, ids.user, CV_USERID_LEN) == 0);

	// the key is pinned: the same key passes, any other is refused before our nonce goes out
	CHECK(cv_session_key(ids.key) == 1);
	ids.key_known = 1;
	sim_reset(M_MATCH);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_MATCH);
	ids.key[0] ^= 1;
	sim_reset(M_MATCH);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_KEY && !sim.sent_forbidden);
	CHECK(cv_session_key(ids.key) == 0);
	memset(ids.key, 0, sizeof(ids.key));
	ids.key_known = 0;

	sim_reset(M_NOMATCH);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_NOMATCH);

	// a reply that fails its check is never a match, and nothing more is sent on that session
	sim_reset(M_BADMAC);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_DEVICE);
	CHECK(sim.closed == 0 && sim.cmd == CV_CMD_VERIFY);

	sim_reset(M_FORGED_PROMPT_ONLY);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_DEVICE);

	sim_reset(M_BUSY_ONCE);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_MATCH && sim.busy_done);

	// a reader that goes quiet ends in a failure inside the time limit
	sim_reset(M_SILENT);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_DEVICE);
	CHECK(sim.clock < 1000 + 60000);

	sim_reset(M_WEDGED);
	CHECK(cv_verify(&T, &ids, 0xfd061c, NULL, 25000) == CV_R_WEDGED);

	// a cancel goes out as the answer to a prompt
	sim_reset(M_MATCH);
	cancel_now = 1;
	{
		struct cv_hooks h = { NULL, NULL, cancel_hook };
		CHECK(cv_verify(&T, &ids, 0xfd061c, &h, 25000) == CV_R_CANCELLED);
	}
	cancel_now = 0;
	CHECK(sim.closed == 1);

	sim_reset(M_ENROLL_OK);
	prompts_seen = 0;
	{
		struct cv_hooks h = { NULL, prompt_hook, cancel_hook };
		CHECK(cv_enroll(&T, &ids, &h, 120000, &handle) == CV_R_DONE && handle == 0xfd061c);
	}
	CHECK(prompts_seen == 4 && sim.closed == 1);
}

static void
test_store(void)
{
	struct fp_user u, v;
	char buf[4096];
	uint8_t secret[FP_SECRET_LEN], pin[FP_PIN_MAX];
	size_t pin_len;
	int n;

	memset(&u, 0, sizeof(u));
	strcpy(u.backend, "controlvault");
	memset(u.userid, 0xab, sizeof(u.userid));
	u.fails = 3;
	u.count = 1;
	u.f[0].ref[0] = 0x00;
	u.f[0].ref[1] = 0xfd;
	u.f[0].ref[2] = 0x06;
	u.f[0].ref[3] = 0x1c;
	u.f[0].ref_len = 4;
	strcpy(u.f[0].label, "right index");
	n = store_format_user(&u, buf, sizeof(buf));
	CHECK(n > 0);
	CHECK(store_parse_user(buf, (size_t)n, &v) == 0 && v.fails == 3 && v.count == 1 && v.f[0].ref_len == 4 &&
	    memcmp(v.f[0].ref, u.f[0].ref, 4) == 0 && strcmp(v.f[0].label, "right index") == 0 &&
	    strcmp(v.backend, "controlvault") == 0 && memcmp(v.userid, u.userid, 20) == 0);
	// a cut anywhere but at the end of a finger line is refused
	for (int i = 0; i < n - 1; i++)
		if (buf[i - 1 < 0 ? 0 : i - 1] != '\n' || strncmp(buf + i, "finger", 6) != 0)
			CHECK(store_parse_user(buf, (size_t)i, &v) != 0);
	// the old daemon's records are not ours
	CHECK(store_parse_user("cvfpd user 1\nuserid abababababababababababababababababababab\nfails 0\n", 66, &v) != 0);
	strcpy(buf, "fingerprintd user 1\nbackend controlvault\nuserid abababababababababababababababababababab\n"
	    "fails 0\nfinger 00000001 a/b\n");
	CHECK(store_parse_user(buf, strlen(buf), &v) != 0);
	strcpy(buf, "fingerprintd user 1\nbackend controlvault\nuserid abababababababababababababababababababab\n"
	    "fails 0\nfinger 00000001 a\nfinger 00000002 b\n");
	CHECK(store_parse_user(buf, strlen(buf), &v) != 0);
	strcpy(buf, "fingerprintd user 1\nbackend Control/vault\nuserid abababababababababababababababababababab\n"
	    "fails 0\n");
	CHECK(store_parse_user(buf, strlen(buf), &v) != 0);
	strcpy(buf, "fingerprintd user 1\nbackend controlvault\nuserid abababababababababababababababababababab\n"
	    "fails 0\nfinger 0 a\n");
	CHECK(store_parse_user(buf, strlen(buf), &v) != 0);
	CHECK(!store_label_ok("") && !store_label_ok("a\n") && !store_label_ok("../x") && store_label_ok("Left thumb_2"));
	CHECK(store_name_ok("controlvault") && !store_name_ok("") && !store_name_ok("../x") && !store_name_ok("A"));

	strcpy(buf, "fingerprintd machine 1\nsecret 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\n");
	CHECK(store_parse_machine(buf, strlen(buf), secret, pin, &pin_len) == 0 && secret[31] == 31 && pin_len == 0);
	CHECK(store_parse_machine(buf, strlen(buf) - 1, secret, pin, &pin_len) != 0);
	strcat(buf, "pin 000102030405060708090a0b0c0d0e0f10111213\n");
	CHECK(store_parse_machine(buf, strlen(buf), secret, pin, &pin_len) == 0 && pin_len == 20 && pin[19] == 0x13);
	strcat(buf, "pin 00\n");
	CHECK(store_parse_machine(buf, strlen(buf), secret, pin, &pin_len) != 0 && pin_len == 0);
	CHECK(store_parse_machine("cvfpd machine 1\nappid 00\n", 25, secret, pin, &pin_len) != 0);
}

// what fingerprintd hands the ControlVault backend becomes the chip's IDs the same way every time
static void
test_cv_ids(void)
{
	struct fp_ctx c;
	struct cv_ids a, b;

	memset(&c, 0, sizeof(c));
	for (int i = 0; i < FP_SECRET_LEN; i++)
		c.secret[i] = (uint8_t)(i * 7);
	memset(c.user, 'U', FP_USER_LEN);
	CHECK(cv_ids_from(&c, &a) == 0 && cv_ids_from(&c, &b) == 0 && memcmp(&a, &b, sizeof(a)) == 0);
	CHECK(memcmp(a.app, c.secret, CV_APPID_LEN) == 0 && memcmp(a.user, c.user, CV_USERID_LEN) == 0);
	for (int i = 0; i < CV_PASS_LEN; i++)
		CHECK((a.pass[i] >= 'A' && a.pass[i] <= 'Z') || (a.pass[i] >= 'a' && a.pass[i] <= 'z') ||
		    (a.pass[i] >= '0' && a.pass[i] <= '9'));
	CHECK(!a.key_known);
	c.secret[20] ^= 1;
	CHECK(cv_ids_from(&c, &b) == 0 && memcmp(a.app, b.app, CV_APPID_LEN) == 0 && memcmp(a.pass, b.pass, CV_PASS_LEN) != 0);
	c.pin_len = 20;
	memset(c.pin, 9, 20);
	CHECK(cv_ids_from(&c, &b) == 0 && b.key_known && b.key[19] == 9);
	// a pin of another length is not a ControlVault key
	c.pin_len = 32;
	CHECK(cv_ids_from(&c, &b) == 0 && !b.key_known);
}

// finding a reader: only a service carrying a backend's own name picks that backend
static uint32_t
fake_lookup(const char *name, void *ctx)
{
	const char *have = ctx;

	return have != NULL && strcmp(name, have) == 0 ? 77 : 0;
}

static void
test_pick(void)
{
	uint32_t s = 1;

	CHECK(fp_pick(fp_backends, fake_lookup, NULL, &s) == NULL && s == 0);
	CHECK(fp_pick(fp_backends, fake_lookup, "other", &s) == NULL && s == 0);
	CHECK(fp_pick(fp_backends, fake_lookup, "controlvault", &s) == &fp_controlvault && s == 77);
	for (int i = 0; fp_backends[i] != NULL; i++) {
		const struct fp_caps *c = fp_backends[i]->caps;
		CHECK(store_name_ok(c->name) && c->prompt && *c->prompt && c->again && *c->again && c->enroll_samples > 0);
		CHECK(c->match == FP_MATCH_ON_CHIP ? fp_backends[i]->enroll && fp_backends[i]->verify :
		    fp_backends[i]->capture && fp_backends[i]->match);
	}
}

static void
test_policy(void)
{
	struct fp_user u;
	int save;

	memset(&u, 0, sizeof(u));
	strcpy(u.backend, "controlvault");
	u.count = 1;
	CHECK(fp_verify_gate(&u, 1, "controlvault") != NULL && strcmp(fp_verify_gate(&u, 1, "controlvault"), "none") == 0);
	CHECK(strcmp(fp_verify_gate(&u, 0, "other"), "none") == 0);
	CHECK(strcmp(fp_verify_gate(&u, 0, NULL), "none") == 0);
	CHECK(fp_verify_gate(&u, 0, "controlvault") == NULL);
	// four no-matches count, the fifth locks, and a locked account is not sent to the reader
	for (int i = 1; i < FP_LOCKOUT; i++)
		CHECK(strcmp(fp_verify_outcome(&u, FP_R_NOMATCH, &save), "nomatch") == 0 && save && u.fails == (uint32_t)i);
	CHECK(strcmp(fp_verify_outcome(&u, FP_R_NOMATCH, &save), "locked") == 0 && u.fails == FP_LOCKOUT);
	CHECK(strcmp(fp_verify_gate(&u, 0, "controlvault"), "locked") == 0);
	u.fails = 2;
	CHECK(strcmp(fp_verify_outcome(&u, FP_R_MATCH, &save), "match") == 0 && save && u.fails == 0);
	CHECK(strcmp(fp_verify_outcome(&u, FP_R_MATCH, &save), "match") == 0 && !save);
	// nothing but a match is a match
	for (int r = FP_R_DONE; r <= FP_R_PIN; r++) {
		const char *w = fp_verify_outcome(&u, (enum fp_result)r, &save);
		CHECK(strcmp(w, "match") != 0 && !save);
	}
	CHECK(strcmp(fp_verify_outcome(&u, (enum fp_result)0, &save), "unavailable") == 0);
}

// the session tests again, through the backend interface fingerprintd uses
static void
test_backend(void)
{
	const struct fp_backend *b = &fp_controlvault;
	struct fp_ctx c;
	struct cv_ids ids;
	uint8_t ref[FP_REF_MAX], pin[FP_PIN_MAX];
	size_t ref_len = 0;

	memset(&c, 0, sizeof(c));
	memset(c.secret, 'S', sizeof(c.secret));
	memset(c.user, 'U', sizeof(c.user));
	cv_backend_use(&T);
	sim_reset(M_ENROLL_OK);
	CHECK(b->enroll(&c, NULL, 120000, ref, &ref_len) == FP_R_DONE && ref_len == 4 && ref[1] == 0xfd && ref[3] == 0x1c);
	CHECK(b->session_pin(pin) == 20);
	CHECK(cv_ids_from(&c, &ids) == 0 && memcmp(sim.app, ids.app, CV_APPID_LEN) == 0 &&
	    memcmp(sim.user, ids.user, CV_USERID_LEN) == 0);
	sim_reset(M_MATCH);
	CHECK(b->verify(&c, ref, ref_len, NULL, 25000) == FP_R_MATCH);
	sim_reset(M_NOMATCH);
	CHECK(b->verify(&c, ref, ref_len, NULL, 25000) == FP_R_NOMATCH);
	// a pinned key passes, any other is refused
	memcpy(c.pin, pin, 20);
	c.pin_len = 20;
	sim_reset(M_MATCH);
	CHECK(b->verify(&c, ref, ref_len, NULL, 25000) == FP_R_MATCH);
	c.pin[3] ^= 0x40;
	sim_reset(M_MATCH);
	CHECK(b->verify(&c, ref, ref_len, NULL, 25000) == FP_R_PIN && b->session_pin(pin) == 0);
	// a reference of the wrong size never reaches the reader
	CHECK(b->verify(&c, ref, 3, NULL, 25000) == FP_R_DEVICE);
	fpc_wipe(&ids, sizeof(ids));
}

int
main(void)
{
	BIGNUM *e = BN_new();

	CHECK(fpc_selftest() == 0);
	sim.rsa = RSA_new();
	BN_set_word(e, 65537);
	if (RSA_generate_key_ex(sim.rsa, 2048, e, NULL) != 1)
		return 1;
	test_rsa();
	test_header();
	test_tlv();
	test_seal();
	test_allowlist();
	test_store();
	test_session();
	test_cv_ids();
	test_pick();
	test_policy();
	test_backend();
	RSA_free(sim.rsa);
	BN_free(e);
	if (failures) {
		fprintf(stderr, "fp_test: %d failed\n", failures);
		return 1;
	}
	printf("fp_test: all passed\n");
	return 0;
}
