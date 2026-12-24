// Kerberos.c - the Kerberos calls apps link, on a system with no Kerberos configuration, tickets or key tables
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Every call that would prove an identity fails with the code MIT's documentation gives for the missing piece.
// Prototypes and codes are from MIT krb5's public headers. The other GSS calls come from GSS.framework, re-exported
#include <GSS/gssapi.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct cc_context_d;

int32_t cc_initialize(struct cc_context_d **context, int32_t version,
                      int32_t *supported_version, const char **vendor)
{
    (void)version;
    if (context != NULL)
        *context = NULL;
    if (supported_version != NULL)
        *supported_version = 0;
    if (vendor != NULL)
        *vendor = NULL;
    return 228; /* ccErrNotImplemented */
}

typedef int32_t krb5_error_code;
typedef void *krb5_context;

// offsets in MIT's krb5 error table
#define KRB5_ERROR(n) (-1765328384 + (n))
enum {
    KRB5_CONFIG_CANTOPEN = KRB5_ERROR(135),
    KRB5_PROG_ETYPE_NOSUPP = KRB5_ERROR(150),
    KRB5_KT_NOTFOUND = KRB5_ERROR(181),
    KRB5_FCC_NOFILE = KRB5_ERROR(195),
};

static krb5_error_code without(void **object, krb5_error_code code)
{
    if (object != NULL)
        *object = NULL;
    return code;
}

const char *error_message(long code)
{
    static _Thread_local char unknown[40];

    switch (code) {
    case 0:
        return "Success";
    case KRB5_CONFIG_CANTOPEN:
        return "Can't open/find Kerberos configuration file";
    case KRB5_PROG_ETYPE_NOSUPP:
        return "Program lacks support for encryption type";
    case KRB5_KT_NOTFOUND:
        return "Key table entry not found";
    case KRB5_FCC_NOFILE:
        return "No credentials cache found";
    }
    if (code > 0 && code < 256)
        return strerror((int)code);
    snprintf(unknown, sizeof(unknown), "Unknown code %ld", code);
    return unknown;
}

void com_err_va(const char *whoami, long code, const char *format, va_list arguments)
{
    if (whoami != NULL)
        fprintf(stderr, "%s: ", whoami);
    if (code != 0)
        fprintf(stderr, "%s ", error_message(code));
    if (format != NULL)
        vfprintf(stderr, format, arguments);
    fputs("\r\n", stderr);
}

// no context is ever made, so the calls below see none
krb5_error_code krb5_init_context(krb5_context *context) { return without(context, KRB5_CONFIG_CANTOPEN); }
void krb5_free_context(krb5_context context) { (void)context; }

krb5_error_code krb5_parse_name(krb5_context context, const char *name, void **principal)
{
    return without(principal, KRB5_CONFIG_CANTOPEN);
}
krb5_error_code krb5_unparse_name(krb5_context context, const void *principal, char **name)
{
    return without((void **)name, KRB5_CONFIG_CANTOPEN);
}
void krb5_free_principal(krb5_context context, void *principal) { }
void krb5_free_unparsed_name(krb5_context context, char *name) { }
void krb5_free_cred_contents(krb5_context context, void *credentials) { }

krb5_error_code krb5_cc_default(krb5_context context, void **cache) { return without(cache, KRB5_FCC_NOFILE); }
krb5_error_code krb5_cc_set_flags(krb5_context context, void *cache, int32_t flags) { return KRB5_FCC_NOFILE; }
krb5_error_code krb5_cc_start_seq_get(krb5_context context, void *cache, void **cursor) { return without(cursor, KRB5_FCC_NOFILE); }
krb5_error_code krb5_cc_next_cred(krb5_context context, void *cache, void **cursor, void *credentials) { return KRB5_FCC_NOFILE; }
krb5_error_code krb5_cc_end_seq_get(krb5_context context, void *cache, void **cursor) { return without(cursor, KRB5_FCC_NOFILE); }

krb5_error_code krb5_kt_default(krb5_context context, void **table) { return without(table, KRB5_KT_NOTFOUND); }
krb5_error_code krb5_kt_resolve(krb5_context context, const char *name, void **table) { return without(table, KRB5_KT_NOTFOUND); }
krb5_error_code krb5_kt_close(krb5_context context, void *table) { return KRB5_KT_NOTFOUND; }
krb5_error_code krb5_kt_start_seq_get(krb5_context context, void *table, void **cursor) { return without(cursor, KRB5_KT_NOTFOUND); }
krb5_error_code krb5_kt_next_entry(krb5_context context, void *table, void *entry, void **cursor) { return KRB5_KT_NOTFOUND; }
krb5_error_code krb5_kt_end_seq_get(krb5_context context, void *table, void **cursor) { return without(cursor, KRB5_KT_NOTFOUND); }
// entries are never filled in, so they own nothing
krb5_error_code krb5_free_keytab_entry_contents(krb5_context context, void *entry) { return 0; }

// the options begin with their flags, and no other field counts without a flag
void krb5_get_init_creds_opt_init(void *options)
{
    if (options != NULL)
        *(int32_t *)options = 0;
}

// a password is never checked, and never accepted
krb5_error_code krb5_get_init_creds_password(krb5_context context, void *credentials, void *client, const char *password,
                                             void *prompter, void *data, int32_t start, const char *service, void *options)
{
    return KRB5_CONFIG_CANTOPEN;
}

krb5_error_code krb5_c_decrypt(krb5_context context, const void *key, int32_t usage, const void *state, const void *input, void *output)
{
    return KRB5_PROG_ETYPE_NOSUPP;
}

// this framework has the name types as variables, GSS.framework as macros
#undef GSS_C_NT_HOSTBASED_SERVICE
#undef GSS_C_NT_USER_NAME
gss_OID GSS_C_NT_HOSTBASED_SERVICE = &__gss_c_nt_hostbased_service_oid_desc;
gss_OID GSS_C_NT_USER_NAME = &__gss_c_nt_user_name_oid_desc;
gss_OID gss_nt_service_name = &__gss_c_nt_hostbased_service_oid_desc;

static OM_uint32 refuse(OM_uint32 *minor, OM_uint32 status)
{
    if (minor != NULL)
        *minor = 0;
    return status;
}

static void clear(gss_buffer_t buffer)
{
    if (buffer != NULL)
        *buffer = (gss_buffer_desc){ 0, NULL };
}

OM_uint32 gss_accept_sec_context(OM_uint32 *minor, gss_ctx_id_t *ctx, gss_cred_id_t cred, gss_buffer_t input,
                                 gss_channel_bindings_t bindings, gss_name_t *source, gss_OID *mech, gss_buffer_t output,
                                 OM_uint32 *flags, OM_uint32 *lifetime, gss_cred_id_t *delegated)
{
    clear(output);
    if (source != NULL)
        *source = GSS_C_NO_NAME;
    if (mech != NULL)
        *mech = GSS_C_NO_OID;
    if (flags != NULL)
        *flags = 0;
    if (lifetime != NULL)
        *lifetime = 0;
    if (delegated != NULL)
        *delegated = GSS_C_NO_CREDENTIAL;
    return refuse(minor, GSS_S_NO_CRED);
}

OM_uint32 gss_inquire_context(OM_uint32 *minor, gss_ctx_id_t ctx, gss_name_t *source, gss_name_t *target, OM_uint32 *lifetime,
                              gss_OID *mech, OM_uint32 *flags, int *local, int *open)
{
    if (source != NULL)
        *source = GSS_C_NO_NAME;
    if (target != NULL)
        *target = GSS_C_NO_NAME;
    if (lifetime != NULL)
        *lifetime = 0;
    if (mech != NULL)
        *mech = GSS_C_NO_OID;
    if (flags != NULL)
        *flags = 0;
    if (local != NULL)
        *local = 0;
    if (open != NULL)
        *open = 0;
    return refuse(minor, GSS_S_NO_CONTEXT);
}

OM_uint32 gss_get_mic(OM_uint32 *minor, gss_ctx_id_t ctx, OM_uint32 qop, gss_buffer_t message, gss_buffer_t token)
{
    clear(token);
    return refuse(minor, GSS_S_NO_CONTEXT);
}

OM_uint32 gss_verify_mic(OM_uint32 *minor, gss_ctx_id_t ctx, gss_buffer_t message, gss_buffer_t token, OM_uint32 *qop)
{
    return refuse(minor, GSS_S_NO_CONTEXT);
}

OM_uint32 gss_wrap_size_limit(OM_uint32 *minor, gss_ctx_id_t ctx, int conf, OM_uint32 qop, OM_uint32 output, OM_uint32 *input)
{
    if (input != NULL)
        *input = 0;
    return refuse(minor, GSS_S_NO_CONTEXT);
}

OM_uint32 gss_inquire_cred_by_mech(OM_uint32 *minor, gss_cred_id_t cred, gss_OID mech, gss_name_t *name, OM_uint32 *initiator,
                                   OM_uint32 *acceptor, gss_cred_usage_t *usage)
{
    if (name != NULL)
        *name = GSS_C_NO_NAME;
    if (initiator != NULL)
        *initiator = 0;
    if (acceptor != NULL)
        *acceptor = 0;
    return refuse(minor, GSS_S_NO_CRED);
}

// the only identifiers handed out are constants
OM_uint32 gss_release_oid(OM_uint32 *minor, gss_OID *oid)
{
    if (oid != NULL)
        *oid = GSS_C_NO_OID;
    return refuse(minor, GSS_S_COMPLETE);
}

OM_uint32 gss_test_oid_set_member(OM_uint32 *minor, gss_OID member, gss_OID_set set, int *present)
{
    if (member == NULL || present == NULL)
        return refuse(minor, GSS_S_FAILURE);
    *present = 0;
    for (size_t i = 0; set != NULL && i < set->count; i++)
        if (set->elements[i].length == member->length && memcmp(set->elements[i].elements, member->elements, member->length) == 0)
            *present = 1;
    return refuse(minor, GSS_S_COMPLETE);
}
