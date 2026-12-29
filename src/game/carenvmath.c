/* The cars' environment map: the leaf arithmetic (see carenv.h). Bit-exact against the mapped original in
 * harness\envtest.c (0x508220 and 0x507d10 as a whole). */
#include <math.h>
#include <string.h>
#include "carenv.h"

void mtxSetRotX(float *m, float deg);                                   /* 0x40cc10 (src\math\vec.c) */
void mtxSetRotY(float *m, float deg);                                   /* 0x40cc60 */
void mtxMul(const float *a, const float *b, float *out);                /* 0x40c7f0 (src\math\mtx.c) */
double vecYawAngle(const float *a, const float *b);                     /* 0x410150 (src\math\angle.c) */
int vecRotateTowards(const float *a, const float *b, float deg, float *out);   /* 0x40b4c0 (src\game\follow.c) */

static const float s_axisX[3] = {1.0f, 0.0f, 0.0f};                    /* 0x55e990 */

/* @ 0x508220  the record: [1] body, [2] GRE1, [3] GRE2 as alpha << 24 | 0xffffff, [4] the upgrades' value in all
 * four bytes (the low bytes of the arguments) */
void carEnvPack(unsigned *rec, int body, int gre1, int gre2, int upgrades)
{
    unsigned u = (unsigned)upgrades & 0xff;
    rec[1] = ((unsigned)body & 0xff) << 24 | 0xffffff;
    rec[3] = ((unsigned)gre2 & 0xff) << 24 | 0xffffff;
    rec[2] = ((unsigned)gre1 & 0xff) << 24 | 0xffffff;
    rec[4] = ((u << 8 | u) << 8 | u) << 8 | u;
}

/* @ 0x507d10 (the factor): the main model (lod < 0) or no camera: the light value; LOD 0: the light value x 1 near
 * the camera (closer than lodNear), 0 beyond lodFar, linear between (0 when they are less than 1e-6 apart). The
 * distance is (dz dz + dy dy) + dx dx, rounded to a float; the rest stays in the x87 register (53 bits) */
double carEnvFactor(const float *camPos, const float *carPos, float light, float lodNear, float lodFar, int lod)
{
    double f, s;
    float dx, dy, dz, dist;
    if (lod != 0 || !camPos)
        return light;
    dx = camPos[0] - carPos[0];
    dy = camPos[1] - carPos[1];
    dz = camPos[2] - carPos[2];
    s = (double)dz * dz + (double)dy * dy;
    s = s + (double)dx * dx;
    dist = (float)sqrt(s);
    if (dist < lodNear)
        f = 1.0;
    else if (!(dist <= lodFar))
        f = 0.0;
    else {
        double d = (double)lodFar - (double)lodNear;
        if (fabs(d) < (double)1e-06f)
            f = 0.0;
        else
            f = 1.0 - ((double)dist - (double)lodNear) / d;
    }
    return f * light;
}

/* @ 0x501d80  the model drawn for a camera: i = the first of the three LOD distances (0x14c51c8 ..) farther than
 * the camera (the Overkill, model 0, compares its first one with the second distance 0x14c51cc too), i - 1 the
 * model (-1 the main one, 0 .. 2 Car<n>LOD1 .. 3); an AI car (mode 1) at i = 0 gets LOD1 (0), never the main model.
 * The distance as 0x507d10's: (dz dz + dy dy) + dx dx on the x87 stack, the root rounded to a float; a distance
 * equal to a threshold counts as beyond it */
int carLodPick(const float *camPos, const float *carPos, int model, int mode, const float *dist)
{
    double dx = (double)camPos[0] - carPos[0], dy = (double)camPos[1] - carPos[1];
    double dz = (double)camPos[2] - carPos[2], s;
    float d;
    int i = 0;
    s = dz * dz + dy * dy;
    s = s + dx * dx;
    d = (float)sqrt(s);
    do {
        float thr = model == 0 && i == 0 ? dist[1] : dist[i];
        if (!(d >= thr))            /* (fcomp: unordered also stops, as "below") */
            break;
        i++;
    } while (i < 3);
    if (mode == 1 && i == 0)
        return 0;
    return i - 1;
}

/* __ftol (0x547e2c) of value x factor */
int carEnvScale(int value, double factor)
{
    return (int)((double)value * factor);
}

/* @ 0x507640 (its environment part): the car's movement since the last draw in its own axes (through the
 * instance's inverse, 0x448d50(car, 0x40) -> car + 0x138), the roll -20 degrees per unit along its z, the yaw of
 * its z axis; out = rotY(yaw) x rotX(roll) (0x40c7f0), the position kept for the next draw */
void carEnvTexMatrix(CARENV *e, const float *carMatrix, const float *carInverse, float *out)
{
    float d[3], l[3], dir[3], rx[16], ry[16];
    int j;
    d[0] = carMatrix[12] - e->prev[0];
    d[1] = carMatrix[13] - e->prev[1];
    d[2] = carMatrix[14] - e->prev[2];
    for (j = 0; j < 3; j++)
        l[j] = (float)(((0.0 + (double)carInverse[j] * d[0]) + (double)carInverse[4 + j] * d[1]) +
                       (double)carInverse[8 + j] * d[2]);
    e->roll = (float)((double)e->roll - (double)l[2] * 20.0f);
    mtxSetRotX(rx, e->roll);
    dir[0] = carMatrix[8], dir[1] = carMatrix[9], dir[2] = carMatrix[10];
    e->yaw = (float)vecYawAngle(s_axisX, dir);
    mtxSetRotY(ry, e->yaw);
    mtxMul(ry, rx, out);
    e->prev[0] = carMatrix[12];
    e->prev[1] = carMatrix[13];
    e->prev[2] = carMatrix[14];
}

/* frndint (round to nearest, even on a tie) + fistp, then the unsigned clamp at 255 (0x507b8d .. 0x507bb5) */
static unsigned lightByte(float v)
{
    unsigned u = (unsigned)(int)rint((double)v);
    return u > 0xff ? 0xff : u;
}

/* @ 0x507950 (its arithmetic, for a call with the light on and lod < 1)  ambientI / directI: CarLight AmbientI /
 * DirectI (0x14c5000 / 0x14c51d4), az / el: AngleAzimuth / AngleElevation (0x14c4f08 / 0x14c5380), light: car data
 * + 0xe824. LOD 0 with a camera: f = 1 nearer than lodNear, 0 beyond lodFar, 1 - (d - lodNear) / (lodFar - lodNear)
 * between (0 when they are less than 1e-6 apart); the ambient ambientI x light faded towards 255 by (a - 255) f + 255,
 * the directional directI x light (rounded to a float) by f; else both unfaded. Each rounded to a float, then to
 * the nearest integer, clamped at 255 (unsigned) -> 0xffvvvvvv. The direction: the z row of rotY(az) (0x40cc60,
 * (0, 0, 1) x its 3 x 3 at 0x507c1a) turned towards (0, 1, 0) by el degrees (0x40b4c0), then normalised unless its
 * length is under 1e-6 or within 1e-6 of 1. The x87 work in 53 bits (the harness's precision). */
void carLightCalc(const float *camPos, const float *carPos, float light, int lod, int ambientI, int directI,
                  float az, float el, float lodNear, float lodFar, unsigned *ambient, unsigned *direct, float *dir)
{
    float amb, dif, m[16], v[3], len;
    double f, a, d, l;
    unsigned b;
    int i;
    if (lod == 0 && camPos) {
        double dx = (double)camPos[0] - carPos[0], dy = (double)camPos[1] - carPos[1];
        double dz = (double)camPos[2] - carPos[2], s;
        float dist;
        s = dz * dz + dy * dy;
        s = s + dx * dx;
        dist = (float)sqrt(s);
        if (dist < lodNear)
            f = 1.0;
        else if (!(dist <= lodFar))
            f = 0.0;
        else if (fabs((double)lodFar - (double)lodNear) < (double)1e-06f)
            f = 0.0;
        else
            f = 1.0 - ((double)dist - (double)lodNear) / ((double)lodFar - (double)lodNear);
        a = (double)ambientI * light;
        if (f < 0.0)
            amb = 255.0f;
        else if (!(f <= 1.0))
            amb = (float)a;
        else
            amb = (float)((a - 255.0) * f + 255.0);
        d = (double)(float)((double)directI * light);
        if (f < 0.0)
            dif = 0.0f;
        else if (!(f <= 1.0))
            dif = (float)d;
        else
            dif = (float)(d * f);
    } else {
        amb = (float)((double)ambientI * light);
        dif = (float)((double)directI * light);
    }
    b = lightByte(amb);
    *ambient = 0xff000000u | b << 16 | b << 8 | b;
    b = lightByte(dif);
    *direct = 0xff000000u | b << 16 | b << 8 | b;
    {
        static const float up[3] = {0.0f, 1.0f, 0.0f};     /* 0x55e9a0 */
        mtxSetRotY(m, az);
        for (i = 0; i < 3; i++) {
            double acc = (double)(float)((double)m[i] * 0.0f);
            acc = (double)m[4 + i] * 0.0f + acc;
            acc = (double)m[8 + i] * 1.0f + acc;
            v[i] = (float)acc;
        }
        vecRotateTowards(v, up, el, dir);
    }
    l = sqrt(((double)dir[2] * dir[2] + (double)dir[1] * dir[1]) + (double)dir[0] * dir[0]);
    len = (float)l;
    if (!(l < (double)1e-06f) && !(fabs((double)len - 1.0) < (double)1e-06f)) {
        double k = 1.0 / (double)len;
        dir[0] = (float)((double)dir[0] * k);
        dir[1] = (float)((double)dir[1] * k);
        dir[2] = (float)((double)dir[2] * k);
    }
}
