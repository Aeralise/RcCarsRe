/* x87 helpers so reconstructed code uses the same instructions as the original VC6 build
 * (fsin / fcos / fpatan) instead of the modern CRT's SSE2 implementations. */
#include <math.h>
#include "rc_base.h"

#ifdef _M_IX86

double x87_sin(double x)
{
    double r;
    __asm {
        fld x
        fsin
        fstp r
    }
    return r;
}

double x87_cos(double x)
{
    double r;
    __asm {
        fld x
        fcos
        fstp r
    }
    return r;
}

double x87_tan(double x)
{
    double r;
    __asm {
        fld x
        fptan
        fstp st(0)
        fstp r
    }
    return r;
}

/* fpatan: atan(y / x) in the quadrant of (x, y) */
double x87_atan2(double y, double x)
{
    double r;
    __asm {
        fld y
        fld x
        fpatan
        fstp r
    }
    return r;
}

/* floor() as used by the original (VC6 CRT 0x548195); the C library result is identical for finite input. */
double crt_floor(double x)
{
    return floor(x);
}

/* acos as the VC6 CRT computes it (_CIacos 0x547d60): atan2(sqrt((1 + x) * (1 - x)), x) with fpatan, at the
 * caller's precision (the CRT only forces round-to-nearest). x = -1 loads the 64-bit pi (fldpi), x = 1 gives 0. */
double x87_acos(double x)
{
    double r;
    __asm {
        fld x
        fld1
        fadd st(0), st(1)
        fld1
        fsub st(0), st(2)
        fmulp st(1), st(0)
        fsqrt
        fxch st(1)
        fpatan
        fstp r
    }
    return r;
}

/* asin as the VC6 CRT computes it (_CIasin 0x547c90): atan2(x, sqrt((1 + x) * (1 - x))) with fpatan */
double x87_asin(double x)
{
    double r;
    __asm {
        fld x
        fld1
        fadd st(0), st(1)
        fld1
        fsub st(0), st(2)
        fmulp st(1), st(0)
        fsqrt
        fpatan
        fstp r
    }
    return r;
}

/* acos(x) * k without rounding acos in between, so that x = -1 keeps the full 64-bit pi of the original */
double x87_acos_scaled(double x, float k)
{
    double r;
    if (x == -1.0) {
        __asm {
            fldpi
            fmul k
            fstp r
        }
        return r;
    }
    __asm {
        fld x
        fld1
        fadd st(0), st(1)
        fld1
        fsub st(0), st(2)
        fmulp st(1), st(0)
        fsqrt
        fxch st(1)
        fpatan
        fmul k
        fstp r
    }
    return r;
}

#else /* the 64-bit game: no inline x87; the C library (results may differ in the last bit) */

double x87_sin(double x) { return sin(x); }
double x87_cos(double x) { return cos(x); }
double x87_tan(double x) { return tan(x); }
double x87_atan2(double y, double x) { return atan2(y, x); }
double crt_floor(double x) { return floor(x); }
double x87_acos(double x) { return atan2(sqrt((1.0 + x) * (1.0 - x)), x); }
double x87_acos_scaled(double x, float k) { return x87_acos(x) * k; }
double x87_asin(double x) { return atan2(x, sqrt((1.0 + x) * (1.0 - x))); }

#endif
