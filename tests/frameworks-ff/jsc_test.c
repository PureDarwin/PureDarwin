// jsc_test.c - the script engine C interface, output compared line by line with the reference system
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <JavaScriptCore/JavaScriptCore.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static JSGlobalContextRef gctx;
static int finalized, initialized;

static char *cstr(JSStringRef s)
{
    size_t n = JSStringGetMaximumUTF8CStringSize(s);
    char *b = malloc(n);

    JSStringGetUTF8CString(s, b, n);
    return b;
}

static void show(const char *label, JSContextRef ctx, JSValueRef v)
{
    JSStringRef s;
    char *c;

    if (!v) {
        printf("%s: (null)\n", label);
        return;
    }
    s = JSValueToStringCopy(ctx, v, NULL);
    c = s ? cstr(s) : strdup("?");
    printf("%s: type %d %s\n", label, JSValueGetType(ctx, v), c);
    free(c);
    if (s)
        JSStringRelease(s);
}

static void show_exc(const char *label, JSContextRef ctx, JSValueRef exc)
{
    JSStringRef n = JSStringCreateWithUTF8CString("name");
    JSValueRef v;

    if (!exc || !JSValueIsObject(ctx, exc)) {
        show(label, ctx, exc);
        JSStringRelease(n);
        return;
    }
    v = JSObjectGetProperty(ctx, (JSObjectRef)exc, n, NULL);
    show(label, ctx, v);
    JSStringRelease(n);
}

static JSValueRef eval(JSContextRef ctx, const char *src, JSValueRef *exc)
{
    JSStringRef s = JSStringCreateWithUTF8CString(src);
    JSValueRef r = JSEvaluateScript(ctx, s, NULL, NULL, 1, exc);

    JSStringRelease(s);
    return r;
}

static void run(const char *src)
{
    JSValueRef exc = NULL;
    JSValueRef r = eval(gctx, src, &exc);

    if (exc)
        show_exc(src, gctx, exc);
    else
        show(src, gctx, r);
}

// class callbacks

static void obj_init(JSContextRef ctx, JSObjectRef o)
{
    (void)ctx, (void)o;
    initialized++;
}

static void obj_final(JSObjectRef o)
{
    (void)o;
    finalized++;
}

static JSValueRef get_count(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef *exc)
{
    int *p = JSObjectGetPrivate(o);

    (void)name, (void)exc;
    return JSValueMakeNumber(ctx, p ? *p : -1);
}

static bool set_count(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef v, JSValueRef *exc)
{
    int *p = JSObjectGetPrivate(o);

    (void)name;
    if (p)
        *p = (int)JSValueToNumber(ctx, v, exc);

    return true;
}

static JSValueRef get_fixed(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef *exc)
{
    (void)o, (void)name, (void)exc;
    return JSValueMakeNumber(ctx, 42);
}

static JSValueRef fn_add(JSContextRef ctx, JSObjectRef f, JSObjectRef self, size_t argc, const JSValueRef argv[],
                         JSValueRef *exc)
{
    int *p = JSObjectGetPrivate(self);
    double d = argc ? JSValueToNumber(ctx, argv[0], exc) : 1;

    (void)f;
    if (p)
        *p += (int)d;

    return JSValueMakeNumber(ctx, p ? *p : -1);
}

static JSValueRef fn_throw(JSContextRef ctx, JSObjectRef f, JSObjectRef self, size_t argc, const JSValueRef argv[],
                           JSValueRef *exc)
{
    JSStringRef m = JSStringCreateWithUTF8CString("from native");
    JSValueRef a = JSValueMakeString(ctx, m);

    (void)f, (void)self, (void)argc, (void)argv;
    *exc = JSObjectMakeError(ctx, 1, &a, NULL);
    JSStringRelease(m);
    return NULL;
}

static JSValueRef dyn_get(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef *exc)
{
    (void)o, (void)exc;
    if (JSStringIsEqualToUTF8CString(name, "magic"))
        return JSValueMakeString(ctx, name);

    return NULL;
}

static bool dyn_set(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef v, JSValueRef *exc)
{
    (void)ctx, (void)o, (void)v, (void)exc;
    return JSStringIsEqualToUTF8CString(name, "swallowed");
}

static bool dyn_delete(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef *exc)
{
    (void)ctx, (void)o, (void)exc;
    return JSStringIsEqualToUTF8CString(name, "magic");
}

static void dyn_names(JSContextRef ctx, JSObjectRef o, JSPropertyNameAccumulatorRef acc)
{
    JSStringRef s = JSStringCreateWithUTF8CString("magic");

    (void)ctx, (void)o;
    JSPropertyNameAccumulatorAddName(acc, s);
    JSStringRelease(s);
}

static JSValueRef call_me(JSContextRef ctx, JSObjectRef f, JSObjectRef self, size_t argc, const JSValueRef argv[],
                          JSValueRef *exc)
{
    (void)f, (void)argv, (void)exc;
    printf("callable: argc %zu this-is-global %d\n", argc, self == JSContextGetGlobalObject(ctx));
    return JSValueMakeNumber(ctx, argc * 10);
}

static JSObjectRef construct_me(JSContextRef ctx, JSObjectRef f, size_t argc, const JSValueRef argv[], JSValueRef *exc)
{
    JSObjectRef o = JSObjectMake(ctx, NULL, NULL);
    JSStringRef n = JSStringCreateWithUTF8CString("args");

    (void)f, (void)argv;
    JSObjectSetProperty(ctx, o, n, JSValueMakeNumber(ctx, argc), 0, exc);
    JSStringRelease(n);
    return o;
}

static bool has_instance(JSContextRef ctx, JSObjectRef c, JSValueRef v, JSValueRef *exc)
{
    (void)c, (void)exc;
    return JSValueIsNumber(ctx, v);
}

static JSValueRef this_fn(JSContextRef ctx, JSObjectRef f, JSObjectRef self, size_t argc, const JSValueRef argv[],
                          JSValueRef *exc)
{
    (void)f, (void)argc, (void)argv, (void)exc;
    printf("this_fn: global %d object %d\n", self == JSContextGetGlobalObject(ctx), JSValueIsObject(ctx, self));
    return self;
}

static JSValueRef global_get(JSContextRef ctx, JSObjectRef o, JSStringRef name, JSValueRef *exc)
{
    (void)o, (void)exc;
    if (JSStringIsEqualToUTF8CString(name, "nativeGlobal"))
        return JSValueMakeNumber(ctx, 7);

    return NULL;
}

static int dealloc_calls;

static void dealloc(void *bytes, void *context)
{
    (void)bytes, (void)context;
    dealloc_calls++;
}

static void print_names(const char *label, JSContextRef ctx, JSObjectRef o)
{
    JSPropertyNameArrayRef a = JSObjectCopyPropertyNames(ctx, o);
    size_t n = JSPropertyNameArrayGetCount(a);

    printf("%s: %zu [", label, n);
    for (size_t i = 0; i < n; i++) {
        char *c = cstr(JSPropertyNameArrayGetNameAtIndex(a, i));

        printf("%s%s", i ? " " : "", c);
        free(c);
    }
    printf("]\n");
    JSPropertyNameArrayRelease(a);
}

static void test_strings(void)
{
    static const JSChar chars[] = { 'h', 0xe9, 0x4e16, 0xd83d, 0xde00, 0 };
    JSStringRef a = JSStringCreateWithUTF8CString("h\xc3\xa9\xe4\xb8\x96\xf0\x9f\x98\x80");
    JSStringRef b = JSStringCreateWithCharacters(chars, 5);
    JSStringRef e = JSStringCreateWithUTF8CString("");
    char buf[6];
    size_t n;

    printf("strings: len %zu equal %d max %zu\n", JSStringGetLength(a), JSStringIsEqual(a, b), JSStringGetMaximumUTF8CStringSize(a));
    n = JSStringGetUTF8CString(a, buf, sizeof(buf));
    printf("truncated: %zu %zu\n", n, strlen(buf));
    printf("chars: %x %x %x\n", JSStringGetCharactersPtr(b)[1], JSStringGetCharactersPtr(b)[3], JSStringGetCharactersPtr(b)[4]);
    printf("empty: len %zu eq %d\n", JSStringGetLength(e), JSStringIsEqualToUTF8CString(e, ""));
    JSStringRelease(JSStringRetain(a));
    JSStringRelease(a), JSStringRelease(b), JSStringRelease(e);
}

static void test_values(void)
{
    JSContextRef ctx = gctx;
    JSValueRef exc = NULL;
    JSStringRef s = JSStringCreateWithUTF8CString("  12.5 ");
    JSValueRef sv = JSValueMakeString(ctx, s);
    JSValueRef nums[] = { JSValueMakeNumber(ctx, 0.1 + 0.2), JSValueMakeNumber(ctx, 1e21), JSValueMakeNumber(ctx, -0.0),
                          JSValueMakeNumber(ctx, NAN), JSValueMakeNumber(ctx, 1.0 / 0), JSValueMakeNumber(ctx, 123456789),
                          JSValueMakeNumber(ctx, 5e-7) };
    JSValueRef sym;
    JSStringRef j;
    char *c;

    printf("tonumber: %g\n", JSValueToNumber(ctx, sv, NULL));
    for (size_t i = 0; i < sizeof(nums) / sizeof(nums[0]); i++)
        show("number", ctx, nums[i]);

    printf("signbit -0: %d\n", signbit(JSValueToNumber(ctx, nums[2], NULL)) != 0);
    printf("types: %d %d %d %d %d\n", JSValueGetType(ctx, JSValueMakeUndefined(ctx)), JSValueGetType(ctx, JSValueMakeNull(ctx)),
           JSValueGetType(ctx, JSValueMakeBoolean(ctx, true)), JSValueGetType(ctx, sv), JSValueGetType(ctx, nums[0]));
    printf("is: %d %d %d %d\n", JSValueIsUndefined(ctx, JSValueMakeUndefined(ctx)), JSValueIsNull(ctx, JSValueMakeNull(ctx)),
           JSValueIsBoolean(ctx, JSValueMakeBoolean(ctx, false)), JSValueIsString(ctx, sv));
    printf("tobool: %d %d %d %d\n", JSValueToBoolean(ctx, sv), JSValueToBoolean(ctx, nums[2]), JSValueToBoolean(ctx, nums[3]),
           JSValueToBoolean(ctx, JSValueMakeNull(ctx)));
    printf("equal: %d %d %d\n", JSValueIsEqual(ctx, sv, JSValueMakeNumber(ctx, 12.5), NULL),
           JSValueIsStrictEqual(ctx, sv, JSValueMakeNumber(ctx, 12.5)), JSValueIsEqual(ctx, JSValueMakeNull(ctx), JSValueMakeUndefined(ctx), NULL));
    sym = JSValueMakeSymbol(ctx, s);
    printf("symbol: type %d is %d\n", JSValueGetType(ctx, sym), JSValueIsSymbol(ctx, sym));
    exc = NULL;
    printf("toobject null: %d\n", JSValueToObject(ctx, JSValueMakeNull(ctx), &exc) != NULL);
    show_exc("toobject exc", ctx, exc);
    show("toobject string", ctx, JSValueToObject(ctx, sv, NULL));
    JSStringRelease(s);

    s = JSStringCreateWithUTF8CString("{\"a\":[1,2,{\"b\":null}],\"c\":\"x\"}");
    sv = JSValueMakeFromJSONString(ctx, s);
    JSStringRelease(s);
    j = JSValueCreateJSONString(ctx, sv, 0, NULL);
    c = cstr(j);
    printf("json: %s\n", c);
    free(c), JSStringRelease(j);
    j = JSValueCreateJSONString(ctx, sv, 2, NULL);
    c = cstr(j);
    printf("json2: %s\n", c);
    free(c), JSStringRelease(j);
    s = JSStringCreateWithUTF8CString("{bad");
    printf("badjson: %d\n", JSValueMakeFromJSONString(ctx, s) != NULL);
    JSStringRelease(s);
    printf("json undefined: %d\n", JSValueCreateJSONString(ctx, JSValueMakeUndefined(ctx), 0, NULL) != NULL);
}

static void test_eval(void)
{
    JSValueRef exc = NULL;
    JSStringRef s;

    run("1 + 2");
    run("'a' + 'b'");
    run("var x = {y: [1, 2, 3]}; x.y.length");
    run("x.y.map(function (v) { return v * 2 }).join('-')");
    run("throw new TypeError('bad')");
    run("undefinedThing.foo");
    run("syntax error here (");
    run("(function () { 'use strict'; return this })()");
    run("typeof Symbol()");
    run("[1, 2, 3].indexOf(2)");
    run("JSON.stringify({a: 1, b: 'two', c: [true, null]})");
    run("Math.max(3, 9, 1)");
    run("parseInt('ff', 16)");
    run("(123.456).toFixed(2)");
    run("String(1/3)");
    run("[3, 1, 2].sort().toString()");
    run("'abc'.replace(/b/, 'X')");
    run("new Date(0).toISOString()");
    run("encodeURIComponent('a b&c')");
    run("throw 5");
    s = JSStringCreateWithUTF8CString("function (");
    printf("syntax ok: %d\n", JSCheckScriptSyntax(gctx, s, NULL, 1, &exc));
    show_exc("syntax exc", gctx, exc);
    JSStringRelease(s);
    s = JSStringCreateWithUTF8CString("var a = 1");
    printf("syntax ok: %d\n", JSCheckScriptSyntax(gctx, s, NULL, 1, NULL));
    JSStringRelease(s);
    s = JSStringCreateWithUTF8CString("this.tag");
    {
        JSObjectRef o = JSObjectMake(gctx, NULL, NULL);
        JSStringRef t = JSStringCreateWithUTF8CString("tag");
        JSStringRef v = JSStringCreateWithUTF8CString("mine");

        JSObjectSetProperty(gctx, o, t, JSValueMakeString(gctx, v), 0, NULL);
        show("eval this", gctx, JSEvaluateScript(gctx, s, o, NULL, 1, NULL));
        JSStringRelease(t), JSStringRelease(v);
    }
    JSStringRelease(s);
}

static void test_objects(void)
{
    JSContextRef ctx = gctx;
    JSObjectRef o = JSObjectMake(ctx, NULL, NULL), arr, f, proto;
    JSStringRef k = JSStringCreateWithUTF8CString("k"), ro = JSStringCreateWithUTF8CString("ro");
    JSStringRef hidden = JSStringCreateWithUTF8CString("hidden"), fixed = JSStringCreateWithUTF8CString("fixed");
    JSStringRef glob = JSStringCreateWithUTF8CString("obj");
    JSValueRef exc = NULL, args[3];
    JSStringRef params[2] = { JSStringCreateWithUTF8CString("a"), JSStringCreateWithUTF8CString("b") };
    JSStringRef body = JSStringCreateWithUTF8CString("return a * b"), name = JSStringCreateWithUTF8CString("mul");

    JSObjectSetProperty(ctx, o, k, JSValueMakeNumber(ctx, 1), 0, NULL);
    JSObjectSetProperty(ctx, o, ro, JSValueMakeNumber(ctx, 2), kJSPropertyAttributeReadOnly, NULL);
    JSObjectSetProperty(ctx, o, hidden, JSValueMakeNumber(ctx, 3), kJSPropertyAttributeDontEnum, NULL);
    JSObjectSetProperty(ctx, o, fixed, JSValueMakeNumber(ctx, 4), kJSPropertyAttributeDontDelete, NULL);
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), glob, o, 0, NULL);
    JSObjectSetProperty(ctx, o, ro, JSValueMakeNumber(ctx, 20), 0, &exc);
    printf("ro set exc: %d\n", exc != NULL);
    run("obj.ro = 99; obj.ro");
    run("Object.keys(obj).join(',')");
    run("delete obj.fixed");
    run("delete obj.k");
    run("JSON.stringify(Object.getOwnPropertyDescriptor(obj, 'hidden'))");
    printf("has: %d %d\n", JSObjectHasProperty(ctx, o, k), JSObjectHasProperty(ctx, o, ro));
    printf("delete ro: %d\n", JSObjectDeleteProperty(ctx, o, ro, NULL));
    printf("delete fixed: %d\n", JSObjectDeleteProperty(ctx, o, fixed, NULL));
    print_names("names", ctx, o);
    run("var P = {inherited: 1}; var C = Object.create(P); C.own = 2; C");
    print_names("names proto", ctx, (JSObjectRef)eval(ctx, "C", NULL));

    args[0] = JSValueMakeNumber(ctx, 5), args[1] = JSValueMakeNull(ctx), args[2] = JSValueMakeBoolean(ctx, true);
    arr = JSObjectMakeArray(ctx, 3, args, NULL);
    printf("array: %d len-of-empty\n", JSValueIsArray(ctx, arr));
    show("array str", ctx, arr);
    show("array[2]", ctx, JSObjectGetPropertyAtIndex(ctx, arr, 2, NULL));
    JSObjectSetPropertyAtIndex(ctx, arr, 5, JSValueMakeNumber(ctx, 9), NULL);
    show("array grown", ctx, arr);
    show("empty array", ctx, JSObjectMakeArray(ctx, 0, NULL, NULL));
    printf("isarray obj: %d\n", JSValueIsArray(ctx, o));

    f = JSObjectMakeFunction(ctx, name, 2, params, body, NULL, 1, NULL);
    args[0] = JSValueMakeNumber(ctx, 6), args[1] = JSValueMakeNumber(ctx, 7);
    show("makefunction", ctx, JSObjectCallAsFunction(ctx, f, NULL, 2, args, NULL));
    printf("isfunction: %d %d ctor %d\n", JSObjectIsFunction(ctx, f), JSObjectIsFunction(ctx, o), JSObjectIsConstructor(ctx, f));
    printf("call nonfunction: %d\n", JSObjectCallAsFunction(ctx, o, NULL, 0, NULL, NULL) != NULL);
    JSStringRelease(body);
    body = JSStringCreateWithUTF8CString("return a +");
    exc = NULL;
    printf("bad function: %d\n", JSObjectMakeFunction(ctx, name, 2, params, body, NULL, 1, &exc) != NULL);
    show_exc("bad function exc", ctx, exc);

    proto = JSObjectMake(ctx, NULL, NULL);
    JSObjectSetProperty(ctx, proto, k, JSValueMakeString(ctx, k), 0, NULL);
    JSObjectSetPrototype(ctx, arr, proto);
    printf("proto same: %d\n", JSObjectGetPrototype(ctx, arr) == proto);
    show("via proto", ctx, JSObjectGetProperty(ctx, arr, k, NULL));
    show("proto of plain", ctx, JSObjectGetPrototype(ctx, proto));

    args[0] = JSValueMakeNumber(ctx, 0);
    show("date", ctx, JSObjectGetProperty(ctx, JSObjectMakeDate(ctx, 1, args, NULL), k, NULL));
    printf("isdate: %d %d\n", JSValueIsDate(ctx, JSObjectMakeDate(ctx, 1, args, NULL)), JSValueIsDate(ctx, o));
    {
        JSStringRef m = JSStringCreateWithUTF8CString("oops"), msg = JSStringCreateWithUTF8CString("message");
        JSObjectRef err;

        args[0] = JSValueMakeString(ctx, m);
        err = JSObjectMakeError(ctx, 1, args, NULL);
        show("error", ctx, err);
        show("error message", ctx, JSObjectGetProperty(ctx, err, msg, NULL));
        JSStringRelease(m), JSStringRelease(msg);
        m = JSStringCreateWithUTF8CString("a+b");
        args[0] = JSValueMakeString(ctx, m);
        show("regexp", ctx, JSObjectMakeRegExp(ctx, 1, args, NULL));
        JSStringRelease(m);
    }
    {
        JSValueRef key = JSValueMakeSymbol(ctx, NULL);
        JSStringRef sk = JSStringCreateWithUTF8CString("strkey");
        JSValueRef skv = JSValueMakeString(ctx, sk);

        JSObjectSetPropertyForKey(ctx, o, key, JSValueMakeNumber(ctx, 11), 0, NULL);
        JSObjectSetPropertyForKey(ctx, o, skv, JSValueMakeNumber(ctx, 12), 0, NULL);
        printf("forkey: %d %d\n", JSObjectHasPropertyForKey(ctx, o, key, NULL), JSObjectHasPropertyForKey(ctx, o, skv, NULL));
        show("forkey sym", ctx, JSObjectGetPropertyForKey(ctx, o, key, NULL));
        show("forkey str", ctx, JSObjectGetPropertyForKey(ctx, o, skv, NULL));
        printf("forkey delete: %d\n", JSObjectDeletePropertyForKey(ctx, o, key, NULL));
        printf("forkey after delete: %d\n", JSObjectHasPropertyForKey(ctx, o, key, NULL));
        JSStringRelease(sk);
    }
    exc = NULL;
    printf("instanceof: %d\n", JSValueIsInstanceOfConstructor(ctx, arr, (JSObjectRef)eval(ctx, "Array", NULL), NULL));
    printf("instanceof bad: %d\n", JSValueIsInstanceOfConstructor(ctx, arr, o, &exc));
    show_exc("instanceof exc", ctx, exc);
    JSStringRelease(k), JSStringRelease(ro), JSStringRelease(hidden), JSStringRelease(fixed), JSStringRelease(glob);
    JSStringRelease(params[0]), JSStringRelease(params[1]), JSStringRelease(body), JSStringRelease(name);
}

static void test_classes(void)
{
    JSContextRef ctx = gctx;
    static const JSStaticValue values[] = { { "count", get_count, set_count, kJSPropertyAttributeDontDelete },
                                            { "fixed", get_fixed, NULL, kJSPropertyAttributeReadOnly },
                                            { 0, 0, 0, 0 } };
    static const JSStaticFunction functions[] = { { "add", fn_add, kJSPropertyAttributeNone },
                                                  { "fail", fn_throw, kJSPropertyAttributeDontEnum },
                                                  { 0, 0, 0 } };
    JSClassDefinition def = kJSClassDefinitionEmpty, ddef = kJSClassDefinitionEmpty, cdef = kJSClassDefinitionEmpty;
    JSClassRef cls, dyn, callable;
    JSStringRef n = JSStringCreateWithUTF8CString("counter"), d = JSStringCreateWithUTF8CString("dyn");
    JSStringRef cn = JSStringCreateWithUTF8CString("callable"), fname = JSStringCreateWithUTF8CString("thisFn");
    JSStringRef ctorName = JSStringCreateWithUTF8CString("Counter");
    JSObjectRef o, dobj, cobj, ctor;
    int *count = calloc(1, sizeof(int));
    JSValueRef args[2];

    def.className = "Counter";
    def.staticValues = values;
    def.staticFunctions = functions;
    def.initialize = obj_init;
    def.finalize = obj_final;
    cls = JSClassCreate(&def);
    o = JSObjectMake(ctx, cls, count);
    printf("initialized: %d private ok %d ofclass %d %d\n", initialized, JSObjectGetPrivate(o) == count,
           JSValueIsObjectOfClass(ctx, o, cls), JSValueIsObjectOfClass(ctx, JSObjectMake(ctx, NULL, NULL), cls));
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), n, o, 0, NULL);
    run("counter.count");
    run("counter.count = 5; counter.count");
    run("counter.add(3)");
    run("counter.add(2); counter.count");
    run("counter.fixed");
    run("counter.fixed = 1; counter.fixed");
    run("delete counter.count");
    run("delete counter.fixed");
    run("typeof counter.add");
    run("counter.add === counter.add");
    run("counter.hasOwnProperty('add')");
    run("Object.getPrototypeOf(counter).hasOwnProperty('add')");
    run("counter.fail()");
    run("try { counter.fail() } catch (e) { e.message }");
    run("var ks = []; for (var key in counter) ks.push(key); ks.sort().join(',')");
    run("counter.extra = 'x'; counter.extra");
    run("typeof counter");
    printf("count now: %d\n", *count);
    run("Object.keys(counter).sort().join(',')");
    run("var all = []; for (var key in counter) all.push(key); all.sort().join(',')");
    printf("setprivate: %d\n", JSObjectSetPrivate(o, count));
    printf("setprivate plain: %d\n", JSObjectSetPrivate(JSObjectMake(ctx, NULL, NULL), count));
    printf("getprivate plain: %d\n", JSObjectGetPrivate(JSObjectMake(ctx, NULL, NULL)) != NULL);

    ddef.className = "Dyn";
    ddef.getProperty = dyn_get;
    ddef.setProperty = dyn_set;
    ddef.deleteProperty = dyn_delete;
    ddef.getPropertyNames = dyn_names;
    ddef.parentClass = cls;
    dyn = JSClassCreate(&ddef);
    dobj = JSObjectMake(ctx, dyn, count);
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), d, dobj, 0, NULL);
    printf("dyn ofclass parent %d initialized %d\n", JSValueIsObjectOfClass(ctx, dobj, cls), initialized);
    run("dyn.magic");
    run("dyn.other");
    run("dyn.count");
    run("dyn.swallowed = 1; dyn.swallowed");
    run("dyn.kept = 2; dyn.kept");
    run("delete dyn.magic");
    run("'magic' in dyn");
    run("'nothing' in dyn");
    run("typeof dyn.add");

    cdef.className = "Callable";
    cdef.callAsFunction = call_me;
    cdef.callAsConstructor = construct_me;
    cdef.hasInstance = has_instance;
    callable = JSClassCreate(&cdef);
    cobj = JSObjectMake(ctx, callable, NULL);
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), cn, cobj, 0, NULL);
    run("typeof callable");
    run("callable(1, 2, 3)");
    run("new callable(1, 2).args");
    printf("isfunction class: %d ctor %d\n", JSObjectIsFunction(ctx, cobj), JSObjectIsConstructor(ctx, cobj));
    args[0] = JSValueMakeNumber(ctx, 1), args[1] = JSValueMakeNumber(ctx, 2);
    printf("hasinstance: %d %d\n", JSValueIsInstanceOfConstructor(ctx, args[0], cobj, NULL),
           JSValueIsInstanceOfConstructor(ctx, cobj, cobj, NULL));
    show("call api", ctx, JSObjectCallAsFunction(ctx, cobj, NULL, 2, args, NULL));
    show("construct api", ctx, JSObjectCallAsConstructor(ctx, cobj, 1, args, NULL));

    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), fname, JSObjectMakeFunctionWithCallback(ctx, fname, this_fn), 0, NULL);
    run("thisFn.name");
    run("thisFn() === this");
    run("thisFn.call(5) instanceof Number");
    run("var tobj = {}; thisFn.call(tobj) === tobj");
    run("typeof thisFn.call");

    ctor = JSObjectMakeConstructor(ctx, cls, NULL);
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), ctorName, ctor, 0, NULL);
    run("var made = new Counter(); made.count");
    run("made instanceof Counter");
    run("typeof Counter.prototype.add");
    printf("ctor private: %d\n", JSObjectGetPrivate(ctor) != NULL);
    printf("ctor setprivate: %d\n", JSObjectSetPrivate(ctor, NULL));

    JSStringRelease(n), JSStringRelease(d), JSStringRelease(cn), JSStringRelease(fname), JSStringRelease(ctorName);
    JSClassRelease(dyn), JSClassRelease(callable), JSClassRelease(cls);
}

static void test_typed(void)
{
    JSContextRef ctx = gctx;
    static unsigned char bytes[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    JSObjectRef ta = JSObjectMakeTypedArray(ctx, kJSTypedArrayTypeUint16Array, 4, NULL);
    JSObjectRef ab, view;
    JSStringRef n = JSStringCreateWithUTF8CString("ta");
    unsigned char *p;

    printf("typed: type %d len %zu bytes %zu off %zu\n", JSValueGetTypedArrayType(ctx, ta, NULL),
           JSObjectGetTypedArrayLength(ctx, ta, NULL), JSObjectGetTypedArrayByteLength(ctx, ta, NULL),
           JSObjectGetTypedArrayByteOffset(ctx, ta, NULL));
    ab = JSObjectMakeArrayBufferWithBytesNoCopy(ctx, bytes, sizeof(bytes), dealloc, NULL, NULL);
    printf("buffer: type %d len %zu same %d\n", JSValueGetTypedArrayType(ctx, ab, NULL), JSObjectGetArrayBufferByteLength(ctx, ab, NULL),
           JSObjectGetArrayBufferBytesPtr(ctx, ab, NULL) == bytes);
    view = JSObjectMakeTypedArrayWithArrayBufferAndOffset(ctx, kJSTypedArrayTypeUint8Array, ab, 4, 8, NULL);
    p = JSObjectGetTypedArrayBytesPtr(ctx, view, NULL);
    printf("view: len %zu off %zu first %d buffer-same %d\n", JSObjectGetTypedArrayLength(ctx, view, NULL),
           JSObjectGetTypedArrayByteOffset(ctx, view, NULL), p ? p[0] : -1, JSObjectGetTypedArrayBuffer(ctx, view, NULL) == ab);
    JSObjectSetProperty(ctx, JSContextGetGlobalObject(ctx), n, view, 0, NULL);
    run("ta[1] = 200; Array.prototype.join.call(ta, ',')");
    printf("bytes[5]: %d\n", bytes[5]);
    run("new Int32Array(2)");
    printf("script types: %d %d %d %d\n", JSValueGetTypedArrayType(ctx, eval(ctx, "new Float64Array(1)", NULL), NULL),
           JSValueGetTypedArrayType(ctx, eval(ctx, "new Int8Array(1)", NULL), NULL),
           JSValueGetTypedArrayType(ctx, eval(ctx, "new Uint8ClampedArray(1)", NULL), NULL),
           JSValueGetTypedArrayType(ctx, eval(ctx, "({})", NULL), NULL));
    printf("not typed: %zu %d\n", JSObjectGetTypedArrayLength(ctx, ab, NULL), JSObjectGetArrayBufferBytesPtr(ctx, ta, NULL) != NULL);
    {
        JSObjectRef nc = JSObjectMakeTypedArrayWithBytesNoCopy(ctx, kJSTypedArrayTypeInt32Array, bytes, 8, dealloc, NULL, NULL);

        printf("nocopy: len %zu type %d\n", JSObjectGetTypedArrayLength(ctx, nc, NULL), JSValueGetTypedArrayType(ctx, nc, NULL));
    }
    JSStringRelease(n);
}

static void test_misc(void)
{
    JSContextGroupRef group = JSContextGroupCreate();
    JSGlobalContextRef a = JSGlobalContextCreateInGroup(group, NULL), b = JSGlobalContextCreateInGroup(group, NULL);
    JSStringRef nm = JSStringCreateWithUTF8CString("probe"), got;
    JSObjectRef resolve, reject, promise;
    JSValueRef v, arg;
    JSClassDefinition gdef = kJSClassDefinitionEmpty;
    JSClassRef gcls;
    JSGlobalContextRef gc;
    char *c;

    printf("group same: %d\n", JSContextGetGroup(a) == group && JSContextGetGroup(b) == group);
    printf("global ctx: %d\n", JSContextGetGlobalContext(a) == a);
    printf("name before: %d\n", JSGlobalContextCopyName(a) != NULL);
    JSGlobalContextSetName(a, nm);
    got = JSGlobalContextCopyName(a);
    c = cstr(got);
    printf("name: %s\n", c);
    free(c), JSStringRelease(got);

    v = eval(a, "var shared = {n: 1}; shared", NULL);
    JSValueProtect(a, v);
    {
        JSStringRef s = JSStringCreateWithUTF8CString("fromA");

        JSObjectSetProperty(b, JSContextGetGlobalObject(b), s, v, 0, NULL);
        show("cross context", b, eval(b, "fromA.n", NULL));
        JSStringRelease(s);
    }
    JSValueUnprotect(a, v);

    promise = JSObjectMakeDeferredPromise(a, &resolve, &reject, NULL);
    {
        JSStringRef s = JSStringCreateWithUTF8CString("pr");

        JSObjectSetProperty(a, JSContextGetGlobalObject(a), s, promise, 0, NULL);
        JSStringRelease(s);
    }
    eval(a, "var settled = 'no'; pr.then(function (x) { settled = 'yes ' + x })", NULL);
    show("before resolve", a, eval(a, "settled", NULL));
    arg = JSValueMakeNumber(a, 3);
    JSObjectCallAsFunction(a, resolve, NULL, 1, &arg, NULL);
    show("after resolve", a, eval(a, "settled", NULL));
    show("after script", a, eval(a, "Promise.resolve(4).then(function (x) { settled = 'again ' + x }); settled", NULL));
    show("next script", a, eval(a, "settled", NULL));

    JSGarbageCollect(a);
    JSGlobalContextRelease(b);
    JSGlobalContextRelease(a);
    JSContextGroupRelease(group);
    JSStringRelease(nm);

    gdef.className = "GlobalThing";
    gdef.getProperty = global_get;
    gcls = JSClassCreate(&gdef);
    gc = JSGlobalContextCreate(gcls);
    show("global class", gc, eval(gc, "nativeGlobal + 1", NULL));
    show("global plain", gc, eval(gc, "var q = 2; q + this.q", NULL));
    show("global builtins", gc, eval(gc, "typeof Math.max + typeof JSON", NULL));
    printf("global private: %d\n", JSObjectGetPrivate(JSContextGetGlobalObject(gc)) != NULL);
    printf("global setprivate: %d\n", JSObjectSetPrivate(JSContextGetGlobalObject(gc), (void *)&gdef));
    printf("global private now: %d\n", JSObjectGetPrivate(JSContextGetGlobalObject(gc)) == (void *)&gdef);
    printf("global ofclass: %d\n", JSValueIsObjectOfClass(gc, JSContextGetGlobalObject(gc), gcls));
    JSGlobalContextRelease(JSGlobalContextRetain(gc));
    JSGlobalContextRelease(gc);
    JSClassRelease(gcls);
}

int main(void)
{
    gctx = JSGlobalContextCreate(NULL);
    test_strings();
    test_values();
    test_eval();
    test_objects();
    test_classes();
    test_typed();
    test_misc();
    JSGlobalContextRelease(gctx);
    printf("dealloc called: %d\n", dealloc_calls > 0);
    printf("finalized: %d\n", finalized > 0);
    printf("done\n");
    return 0;
}
