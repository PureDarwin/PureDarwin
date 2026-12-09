// uuid.h - the libc uuid calls, for the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_UUID_H
#define PD_HOST_UUID_H
typedef unsigned char uuid_t[16];
typedef char uuid_string_t[37];
static const uuid_t UUID_NULL = { 0 };
#ifdef __cplusplus
extern "C" {
#endif
void uuid_clear(uuid_t uu);
void uuid_copy(uuid_t dst, const uuid_t src);
int uuid_compare(const uuid_t a, const uuid_t b);
int uuid_is_null(const uuid_t uu);
void uuid_generate(uuid_t out);
void uuid_generate_random(uuid_t out);
int uuid_parse(const char *in, uuid_t uu);
void uuid_unparse(const uuid_t uu, char *out);
void uuid_unparse_upper(const uuid_t uu, char *out);
void uuid_unparse_lower(const uuid_t uu, char *out);
#ifdef __cplusplus
}
#endif
#endif
