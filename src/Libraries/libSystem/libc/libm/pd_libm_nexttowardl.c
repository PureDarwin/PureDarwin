/*
 * nexttowardl(3), and nexttoward(3) on arm64. openlibm aliases it to nextafterl with __strong_reference,
 * which emits nothing on Mach-O; for long double the two are identical.
 */
#include <float.h>
#include <math.h>

long double nexttowardl(long double x, long double y)
{
#if LDBL_MANT_DIG == DBL_MANT_DIG
    // arm64: long double is double, and openlibm builds no *l functions
    return nextafter((double)x, (double)y);
#else
    return nextafterl(x, y);
#endif
}

#if LDBL_MANT_DIG == DBL_MANT_DIG
// openlibm's nexttoward lives in ld80/, which arm64 does not build
double nexttoward(double x, long double y)
{
    return nextafter(x, (double)y);
}
#endif
