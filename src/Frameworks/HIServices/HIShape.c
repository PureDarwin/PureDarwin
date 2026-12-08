// HIShape.c - HIShape regions as sets of non-overlapping rectangles
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A shape is a list of disjoint rectangles in bands, so union, intersection and difference
// run on the grid the two operands' edges make. Shapes made from a CGPath are not offered:
// HIShapeCreateWithPath is not here, and HIShapeReplacePathInCGContext adds the rectangles.

#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <CoreGraphics/CoreGraphics.h>
#include <MacTypes.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef const struct __HIShape *HIShapeRef;
typedef struct __HIShape *HIMutableShapeRef;

enum {
    kHIShapeEnumerateInit = 1,
    kHIShapeEnumerateRect = 2,
    kHIShapeEnumerateTerminate = 3,
    kHIShapeParseFromTop = 1 << 0,
    kHIShapeParseFromBottom = 1 << 1,
    kHIShapeParseFromLeft = 1 << 2,
    kHIShapeParseFromRight = 1 << 3,
    kHIShapeParseFromTopLeft = kHIShapeParseFromTop | kHIShapeParseFromLeft,
    hiParamErr = -50,
};

typedef OSStatus (*HIShapeEnumerateProcPtr)(int inMessage, HIShapeRef inShape, const CGRect *inRect, void *inRefcon);

struct __HIShape {
    CFRuntimeBase base;
    Boolean mutableShape;
    CFIndex count, capacity;
    CGRect *rects;
};

static CFTypeID sShapeType;
static pthread_once_t sOnce = PTHREAD_ONCE_INIT;

static void shapeFinalize(CFTypeRef cf)
{
    free(((struct __HIShape *)cf)->rects);
}

static Boolean shapeEqual(CFTypeRef a, CFTypeRef b)
{
    const struct __HIShape *x = a, *y = b;
    return x->count == y->count && (x->count == 0 || memcmp(x->rects, y->rects, sizeof(CGRect) * x->count) == 0);
}

static const CFRuntimeClass sShapeClass = { 0, "HIShape", NULL, NULL, shapeFinalize, shapeEqual, NULL, NULL, NULL };

static void registerClass(void)
{
    sShapeType = _CFRuntimeRegisterClass(&sShapeClass);
}

CFTypeID HIShapeGetTypeID(void)
{
    pthread_once(&sOnce, registerClass);
    return sShapeType;
}

static struct __HIShape *newShape(Boolean mut)
{
    struct __HIShape *s = (struct __HIShape *)_CFRuntimeCreateInstance(kCFAllocatorDefault, HIShapeGetTypeID(),
                                                                       sizeof(*s) - sizeof(CFRuntimeBase), NULL);
    if (s)
        s->mutableShape = mut;
    return s;
}

static CGRect standardize(CGRect r)
{
    if (r.size.width < 0) {
        r.origin.x += r.size.width;
        r.size.width = -r.size.width;
    }
    if (r.size.height < 0) {
        r.origin.y += r.size.height;
        r.size.height = -r.size.height;
    }
    return r;
}

static Boolean append(struct __HIShape *s, CGRect r)
{
    if (s->count == s->capacity) {
        CFIndex cap = s->capacity ? s->capacity * 2 : 4;
        CGRect *p = realloc(s->rects, sizeof(CGRect) * cap);
        if (p == NULL)
            return false;
        s->rects = p;
        s->capacity = cap;
    }
    s->rects[s->count++] = r;
    return true;
}

static int cmpDouble(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static CFIndex uniq(double *v, CFIndex n)
{
    qsort(v, n, sizeof(double), cmpDouble);
    CFIndex m = 0;
    for (CFIndex i = 0; i < n; i++) {
        if (m == 0 || v[i] != v[m - 1])
            v[m++] = v[i];
    }
    return m;
}

static Boolean covers(const struct __HIShape *s, double x, double y)
{
    for (CFIndex i = 0; i < s->count; i++) {
        const CGRect *r = &s->rects[i];
        if (x >= r->origin.x && x < r->origin.x + r->size.width && y >= r->origin.y && y < r->origin.y + r->size.height)
            return true;
    }
    return false;
}

// op 0 union, 1 intersection, 2 difference: the result of a on b as new disjoint rectangles in out
static Boolean combine(const struct __HIShape *a, const struct __HIShape *b, int op, struct __HIShape *out)
{
    CFIndex n = a->count + (b ? b->count : 0);
    double *xs = malloc(sizeof(double) * (2 * n + 1)), *ys = malloc(sizeof(double) * (2 * n + 1));
    CGRect *prev = NULL;
    Boolean ok = xs && ys;
    CFIndex nx = 0, ny = 0;
    if (ok) {
        for (int k = 0; k < 2; k++) {
            const struct __HIShape *s = k ? b : a;
            for (CFIndex i = 0; s && i < s->count; i++) {
                xs[nx++] = s->rects[i].origin.x;
                xs[nx++] = s->rects[i].origin.x + s->rects[i].size.width;
                ys[ny++] = s->rects[i].origin.y;
                ys[ny++] = s->rects[i].origin.y + s->rects[i].size.height;
            }
        }
        nx = uniq(xs, nx);
        ny = uniq(ys, ny);
    }
    CFIndex firstOfBand = 0;
    for (CFIndex j = 0; ok && j + 1 < ny; j++) {
        double midY = (ys[j] + ys[j + 1]) / 2;
        CFIndex bandStart = out->count;
        CFIndex i = 0;
        while (ok && i + 1 < nx) {
            double midX = (xs[i] + xs[i + 1]) / 2;
            Boolean ina = covers(a, midX, midY), inb = b && covers(b, midX, midY);
            Boolean in = op == 0 ? (ina || inb) : op == 1 ? (ina && inb) : (ina && !inb);
            if (!in) {
                i++;
                continue;
            }
            CFIndex e = i + 1;
            while (e + 1 < nx) {
                double mx = (xs[e] + xs[e + 1]) / 2;
                Boolean pa = covers(a, mx, midY), pb = b && covers(b, mx, midY);
                if (!(op == 0 ? (pa || pb) : op == 1 ? (pa && pb) : (pa && !pb)))
                    break;
                e++;
            }
            ok = append(out, CGRectMake(xs[i], ys[j], xs[e] - xs[i], ys[j + 1] - ys[j]));
            i = e;
        }
        // a band with the same spans as the one above it, touching it, grows that one downward
        CFIndex bandLen = out->count - bandStart, prevLen = bandStart - firstOfBand;
        if (ok && bandLen > 0 && prevLen == bandLen) {
            prev = out->rects + firstOfBand;
            Boolean same = true;
            for (CFIndex k = 0; k < bandLen && same; k++) {
                const CGRect *p = &prev[k], *c = &out->rects[bandStart + k];
                same = p->origin.x == c->origin.x && p->size.width == c->size.width && p->origin.y + p->size.height == c->origin.y;
            }
            if (same) {
                for (CFIndex k = 0; k < bandLen; k++)
                    prev[k].size.height += out->rects[bandStart + k].size.height;
                out->count = bandStart;
                continue;
            }
        }
        if (bandLen > 0)
            firstOfBand = bandStart;
        else
            firstOfBand = out->count;
    }
    free(xs);
    free(ys);
    return ok;
}

static void setRects(struct __HIShape *dst, struct __HIShape *tmp)
{
    free(dst->rects);
    dst->rects = tmp->rects;
    dst->count = tmp->count;
    dst->capacity = tmp->capacity;
    tmp->rects = NULL;
    tmp->count = tmp->capacity = 0;
}

static HIShapeRef make(const struct __HIShape *a, const struct __HIShape *b, int op, Boolean mut)
{
    struct __HIShape *s = newShape(mut);
    if (s && !combine(a, b, op, s)) {
        CFRelease(s);
        return NULL;
    }
    return s;
}

static void apply(struct __HIShape *dst, const struct __HIShape *b, int op)
{
    struct __HIShape tmp = { 0 };
    if (combine(dst, b, op, &tmp))
        setRects(dst, &tmp);
    else
        free(tmp.rects);
}

HIShapeRef HIShapeCreateEmpty(void) { return newShape(false); }
HIMutableShapeRef HIShapeCreateMutable(void) { return newShape(true); }

static struct __HIShape *rectShape(const CGRect *r, Boolean mut)
{
    struct __HIShape *s = newShape(mut);
    CGRect n = r ? standardize(*r) : CGRectZero;
    if (s && r && n.size.width > 0 && n.size.height > 0 && !append(s, n)) {
        CFRelease(s);
        return NULL;
    }
    return s;
}

HIShapeRef HIShapeCreateWithRect(const CGRect *inRect) { return rectShape(inRect, false); }
HIMutableShapeRef HIShapeCreateMutableWithRect(const CGRect *inRect) { return rectShape(inRect, true); }

HIShapeRef HIShapeCreateCopy(HIShapeRef inShape)
{
    return inShape ? make(inShape, NULL, 0, false) : NULL;
}

HIMutableShapeRef HIShapeCreateMutableCopy(HIShapeRef inShape)
{
    return inShape ? (HIMutableShapeRef)make(inShape, NULL, 0, true) : NULL;
}

HIShapeRef HIShapeCreateUnion(HIShapeRef a, HIShapeRef b) { return a && b ? make(a, b, 0, false) : NULL; }
HIShapeRef HIShapeCreateIntersection(HIShapeRef a, HIShapeRef b) { return a && b ? make(a, b, 1, false) : NULL; }
HIShapeRef HIShapeCreateDifference(HIShapeRef a, HIShapeRef b) { return a && b ? make(a, b, 2, false) : NULL; }

Boolean HIShapeIsEmpty(HIShapeRef inShape) { return inShape == NULL || inShape->count == 0; }

Boolean HIShapeIsRectangular(HIShapeRef inShape) { return inShape && inShape->count == 1; }

// returns outRect, as the C API does: the rectangle goes through the pointer
CGRect *HIShapeGetBounds(HIShapeRef inShape, CGRect *outRect)
{
    CGRect b = CGRectNull;
    for (CFIndex i = 0; inShape && i < inShape->count; i++)
        b = CGRectUnion(b, inShape->rects[i]);
    if (CGRectIsNull(b))
        b = CGRectZero;
    if (outRect)
        *outRect = b;
    return outRect;
}

Boolean HIShapeIntersectsRect(HIShapeRef inShape, const CGRect *inRect)
{
    if (inShape == NULL || inRect == NULL)
        return false;
    CGRect q = standardize(*inRect);
    for (CFIndex i = 0; i < inShape->count; i++) {
        CGRect x = CGRectIntersection(inShape->rects[i], q);
        if (!CGRectIsNull(x) && x.size.width > 0 && x.size.height > 0)
            return true;
    }
    return false;
}

Boolean HIShapeContainsPoint(HIShapeRef inShape, const CGPoint *inPoint)
{
    return inShape && inPoint && covers(inShape, inPoint->x, inPoint->y);
}

OSStatus HIShapeSetEmpty(HIMutableShapeRef inShape)
{
    if (inShape == NULL || !inShape->mutableShape)
        return hiParamErr;
    inShape->count = 0;
    return 0;
}

OSStatus HIShapeSetWithShape(HIMutableShapeRef inDestShape, HIShapeRef inSrcShape)
{
    if (inDestShape == NULL || !inDestShape->mutableShape || inSrcShape == NULL)
        return hiParamErr;
    struct __HIShape tmp = { 0 };
    if (!combine(inSrcShape, NULL, 0, &tmp)) {
        free(tmp.rects);
        return hiParamErr;
    }
    setRects(inDestShape, &tmp);
    return 0;
}

#define MUTATE(name, op) \
    OSStatus name(HIShapeRef inShape1, HIShapeRef inShape2, HIMutableShapeRef outResult) \
    { \
        if (!outResult || !outResult->mutableShape || !inShape1 || !inShape2) \
            return hiParamErr; \
        struct __HIShape tmp = { 0 }; \
        if (!combine(inShape1, inShape2, op, &tmp)) { \
            free(tmp.rects); \
            return hiParamErr; \
        } \
        setRects(outResult, &tmp); \
        return 0; \
    }

MUTATE(HIShapeUnion, 0)
MUTATE(HIShapeIntersect, 1)
MUTATE(HIShapeDifference, 2)

OSStatus HIShapeUnionWithRect(HIMutableShapeRef inShape, const CGRect *inRect)
{
    if (inShape == NULL || !inShape->mutableShape || inRect == NULL)
        return hiParamErr;
    struct __HIShape *r = rectShape(inRect, false);
    if (r == NULL)
        return hiParamErr;
    apply(inShape, r, 0);
    CFRelease(r);
    return 0;
}

OSStatus HIShapeOffset(HIMutableShapeRef inShape, CGFloat inDX, CGFloat inDY)
{
    if (inShape == NULL || !inShape->mutableShape)
        return hiParamErr;
    for (CFIndex i = 0; i < inShape->count; i++) {
        inShape->rects[i].origin.x += inDX;
        inShape->rects[i].origin.y += inDY;
    }
    return 0;
}

OSStatus HIShapeEnumerate(HIShapeRef inShape, OptionBits inOptions, HIShapeEnumerateProcPtr inProc, void *inRefcon)
{
    if (inShape == NULL || inProc == NULL)
        return hiParamErr;
    OSStatus err = inProc(kHIShapeEnumerateInit, inShape, NULL, inRefcon);
    // bands run top down by default, the rectangles of a band left to right
    Boolean fromBottom = inOptions & kHIShapeParseFromBottom, fromRight = inOptions & kHIShapeParseFromRight;
    CFIndex n = inShape->count;
    for (CFIndex k = 0; err == 0 && k < n; k++) {
        CFIndex i = fromBottom ? n - 1 - k : k;
        if (fromBottom != fromRight) {
            // reverse only within the band: find the band that holds rect i and index into it from the other end
            CFIndex lo = i, hi = i;
            while (lo > 0 && inShape->rects[lo - 1].origin.y == inShape->rects[i].origin.y)
                lo--;
            while (hi + 1 < n && inShape->rects[hi + 1].origin.y == inShape->rects[i].origin.y)
                hi++;
            i = lo + hi - i;
        }
        err = inProc(kHIShapeEnumerateRect, inShape, &inShape->rects[i], inRefcon);
    }
    OSStatus end = inProc(kHIShapeEnumerateTerminate, inShape, NULL, inRefcon);
    return err ? err : end;
}

OSStatus HIShapeReplacePathInCGContext(HIShapeRef inShape, CGContextRef inContext)
{
    if (inShape == NULL || inContext == NULL)
        return hiParamErr;
    CGContextBeginPath(inContext);
    for (CFIndex i = 0; i < inShape->count; i++)
        CGContextAddRect(inContext, inShape->rects[i]);
    return 0;
}
