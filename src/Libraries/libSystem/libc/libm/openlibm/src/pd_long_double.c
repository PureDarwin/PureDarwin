// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// arm64's long double is double. openlibm covers that with __strong_reference, which emits nothing on Mach-O,
// so programs that ask for sinl and friends get them here. frexpl and nanl are in pd_arm64.c
#include <complex.h>
#include <float.h>
#include <math.h>

_Static_assert(LDBL_MANT_DIG == DBL_MANT_DIG, "long double has to be double");

#define F1(name) long double name##l(long double x) { return name((double)x); }
#define F2(name) long double name##l(long double x, long double y) { return name((double)x, (double)y); }
#define FI(type, name) type name##l(long double x) { return name((double)x); }
#define C1(name) long double complex name##l(long double complex z) { return name((double complex)z); }
#define CR(name) long double name##l(long double complex z) { return name((double complex)z); }

double lgamma_r(double, int *);

F1(acos) F1(acosh) F1(asin) F1(asinh) F1(atan) F1(atanh) F1(cbrt) F1(ceil) F1(cos) F1(cosh) F1(erf) F1(erfc)
F1(exp) F1(exp2) F1(expm1) F1(fabs) F1(floor) F1(lgamma) F1(log) F1(log10) F1(log1p) F1(log2) F1(logb)
F1(nearbyint) F1(rint) F1(round) F1(sin) F1(sinh) F1(sqrt) F1(tan) F1(tanh) F1(tgamma) F1(trunc)
F2(atan2) F2(copysign) F2(fmax) F2(fmin) F2(fmod) F2(hypot) F2(nextafter) F2(pow) F2(remainder)
FI(int, ilogb) FI(long, lrint) FI(long, lround) FI(long long, llrint) FI(long long, llround)

C1(cacos) C1(cacosh) C1(casin) C1(casinh) C1(catan) C1(catanh) C1(ccos) C1(ccosh) C1(cexp) C1(clog)
C1(conj) C1(cproj) C1(csin) C1(csinh) C1(csqrt) C1(ctan) C1(ctanh)
CR(cabs) CR(carg) CR(cimag) CR(creal)

long double complex cpowl(long double complex x, long double complex y) { return cpow((double complex)x, (double complex)y); }
long double fmal(long double x, long double y, long double z) { return fma((double)x, (double)y, (double)z); }
long double lgammal_r(long double x, int *sign) { return lgamma_r((double)x, sign); }
long double remquol(long double x, long double y, int *quotient) { return remquo((double)x, (double)y, quotient); }
long double scalbnl(long double x, int n) { return scalbn((double)x, n); }

long double modfl(long double x, long double *whole)
{
    double w, part = modf((double)x, &w);
    *whole = w;
    return part;
}
