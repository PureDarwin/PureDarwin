/*
 * Apple's __exp10 / __exp10f (base-10 exponential): 10**x
 * clang turns pow(10.0, x) into these on Darwin, so they have to be as good as pow: exp(x * ln 10) multiplies the
 * rounding error of the product by x and missed even 10**1. Built with -fno-builtin-pow, or it would call itself
 */
#include <math.h>

double __exp10(double x)
{
    return pow(10.0, x);
}

float __exp10f(float x)
{
    return (float)pow(10.0, x);
}
