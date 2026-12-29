/* Angles between vectors (0x410080 - 0x410150). The original returns them unrounded in ST0. */
#include <math.h>
#include "rc_base.h"
#include "geom.h"

double x87_acos_scaled(double x, float k);

#define RAD2DEG 57.2957763671875f   /* 0x554394 */

/* @ 0x410080  cosine of the angle between a and b, clamped to [-1, 1]; 0 for a zero vector */
double vecCosAngle(const float *a, const float *b)
{
    float lb = (float)sqrt(((double)b[2] * b[2] + (double)b[1] * b[1]) + (double)b[0] * b[0]);
    double p = sqrt(((double)a[2] * a[2] + (double)a[1] * a[1]) + (double)a[0] * a[0]) * lb, c;
    if (fabs(p) < 1e-06f)
        return 0.0f;
    c = (((double)a[2] * b[2] + (double)a[1] * b[1]) + (double)a[0] * b[0]) / p;
    if (c < -1.0f)
        return -1.0f;
    if (c > 1.0f)
        return 1.0f;
    return c;
}

/* @ 0x410130  angle between a and b in degrees, 0 .. 180 */
double vecAngle(const float *a, const float *b)
{
    return x87_acos_scaled(vecCosAngle(a, b), RAD2DEG);
}

/* @ 0x410150  signed angle from a to b in the XZ plane, degrees, -180 .. 180 */
double vecYawAngle(const float *a, const float *b)
{
    float ha[3], hb[3];
    double ang;
    ha[1] = 0.0f;
    hb[1] = 0.0f;
    ha[0] = a[0];
    ha[2] = a[2];
    hb[0] = b[0];
    hb[2] = b[2];
    ang = x87_acos_scaled(vecCosAngle(ha, hb), RAD2DEG);
    if (ang < 0.0f)
        ang = 0.0f;
    else if (ang > 180.0f)
        ang = 180.0f;
    if ((double)ha[2] * hb[0] - (double)hb[2] * ha[0] < 0.0f)
        ang = -ang;
    return ang;
}

/* @ 0x410380  signed angle from a to b in the YZ plane, degrees, -180 .. 180 */
double vecPitchAngle(const float *a, const float *b)
{
    float ha[3], hb[3];
    double ang;
    ha[0] = 0.0f;
    hb[0] = 0.0f;
    ha[1] = a[1];
    ha[2] = a[2];
    hb[1] = b[1];
    hb[2] = b[2];
    ang = x87_acos_scaled(vecCosAngle(ha, hb), RAD2DEG);
    if (ang < 0.0f)
        ang = 0.0f;
    else if (ang > 180.0f)
        ang = 180.0f;
    if ((double)hb[2] * ha[1] - (double)hb[1] * ha[2] < 0.0f)
        ang = -ang;
    return ang;
}
