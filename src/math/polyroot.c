/* Real roots of polynomials (0x40bdc0 - 0x40c4b0): the quadratic, the cubic (Cardano) and the quartic (through its
 * resolvent cubic and two quadratics). Used by the contact response's sliding direction (0x475a40, src\phys\rbfrict.c).
 * Ported from the disassembly (scripts\disasm.py 0x40bdc0 0x40c4c0): values the original keeps on the x87 stack are
 * doubles here, values it stores are floats. The cube roots are the CRT's pow (0x547a70) with the exponent
 * (double)0.33333334f (0x554440), the arc cosine is the CRT's (0x547d60). Compared with the original in
 * harness\fricttest.c. */
#include <math.h>
#include "polyroot.h"

double x87_sin(double x);
double x87_cos(double x);
double x87_acos(double x);

#define K3 0.33333334f              /* 0x55445c */
#define K27 0.074074075f            /* 0x554458: 2 / 27 */
#define THIRD 0.3333333432674408    /* 0x554440 (a double) */

/* @ 0x40bdc0  a x^2 + b x + c = 0: the number of roots (0 .. 2); one root is written to both */
int polyQuadratic(float a, float b, float c, float *r0, float *r1)
{
    double p, D, s;
    float pf, Df;
    if (fabs((double)a) < 1e-05f) {
        if (fabs((double)b) < 1e-05f)
            return 0;
        *r1 = *r0 = (float)-((double)c / b);
        return 1;
    }
    p = (double)b / ((double)a + a);
    pf = (float)p;
    D = p * pf - (double)c / a;
    Df = (float)D;
    if (fabs(D) < 1e-06f) {
        *r1 = *r0 = -pf;
        return 1;
    }
    if (!(Df > 0.0f))
        return 0;
    s = sqrt((double)Df);
    *r0 = (float)(s - pf);
    *r1 = (float)(-s - pf);
    return 2;
}

/* @ 0x40bea0  a x^3 + b x^2 + c x + d = 0: the number of different roots found (1 .. 3; a under 1e-5: the
 * quadratic's); the unused outputs repeat a root */
int polyCubic(float a, float b, float c, float d, float *r0, float *r1, float *r2)
{
    float B, p, q, p3, Df;
    double C, B2, D, s;
    int n;
    if (fabs((double)a) < 1e-05f) {
        n = polyQuadratic(b, c, d, r0, r1);
        *r2 = n > 1 ? *r1 : *r0;
        return n;
    }
    B = (float)((double)b / a);
    C = (double)c / a;
    B2 = (double)B * B;
    p = (float)((C - B2 * K3) * K3);
    q = (float)((((B2 * B) * K27 - (C * B) * K3) + (double)d / a) * 0.5f);
    p3 = (float)(((double)p * p) * p);
    D = (double)q * q + p3;
    Df = (float)D;
    if (fabs(D) < 1e-06f) {
        if (fabs((double)q) < 1e-06f) {
            *r2 = 0.0f;
            *r1 = 0.0f;
            *r0 = 0.0f;
            n = 1;
        } else {
            double u;
            q = -q;
            u = q < 0.0f ? -pow(-(double)q, THIRD) : pow((double)q, THIRD);
            *r0 = (float)(u + u);
            *r2 = (float)-u;
            *r1 = (float)-u;
            n = 2;
        }
    } else if (Df < 0.0f) {
        double m = sqrt(-(double)p3), phi = x87_acos(-((double)q / m)) * K3, s1;
        float t2 = (float)(sqrt(-(double)p) * 2.0), c1;
        c1 = (float)((x87_cos(phi) * t2) * 0.5f);
        s1 = ((x87_sin(phi) * sqrt(3.0)) * t2) * 0.5f;
        *r0 = (float)((double)c1 + c1);
        *r1 = (float)(-(double)c1 - s1);
        *r2 = (float)(s1 - c1);
        n = 3;
    } else {
        double sd = sqrt((double)Df), u, v, U, V;
        float sdf = (float)sd, uf, vf, Uf;
        u = sd - q;
        uf = (float)u;
        U = u < 0.0 ? -pow(-(double)uf, THIRD) : pow((double)uf, THIRD);
        Uf = (float)U;
        v = (double)sdf + q;
        vf = (float)v;
        V = v < 0.0 ? -pow(-(double)vf, THIRD) : pow((double)vf, THIRD);
        *r2 = *r1 = *r0 = (float)(-V + Uf);
        n = 1;
    }
    s = (double)B * K3;
    *r0 = (float)(*r0 - s);
    *r1 = (float)(*r1 - s);
    *r2 = (float)(*r2 - s);
    return n;
}

/* @ 0x40c180  x^4 + a x^3 + b x^2 + c x + d = 0: the number of roots found (0 .. 4) */
int polyQuartic(float a, float b, float c, float d, float *r0, float *r1, float *r2, float *r3)
{
    double A2 = (double)a * a, V, s;
    float p = (float)(b - A2 * 0.375f);
    float q = (float)(((A2 * a) * 0.125f - ((double)a * b) * 0.5f) + c);
    float r = (float)(((((double)b * 0.0625f - A2 * 0.01171875f) * A2) - ((double)a * c) * 0.25f) + d);
    float z, u, v, vf, w1, w2;
    int n, n1;
    if (fabs((double)r) < 1e-06f) {
        *r0 = 0.0f;
        n = polyCubic(1.0f, 0.0f, p, q, r1, r2, r3) + 1;
        if (n == 1)
            *r3 = *r2 = *r1 = *r0;
    } else {
        polyCubic(1.0f, (float)(p * -0.5f), -r, (float)(((double)r * p) * 0.5f - ((double)q * q) * 0.125f), r0, r1,
                  r2);
        z = *r0;
        u = (float)((double)z * z - r);
        v = (float)(((double)z + z) - p);
        if (fabs((double)u) < 1e-06f)
            u = 0.0f;
        else if (!(u > 0.0f))
            return 0;
        else
            u = (float)sqrt((double)u);
        if (fabs((double)v) < 1e-06f)
            V = 0.0;
        else if (!(v > 0.0f))
            return 0;
        else
            V = sqrt((double)v);
        vf = (float)V;
        w1 = q < 0.0f ? (float)-V : (float)V;
        n1 = polyQuadratic(1.0f, w1, (float)((double)z - u), r0, r1);
        w2 = q < 0.0f ? vf : -vf;
        if (n1 == 1) {
            n = polyQuadratic(1.0f, w2, (float)((double)u + z), r1, r2) + 1;
            *r3 = *r2;
        } else if (n1 == 2) {
            n = polyQuadratic(1.0f, w2, (float)((double)u + z), r2, r3) + 2;
        } else {
            n = polyQuadratic(1.0f, w2, (float)((double)u + z), r0, r1);
            *r3 = *r2 = *r1;
        }
    }
    s = (double)a * 0.25f;
    *r0 = (float)(*r0 - s);
    *r1 = (float)(*r1 - s);
    *r2 = (float)(*r2 - s);
    *r3 = (float)(*r3 - s);
    return n;
}
