// JSCore.c - the script engine C interface over the QuickJS engine
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "JavaScript.h"
#include "quickjs.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include "JSStringRefCF.h"
#endif

// value refs: odd words are immediates, word|2 is a boxed primitive, anything else is a QuickJS object pointer
#define REF_INT 0x1
#define REF_UNDEFINED ((uintptr_t)0x3)
#define REF_NULL ((uintptr_t)0x5)
#define REF_FALSE ((uintptr_t)0x7)
#define REF_TRUE ((uintptr_t)0x9)
#define REF_BOX 0x2

typedef struct PDBox {
    JSValue v;
    unsigned protect;
    bool scoped;
} PDBox;

typedef struct PDTemp {
    JSValue v;
    PDBox *box;
} PDTemp;

typedef struct PDProt {
    uintptr_t ref;
    unsigned count;
} PDProt;

typedef struct PDGroup {
    atomic_int rc;
    JSRuntime *rt;
    pthread_mutex_t lock;
    int entries;
    PDTemp *temps;
    size_t ntemps, captemps;
    PDProt *prot;
    size_t nprot, capprot;
} PDGroup;

enum { H_EQ, H_SEQ, H_NAMES, H_SYMBOL, H_TAG, H_OBJECT, H_DATE, H_ERROR, H_REGEXP, H_DEFERRED, H_COUNT };

typedef struct PDProto {
    JSClassRef cls;
    JSValue proto;
} PDProto;

struct OpaqueJSContext {
    atomic_int rc;
    PDGroup *g;
    JSContext *ctx;
    JSValue global;
    JSValue proxy;
    JSValue fproto;
    JSValue helpers[H_COUNT];
    PDProto *protos;
    size_t nprotos;
    JSStringRef name;
    bool inspectable;
};
typedef struct OpaqueJSContext PDCtx;

struct OpaqueJSString {
    atomic_int rc;
    size_t length;
    JSChar chars[];
};

typedef struct PDStaticValue {
    char *name;
    JSObjectGetPropertyCallback get;
    JSObjectSetPropertyCallback set;
    JSPropertyAttributes attributes;
} PDStaticValue;

typedef struct PDStaticFunction {
    char *name;
    JSObjectCallAsFunctionCallback call;
    JSPropertyAttributes attributes;
} PDStaticFunction;

struct OpaqueJSClass {
    atomic_int rc;
    JSClassDefinition def;
    char *name;
    JSClassRef parent;
    JSClassRef protoClass;
    PDStaticValue *values;
    size_t nvalues;
    PDStaticFunction *functions;
    size_t nfunctions;
};

typedef struct PDCached {
    JSAtom atom;
    JSValue fn;
    int flags;
} PDCached;

enum { K_CLASS, K_FUNCTION, K_CONSTRUCTOR };

typedef struct PDObj {
    int kind;
    JSClassRef cls;
    void *priv;
    JSObjectCallAsFunctionCallback fn;
    JSObjectCallAsConstructorCallback ctor;
    JSClassRef ctorClass;
    void *globalObj;
    PDCached *cached;
    size_t ncached;
    bool listing;
} PDObj;

struct OpaqueJSPropertyNameArray {
    atomic_int rc;
    size_t count;
    JSStringRef names[];
};

struct OpaqueJSPropertyNameAccumulator {
    JSStringRef *names;
    size_t count, cap;
};

const JSClassDefinition kJSClassDefinitionEmpty = { 0 };

static JSClassID pdObjClass, pdFnClass;
static JSClassID taClass[13], abClass;
static pthread_once_t classOnce = PTHREAD_ONCE_INIT;

// global objects of contexts made with a class, and the hidden object carrying that class
typedef struct PDGlobalEntry {
    void *global;
    PDObj *obj;
} PDGlobalEntry;
static PDGlobalEntry *globals;
static size_t nglobals;
static pthread_mutex_t globalsLock = PTHREAD_MUTEX_INITIALIZER;

static void *xrealloc(void *p, size_t n)
{
    void *r = realloc(p, n ? n : 1);

    if (!r)
        abort();

    return r;
}

// group lock and temporaries

static void pd_lock(PDGroup *g)
{
    pthread_mutex_lock(&g->lock);
    if (++g->entries == 1)
        JS_UpdateStackTop(g->rt);
}

static void pd_unlock(PDGroup *g)
{
    g->entries--;
    pthread_mutex_unlock(&g->lock);
}

static void free_box(JSRuntime *rt, PDBox *b)
{
    JS_FreeValueRT(rt, b->v);
    free(b);
}

static void release_temps(PDGroup *g, size_t mark)
{
    while (g->ntemps > mark) {
        PDTemp t = g->temps[--g->ntemps];

        if (t.box) {
            t.box->scoped = false;
            if (!t.box->protect)
                free_box(g->rt, t.box);
        } else {
            JS_FreeValueRT(g->rt, t.v);
        }
    }
}

static void push_temp(PDGroup *g, JSValue v, PDBox *box)
{
    if (g->ntemps == g->captemps) {
        g->captemps = g->captemps ? g->captemps * 2 : 256;
        g->temps = xrealloc(g->temps, g->captemps * sizeof(PDTemp));
    }
    g->temps[g->ntemps++] = (PDTemp){ v, box };
}

// takes ownership of v
static JSValueRef from_js(PDGroup *g, JSValue v)
{
    int tag = JS_VALUE_GET_NORM_TAG(v);
    PDBox *b;

    switch (tag) {
    case JS_TAG_INT:
        return (JSValueRef)(((uintptr_t)(uint32_t)JS_VALUE_GET_INT(v) << 32) | REF_INT);
    case JS_TAG_BOOL:
        return (JSValueRef)(JS_VALUE_GET_INT(v) ? REF_TRUE : REF_FALSE);
    case JS_TAG_NULL:
        return (JSValueRef)REF_NULL;
    case JS_TAG_UNDEFINED:
    case JS_TAG_UNINITIALIZED:
    case JS_TAG_EXCEPTION:
        return (JSValueRef)REF_UNDEFINED;
    case JS_TAG_FLOAT64: {
        double d = JS_VALUE_GET_FLOAT64(v);

        if (d >= INT32_MIN && d <= INT32_MAX && d == (int32_t)d && !(d == 0 && signbit(d)))
            return (JSValueRef)(((uintptr_t)(uint32_t)(int32_t)d << 32) | REF_INT);

        break;
    }
    case JS_TAG_OBJECT:
        push_temp(g, v, NULL);
        return (JSValueRef)JS_VALUE_GET_PTR(v);
    default:
        break;
    }
    b = xrealloc(NULL, sizeof(PDBox));
    b->v = v, b->protect = 0, b->scoped = true;
    push_temp(g, v, b);
    return (JSValueRef)((uintptr_t)b | REF_BOX);
}

// borrowed view of a ref
static JSValue to_js(JSValueRef ref)
{
    uintptr_t r = (uintptr_t)ref;

    if (!r)
        return JS_UNDEFINED;

    if (r & 1) {
        if ((r & 0xf) == REF_INT)
            return JS_NewInt32(NULL, (int32_t)(uint32_t)(r >> 32));

        switch (r) {
        case REF_NULL:
            return JS_NULL;
        case REF_FALSE:
            return JS_FALSE;
        case REF_TRUE:
            return JS_TRUE;
        default:
            return JS_UNDEFINED;
        }
    }
    if ((r & 7) == REF_BOX)
        return ((PDBox *)(r & ~(uintptr_t)7))->v;

    return JS_MKPTR(JS_TAG_OBJECT, (void *)r);
}

static JSValue dup_js(JSContext *ctx, JSValueRef ref)
{
    return JS_DupValue(ctx, to_js(ref));
}

static bool is_object_ref(JSValueRef ref)
{
    uintptr_t r = (uintptr_t)ref;

    return r && !(r & 7);
}

// strings

static JSStringRef str_alloc(size_t len)
{
    JSStringRef s = xrealloc(NULL, sizeof(struct OpaqueJSString) + (len + 1) * sizeof(JSChar));

    atomic_init(&s->rc, 1);
    s->length = len;
    s->chars[len] = 0;
    return s;
}

// UTF-8 to UTF-16, keeping encoded lone surrogates and turning malformed bytes into U+FFFD
static JSStringRef str_from_utf8(const char *p, size_t n)
{
    JSStringRef s = str_alloc(n);
    const unsigned char *u = (const unsigned char *)p, *end = u + n;
    size_t o = 0;

    while (u < end) {
        uint32_t c = *u++;
        int extra = 0;

        if (c >= 0xf0 && c < 0xf8)
            extra = 3, c &= 7;
        else if (c >= 0xe0)
            extra = c < 0xf0 ? 2 : -1, c &= 0xf;
        else if (c >= 0xc0)
            extra = 1, c &= 0x1f;
        else if (c >= 0x80)
            extra = -1;

        if (extra < 0) {
            s->chars[o++] = 0xfffd;
            continue;
        }
        for (int i = 0; i < extra; i++) {
            if (u >= end || (*u & 0xc0) != 0x80) {
                c = 0xfffd;
                break;
            }
            c = (c << 6) | (*u++ & 0x3f);
        }
        if (c >= 0x10000 && c <= 0x10ffff) {
            c -= 0x10000;
            s->chars[o++] = 0xd800 | (c >> 10);
            s->chars[o++] = 0xdc00 | (c & 0x3ff);
        } else {
            s->chars[o++] = c > 0x10ffff ? 0xfffd : c;
        }
    }
    s->length = o;
    s->chars[o] = 0;
    return s;
}

// UTF-16 to UTF-8, lone surrogates as their three byte form when keep is set, else as U+FFFD
static size_t utf16_to_utf8(const JSChar *c, size_t n, char *out, size_t cap, bool keep, size_t *used)
{
    size_t o = 0, i;

    for (i = 0; i < n; i++) {
        uint32_t ch = c[i];
        char buf[4];
        int len;

        if (ch >= 0xd800 && ch < 0xdc00 && i + 1 < n && c[i + 1] >= 0xdc00 && c[i + 1] < 0xe000) {
            ch = 0x10000 + ((ch - 0xd800) << 10) + (c[i + 1] - 0xdc00);
            i++;
        } else if (ch >= 0xd800 && ch < 0xe000 && !keep) {
            ch = 0xfffd;
        }

        if (ch < 0x80) {
            buf[0] = ch, len = 1;
        } else if (ch < 0x800) {
            buf[0] = 0xc0 | (ch >> 6), buf[1] = 0x80 | (ch & 0x3f), len = 2;
        } else if (ch < 0x10000) {
            buf[0] = 0xe0 | (ch >> 12), buf[1] = 0x80 | ((ch >> 6) & 0x3f), buf[2] = 0x80 | (ch & 0x3f), len = 3;
        } else {
            buf[0] = 0xf0 | (ch >> 18), buf[1] = 0x80 | ((ch >> 12) & 0x3f);
            buf[2] = 0x80 | ((ch >> 6) & 0x3f), buf[3] = 0x80 | (ch & 0x3f), len = 4;
        }
        if (o + len > cap) {
            if (ch >= 0x10000)
                i--;

            break;
        }
        memcpy(out + o, buf, len);
        o += len;
    }
    if (used)
        *used = i;

    return o;
}

// heap UTF-8 copy, NUL terminated
static char *str_utf8(JSStringRef s, size_t *len)
{
    size_t cap = s ? s->length * 3 + 1 : 1;
    char *buf = xrealloc(NULL, cap);
    size_t n = s ? utf16_to_utf8(s->chars, s->length, buf, cap - 1, true, NULL) : 0;

    buf[n] = 0;
    if (len)
        *len = n;

    return buf;
}

static JSValue str_to_js(JSContext *ctx, JSStringRef s)
{
    size_t n;
    char *u = str_utf8(s, &n);
    JSValue v = JS_NewStringLen(ctx, u, n);

    free(u);
    return v;
}

static JSAtom str_atom(JSContext *ctx, JSStringRef s)
{
    size_t n;
    char *u = str_utf8(s, &n);
    JSAtom a = JS_NewAtomLen(ctx, u, n);

    free(u);
    return a;
}

// a string value to a new string ref, NULL with the exception pending
static JSStringRef str_from_js(JSContext *ctx, JSValueConst v)
{
    size_t n;
    const char *u = JS_ToCStringLen(ctx, &n, v);
    JSStringRef s;

    if (!u)
        return NULL;

    s = str_from_utf8(u, n);
    JS_FreeCString(ctx, u);
    return s;
}

static JSStringRef atom_name(JSContext *ctx, JSAtom atom)
{
    JSValue v = JS_AtomToString(ctx, atom);
    JSStringRef s = str_from_js(ctx, v);

    JS_FreeValue(ctx, v);
    return s;
}

static bool atom_is_symbol(JSContext *ctx, JSAtom atom)
{
    JSValue v = JS_AtomToValue(ctx, atom);
    bool sym = JS_IsSymbol(v);

    JS_FreeValue(ctx, v);
    return sym;
}

// exceptions

static void take_exception(PDCtx *c, JSValueRef *exception)
{
    JSValue e = JS_GetException(c->ctx);

    if (exception)
        *exception = from_js(c->g, e);
    else
        JS_FreeValue(c->ctx, e);
}

static void clear_exception(PDCtx *c)
{
    JS_FreeValue(c->ctx, JS_GetException(c->ctx));
}

static void drain_jobs(PDCtx *c)
{
    JSContext *jctx;

    if (c->g->entries != 1)
        return;

    for (;;) {
        int r = JS_ExecutePendingJob(c->g->rt, &jctx);

        if (!r)
            break;

        if (r < 0)
            JS_FreeValue(jctx, JS_GetException(jctx));
    }
}

// objects

static PDObj *obj_data(JSValueConst v)
{
    JSClassID id = JS_GetClassID(v);

    if (id && (id == pdObjClass || id == pdFnClass))
        return JS_GetOpaque(v, id);

    return NULL;
}

static PDObj *global_data(void *p)
{
    PDObj *o = NULL;

    pthread_mutex_lock(&globalsLock);
    for (size_t i = 0; i < nglobals; i++) {
        if (globals[i].global == p) {
            o = globals[i].obj;
            break;
        }
    }
    pthread_mutex_unlock(&globalsLock);
    return o;
}

static PDObj *ref_data(JSObjectRef object)
{
    PDObj *o;

    if (!is_object_ref(object))
        return NULL;

    o = obj_data(to_js(object));
    return o ? o : global_data((void *)object);
}

static JSObjectRef self_ref(PDObj *o, JSValueConst obj)
{
    return (JSObjectRef)(o->globalObj ? o->globalObj : JS_VALUE_GET_PTR(obj));
}

static PDCtx *pd_ctx(JSContext *ctx)
{
    return JS_GetContextOpaque(ctx);
}

static int prop_flags(JSPropertyAttributes a)
{
    int f = 0;

    if (!(a & kJSPropertyAttributeReadOnly))
        f |= JS_PROP_WRITABLE;

    if (!(a & kJSPropertyAttributeDontEnum))
        f |= JS_PROP_ENUMERABLE;

    if (!(a & kJSPropertyAttributeDontDelete))
        f |= JS_PROP_CONFIGURABLE;

    return f;
}

static JSValueRef throw_ref(PDCtx *c, JSValueRef exc)
{
    JS_Throw(c->ctx, dup_js(c->ctx, exc));
    return NULL;
}

static JSValue new_callback_object(PDCtx *c, JSValueConst proto, bool callable, PDObj *o)
{
    JSValue v = JS_NewObjectProtoClass(c->ctx, proto, callable ? pdFnClass : pdObjClass);

    if (JS_IsException(v)) {
        free(o);
        return v;
    }
    JS_SetOpaque(v, o);
    return v;
}

static JSValue make_static_function(PDCtx *c, const char *name, JSObjectCallAsFunctionCallback call)
{
    PDObj *o = xrealloc(NULL, sizeof(PDObj));
    JSValue f;

    memset(o, 0, sizeof(*o));
    o->kind = K_FUNCTION;
    o->fn = call;
    f = new_callback_object(c, c->fproto, true, o);
    if (!JS_IsException(f)) {
        JS_DefinePropertyValueStr(c->ctx, f, "name", JS_NewString(c->ctx, name ? name : "anonymous"), JS_PROP_CONFIGURABLE);
        JS_DefinePropertyValueStr(c->ctx, f, "length", JS_NewInt32(c->ctx, 0), JS_PROP_CONFIGURABLE);
    }
    return f;
}

static JSValue class_prototype(PDCtx *c, JSClassRef cls);

static bool class_has(JSClassRef cls, JSClassRef want)
{
    for (; cls; cls = cls->parent) {
        if (cls == want)
            return true;
    }
    return false;
}

static PDStaticValue *find_value(JSClassRef k, const char *name)
{
    for (size_t i = 0; i < k->nvalues; i++) {
        if (!strcmp(k->values[i].name, name))
            return &k->values[i];
    }
    return NULL;
}

static PDStaticFunction *find_function(JSClassRef k, const char *name)
{
    for (size_t i = 0; i < k->nfunctions; i++) {
        if (!strcmp(k->functions[i].name, name))
            return &k->functions[i];
    }
    return NULL;
}

static int pd_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst obj, JSAtom atom)
{
    PDObj *o = obj_data(obj);
    PDCtx *c = pd_ctx(ctx);
    JSObjectRef self;
    JSStringRef name = NULL;
    const char *cname = NULL;
    int found = 0;
    size_t mark;
    JSValue value = JS_UNDEFINED;
    int flags = 0;

    if (!o || !o->cls || atom_is_symbol(ctx, atom))
        return 0;

    for (size_t i = 0; i < o->ncached; i++) {
        if (o->cached[i].atom == atom) {
            if (desc) {
                desc->flags = o->cached[i].flags;
                desc->value = JS_DupValue(ctx, o->cached[i].fn);
                desc->getter = desc->setter = JS_UNDEFINED;
            }
            return 1;
        }
    }
    self = self_ref(o, obj);
    name = atom_name(ctx, atom);
    if (!name)
        return -1;

    cname = JS_AtomToCString(ctx, atom);
    mark = c->g->ntemps;
    for (JSClassRef k = o->cls; k && !found; k = k->parent) {
        JSValueRef exc = NULL, r = NULL;
        PDStaticValue *sv;
        PDStaticFunction *sf;

        if (k->def.hasProperty) {
            if (k->def.hasProperty(c, self, name)) {
                found = 1;
                flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
                if (desc && k->def.getProperty) {
                    r = k->def.getProperty(c, self, name, &exc);
                    if (exc) {
                        throw_ref(c, exc);
                        found = -1;
                        break;
                    }
                    value = dup_js(ctx, r);
                }
                break;
            }
        } else if (k->def.getProperty) {
            r = k->def.getProperty(c, self, name, &exc);
            if (exc) {
                throw_ref(c, exc);
                found = -1;
                break;
            }
            if (r) {
                found = 1;
                flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
                value = dup_js(ctx, r);
                break;
            }
        }
        if (cname && (sv = find_value(k, cname)) && sv->get) {
            r = sv->get(c, self, name, &exc);
            if (exc) {
                throw_ref(c, exc);
                found = -1;
                break;
            }
            if (r) {
                found = 1;
                flags = prop_flags(sv->attributes);
                value = dup_js(ctx, r);
                break;
            }
        }
        if (cname && (sf = find_function(k, cname))) {
            JSValue f = make_static_function(c, cname, sf->call);

            if (JS_IsException(f)) {
                found = -1;
                break;
            }
            o->cached = xrealloc(o->cached, (o->ncached + 1) * sizeof(PDCached));
            flags = prop_flags(sf->attributes);
            o->cached[o->ncached++] = (PDCached){ JS_DupAtom(ctx, atom), JS_DupValue(ctx, f), flags };
            found = 1;
            value = f;
            break;
        }
    }
    release_temps(c->g, mark);
    JS_FreeCString(ctx, cname);
    JSStringRelease(name);
    if (found > 0 && desc) {
        desc->flags = flags;
        desc->value = value;
        desc->getter = desc->setter = JS_UNDEFINED;
    } else {
        JS_FreeValue(ctx, value);
    }
    return found;
}

static int ordinary_set(JSContext *ctx, JSValueConst obj, JSAtom atom, JSValueConst val, JSValueConst receiver, int flags)
{
    JSValue proto = JS_GetPrototype(ctx, obj);
    int r;

    if (JS_IsObject(proto)) {
        r = JS_SetPropertyInternal(ctx, proto, atom, JS_DupValue(ctx, val), receiver, flags);
    } else {
        r = JS_DefinePropertyValue(ctx, receiver, atom, JS_DupValue(ctx, val),
                                   JS_PROP_C_W_E | JS_PROP_NO_EXOTIC | (flags & JS_PROP_THROW));
    }
    JS_FreeValue(ctx, proto);
    return r;
}

static int pd_set_property(JSContext *ctx, JSValueConst obj, JSAtom atom, JSValueConst val, JSValueConst receiver, int flags)
{
    PDObj *o = obj_data(obj);
    PDCtx *c = pd_ctx(ctx);
    void *rp = JS_IsObject(receiver) ? JS_VALUE_GET_PTR(receiver) : NULL;
    bool own = o && o->cls && (rp == JS_VALUE_GET_PTR(obj) || (o->globalObj && rp == o->globalObj));
    JSStringRef name;
    const char *cname;
    size_t mark;
    int result = -2;

    for (size_t i = 0; own && i < o->ncached; i++) {
        if (o->cached[i].atom == atom) {
            JS_FreeAtom(ctx, o->cached[i].atom);
            JS_FreeValue(ctx, o->cached[i].fn);
            o->cached[i] = o->cached[--o->ncached];
            return JS_DefinePropertyValue(ctx, receiver, atom, JS_DupValue(ctx, val), JS_PROP_C_W_E | JS_PROP_NO_EXOTIC);
        }
    }
    if (!own || atom_is_symbol(ctx, atom))
        return ordinary_set(ctx, obj, atom, val, receiver, flags);

    name = atom_name(ctx, atom);
    if (!name)
        return -1;

    cname = JS_AtomToCString(ctx, atom);
    mark = c->g->ntemps;
    for (JSClassRef k = o->cls; k && result == -2; k = k->parent) {
        JSValueRef exc = NULL;
        JSValueRef vref = from_js(c->g, JS_DupValue(ctx, val));
        PDStaticValue *sv;
        PDStaticFunction *sf;

        if (k->def.setProperty) {
            bool done = k->def.setProperty(c, self_ref(o, obj), name, vref, &exc);

            if (exc) {
                throw_ref(c, exc);
                result = -1;
            } else if (done) {
                result = 1;
            }
            if (result != -2)
                break;
        }
        if (cname && (sv = find_value(k, cname))) {
            if (sv->attributes & kJSPropertyAttributeReadOnly) {
                result = 0;
                break;
            }
            if (sv->set) {
                bool done = sv->set(c, self_ref(o, obj), name, vref, &exc);

                if (exc) {
                    throw_ref(c, exc);
                    result = -1;
                } else if (done) {
                    result = 1;
                }
                if (result != -2)
                    break;
            }
        }
        if (cname && (sf = find_function(k, cname))) {
            if (sf->attributes & kJSPropertyAttributeReadOnly)
                result = 0;

            break;
        }
    }
    release_temps(c->g, mark);
    JS_FreeCString(ctx, cname);
    JSStringRelease(name);
    if (result == 0 && (flags & JS_PROP_THROW)) {
        JS_ThrowTypeError(ctx, "Attempted to assign to readonly property.");
        return -1;
    }
    if (result != -2)
        return result;

    return ordinary_set(ctx, obj, atom, val, receiver, flags);
}

static int pd_delete_property(JSContext *ctx, JSValueConst obj, JSAtom atom)
{
    PDObj *o = obj_data(obj);
    PDCtx *c = pd_ctx(ctx);
    JSStringRef name;
    const char *cname;
    size_t mark;
    int result = 1;

    if (!o || !o->cls || atom_is_symbol(ctx, atom))
        return 1;

    for (size_t i = 0; i < o->ncached; i++) {
        if (o->cached[i].atom == atom) {
            JS_FreeAtom(ctx, o->cached[i].atom);
            JS_FreeValue(ctx, o->cached[i].fn);
            o->cached[i] = o->cached[--o->ncached];
            return 1;
        }
    }
    name = atom_name(ctx, atom);
    if (!name)
        return -1;

    cname = JS_AtomToCString(ctx, atom);
    mark = c->g->ntemps;
    for (JSClassRef k = o->cls; k; k = k->parent) {
        JSValueRef exc = NULL;
        PDStaticValue *sv;
        PDStaticFunction *sf;

        if (k->def.deleteProperty) {
            bool done = k->def.deleteProperty(c, self_ref(o, obj), name, &exc);

            if (exc) {
                throw_ref(c, exc);
                result = -1;
                break;
            }
            if (done)
                break;
        }
        if (cname && (sv = find_value(k, cname))) {
            result = !(sv->attributes & kJSPropertyAttributeDontDelete);
            break;
        }
        if (cname && (sf = find_function(k, cname))) {
            result = !(sf->attributes & kJSPropertyAttributeDontDelete);
            break;
        }
    }
    release_temps(c->g, mark);
    JS_FreeCString(ctx, cname);
    JSStringRelease(name);
    return result;
}

static void add_atom(JSContext *ctx, JSPropertyEnum **tab, uint32_t *n, JSAtom a, JSAtom *skip, uint32_t nskip)
{
    for (uint32_t i = 0; i < nskip; i++) {
        if (skip[i] == a) {
            JS_FreeAtom(ctx, a);
            return;
        }
    }
    for (uint32_t i = 0; i < *n; i++) {
        if ((*tab)[i].atom == a) {
            JS_FreeAtom(ctx, a);
            return;
        }
    }
    *tab = js_realloc(ctx, *tab, (*n + 1) * sizeof(JSPropertyEnum));
    (*tab)[*n].atom = a;
    (*tab)[*n].is_enumerable = true;
    (*n)++;
}

static int pd_get_own_property_names(JSContext *ctx, JSPropertyEnum **ptab, uint32_t *plen, JSValueConst obj)
{
    PDObj *o = obj_data(obj);
    PDCtx *c = pd_ctx(ctx);
    JSPropertyEnum *tab = js_malloc(ctx, sizeof(JSPropertyEnum)), *shape = NULL;
    uint32_t n = 0, nshape = 0;
    JSAtom *skip = NULL;
    size_t mark;

    *ptab = tab, *plen = 0;
    if (!o || !o->cls || o->listing)
        return 0;

    // names already stored on the object are listed by the engine itself
    o->listing = true;
    JS_GetOwnPropertyNames(ctx, &shape, &nshape, obj, JS_GPN_STRING_MASK);
    o->listing = false;
    skip = xrealloc(NULL, (nshape + 1) * sizeof(JSAtom));
    for (uint32_t i = 0; i < nshape; i++)
        skip[i] = shape[i].atom;

    mark = c->g->ntemps;
    for (JSClassRef k = o->cls; k; k = k->parent) {
        if (k->def.getPropertyNames) {
            struct OpaqueJSPropertyNameAccumulator acc = { 0 };

            k->def.getPropertyNames(c, self_ref(o, obj), &acc);
            for (size_t i = 0; i < acc.count; i++) {
                add_atom(ctx, &tab, &n, str_atom(ctx, acc.names[i]), skip, nshape);
                JSStringRelease(acc.names[i]);
            }
            free(acc.names);
        }
        for (size_t i = 0; i < k->nvalues; i++) {
            if (!(k->values[i].attributes & kJSPropertyAttributeDontEnum))
                add_atom(ctx, &tab, &n, JS_NewAtom(ctx, k->values[i].name), skip, nshape);
        }
        for (size_t i = 0; i < k->nfunctions; i++) {
            if (!(k->functions[i].attributes & kJSPropertyAttributeDontEnum))
                add_atom(ctx, &tab, &n, JS_NewAtom(ctx, k->functions[i].name), skip, nshape);
        }
    }
    release_temps(c->g, mark);
    JS_FreePropertyEnum(ctx, shape, nshape);
    free(skip);
    *ptab = tab, *plen = n;
    return 0;
}

static void pd_finalizer(JSRuntime *rt, JSValue val)
{
    PDObj *o = obj_data(val);

    if (!o)
        return;

    for (JSClassRef k = o->cls; k; k = k->parent) {
        if (k->def.finalize)
            k->def.finalize(self_ref(o, val));
    }
    for (size_t i = 0; i < o->ncached; i++) {
        JS_FreeAtomRT(rt, o->cached[i].atom);
        JS_FreeValueRT(rt, o->cached[i].fn);
    }
    free(o->cached);
    if (o->cls)
        JSClassRelease(o->cls);

    if (o->ctorClass)
        JSClassRelease(o->ctorClass);

    free(o);
}

static void pd_gc_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    PDObj *o = obj_data(val);

    for (size_t i = 0; o && i < o->ncached; i++)
        JS_MarkValue(rt, o->cached[i].fn, mark_func);
}

static JSObjectCallAsFunctionCallback class_call(JSClassRef k)
{
    for (; k; k = k->parent) {
        if (k->def.callAsFunction)
            return k->def.callAsFunction;
    }
    return NULL;
}

static JSObjectCallAsConstructorCallback class_construct(JSClassRef k)
{
    for (; k; k = k->parent) {
        if (k->def.callAsConstructor)
            return k->def.callAsConstructor;
    }
    return NULL;
}

static JSValue pd_call(JSContext *ctx, JSValueConst func, JSValueConst this_val, int argc, JSValueConst *argv, int flags)
{
    PDObj *o = obj_data(func);
    PDCtx *c = pd_ctx(ctx);
    size_t mark = c->g->ntemps;
    JSValueRef *args = xrealloc(NULL, (argc + 1) * sizeof(JSValueRef));
    JSValueRef exc = NULL, r = NULL;
    JSObjectRef self = (JSObjectRef)JS_VALUE_GET_PTR(func);
    JSValue result = JS_UNDEFINED;

    for (int i = 0; i < argc; i++)
        args[i] = from_js(c->g, JS_DupValue(ctx, argv[i]));

    if (flags & JS_CALL_FLAG_CONSTRUCTOR) {
        JSObjectCallAsConstructorCallback ctor = o->kind == K_CONSTRUCTOR ? o->ctor : class_construct(o->cls);

        if (ctor)
            r = ctor(c, self, argc, args, &exc);
        else if (o->kind == K_CONSTRUCTOR)
            r = JSObjectMake(c, o->ctorClass, NULL);
        else
            JS_ThrowTypeError(ctx, "not a constructor");
    } else {
        JSObjectCallAsFunctionCallback fn = o->kind == K_CLASS ? class_call(o->cls) : o->fn;
        JSObjectRef thisObject;

        if (JS_IsUndefined(this_val) || JS_IsNull(this_val)) {
            thisObject = (JSObjectRef)JS_VALUE_GET_PTR(c->global);
        } else if (JS_IsObject(this_val)) {
            thisObject = (JSObjectRef)JS_VALUE_GET_PTR(this_val);
        } else {
            JSValue t = JS_Call(ctx, c->helpers[H_OBJECT], JS_UNDEFINED, 1, &this_val);

            thisObject = (JSObjectRef)from_js(c->g, t);
        }
        if (fn)
            r = fn(c, self, thisObject, argc, args, &exc);
        else
            JS_ThrowTypeError(ctx, "not a function");
    }
    free(args);
    if (exc) {
        JS_Throw(ctx, dup_js(ctx, exc));
        result = JS_EXCEPTION;
    } else if (JS_HasException(ctx)) {
        result = JS_EXCEPTION;
    } else if (r) {
        result = dup_js(ctx, r);
    }
    release_temps(c->g, mark);
    return result;
}

static JSClassExoticMethods pdExotic = {
    .get_own_property = pd_get_own_property,
    .get_own_property_names = pd_get_own_property_names,
    .delete_property = pd_delete_property,
    .set_property = pd_set_property,
};

static void init_classes(void)
{
    JS_NewClassID(&pdObjClass);
    JS_NewClassID(&pdFnClass);
}

// classes

static JSClassRef class_new(const JSClassDefinition *def, bool withFunctions)
{
    JSClassRef k = xrealloc(NULL, sizeof(struct OpaqueJSClass));
    size_t n = 0;

    memset(k, 0, sizeof(*k));
    atomic_init(&k->rc, 1);
    k->def = *def;
    k->name = strdup(def->className ? def->className : "Object");
    k->def.className = k->name;
    k->parent = def->parentClass ? JSClassRetain(def->parentClass) : NULL;
    for (n = 0; def->staticValues && def->staticValues[n].name; n++) {
    }
    k->values = xrealloc(NULL, (n + 1) * sizeof(PDStaticValue));
    for (size_t i = 0; i < n; i++) {
        const JSStaticValue *s = &def->staticValues[i];

        k->values[i] = (PDStaticValue){ strdup(s->name), s->getProperty, s->setProperty, s->attributes };
    }
    k->nvalues = n;
    for (n = 0; withFunctions && def->staticFunctions && def->staticFunctions[n].name; n++) {
    }
    k->functions = xrealloc(NULL, (n + 1) * sizeof(PDStaticFunction));
    for (size_t i = 0; i < n; i++) {
        const JSStaticFunction *s = &def->staticFunctions[i];

        k->functions[i] = (PDStaticFunction){ strdup(s->name), s->callAsFunction, s->attributes };
    }
    k->nfunctions = n;
    k->def.staticValues = NULL;
    k->def.staticFunctions = NULL;
    return k;
}

JSClassRef JSClassCreate(const JSClassDefinition *definition)
{
    JSClassRef k;

    if (!definition)
        definition = &kJSClassDefinitionEmpty;

    pthread_once(&classOnce, init_classes);
    if (definition->attributes & kJSClassAttributeNoAutomaticPrototype)
        return class_new(definition, true);

    // the static functions live on an automatic prototype object, as on the reference system
    k = class_new(definition, false);
    JSClassDefinition pd = kJSClassDefinitionEmpty;

    pd.className = definition->className;
    pd.staticFunctions = definition->staticFunctions;
    k->protoClass = class_new(&pd, true);
    return k;
}

JSClassRef JSClassRetain(JSClassRef jsClass)
{
    if (jsClass)
        atomic_fetch_add(&jsClass->rc, 1);

    return jsClass;
}

void JSClassRelease(JSClassRef k)
{
    if (!k || atomic_fetch_sub(&k->rc, 1) != 1)
        return;

    for (size_t i = 0; i < k->nvalues; i++)
        free(k->values[i].name);

    for (size_t i = 0; i < k->nfunctions; i++)
        free(k->functions[i].name);

    free(k->values);
    free(k->functions);
    free(k->name);
    JSClassRelease(k->parent);
    JSClassRelease(k->protoClass);
    free(k);
}

static bool class_callable(JSClassRef k)
{
    return class_call(k) || class_construct(k);
}

static void class_initialize(PDCtx *c, JSClassRef k, JSObjectRef self)
{
    if (!k)
        return;

    class_initialize(c, k->parent, self);
    if (k->def.initialize)
        k->def.initialize(c, self);
}

// the shared prototype of a class in this context, a borrowed value
static JSValue class_prototype(PDCtx *c, JSClassRef cls)
{
    JSValue parent = JS_UNDEFINED, proto;
    PDObj *o;

    if (!cls || !cls->protoClass)
        return JS_UNDEFINED;

    for (size_t i = 0; i < c->nprotos; i++) {
        if (c->protos[i].cls == cls)
            return c->protos[i].proto;
    }
    parent = class_prototype(c, cls->parent);
    if (JS_IsUndefined(parent))
        parent = JS_GetClassProto(c->ctx, 1), JS_FreeValue(c->ctx, parent);

    o = xrealloc(NULL, sizeof(PDObj));
    memset(o, 0, sizeof(*o));
    o->cls = JSClassRetain(cls->protoClass);
    proto = new_callback_object(c, parent, false, o);
    if (JS_IsException(proto)) {
        clear_exception(c);
        return JS_UNDEFINED;
    }
    c->protos = xrealloc(c->protos, (c->nprotos + 1) * sizeof(PDProto));
    c->protos[c->nprotos++] = (PDProto){ JSClassRetain(cls), proto };
    return proto;
}

// contexts

static PDGroup *group_new(void)
{
    PDGroup *g = xrealloc(NULL, sizeof(PDGroup));
    pthread_mutexattr_t attr;
    JSClassDef def = { .class_name = "Object", .finalizer = pd_finalizer, .gc_mark = pd_gc_mark, .exotic = &pdExotic };

    pthread_once(&classOnce, init_classes);
    memset(g, 0, sizeof(*g));
    atomic_init(&g->rc, 1);
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g->lock, &attr);
    pthread_mutexattr_destroy(&attr);
    g->rt = JS_NewRuntime();
    JS_SetRuntimeOpaque(g->rt, g);
    JS_NewClass(g->rt, pdObjClass, &def);
    def.class_name = "Function";
    def.call = pd_call;
    JS_NewClass(g->rt, pdFnClass, &def);
    return g;
}

JSContextGroupRef JSContextGroupCreate(void)
{
    return (JSContextGroupRef)group_new();
}

JSContextGroupRef JSContextGroupRetain(JSContextGroupRef group)
{
    if (group)
        atomic_fetch_add(&((PDGroup *)group)->rc, 1);

    return group;
}

void JSContextGroupRelease(JSContextGroupRef group)
{
    PDGroup *g = (PDGroup *)group;

    if (!g || atomic_fetch_sub(&g->rc, 1) != 1)
        return;

    pd_lock(g);
    release_temps(g, 0);
    for (size_t i = 0; i < g->capprot; i++) {
        uintptr_t r = g->prot[i].ref;

        if (!r || r == 1)
            continue;

        if ((r & 7) == REF_BOX)
            free_box(g->rt, (PDBox *)(r & ~(uintptr_t)7));
        else
            JS_FreeValueRT(g->rt, JS_MKPTR(JS_TAG_OBJECT, (void *)r));
    }
    free(g->prot);
    free(g->temps);
    JS_RunGC(g->rt);
    JS_FreeRuntime(g->rt);
    pd_unlock(g);
    pthread_mutex_destroy(&g->lock);
    free(g);
}

static const char helperSource[] =
    "(function(){var S=Symbol,ts=Object.prototype.toString,O=Object,D=Date,E=Error,R=RegExp,P=Promise,"
    "ap=Reflect.apply,cons=Reflect.construct;return ["
    "function(a,b){return a==b},function(a,b){return a===b},"
    "function(o){var r=[];for(var k in o)r.push(k);return r},"
    "function(d){return d===undefined?S():S(d)},function(v){return ap(ts,v,[])},function(v){return O(v)},"
    "function(a){return cons(D,a)},function(a){return cons(E,a)},function(a){return cons(R,a)},"
    "function(){var r={};r.p=new P(function(a,b){r.a=a;r.b=b});return r}]})()";

static void find_builtin_classes(JSContext *ctx)
{
    static const int types[] = { JS_TYPED_ARRAY_INT8,   JS_TYPED_ARRAY_INT16,     JS_TYPED_ARRAY_INT32,
                                 JS_TYPED_ARRAY_UINT8,  JS_TYPED_ARRAY_UINT8C,    JS_TYPED_ARRAY_UINT16,
                                 JS_TYPED_ARRAY_UINT32, JS_TYPED_ARRAY_FLOAT32,   JS_TYPED_ARRAY_FLOAT64,
                                 -1,                    -1,                       JS_TYPED_ARRAY_BIG_INT64,
                                 JS_TYPED_ARRAY_BIG_UINT64 };
    JSValue zero = JS_NewInt32(ctx, 0), ab;

    if (abClass)
        return;

    for (int i = 0; i < 13; i++) {
        JSValue v;

        if (types[i] < 0)
            continue;

        v = JS_NewTypedArray(ctx, 1, &zero, types[i]);
        taClass[i] = JS_GetClassID(v);
        JS_FreeValue(ctx, v);
    }
    ab = JS_NewArrayBufferCopy(ctx, (const uint8_t *)"", 1);
    abClass = JS_GetClassID(ab);
    JS_FreeValue(ctx, ab);
}

JSGlobalContextRef JSGlobalContextCreateInGroup(JSContextGroupRef group, JSClassRef globalObjectClass)
{
    PDGroup *g = group ? (PDGroup *)JSContextGroupRetain(group) : group_new();
    PDCtx *c = xrealloc(NULL, sizeof(PDCtx));
    JSValue list;

    memset(c, 0, sizeof(*c));
    atomic_init(&c->rc, 1);
    c->g = g;
    c->proxy = JS_UNDEFINED;
    pd_lock(g);
    c->ctx = JS_NewContext(g->rt);
    JS_SetContextOpaque(c->ctx, c);
    c->global = JS_GetGlobalObject(c->ctx);
    pthread_mutex_lock(&globalsLock);
    find_builtin_classes(c->ctx);
    pthread_mutex_unlock(&globalsLock);
    list = JS_Eval(c->ctx, helperSource, sizeof(helperSource) - 1, "<init>", 0);
    for (int i = 0; i < H_COUNT; i++)
        c->helpers[i] = JS_GetPropertyUint32(c->ctx, list, i);

    JS_FreeValue(c->ctx, list);
    c->fproto = JS_Eval(c->ctx, "Function.prototype", 18, "<init>", 0);

    // a class on the global object sits in a hidden object between the global object and its prototype
    if (globalObjectClass) {
        JSValue oldProto = JS_GetPrototype(c->ctx, c->global);
        JSValue proto = class_prototype(c, globalObjectClass);
        PDObj *o = xrealloc(NULL, sizeof(PDObj));

        memset(o, 0, sizeof(*o));
        o->cls = JSClassRetain(globalObjectClass);
        o->globalObj = JS_VALUE_GET_PTR(c->global);
        c->proxy = new_callback_object(c, JS_IsUndefined(proto) ? oldProto : proto, false, o);
        JS_SetPrototype(c->ctx, c->global, c->proxy);
        JS_FreeValue(c->ctx, oldProto);
        pthread_mutex_lock(&globalsLock);
        globals = xrealloc(globals, (nglobals + 1) * sizeof(PDGlobalEntry));
        globals[nglobals++] = (PDGlobalEntry){ o->globalObj, o };
        pthread_mutex_unlock(&globalsLock);
        class_initialize(c, globalObjectClass, (JSObjectRef)o->globalObj);
    }
    pd_unlock(g);
    return c;
}

JSGlobalContextRef JSGlobalContextCreate(JSClassRef globalObjectClass)
{
    return JSGlobalContextCreateInGroup(NULL, globalObjectClass);
}

JSGlobalContextRef JSGlobalContextRetain(JSGlobalContextRef ctx)
{
    if (ctx)
        atomic_fetch_add(&ctx->rc, 1);

    return ctx;
}

void JSGlobalContextRelease(JSGlobalContextRef ctx)
{
    PDCtx *c = ctx;
    PDGroup *g;

    if (!c || atomic_fetch_sub(&c->rc, 1) != 1)
        return;

    g = c->g;
    JSContextGroupRetain((JSContextGroupRef)g);
    pd_lock(g);
    pthread_mutex_lock(&globalsLock);
    for (size_t i = 0; i < nglobals; i++) {
        if (globals[i].global == JS_VALUE_GET_PTR(c->global)) {
            globals[i] = globals[--nglobals];
            break;
        }
    }
    pthread_mutex_unlock(&globalsLock);
    for (int i = 0; i < H_COUNT; i++)
        JS_FreeValue(c->ctx, c->helpers[i]);

    for (size_t i = 0; i < c->nprotos; i++) {
        JS_FreeValue(c->ctx, c->protos[i].proto);
        JSClassRelease(c->protos[i].cls);
    }
    free(c->protos);
    JS_FreeValue(c->ctx, c->proxy);
    JS_FreeValue(c->ctx, c->fproto);
    JS_FreeValue(c->ctx, c->global);
    JS_FreeContext(c->ctx);
    if (c->name)
        JSStringRelease(c->name);

    pd_unlock(g);
    free(c);
    JSContextGroupRelease((JSContextGroupRef)g);
    JSContextGroupRelease((JSContextGroupRef)g);
}

JSObjectRef JSContextGetGlobalObject(JSContextRef ctx)
{
    return (JSObjectRef)JS_VALUE_GET_PTR(ctx->global);
}

JSContextGroupRef JSContextGetGroup(JSContextRef ctx)
{
    return (JSContextGroupRef)ctx->g;
}

JSGlobalContextRef JSContextGetGlobalContext(JSContextRef ctx)
{
    return (JSGlobalContextRef)ctx;
}

JSStringRef JSGlobalContextCopyName(JSGlobalContextRef ctx)
{
    return ctx->name ? JSStringRetain(ctx->name) : NULL;
}

void JSGlobalContextSetName(JSGlobalContextRef ctx, JSStringRef name)
{
    JSStringRef old = ctx->name;

    ctx->name = name ? JSStringRetain(name) : NULL;
    if (old)
        JSStringRelease(old);
}

bool JSGlobalContextIsInspectable(JSGlobalContextRef ctx)
{
    return ctx->inspectable;
}

void JSGlobalContextSetInspectable(JSGlobalContextRef ctx, bool inspectable)
{
    ctx->inspectable = inspectable;
}

// evaluation

static JSValue eval_string(PDCtx *c, JSStringRef script, JSValueConst thisv, JSStringRef url, int flags)
{
    size_t n;
    char *src = str_utf8(script, &n);
    char *file = url ? str_utf8(url, NULL) : NULL;
    JSValue r = JS_EvalThis(c->ctx, thisv, src, n, file ? file : "", flags);

    free(src);
    free(file);
    return r;
}

JSValueRef JSEvaluateScript(JSContextRef ctx, JSStringRef script, JSObjectRef thisObject, JSStringRef sourceURL,
                            int startingLineNumber, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    PDGroup *g = c->g;
    JSValue r;
    JSValueRef ref = NULL;

    (void)startingLineNumber;

    pd_lock(g);
    r = eval_string(c, script, thisObject ? to_js(thisObject) : c->global, sourceURL, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r))
        take_exception(c, exception);
    else
        ref = from_js(g, r);

    drain_jobs(c);
    pd_unlock(g);
    return ref;
}

bool JSCheckScriptSyntax(JSContextRef ctx, JSStringRef script, JSStringRef sourceURL, int startingLineNumber,
                         JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    PDGroup *g = c->g;
    JSValue r;
    bool ok;

    (void)startingLineNumber;

    pd_lock(g);
    r = eval_string(c, script, c->global, sourceURL, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    ok = !JS_IsException(r);
    if (ok)
        JS_FreeValue(c->ctx, r);
    else
        take_exception(c, exception);

    pd_unlock(g);
    return ok;
}

void JSGarbageCollect(JSContextRef ctx)
{
    if (!ctx)
        return;

    pd_lock(ctx->g);
    JS_RunGC(ctx->g->rt);
    pd_unlock(ctx->g);
}

// strings

JSStringRef JSStringCreateWithCharacters(const JSChar *chars, size_t numChars)
{
    JSStringRef s = str_alloc(numChars);

    if (numChars)
        memcpy(s->chars, chars, numChars * sizeof(JSChar));

    return s;
}

JSStringRef JSStringCreateWithUTF8CString(const char *string)
{
    return str_from_utf8(string ? string : "", string ? strlen(string) : 0);
}

JSStringRef JSStringRetain(JSStringRef string)
{
    atomic_fetch_add(&string->rc, 1);
    return string;
}

void JSStringRelease(JSStringRef string)
{
    if (string && atomic_fetch_sub(&string->rc, 1) == 1)
        free(string);
}

size_t JSStringGetLength(JSStringRef string)
{
    return string ? string->length : 0;
}

const JSChar *JSStringGetCharactersPtr(JSStringRef string)
{
    return string ? string->chars : NULL;
}

size_t JSStringGetMaximumUTF8CStringSize(JSStringRef string)
{
    return string->length * 3 + 1;
}

size_t JSStringGetUTF8CString(JSStringRef string, char *buffer, size_t bufferSize)
{
    size_t n;

    if (!string || !buffer || !bufferSize)
        return 0;

    n = utf16_to_utf8(string->chars, string->length, buffer, bufferSize - 1, false, NULL);
    buffer[n] = 0;
    return n + 1;
}

bool JSStringIsEqual(JSStringRef a, JSStringRef b)
{
    return a->length == b->length && !memcmp(a->chars, b->chars, a->length * sizeof(JSChar));
}

bool JSStringIsEqualToUTF8CString(JSStringRef a, const char *b)
{
    JSStringRef s = JSStringCreateWithUTF8CString(b);
    bool eq = JSStringIsEqual(a, s);

    JSStringRelease(s);
    return eq;
}

#if defined(__APPLE__)
JSStringRef JSStringCreateWithCFString(CFStringRef string)
{
    CFIndex n = CFStringGetLength(string);
    JSStringRef s = str_alloc(n);

    CFStringGetCharacters(string, CFRangeMake(0, n), (UniChar *)s->chars);
    return s;
}

CFStringRef JSStringCopyCFString(CFAllocatorRef alloc, JSStringRef string)
{
    return CFStringCreateWithCharacters(alloc, (const UniChar *)string->chars, string->length);
}
#endif

// values

JSType JSValueGetType(JSContextRef ctx, JSValueRef value)
{
    JSValue v = to_js(value);

    (void)ctx;

    switch (JS_VALUE_GET_NORM_TAG(v)) {
    case JS_TAG_UNDEFINED:
        return kJSTypeUndefined;
    case JS_TAG_NULL:
        return kJSTypeNull;
    case JS_TAG_BOOL:
        return kJSTypeBoolean;
    case JS_TAG_INT:
    case JS_TAG_FLOAT64:
        return kJSTypeNumber;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
        return kJSTypeString;
    case JS_TAG_SYMBOL:
        return kJSTypeSymbol;
    case JS_TAG_BIG_INT:
    case JS_TAG_SHORT_BIG_INT:
        return kJSTypeBigInt;
    default:
        return kJSTypeObject;
    }
}

bool JSValueIsUndefined(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeUndefined;
}

bool JSValueIsNull(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeNull;
}

bool JSValueIsBoolean(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeBoolean;
}

bool JSValueIsNumber(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeNumber;
}

bool JSValueIsString(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeString;
}

bool JSValueIsSymbol(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeSymbol;
}

bool JSValueIsBigInt(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeBigInt;
}

bool JSValueIsObject(JSContextRef ctx, JSValueRef value)
{
    return JSValueGetType(ctx, value) == kJSTypeObject;
}

bool JSValueIsObjectOfClass(JSContextRef ctx, JSValueRef value, JSClassRef jsClass)
{
    PDObj *o = is_object_ref(value) ? ref_data((JSObjectRef)value) : NULL;

    (void)ctx;
    return o && class_has(o->kind == K_CONSTRUCTOR ? o->ctorClass : o->cls, jsClass);
}

bool JSValueIsArray(JSContextRef ctx, JSValueRef value)
{
    int r;

    pd_lock(ctx->g);
    r = JS_IsArray(ctx->ctx, to_js(value));
    if (r < 0)
        clear_exception((PDCtx *)ctx);

    pd_unlock(ctx->g);
    return r > 0;
}

static JSValue call_helper(PDCtx *c, int h, int argc, JSValueConst *argv)
{
    return JS_Call(c->ctx, c->helpers[h], JS_UNDEFINED, argc, argv);
}

bool JSValueIsDate(JSContextRef ctx, JSValueRef value)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue v = to_js(value), tag;
    const char *s;
    bool r = false;

    if (!JS_IsObject(v))
        return false;

    pd_lock(c->g);
    tag = call_helper(c, H_TAG, 1, &v);
    s = JS_ToCString(c->ctx, tag);
    r = s && !strcmp(s, "[object Date]");
    JS_FreeCString(c->ctx, s);
    JS_FreeValue(c->ctx, tag);
    clear_exception(c);
    pd_unlock(c->g);
    return r;
}

JSTypedArrayType JSValueGetTypedArrayType(JSContextRef ctx, JSValueRef value, JSValueRef *exception)
{
    JSClassID id = JS_GetClassID(to_js(value));

    (void)ctx, (void)exception;

    if (!id)
        return kJSTypedArrayTypeNone;

    if (id == abClass)
        return kJSTypedArrayTypeArrayBuffer;

    for (int i = 0; i < 13; i++) {
        if (taClass[i] && taClass[i] == id)
            return (JSTypedArrayType)i;
    }
    return kJSTypedArrayTypeNone;
}

bool JSValueIsEqual(JSContextRef ctx, JSValueRef a, JSValueRef b, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue args[2] = { to_js(a), to_js(b) }, r;
    bool eq = false;

    pd_lock(c->g);
    r = call_helper(c, H_EQ, 2, args);
    if (JS_IsException(r))
        take_exception(c, exception);
    else
        eq = JS_ToBool(c->ctx, r);

    pd_unlock(c->g);
    return eq;
}

bool JSValueIsStrictEqual(JSContextRef ctx, JSValueRef a, JSValueRef b)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue args[2] = { to_js(a), to_js(b) }, r;
    bool eq;

    pd_lock(c->g);
    r = call_helper(c, H_SEQ, 2, args);
    eq = JS_ToBool(c->ctx, r);
    JS_FreeValue(c->ctx, r);
    pd_unlock(c->g);
    return eq;
}

bool JSValueIsInstanceOfConstructor(JSContextRef ctx, JSValueRef value, JSObjectRef constructor, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    PDObj *o = ref_data(constructor);
    int r = 0;

    pd_lock(c->g);
    for (JSClassRef k = o ? o->cls : NULL; k; k = k->parent) {
        JSValueRef exc = NULL;

        if (!k->def.hasInstance)
            continue;

        r = k->def.hasInstance(c, constructor, value, &exc);
        if (exc) {
            if (exception)
                *exception = exc;

            r = 0;
        }
        pd_unlock(c->g);
        return r;
    }
    if (!JS_IsFunction(c->ctx, to_js(constructor))) {
        pd_unlock(c->g);
        return false;
    }
    r = JS_IsInstanceOf(c->ctx, to_js(value), to_js(constructor));
    if (r < 0)
        take_exception(c, exception);

    pd_unlock(c->g);
    return r > 0;
}

JSValueRef JSValueMakeUndefined(JSContextRef ctx)
{
    (void)ctx;
    return (JSValueRef)REF_UNDEFINED;
}

JSValueRef JSValueMakeNull(JSContextRef ctx)
{
    (void)ctx;
    return (JSValueRef)REF_NULL;
}

JSValueRef JSValueMakeBoolean(JSContextRef ctx, bool boolean)
{
    (void)ctx;
    return (JSValueRef)(boolean ? REF_TRUE : REF_FALSE);
}

JSValueRef JSValueMakeNumber(JSContextRef ctx, double number)
{
    JSValueRef r;

    pd_lock(ctx->g);
    r = from_js(ctx->g, JS_NewFloat64(ctx->ctx, number));
    pd_unlock(ctx->g);
    return r;
}

JSValueRef JSValueMakeString(JSContextRef ctx, JSStringRef string)
{
    JSValueRef r;

    pd_lock(ctx->g);
    r = from_js(ctx->g, str_to_js(ctx->ctx, string));
    pd_unlock(ctx->g);
    return r;
}

JSValueRef JSValueMakeSymbol(JSContextRef ctx, JSStringRef description)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue d = description ? str_to_js(c->ctx, description) : JS_UNDEFINED;
    JSValueRef r;

    pd_lock(c->g);
    r = from_js(c->g, call_helper(c, H_SYMBOL, 1, &d));
    JS_FreeValue(c->ctx, d);
    pd_unlock(c->g);
    return r;
}

JSValueRef JSValueMakeFromJSONString(JSContextRef ctx, JSStringRef string)
{
    PDCtx *c = (PDCtx *)ctx;
    size_t n;
    char *u = str_utf8(string, &n);
    JSValue v;
    JSValueRef r = NULL;

    pd_lock(c->g);
    v = JS_ParseJSON(c->ctx, u, n, "");
    if (JS_IsException(v))
        clear_exception(c);
    else
        r = from_js(c->g, v);

    pd_unlock(c->g);
    free(u);
    return r;
}

JSStringRef JSValueCreateJSONString(JSContextRef ctx, JSValueRef value, unsigned indent, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue space = indent ? JS_NewInt32(c->ctx, indent > 10 ? 10 : indent) : JS_UNDEFINED, r;
    JSStringRef s = NULL;

    pd_lock(c->g);
    r = JS_JSONStringify(c->ctx, to_js(value), JS_UNDEFINED, space);
    if (JS_IsException(r))
        take_exception(c, exception);
    else if (JS_IsString(r))
        s = str_from_js(c->ctx, r);

    JS_FreeValue(c->ctx, r);
    pd_unlock(c->g);
    return s;
}

bool JSValueToBoolean(JSContextRef ctx, JSValueRef value)
{
    bool r;

    pd_lock(ctx->g);
    r = JS_ToBool(ctx->ctx, to_js(value)) > 0;
    pd_unlock(ctx->g);
    return r;
}

// a class's conversion callback, when it has one; NULL otherwise
static JSValueRef convert_object(PDCtx *c, JSValueRef value, JSType type, JSValueRef *exception, bool *handled)
{
    PDObj *o = is_object_ref(value) ? ref_data((JSObjectRef)value) : NULL;

    *handled = false;
    for (JSClassRef k = o ? o->cls : NULL; k; k = k->parent) {
        JSValueRef exc = NULL, r;

        if (!k->def.convertToType)
            continue;

        r = k->def.convertToType(c, (JSObjectRef)value, type, &exc);
        if (exc) {
            if (exception)
                *exception = exc;

            *handled = true;
            return NULL;
        }
        if (r) {
            *handled = true;
            return r;
        }
    }
    return NULL;
}

double JSValueToNumber(JSContextRef ctx, JSValueRef value, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    double d = NAN;
    bool handled;
    JSValueRef conv;

    pd_lock(c->g);
    conv = convert_object(c, value, kJSTypeNumber, exception, &handled);
    if (handled && !conv) {
        pd_unlock(c->g);
        return NAN;
    }
    if (JS_ToFloat64(c->ctx, &d, to_js(conv ? conv : value)) < 0) {
        take_exception(c, exception);
        d = NAN;
    }
    pd_unlock(c->g);
    return d;
}

JSStringRef JSValueToStringCopy(JSContextRef ctx, JSValueRef value, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSStringRef s = NULL;
    bool handled;
    JSValueRef conv;
    JSValue v;

    pd_lock(c->g);
    conv = convert_object(c, value, kJSTypeString, exception, &handled);
    if (handled && !conv) {
        pd_unlock(c->g);
        return NULL;
    }
    v = JS_ToString(c->ctx, to_js(conv ? conv : value));
    if (JS_IsException(v))
        take_exception(c, exception);
    else
        s = str_from_js(c->ctx, v);

    JS_FreeValue(c->ctx, v);
    pd_unlock(c->g);
    return s;
}

JSObjectRef JSValueToObject(JSContextRef ctx, JSValueRef value, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue v = to_js(value), r;
    JSObjectRef o = NULL;

    pd_lock(c->g);
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_ThrowTypeError(c->ctx, "%s is not an object", JS_IsNull(v) ? "null" : "undefined");
        take_exception(c, exception);
    } else {
        r = call_helper(c, H_OBJECT, 1, &v);
        if (JS_IsException(r))
            take_exception(c, exception);
        else
            o = (JSObjectRef)from_js(c->g, r);
    }
    pd_unlock(c->g);
    return o;
}

// protection, a count per ref in an open addressed table; slot ref 1 marks a deleted entry
static PDProt *prot_find(PDGroup *g, uintptr_t ref, bool insert)
{
    PDProt *tomb = NULL;
    size_t mask, i;

    if (insert && (g->nprot + 1) * 2 > g->capprot) {
        PDProt *old = g->prot;
        size_t oldcap = g->capprot;

        g->capprot = oldcap ? oldcap * 2 : 64;
        g->prot = calloc(g->capprot, sizeof(PDProt));
        g->nprot = 0;
        for (size_t j = 0; j < oldcap; j++) {
            if (old[j].ref > 1) {
                *prot_find(g, old[j].ref, true) = old[j];
                g->nprot++;
            }
        }
        free(old);
    }
    if (!g->capprot)
        return NULL;

    mask = g->capprot - 1;
    for (i = (ref >> 3) * 0x9e3779b97f4a7c15ull & mask;; i = (i + 1) & mask) {
        PDProt *p = &g->prot[i];

        if (p->ref == ref)
            return p;

        if (p->ref == 1 && !tomb)
            tomb = p;

        if (!p->ref) {
            if (!insert)
                return NULL;

            return tomb ? tomb : p;
        }
    }
}

void JSValueProtect(JSContextRef ctx, JSValueRef value)
{
    uintptr_t r = (uintptr_t)value;
    PDGroup *g;
    PDProt *p;

    if (!ctx || !r || (r & 1))
        return;

    g = ctx->g;
    pd_lock(g);
    p = prot_find(g, r, true);
    if (p->ref != r) {
        p->ref = r, p->count = 0;
        g->nprot++;
        if ((r & 7) != REF_BOX)
            JS_DupValue(ctx->ctx, to_js(value));
    }
    p->count++;
    if ((r & 7) == REF_BOX)
        ((PDBox *)(r & ~(uintptr_t)7))->protect++;

    pd_unlock(g);
}

void JSValueUnprotect(JSContextRef ctx, JSValueRef value)
{
    uintptr_t r = (uintptr_t)value;
    PDGroup *g;
    PDProt *p;

    if (!ctx || !r || (r & 1))
        return;

    g = ctx->g;
    pd_lock(g);
    p = prot_find(g, r, false);
    if (p && p->ref == r && --p->count == 0) {
        p->ref = 1;
        g->nprot--;
        if ((r & 7) == REF_BOX) {
            PDBox *b = (PDBox *)(r & ~(uintptr_t)7);

            if (--b->protect == 0 && !b->scoped)
                free_box(g->rt, b);
        } else {
            JS_FreeValue(ctx->ctx, to_js(value));
        }
    } else if (p && p->ref == r && (r & 7) == REF_BOX) {
        ((PDBox *)(r & ~(uintptr_t)7))->protect--;
    }
    pd_unlock(g);
}

// objects

JSObjectRef JSObjectMake(JSContextRef ctx, JSClassRef jsClass, void *data)
{
    PDCtx *c = (PDCtx *)ctx;
    JSObjectRef r = NULL;
    JSValue v, proto;
    PDObj *o;

    pd_lock(c->g);
    if (!jsClass) {
        r = (JSObjectRef)from_js(c->g, JS_NewObject(c->ctx));
        pd_unlock(c->g);
        return r;
    }
    o = xrealloc(NULL, sizeof(PDObj));
    memset(o, 0, sizeof(*o));
    o->cls = JSClassRetain(jsClass);
    o->priv = data;
    proto = class_prototype(c, jsClass);
    if (JS_IsUndefined(proto))
        proto = JS_GetClassProto(c->ctx, 1), JS_FreeValue(c->ctx, proto);

    v = new_callback_object(c, proto, class_callable(jsClass), o);
    if (JS_IsException(v)) {
        clear_exception(c);
    } else {
        if (class_construct(jsClass))
            JS_SetConstructorBit(c->ctx, v, true);

        r = (JSObjectRef)from_js(c->g, v);
        class_initialize(c, jsClass, r);
    }
    pd_unlock(c->g);
    return r;
}

JSObjectRef JSObjectMakeFunctionWithCallback(JSContextRef ctx, JSStringRef name, JSObjectCallAsFunctionCallback callAsFunction)
{
    PDCtx *c = (PDCtx *)ctx;
    char *n = name ? str_utf8(name, NULL) : NULL;
    JSValue f;
    JSObjectRef r = NULL;

    pd_lock(c->g);
    f = make_static_function(c, n ? n : "anonymous", callAsFunction);
    if (JS_IsException(f))
        clear_exception(c);
    else
        r = (JSObjectRef)from_js(c->g, f);

    pd_unlock(c->g);
    free(n);
    return r;
}

JSObjectRef JSObjectMakeConstructor(JSContextRef ctx, JSClassRef jsClass, JSObjectCallAsConstructorCallback callAsConstructor)
{
    PDCtx *c = (PDCtx *)ctx;
    PDObj *o = xrealloc(NULL, sizeof(PDObj));
    JSValue f, proto;
    JSObjectRef r = NULL;

    memset(o, 0, sizeof(*o));
    o->kind = K_CONSTRUCTOR;
    o->ctor = callAsConstructor;
    o->ctorClass = JSClassRetain(jsClass);
    pd_lock(c->g);
    f = new_callback_object(c, c->fproto, true, o);
    if (JS_IsException(f)) {
        clear_exception(c);
        pd_unlock(c->g);
        return NULL;
    }
    JS_SetConstructorBit(c->ctx, f, true);
    proto = class_prototype(c, jsClass);
    if (JS_IsUndefined(proto))
        proto = JS_GetClassProto(c->ctx, 1), JS_FreeValue(c->ctx, proto);

    JS_DefinePropertyValueStr(c->ctx, f, "prototype", JS_DupValue(c->ctx, proto), 0);
    r = (JSObjectRef)from_js(c->g, f);
    pd_unlock(c->g);
    return r;
}

static JSValue args_array(PDCtx *c, size_t argc, const JSValueRef argv[])
{
    JSValue a = JS_NewArray(c->ctx);

    for (size_t i = 0; i < argc; i++)
        JS_SetPropertyUint32(c->ctx, a, i, dup_js(c->ctx, argv[i]));

    return a;
}

static JSObjectRef make_with_helper(JSContextRef ctx, int h, size_t argc, const JSValueRef argv[], JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue a, r;
    JSObjectRef o = NULL;

    pd_lock(c->g);
    a = args_array(c, argc, argv);
    r = call_helper(c, h, 1, &a);
    JS_FreeValue(c->ctx, a);
    if (JS_IsException(r))
        take_exception(c, exception);
    else
        o = (JSObjectRef)from_js(c->g, r);

    pd_unlock(c->g);
    return o;
}

JSObjectRef JSObjectMakeArray(JSContextRef ctx, size_t argumentCount, const JSValueRef arguments[], JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSObjectRef o;

    (void)exception;

    pd_lock(c->g);
    o = (JSObjectRef)from_js(c->g, args_array(c, argumentCount, arguments));
    pd_unlock(c->g);
    return o;
}

JSObjectRef JSObjectMakeDate(JSContextRef ctx, size_t argumentCount, const JSValueRef arguments[], JSValueRef *exception)
{
    return make_with_helper(ctx, H_DATE, argumentCount, arguments, exception);
}

JSObjectRef JSObjectMakeError(JSContextRef ctx, size_t argumentCount, const JSValueRef arguments[], JSValueRef *exception)
{
    return make_with_helper(ctx, H_ERROR, argumentCount, arguments, exception);
}

JSObjectRef JSObjectMakeRegExp(JSContextRef ctx, size_t argumentCount, const JSValueRef arguments[], JSValueRef *exception)
{
    return make_with_helper(ctx, H_REGEXP, argumentCount, arguments, exception);
}

JSObjectRef JSObjectMakeDeferredPromise(JSContextRef ctx, JSObjectRef *resolve, JSObjectRef *reject, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue r;
    JSObjectRef p = NULL;

    pd_lock(c->g);
    r = call_helper(c, H_DEFERRED, 0, NULL);
    if (JS_IsException(r)) {
        take_exception(c, exception);
    } else {
        p = (JSObjectRef)from_js(c->g, JS_GetPropertyStr(c->ctx, r, "p"));
        if (resolve)
            *resolve = (JSObjectRef)from_js(c->g, JS_GetPropertyStr(c->ctx, r, "a"));

        if (reject)
            *reject = (JSObjectRef)from_js(c->g, JS_GetPropertyStr(c->ctx, r, "b"));

        JS_FreeValue(c->ctx, r);
    }
    pd_unlock(c->g);
    return p;
}

JSObjectRef JSObjectMakeFunction(JSContextRef ctx, JSStringRef name, unsigned parameterCount, const JSStringRef parameterNames[],
                                 JSStringRef body, JSStringRef sourceURL, int startingLineNumber, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    char *n = name ? str_utf8(name, NULL) : strdup("anonymous");
    char *b = str_utf8(body, NULL);
    char *file = sourceURL ? str_utf8(sourceURL, NULL) : NULL;
    size_t cap = strlen(n) + strlen(b) + 64, len;
    char *src;
    JSValue r;
    JSObjectRef o = NULL;

    (void)startingLineNumber;

    for (unsigned i = 0; i < parameterCount; i++)
        cap += parameterNames[i]->length * 3 + 2;

    src = xrealloc(NULL, cap);
    len = snprintf(src, cap, "(function %s(", n);
    for (unsigned i = 0; i < parameterCount; i++) {
        char *p = str_utf8(parameterNames[i], NULL);

        len += snprintf(src + len, cap - len, "%s%s", i ? "," : "", p);
        free(p);
    }
    len += snprintf(src + len, cap - len, ") {\n%s\n})", b);
    pd_lock(c->g);
    r = JS_Eval(c->ctx, src, len, file ? file : "", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r))
        take_exception(c, exception);
    else
        o = (JSObjectRef)from_js(c->g, r);

    pd_unlock(c->g);
    free(src), free(n), free(b), free(file);
    return o;
}

// the hidden class carrier stands in for the global object's own prototype
static JSValue proto_holder(PDCtx *c, JSObjectRef object)
{
    PDObj *o = global_data((void *)object);

    if (o && JS_VALUE_GET_PTR(c->global) == (void *)object && JS_IsObject(c->proxy))
        return c->proxy;

    return to_js(object);
}

JSValueRef JSObjectGetPrototype(JSContextRef ctx, JSObjectRef object)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValueRef r;

    pd_lock(c->g);
    r = from_js(c->g, JS_GetPrototype(c->ctx, proto_holder(c, object)));
    pd_unlock(c->g);
    return r;
}

void JSObjectSetPrototype(JSContextRef ctx, JSObjectRef object, JSValueRef value)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue v = to_js(value);

    if (!JS_IsObject(v) && !JS_IsNull(v))
        return;

    pd_lock(c->g);
    if (JS_SetPrototype(c->ctx, proto_holder(c, object), v) < 0)
        clear_exception(c);

    pd_unlock(c->g);
}

bool JSObjectHasProperty(JSContextRef ctx, JSObjectRef object, JSStringRef propertyName)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    int r;

    pd_lock(c->g);
    a = str_atom(c->ctx, propertyName);
    r = JS_HasProperty(c->ctx, to_js(object), a);
    if (r < 0)
        clear_exception(c);

    JS_FreeAtom(c->ctx, a);
    pd_unlock(c->g);
    return r > 0;
}

static JSValueRef get_atom(PDCtx *c, JSObjectRef object, JSAtom a, JSValueRef *exception)
{
    JSValue v = JS_GetProperty(c->ctx, to_js(object), a);

    if (JS_IsException(v)) {
        take_exception(c, exception);
        return NULL;
    }
    return from_js(c->g, v);
}

static void set_atom(PDCtx *c, JSObjectRef object, JSAtom a, JSValueRef value, JSPropertyAttributes attributes,
                     JSValueRef *exception)
{
    JSValue o = to_js(object);
    int r;

    if (attributes && JS_HasProperty(c->ctx, o, a) == 0)
        r = JS_DefinePropertyValue(c->ctx, o, a, dup_js(c->ctx, value), prop_flags(attributes));
    else
        r = JS_SetPropertyInternal(c->ctx, o, a, dup_js(c->ctx, value), o, 0);

    if (r < 0)
        take_exception(c, exception);
}

static bool delete_atom(PDCtx *c, JSObjectRef object, JSAtom a, JSValueRef *exception)
{
    int r = JS_DeleteProperty(c->ctx, to_js(object), a, 0);

    if (r < 0)
        take_exception(c, exception);

    return r > 0;
}

JSValueRef JSObjectGetProperty(JSContextRef ctx, JSObjectRef object, JSStringRef propertyName, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    JSValueRef r;

    pd_lock(c->g);
    a = str_atom(c->ctx, propertyName);
    r = get_atom(c, object, a, exception);
    JS_FreeAtom(c->ctx, a);
    pd_unlock(c->g);
    return r;
}

void JSObjectSetProperty(JSContextRef ctx, JSObjectRef object, JSStringRef propertyName, JSValueRef value,
                         JSPropertyAttributes attributes, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;

    pd_lock(c->g);
    a = str_atom(c->ctx, propertyName);
    set_atom(c, object, a, value, attributes, exception);
    JS_FreeAtom(c->ctx, a);
    pd_unlock(c->g);
}

bool JSObjectDeleteProperty(JSContextRef ctx, JSObjectRef object, JSStringRef propertyName, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    bool r;

    pd_lock(c->g);
    a = str_atom(c->ctx, propertyName);
    r = delete_atom(c, object, a, exception);
    JS_FreeAtom(c->ctx, a);
    pd_unlock(c->g);
    return r;
}

static JSAtom key_atom(PDCtx *c, JSValueRef key, JSValueRef *exception)
{
    JSAtom a = JS_ValueToAtom(c->ctx, to_js(key));

    if (a == JS_ATOM_NULL)
        take_exception(c, exception);

    return a;
}

bool JSObjectHasPropertyForKey(JSContextRef ctx, JSObjectRef object, JSValueRef propertyKey, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    int r = 0;

    pd_lock(c->g);
    a = key_atom(c, propertyKey, exception);
    if (a != JS_ATOM_NULL) {
        r = JS_HasProperty(c->ctx, to_js(object), a);
        if (r < 0)
            take_exception(c, exception);

        JS_FreeAtom(c->ctx, a);
    }
    pd_unlock(c->g);
    return r > 0;
}

JSValueRef JSObjectGetPropertyForKey(JSContextRef ctx, JSObjectRef object, JSValueRef propertyKey, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    JSValueRef r = NULL;

    pd_lock(c->g);
    a = key_atom(c, propertyKey, exception);
    if (a != JS_ATOM_NULL) {
        r = get_atom(c, object, a, exception);
        JS_FreeAtom(c->ctx, a);
    }
    pd_unlock(c->g);
    return r;
}

void JSObjectSetPropertyForKey(JSContextRef ctx, JSObjectRef object, JSValueRef propertyKey, JSValueRef value,
                               JSPropertyAttributes attributes, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;

    pd_lock(c->g);
    a = key_atom(c, propertyKey, exception);
    if (a != JS_ATOM_NULL) {
        set_atom(c, object, a, value, attributes, exception);
        JS_FreeAtom(c->ctx, a);
    }
    pd_unlock(c->g);
}

bool JSObjectDeletePropertyForKey(JSContextRef ctx, JSObjectRef object, JSValueRef propertyKey, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    bool r = false;

    pd_lock(c->g);
    a = key_atom(c, propertyKey, exception);
    if (a != JS_ATOM_NULL) {
        r = delete_atom(c, object, a, exception);
        JS_FreeAtom(c->ctx, a);
    }
    pd_unlock(c->g);
    return r;
}

JSValueRef JSObjectGetPropertyAtIndex(JSContextRef ctx, JSObjectRef object, unsigned propertyIndex, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;
    JSValueRef r;

    pd_lock(c->g);
    a = JS_NewAtomUInt32(c->ctx, propertyIndex);
    r = get_atom(c, object, a, exception);
    JS_FreeAtom(c->ctx, a);
    pd_unlock(c->g);
    return r;
}

void JSObjectSetPropertyAtIndex(JSContextRef ctx, JSObjectRef object, unsigned propertyIndex, JSValueRef value,
                                JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSAtom a;

    pd_lock(c->g);
    a = JS_NewAtomUInt32(c->ctx, propertyIndex);
    set_atom(c, object, a, value, 0, exception);
    JS_FreeAtom(c->ctx, a);
    pd_unlock(c->g);
}

void *JSObjectGetPrivate(JSObjectRef object)
{
    PDObj *o = ref_data(object);

    return o && o->kind == K_CLASS ? o->priv : NULL;
}

bool JSObjectSetPrivate(JSObjectRef object, void *data)
{
    PDObj *o = ref_data(object);

    if (!o || o->kind != K_CLASS)
        return false;

    o->priv = data;
    return true;
}

bool JSObjectIsFunction(JSContextRef ctx, JSObjectRef object)
{
    return is_object_ref(object) && JS_IsFunction(ctx->ctx, to_js(object));
}

bool JSObjectIsConstructor(JSContextRef ctx, JSObjectRef object)
{
    return is_object_ref(object) && JS_IsConstructor(ctx->ctx, to_js(object));
}

JSValueRef JSObjectCallAsFunction(JSContextRef ctx, JSObjectRef object, JSObjectRef thisObject, size_t argumentCount,
                                  const JSValueRef arguments[], JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue *argv, r;
    JSValueRef ref = NULL;

    if (!JSObjectIsFunction(ctx, object))
        return NULL;

    argv = xrealloc(NULL, (argumentCount + 1) * sizeof(JSValue));
    for (size_t i = 0; i < argumentCount; i++)
        argv[i] = to_js(arguments[i]);

    pd_lock(c->g);
    r = JS_Call(c->ctx, to_js(object), thisObject ? to_js(thisObject) : c->global, argumentCount, argv);
    if (JS_IsException(r))
        take_exception(c, exception);
    else
        ref = from_js(c->g, r);

    drain_jobs(c);
    pd_unlock(c->g);
    free(argv);
    return ref;
}

JSObjectRef JSObjectCallAsConstructor(JSContextRef ctx, JSObjectRef object, size_t argumentCount, const JSValueRef arguments[],
                                      JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue *argv, r;
    JSObjectRef ref = NULL;

    if (!JSObjectIsConstructor(ctx, object))
        return NULL;

    argv = xrealloc(NULL, (argumentCount + 1) * sizeof(JSValue));
    for (size_t i = 0; i < argumentCount; i++)
        argv[i] = to_js(arguments[i]);

    pd_lock(c->g);
    r = JS_CallConstructor(c->ctx, to_js(object), argumentCount, argv);
    if (JS_IsException(r))
        take_exception(c, exception);
    else if (JS_IsObject(r))
        ref = (JSObjectRef)from_js(c->g, r);
    else
        JS_FreeValue(c->ctx, r);

    drain_jobs(c);
    pd_unlock(c->g);
    free(argv);
    return ref;
}

// property names

JSPropertyNameArrayRef JSObjectCopyPropertyNames(JSContextRef ctx, JSObjectRef object)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue o = to_js(object), list;
    JSPropertyNameArrayRef a;
    uint32_t n = 0;
    int64_t len = 0;

    pd_lock(c->g);
    list = call_helper(c, H_NAMES, 1, &o);
    if (JS_IsException(list)) {
        clear_exception(c);
        list = JS_NewArray(c->ctx);
    }
    JSValue lv = JS_GetPropertyStr(c->ctx, list, "length");

    JS_ToInt64(c->ctx, &len, lv);
    JS_FreeValue(c->ctx, lv);
    a = xrealloc(NULL, sizeof(struct OpaqueJSPropertyNameArray) + (len + 1) * sizeof(JSStringRef));
    atomic_init(&a->rc, 1);
    for (int64_t i = 0; i < len; i++) {
        JSValue s = JS_GetPropertyUint32(c->ctx, list, i);
        JSStringRef str = str_from_js(c->ctx, s);

        JS_FreeValue(c->ctx, s);
        if (str)
            a->names[n++] = str;
        else
            clear_exception(c);
    }
    a->count = n;
    JS_FreeValue(c->ctx, list);
    pd_unlock(c->g);
    return a;
}

JSPropertyNameArrayRef JSPropertyNameArrayRetain(JSPropertyNameArrayRef array)
{
    atomic_fetch_add(&array->rc, 1);
    return array;
}

void JSPropertyNameArrayRelease(JSPropertyNameArrayRef array)
{
    if (!array || atomic_fetch_sub(&array->rc, 1) != 1)
        return;

    for (size_t i = 0; i < array->count; i++)
        JSStringRelease(array->names[i]);

    free(array);
}

size_t JSPropertyNameArrayGetCount(JSPropertyNameArrayRef array)
{
    return array->count;
}

JSStringRef JSPropertyNameArrayGetNameAtIndex(JSPropertyNameArrayRef array, size_t index)
{
    return index < array->count ? array->names[index] : NULL;
}

void JSPropertyNameAccumulatorAddName(JSPropertyNameAccumulatorRef accumulator, JSStringRef propertyName)
{
    if (accumulator->count == accumulator->cap) {
        accumulator->cap = accumulator->cap ? accumulator->cap * 2 : 8;
        accumulator->names = xrealloc(accumulator->names, accumulator->cap * sizeof(JSStringRef));
    }
    accumulator->names[accumulator->count++] = JSStringRetain(propertyName);
}

// typed arrays

static const int qjsTypedArray[] = { JS_TYPED_ARRAY_INT8,   JS_TYPED_ARRAY_INT16,     JS_TYPED_ARRAY_INT32,
                                     JS_TYPED_ARRAY_UINT8,  JS_TYPED_ARRAY_UINT8C,    JS_TYPED_ARRAY_UINT16,
                                     JS_TYPED_ARRAY_UINT32, JS_TYPED_ARRAY_FLOAT32,   JS_TYPED_ARRAY_FLOAT64,
                                     -1,                    -1,                       JS_TYPED_ARRAY_BIG_INT64,
                                     JS_TYPED_ARRAY_BIG_UINT64 };
static const unsigned elementSize[] = { 1, 2, 4, 1, 1, 2, 4, 4, 8, 1, 1, 8, 8 };

typedef struct PDDealloc {
    JSTypedArrayBytesDeallocator fn;
    void *context;
} PDDealloc;

static void free_bytes(JSRuntime *rt, void *opaque, void *ptr)
{
    PDDealloc *d = opaque;

    (void)rt;

    if (d) {
        if (d->fn)
            d->fn(ptr, d->context);

        free(d);
    }
}

static bool valid_type(JSTypedArrayType t)
{
    return (unsigned)t < 13 && qjsTypedArray[t] >= 0;
}

static JSObjectRef new_typed(PDCtx *c, JSTypedArrayType type, int argc, JSValue *argv, JSValueRef *exception)
{
    JSValue r = JS_NewTypedArray(c->ctx, argc, argv, qjsTypedArray[type]);

    if (JS_IsException(r)) {
        take_exception(c, exception);
        return NULL;
    }
    return (JSObjectRef)from_js(c->g, r);
}

static JSValue new_buffer(PDCtx *c, void *bytes, size_t len, JSTypedArrayBytesDeallocator fn, void *context)
{
    PDDealloc *d = xrealloc(NULL, sizeof(PDDealloc));

    d->fn = fn, d->context = context;
    return JS_NewArrayBuffer(c->ctx, bytes, len, free_bytes, d, false);
}

JSObjectRef JSObjectMakeTypedArray(JSContextRef ctx, JSTypedArrayType arrayType, size_t length, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue len;
    JSObjectRef r;

    if (!valid_type(arrayType))
        return NULL;

    pd_lock(c->g);
    len = JS_NewInt64(c->ctx, length);
    r = new_typed(c, arrayType, 1, &len, exception);
    pd_unlock(c->g);
    return r;
}

JSObjectRef JSObjectMakeTypedArrayWithBytesNoCopy(JSContextRef ctx, JSTypedArrayType arrayType, void *bytes, size_t byteLength,
                                                  JSTypedArrayBytesDeallocator bytesDeallocator, void *deallocatorContext,
                                                  JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue args[3];
    JSObjectRef r;

    if (!valid_type(arrayType))
        return NULL;

    pd_lock(c->g);
    args[0] = new_buffer(c, bytes, byteLength, bytesDeallocator, deallocatorContext);
    args[1] = JS_NewInt32(c->ctx, 0);
    args[2] = JS_NewInt64(c->ctx, byteLength / elementSize[arrayType]);
    r = new_typed(c, arrayType, 3, args, exception);
    JS_FreeValue(c->ctx, args[0]);
    pd_unlock(c->g);
    return r;
}

JSObjectRef JSObjectMakeTypedArrayWithArrayBuffer(JSContextRef ctx, JSTypedArrayType arrayType, JSObjectRef buffer,
                                                  JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue b = to_js(buffer);
    JSObjectRef r;

    if (!valid_type(arrayType))
        return NULL;

    pd_lock(c->g);
    r = new_typed(c, arrayType, 1, &b, exception);
    pd_unlock(c->g);
    return r;
}

JSObjectRef JSObjectMakeTypedArrayWithArrayBufferAndOffset(JSContextRef ctx, JSTypedArrayType arrayType, JSObjectRef buffer,
                                                           size_t byteOffset, size_t length, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue args[3];
    JSObjectRef r;

    if (!valid_type(arrayType))
        return NULL;

    pd_lock(c->g);
    args[0] = to_js(buffer);
    args[1] = JS_NewInt64(c->ctx, byteOffset);
    args[2] = JS_NewInt64(c->ctx, length);
    r = new_typed(c, arrayType, 3, args, exception);
    pd_unlock(c->g);
    return r;
}

// a typed array's buffer, offset and length, false when the object is not one
static bool typed_info(PDCtx *c, JSObjectRef object, JSValue *buf, size_t *off, size_t *len, size_t *bpe)
{
    JSTypedArrayType t = JSValueGetTypedArrayType(c, object, NULL);

    if (t == kJSTypedArrayTypeNone || t == kJSTypedArrayTypeArrayBuffer)
        return false;

    *buf = JS_GetTypedArrayBuffer(c->ctx, to_js(object), off, len, bpe);
    if (JS_IsException(*buf)) {
        clear_exception(c);
        return false;
    }
    return true;
}

void *JSObjectGetTypedArrayBytesPtr(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue buf;
    size_t off, len, bpe, size;
    uint8_t *p = NULL;

    (void)exception;

    pd_lock(c->g);
    // the start of the whole buffer, the view's offset not applied, as on the reference system
    if (typed_info(c, object, &buf, &off, &len, &bpe)) {
        p = JS_GetArrayBuffer(c->ctx, &size, buf);
        if (!p)
            clear_exception(c);

        JS_FreeValue(c->ctx, buf);
    }
    pd_unlock(c->g);
    return p;
}

static size_t typed_field(JSContextRef ctx, JSObjectRef object, int which)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue buf;
    size_t off = 0, len = 0, bpe = 1, r = 0;

    pd_lock(c->g);
    if (typed_info(c, object, &buf, &off, &len, &bpe)) {
        r = which == 0 ? len / (bpe ? bpe : 1) : which == 1 ? len : off;
        JS_FreeValue(c->ctx, buf);
    }
    pd_unlock(c->g);
    return r;
}

size_t JSObjectGetTypedArrayLength(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    (void)exception;
    return typed_field(ctx, object, 0);
}

size_t JSObjectGetTypedArrayByteLength(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    (void)exception;
    return typed_field(ctx, object, 1);
}

size_t JSObjectGetTypedArrayByteOffset(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    (void)exception;
    return typed_field(ctx, object, 2);
}

JSObjectRef JSObjectGetTypedArrayBuffer(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue buf;
    size_t off, len, bpe;
    JSObjectRef r = NULL;

    (void)exception;

    pd_lock(c->g);
    if (typed_info(c, object, &buf, &off, &len, &bpe))
        r = (JSObjectRef)from_js(c->g, buf);

    pd_unlock(c->g);
    return r;
}

JSObjectRef JSObjectMakeArrayBufferWithBytesNoCopy(JSContextRef ctx, void *bytes, size_t byteLength,
                                                   JSTypedArrayBytesDeallocator bytesDeallocator, void *deallocatorContext,
                                                   JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    JSValue b;
    JSObjectRef r = NULL;

    pd_lock(c->g);
    b = new_buffer(c, bytes, byteLength, bytesDeallocator, deallocatorContext);
    if (JS_IsException(b))
        take_exception(c, exception);
    else
        r = (JSObjectRef)from_js(c->g, b);

    pd_unlock(c->g);
    return r;
}

void *JSObjectGetArrayBufferBytesPtr(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    size_t size;
    uint8_t *p;

    (void)exception;

    if (JSValueGetTypedArrayType(ctx, object, NULL) != kJSTypedArrayTypeArrayBuffer)
        return NULL;

    pd_lock(c->g);
    p = JS_GetArrayBuffer(c->ctx, &size, to_js(object));
    if (!p)
        clear_exception(c);

    pd_unlock(c->g);
    return p;
}

size_t JSObjectGetArrayBufferByteLength(JSContextRef ctx, JSObjectRef object, JSValueRef *exception)
{
    PDCtx *c = (PDCtx *)ctx;
    size_t size = 0;

    (void)exception;

    if (JSValueGetTypedArrayType(ctx, object, NULL) != kJSTypedArrayTypeArrayBuffer)
        return 0;

    pd_lock(c->g);
    if (!JS_GetArrayBuffer(c->ctx, &size, to_js(object))) {
        clear_exception(c);
        size = 0;
    }
    pd_unlock(c->g);
    return size;
}
