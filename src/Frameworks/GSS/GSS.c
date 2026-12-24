// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// GSS-API with no security mechanisms, what a Mac without Kerberos credentials answers too.
// Callers such as Qt's Negotiate authentication see it unavailable and fall back to other schemes
#include <GSS/gssapi.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>
#include <string.h>

// 1.2.840.113554.1.2.1.4 and 1.2.840.113554.1.2.1.1
gss_OID_desc __gss_c_nt_hostbased_service_oid_desc = { 10, "\x2a\x86\x48\x86\xf7\x12\x01\x02\x01\x04" };
gss_OID_desc __gss_c_nt_user_name_oid_desc = { 10, "\x2a\x86\x48\x86\xf7\x12\x01\x02\x01\x01" };

OM_uint32 gss_import_name(OM_uint32 *minor, const gss_buffer_t name, gss_OID type, gss_name_t *out)
{
    if (minor)
        *minor = 0;
    if (out)
        *out = GSS_C_NO_NAME;
    return GSS_S_UNAVAILABLE;
}

OM_uint32 gss_release_name(OM_uint32 *minor, gss_name_t *name)
{
    if (minor)
        *minor = 0;
    if (name)
        *name = GSS_C_NO_NAME;
    return GSS_S_COMPLETE;
}

OM_uint32 gss_acquire_cred(OM_uint32 *minor, gss_name_t name, OM_uint32 time, gss_OID_set mechs,
    gss_cred_usage_t usage, gss_cred_id_t *cred, gss_OID_set *actualMechs, OM_uint32 *actualTime)
{
    if (minor)
        *minor = 0;
    if (cred)
        *cred = GSS_C_NO_CREDENTIAL;
    if (actualMechs)
        *actualMechs = GSS_C_NO_OID_SET;
    if (actualTime)
        *actualTime = 0;
    return GSS_S_NO_CRED;
}

OM_uint32 gss_release_cred(OM_uint32 *minor, gss_cred_id_t *cred)
{
    if (minor)
        *minor = 0;
    if (cred)
        *cred = GSS_C_NO_CREDENTIAL;
    return GSS_S_COMPLETE;
}

OM_uint32 gss_init_sec_context(OM_uint32 *minor, gss_cred_id_t cred, gss_ctx_id_t *ctx, gss_name_t target,
    gss_OID mech, OM_uint32 reqFlags, OM_uint32 time, gss_channel_bindings_t bindings, const gss_buffer_t input,
    gss_OID *actualMech, gss_buffer_t output, OM_uint32 *retFlags, OM_uint32 *retTime)
{
    if (minor)
        *minor = 0;
    if (output) {
        output->length = 0;
        output->value = NULL;
    }
    if (actualMech)
        *actualMech = GSS_C_NO_OID;
    if (retFlags)
        *retFlags = 0;
    if (retTime)
        *retTime = 0;
    return GSS_S_UNAVAILABLE;
}

OM_uint32 gss_delete_sec_context(OM_uint32 *minor, gss_ctx_id_t *ctx, gss_buffer_t output)
{
    if (minor)
        *minor = 0;
    if (ctx)
        *ctx = GSS_C_NO_CONTEXT;
    if (output) {
        output->length = 0;
        output->value = NULL;
    }
    return GSS_S_COMPLETE;
}

OM_uint32 gss_release_buffer(OM_uint32 *minor, gss_buffer_t buffer)
{
    if (minor)
        *minor = 0;
    if (buffer) {
        free(buffer->value);
        buffer->length = 0;
        buffer->value = NULL;
    }
    return GSS_S_COMPLETE;
}

OM_uint32 gss_display_status(OM_uint32 *minor, OM_uint32 status, int type, gss_OID mech, OM_uint32 *context,
    gss_buffer_t string)
{
    const char *text = type == GSS_C_GSS_CODE && status == GSS_S_NO_CRED ? "No credentials were supplied" :
        type == GSS_C_GSS_CODE && status == GSS_S_COMPLETE ? "The routine completed successfully" :
        "No security mechanisms are installed";

    if (minor)
        *minor = 0;
    if (context)
        *context = 0;
    if (!string)
        return GSS_S_FAILURE;
    string->value = strdup(text);
    string->length = strlen(text);
    return GSS_S_COMPLETE;
}

// 1.2.840.113554.1.2.2, Kerberos 5. No mechanism is installed, the OID is only for callers that name it
gss_OID_desc __gss_krb5_mechanism_oid_desc = { 9, "\x2a\x86\x48\x86\xf7\x12\x01\x02\x02" };

// no credential or name object is ever handed out, so these see none: no name, no lifetime, no display text
typedef const struct __GSSCredential *GSSCredentialRef;
typedef const struct __GSSName *GSSNameRef;

GSSNameRef GSSCredentialCopyName(GSSCredentialRef cred)
{
    return NULL;
}

OM_uint32 GSSCredentialGetLifetime(GSSCredentialRef cred)
{
    return 0;
}

CFStringRef GSSNameCreateDisplayString(GSSNameRef name)
{
    return NULL;
}

// walks the credentials of a mechanism: there are none to report
void gss_iter_creds(OM_uint32 flags, gss_OID mech, void (^useCred)(gss_OID mech, gss_cred_id_t cred))
{
}

// 1.3.6.1.5.6.4 and Apple's 1.2.752.43.13.5
gss_OID_desc __gss_c_nt_export_name_oid_desc = { 6, "\x2b\x06\x01\x05\x06\x04" };
gss_OID_desc __gss_krb5_copy_ccache_x_oid_desc = { 6, "\x2a\x85\x70\x2b\x0d\x05" };

static OM_uint32 noMinor(OM_uint32 *minor)
{
    if (minor)
        *minor = 0;
    return GSS_S_COMPLETE;
}

// OID sets are real, so a caller can build the list of mechanisms it wants; none of them is available
OM_uint32 gss_create_empty_oid_set(OM_uint32 *minor, gss_OID_set *set)
{
    noMinor(minor);
    if (set == NULL)
        return GSS_S_FAILURE;
    *set = calloc(1, sizeof(gss_OID_set_desc));
    return *set ? GSS_S_COMPLETE : GSS_S_FAILURE;
}

OM_uint32 gss_add_oid_set_member(OM_uint32 *minor, const gss_OID member, gss_OID_set *set)
{
    noMinor(minor);
    if (member == NULL || set == NULL || *set == NULL)
        return GSS_S_FAILURE;
    for (size_t i = 0; i < (*set)->count; i++)
        if ((*set)->elements[i].length == member->length && memcmp((*set)->elements[i].elements, member->elements, member->length) == 0)
            return GSS_S_COMPLETE;
    gss_OID grown = realloc((*set)->elements, ((*set)->count + 1) * sizeof(gss_OID_desc));
    void *bytes = malloc(member->length);
    if (grown == NULL || bytes == NULL) {
        free(bytes);
        if (grown)
            (*set)->elements = grown;
        return GSS_S_FAILURE;
    }
    memcpy(bytes, member->elements, member->length);
    grown[(*set)->count] = (gss_OID_desc){ member->length, bytes };
    (*set)->elements = grown;
    (*set)->count++;
    return GSS_S_COMPLETE;
}

OM_uint32 gss_release_oid_set(OM_uint32 *minor, gss_OID_set *set)
{
    noMinor(minor);
    if (set && *set) {
        for (size_t i = 0; i < (*set)->count; i++)
            free((*set)->elements[i].elements);
        free((*set)->elements);
        free(*set);
        *set = GSS_C_NO_OID_SET;
    }
    return GSS_S_COMPLETE;
}

OM_uint32 gss_indicate_mechs(OM_uint32 *minor, gss_OID_set *mechs)
{
    return gss_create_empty_oid_set(minor, mechs);
}

typedef struct {
    size_t count;
    gss_buffer_desc *elements;
} gss_buffer_set_desc, *gss_buffer_set_t;

OM_uint32 gss_release_buffer_set(OM_uint32 *minor, gss_buffer_set_t *set)
{
    noMinor(minor);
    if (set && *set) {
        for (size_t i = 0; i < (*set)->count; i++)
            free((*set)->elements[i].value);
        free((*set)->elements);
        free(*set);
        *set = NULL;
    }
    return GSS_S_COMPLETE;
}

// no name is ever made, so the calls that take one have nothing to work with
OM_uint32 gss_display_name(OM_uint32 *minor, gss_name_t name, gss_buffer_t output, gss_OID *type)
{
    noMinor(minor);
    if (output)
        *output = (gss_buffer_desc){ 0, NULL };
    if (type)
        *type = NULL;
    return GSS_S_BAD_NAME;
}

OM_uint32 gss_export_name(OM_uint32 *minor, gss_name_t name, gss_buffer_t output)
{
    noMinor(minor);
    if (output)
        *output = (gss_buffer_desc){ 0, NULL };
    return GSS_S_BAD_NAME;
}

OM_uint32 gss_compare_name(OM_uint32 *minor, gss_name_t a, gss_name_t b, int *equal)
{
    noMinor(minor);
    if (equal)
        *equal = 0;
    return GSS_S_BAD_NAME;
}

OM_uint32 gss_destroy_cred(OM_uint32 *minor, gss_cred_id_t *cred)
{
    return gss_release_cred(minor, cred);
}

OM_uint32 gss_inquire_cred(OM_uint32 *minor, gss_cred_id_t cred, gss_name_t *name, OM_uint32 *lifetime, gss_cred_usage_t *usage,
                           gss_OID_set *mechs)
{
    noMinor(minor);
    if (name)
        *name = GSS_C_NO_NAME;
    if (lifetime)
        *lifetime = 0;
    if (mechs)
        *mechs = GSS_C_NO_OID_SET;
    return GSS_S_NO_CRED;
}

OM_uint32 gss_inquire_cred_by_oid(OM_uint32 *minor, gss_cred_id_t cred, gss_OID oid, gss_buffer_set_t *data)
{
    noMinor(minor);
    if (data)
        *data = NULL;
    return GSS_S_NO_CRED;
}

OM_uint32 gss_wrap(OM_uint32 *minor, gss_ctx_id_t ctx, int conf, OM_uint32 qop, const gss_buffer_t input, int *confState,
                   gss_buffer_t output)
{
    noMinor(minor);
    if (output)
        *output = (gss_buffer_desc){ 0, NULL };
    return GSS_S_NO_CONTEXT;
}

OM_uint32 gss_unwrap(OM_uint32 *minor, gss_ctx_id_t ctx, const gss_buffer_t input, gss_buffer_t output, int *confState,
                     OM_uint32 *qop)
{
    noMinor(minor);
    if (output)
        *output = (gss_buffer_desc){ 0, NULL };
    return GSS_S_NO_CONTEXT;
}

// Apple's credential calls: there is no default credential and no credential has a UUID
OM_uint32 gss_aapl_initial_cred(gss_name_t name, gss_OID mech, CFDictionaryRef attributes, gss_cred_id_t *cred, CFErrorRef *error)
{
    if (cred)
        *cred = GSS_C_NO_CREDENTIAL;
    if (error)
        *error = NULL;
    return GSS_S_NO_CRED;
}

gss_name_t GSSCreateName(CFTypeRef name, gss_OID nameType, CFErrorRef *error)
{
    if (error)
        *error = NULL;
    return GSS_C_NO_NAME;
}

CFUUIDRef GSSCredentialCopyUUID(gss_cred_id_t credential)
{
    return NULL;
}

// 1.3.6.1.5.5.2 and 1.3.6.1.4.1.311.2.2.10. Mono's System.Net binds to them when its native library loads
gss_OID_desc __gss_spnego_mechanism_oid_desc = { 6, "\x2b\x06\x01\x05\x05\x02" };
gss_OID_desc __gss_ntlm_mechanism_oid_desc = { 10, "\x2b\x06\x01\x04\x01\x82\x37\x02\x02\x0a" };

int gss_oid_equal(const gss_OID a, const gss_OID b)
{
    if (a == b)
        return 1;
    return a && b && a->length == b->length && memcmp(a->elements, b->elements, a->length) == 0;
}

OM_uint32 gss_acquire_cred_with_password(OM_uint32 *minor, const gss_name_t name, const gss_buffer_t password, OM_uint32 time,
                                         const gss_OID_set mechs, gss_cred_usage_t usage, gss_cred_id_t *cred,
                                         gss_OID_set *actualMechs, OM_uint32 *actualTime)
{
    return gss_acquire_cred(minor, name, time, mechs, usage, cred, actualMechs, actualTime);
}

OM_uint32 gss_accept_sec_context(OM_uint32 *minor, gss_ctx_id_t *ctx, gss_cred_id_t cred, const gss_buffer_t input,
                                 gss_channel_bindings_t bindings, gss_name_t *source, gss_OID *mech, gss_buffer_t output,
                                 OM_uint32 *retFlags, OM_uint32 *retTime, gss_cred_id_t *delegated)
{
    noMinor(minor);
    if (source)
        *source = GSS_C_NO_NAME;
    if (mech)
        *mech = GSS_C_NO_OID;
    if (output)
        *output = (gss_buffer_desc){ 0, NULL };
    if (retFlags)
        *retFlags = 0;
    if (retTime)
        *retTime = 0;
    if (delegated)
        *delegated = GSS_C_NO_CREDENTIAL;
    return GSS_S_UNAVAILABLE;
}

OM_uint32 gss_inquire_context(OM_uint32 *minor, gss_ctx_id_t ctx, gss_name_t *source, gss_name_t *target, OM_uint32 *lifetime,
                              gss_OID *mech, OM_uint32 *flags, int *local, int *open)
{
    noMinor(minor);
    if (source)
        *source = GSS_C_NO_NAME;
    if (target)
        *target = GSS_C_NO_NAME;
    if (lifetime)
        *lifetime = 0;
    if (mech)
        *mech = GSS_C_NO_OID;
    if (flags)
        *flags = 0;
    if (local)
        *local = 0;
    if (open)
        *open = 0;
    return GSS_S_NO_CONTEXT;
}
