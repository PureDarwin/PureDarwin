// pd_ccdrbg_nisthmac.c - HMAC_DRBG of NIST SP 800-90A Rev. 1 section 10.1.2 behind the ccdrbg interface
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <corecrypto/cc_priv.h>
#include <corecrypto/cc_error.h>
#include <corecrypto/ccdrbg.h>
#include <corecrypto/ccdrbg_impl.h>
#include <corecrypto/cchmac.h>

// SHA-512 has the largest output the kernel asks for
#define PD_HMAC_DRBG_MAX_OUTLEN 64
// reseed_interval of table 2, the generate limit per request of 10.1.2.5
#define PD_HMAC_DRBG_RESEED_INTERVAL ((uint64_t)1 << 48)
#define PD_HMAC_DRBG_MAX_REQUEST 65536
// max_length of table 2 caps entropy, nonce, personalization and additional input
#define PD_HMAC_DRBG_MAX_INPUT ((size_t)1 << 32)

struct pd_hmac_drbg_state {
	const struct ccdrbg_nisthmac_custom *custom;
	uint8_t key[PD_HMAC_DRBG_MAX_OUTLEN];
	uint8_t v[PD_HMAC_DRBG_MAX_OUTLEN];
	uint64_t reseed_counter;
};

static size_t
pd_hmac_drbg_outlen(const struct pd_hmac_drbg_state *st)
{
	return st->custom->di->output_size;
}

// HMAC_DRBG_Update of 10.1.2.2 over up to three concatenated inputs
static void
pd_hmac_drbg_update(struct pd_hmac_drbg_state *st,
    size_t len1, const void *in1, size_t len2, const void *in2, size_t len3, const void *in3)
{
	const struct ccdigest_info *di = st->custom->di;
	size_t outlen = pd_hmac_drbg_outlen(st);
	bool have_input = (len1 + len2 + len3) != 0;
	cchmac_di_decl(di, hc);

	for (uint8_t round = 0; round < 2; round++) {
		// K = HMAC(K, V || round || input)
		cchmac_init(di, hc, outlen, st->key);
		cchmac_update(di, hc, outlen, st->v);
		cchmac_update(di, hc, 1, &round);
		if (len1) {
			cchmac_update(di, hc, len1, in1);
		}
		if (len2) {
			cchmac_update(di, hc, len2, in2);
		}
		if (len3) {
			cchmac_update(di, hc, len3, in3);
		}
		cchmac_final(di, hc, st->key);

		// V = HMAC(K, V)
		cchmac(di, outlen, st->key, outlen, st->v, st->v);

		// with no input the second round is skipped
		if (!have_input) {
			break;
		}
	}
	cchmac_di_clear(di, hc);
}

static int
pd_hmac_drbg_init(const struct ccdrbg_info *info, struct ccdrbg_state *drbg,
    size_t entropy_len, const void *entropy, size_t nonce_len, const void *nonce,
    size_t ps_len, const void *ps)
{
	struct pd_hmac_drbg_state *st = (struct pd_hmac_drbg_state *)drbg;
	const struct ccdrbg_nisthmac_custom *custom = info->custom;
	size_t outlen = custom->di->output_size;

	if (outlen > PD_HMAC_DRBG_MAX_OUTLEN) {
		return CCDRBG_STATUS_PARAM_ERROR;
	}
	// the seed needs security_strength bits of entropy, half the output for these digests
	if (entropy_len < outlen / 2 || entropy_len > PD_HMAC_DRBG_MAX_INPUT ||
	    nonce_len > PD_HMAC_DRBG_MAX_INPUT || ps_len > PD_HMAC_DRBG_MAX_INPUT) {
		return CCDRBG_STATUS_PARAM_ERROR;
	}

	// 10.1.2.3: Key = 0x00..., V = 0x01..., then update with the seed material
	st->custom = custom;
	cc_memset(st->key, 0x00, sizeof(st->key));
	cc_memset(st->v, 0x01, sizeof(st->v));
	pd_hmac_drbg_update(st, entropy_len, entropy, nonce_len, nonce, ps_len, ps);
	st->reseed_counter = 1;
	return CCDRBG_STATUS_OK;
}

static int
pd_hmac_drbg_reseed(struct ccdrbg_state *drbg, size_t entropy_len, const void *entropy,
    size_t add_len, const void *add)
{
	struct pd_hmac_drbg_state *st = (struct pd_hmac_drbg_state *)drbg;
	size_t outlen = pd_hmac_drbg_outlen(st);

	if (entropy_len < outlen / 2 || entropy_len > PD_HMAC_DRBG_MAX_INPUT || add_len > PD_HMAC_DRBG_MAX_INPUT) {
		return CCDRBG_STATUS_PARAM_ERROR;
	}

	// 10.1.2.4
	pd_hmac_drbg_update(st, entropy_len, entropy, add_len, add, 0, NULL);
	st->reseed_counter = 1;
	return CCDRBG_STATUS_OK;
}

static int
pd_hmac_drbg_generate(struct ccdrbg_state *drbg, size_t out_len, void *out,
    size_t add_len, const void *add)
{
	struct pd_hmac_drbg_state *st = (struct pd_hmac_drbg_state *)drbg;
	const struct ccdigest_info *di = st->custom->di;
	size_t outlen = pd_hmac_drbg_outlen(st);
	uint8_t *dst = out;

	if (out_len > PD_HMAC_DRBG_MAX_REQUEST || add_len > PD_HMAC_DRBG_MAX_INPUT) {
		return CCDRBG_STATUS_PARAM_ERROR;
	}
	// 10.1.2.5 step 1, the strict mode asks the caller to reseed
	if (st->custom->strictFIPS && st->reseed_counter > PD_HMAC_DRBG_RESEED_INTERVAL) {
		return CCDRBG_STATUS_NEED_RESEED;
	}

	if (add_len) {
		pd_hmac_drbg_update(st, add_len, add, 0, NULL, 0, NULL);
	}

	// V = HMAC(K, V) until enough bytes are out
	while (out_len) {
		size_t n = out_len < outlen ? out_len : outlen;
		cchmac(di, outlen, st->key, outlen, st->v, st->v);
		cc_memcpy(dst, st->v, n);
		dst += n;
		out_len -= n;
	}

	pd_hmac_drbg_update(st, add_len, add, 0, NULL, 0, NULL);
	st->reseed_counter++;
	return CCDRBG_STATUS_OK;
}

static void
pd_hmac_drbg_done(struct ccdrbg_state *drbg)
{
	struct pd_hmac_drbg_state *st = (struct pd_hmac_drbg_state *)drbg;

	cc_clear(sizeof(*st), st);
}

void
ccdrbg_factory_nisthmac(struct ccdrbg_info *info, const struct ccdrbg_nisthmac_custom *custom)
{
	info->size = sizeof(struct pd_hmac_drbg_state);
	info->init = pd_hmac_drbg_init;
	info->reseed = pd_hmac_drbg_reseed;
	info->generate = pd_hmac_drbg_generate;
	info->done = pd_hmac_drbg_done;
	info->custom = custom;
}
