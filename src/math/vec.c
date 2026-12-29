/* Vector and matrix-row helpers of the math module. */
#include <math.h>
#include <string.h>
#include "rc_base.h"

#define DEG2RAD 0.017453292f

/* @ 0x40cbb0  position (row 3) of a matrix */
void mtxGetPos(const float *m, float *out)
{
    out[0] = m[12];
    out[1] = m[13];
    out[2] = m[14];
}

/* @ 0x40cbd0  row 1 (local Y axis) */
void mtxGetAxisY(const float *m, float *out)
{
    out[0] = m[4];
    out[1] = m[5];
    out[2] = m[6];
}

/* @ 0x40cbf0  row 2 (local Z axis, the "direction") */
void mtxGetAxisZ(const float *m, float *out)
{
    out[0] = m[8];
    out[1] = m[9];
    out[2] = m[10];
}

/* Same angle handling as mtxRotX: cosine of the unrounded radians, sine of the float-rounded ones. */
static void sincos_deg(float deg, float *s, float *c)
{
    double rad = (double)deg * (double)DEG2RAD;
    *c = (float)cos(rad);
    *s = (float)sin((double)(float)rad);
}

/* @ 0x40cc10  m = rotation about X by deg */
void mtxSetRotX(float *m, float deg)
{
    float s, c;
    sincos_deg(deg, &s, &c);
    memset(m, 0, 16 * sizeof(float));
    m[0] = 1.0f;
    m[15] = 1.0f;
    m[5] = c;
    m[6] = s;
    m[9] = -s;
    m[10] = c;
}

/* @ 0x40cc60  m = rotation about Y by deg */
void mtxSetRotY(float *m, float deg)
{
    float s, c;
    sincos_deg(deg, &s, &c);
    memset(m, 0, 16 * sizeof(float));
    m[5] = 1.0f;
    m[15] = 1.0f;
    m[0] = c;
    m[2] = -s;
    m[8] = s;
    m[10] = c;
}

/* @ 0x40ccb0  m = rotation about Z by deg */
void mtxSetRotZ(float *m, float deg)
{
    float s, c;
    sincos_deg(deg, &s, &c);
    memset(m, 0, 16 * sizeof(float));
    m[10] = 1.0f;
    m[15] = 1.0f;
    m[0] = c;
    m[1] = s;
    m[4] = -s;
    m[5] = c;
}

/* @ 0x40cd00  normalise in place; 0 when the length is below 1e-6, already-unit vectors are left alone. */
int vecNormalize(float *v)
{
    float len = (float)sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]);
    double inv;
    if (len < 1e-06f)
        return 0;
    if (fabs((double)len - 1.0) >= 1e-06f) {
        inv = 1.0 / (double)len;
        v[0] = (float)(inv * v[0]);
        v[1] = (float)(inv * v[1]);
        v[2] = (float)(inv * v[2]);
    }
    return 1;
}

/* @ 0x4159b0  b made perpendicular to a: a x (b x a), the cross b x a normalised first and the result after (each
 * left alone below 1e-6 or at length 1). The x87 order of the original: the first cross stays in registers (the
 * first length test uses the unrounded root, the division its float), the second length adds the unrounded z. */
void vecPerpTo(const float *a, const float *b, float *out)
{
    double c0 = (double)b[1] * a[2] - (double)a[1] * b[2];
    double c1 = (double)a[0] * b[2] - (double)b[0] * a[2];
    double c2 = (double)a[1] * b[0] - (double)a[0] * b[1];
    double ld = sqrt((c2 * c2 + c1 * c1) + c0 * c0), o2;
    float l = (float)ld;
    if (ld >= 1e-06f && fabs((double)l - 1.0) >= 1e-06f) {
        double k = 1.0 / (double)l;
        c0 = c0 * k;
        c1 = c1 * k;
        c2 = c2 * k;
    }
    out[0] = (float)(c2 * a[1] - c1 * a[2]);
    out[1] = (float)(c0 * a[2] - c2 * a[0]);
    o2 = c1 * a[0] - c0 * a[1];
    out[2] = (float)o2;
    l = (float)sqrt((o2 * o2 + (double)out[1] * out[1]) + (double)out[0] * out[0]);
    if (l >= 1e-06f && fabs((double)l - 1.0) >= 1e-06f) {
        double k = 1.0 / (double)l;
        out[0] = (float)(k * out[0]);
        out[1] = (float)(k * out[1]);
        out[2] = (float)(k * out[2]);
    }
}
