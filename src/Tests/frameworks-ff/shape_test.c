// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreGraphics/CoreGraphics.h>
#include "common.h"

typedef const struct __HIShape *HIShapeRef;
typedef struct __HIShape *HIMutableShapeRef;
extern HIShapeRef HIShapeCreateWithRect(const CGRect *);
extern HIMutableShapeRef HIShapeCreateMutable(void);
extern HIShapeRef HIShapeCreateUnion(HIShapeRef, HIShapeRef);
extern HIShapeRef HIShapeCreateIntersection(HIShapeRef, HIShapeRef);
extern HIShapeRef HIShapeCreateDifference(HIShapeRef, HIShapeRef);
extern CGRect *HIShapeGetBounds(HIShapeRef, CGRect *);
extern Boolean HIShapeIsEmpty(HIShapeRef);
extern Boolean HIShapeIsRectangular(HIShapeRef);
extern Boolean HIShapeIntersectsRect(HIShapeRef, const CGRect *);
extern int HIShapeEnumerate(HIShapeRef, unsigned, int (*)(int, HIShapeRef, const CGRect *, void *), void *);
extern int HIShapeUnionWithRect(HIMutableShapeRef, const CGRect *);

static int count(int msg, HIShapeRef s, const CGRect *r, void *refcon)
{
    if (msg == 2)
        (*(int *)refcon)++;
    return 0;
}

int main(void)
{
    CGRect a = CGRectMake(0, 0, 10, 10), b = CGRectMake(5, 5, 10, 10), out;
    HIShapeRef sa = HIShapeCreateWithRect(&a), sb = HIShapeCreateWithRect(&b);
    CHECK(HIShapeIsRectangular(sa) && !HIShapeIsEmpty(sa), "a rectangle is rectangular");
    HIShapeRef u = HIShapeCreateUnion(sa, sb), i = HIShapeCreateIntersection(sa, sb), d = HIShapeCreateDifference(sa, sb);
    HIShapeGetBounds(i, &out);
    CHECK(out.origin.x == 5 && out.origin.y == 5 && out.size.width == 5 && out.size.height == 5, "intersection is 5,5 5x5");
    HIShapeGetBounds(u, &out);
    CHECK(out.size.width == 15 && out.size.height == 15 && !HIShapeIsRectangular(u), "union bounds 15x15, not rectangular");
    int n = 0;
    HIShapeEnumerate(u, 1, count, &n);
    CHECK(n == 3, "union is three bands: %d", n);
    n = 0;
    HIShapeEnumerate(d, 1, count, &n);
    CHECK(n == 2, "difference is two rectangles: %d", n);
    CGRect inside = CGRectMake(12, 12, 1, 1), hole = CGRectMake(11, 0, 3, 3);
    CHECK(HIShapeIntersectsRect(u, &inside) && !HIShapeIntersectsRect(u, &hole), "hit tests");
    HIMutableShapeRef m = HIShapeCreateMutable();
    CHECK(HIShapeIsEmpty(m), "empty shape");
    HIShapeUnionWithRect(m, &a);
    HIShapeUnionWithRect(m, &b);
    n = 0;
    HIShapeEnumerate(m, 1, count, &n);
    CHECK(n == 3, "mutable union matches: %d", n);
    DONE("HIShape");
}
