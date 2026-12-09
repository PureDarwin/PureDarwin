// fp_fuzz.c - libFuzzer target: whatever a reader sends must be refused cleanly or parsed in bounds
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "cv_proto.h"
#include "store.h"

#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t n);

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t n)
{
	static uint8_t out[CV_MAX_FRAME];
	struct cv_keys k;
	struct cv_hdr h;
	struct cv_tlv v[16];
	struct fp_user u;
	size_t plen;
	int c;

	memset(&k, 0x42, sizeof(k));
	(void)cv_hdr_parse(data, n, &h);
	if (cv_unseal(&k, 1, data, n, &h, out, sizeof(out), &plen) == CV_OPEN_OK && plen > sizeof(out))
		__builtin_trap();
	c = cv_tlv_parse(data, n, v, 16);
	for (int i = 0; i < c; i++)
		if (v[i].v < data || v[i].v + v[i].len > data + n)
			__builtin_trap();
	(void)store_parse_user((const char *)data, n, &u);
	{
		uint8_t secret[FP_SECRET_LEN], pin[FP_PIN_MAX];
		size_t pin_len;
		(void)store_parse_machine((const char *)data, n, secret, pin, &pin_len);
		if (pin_len > FP_PIN_MAX)
			__builtin_trap();
	}
	return 0;
}
