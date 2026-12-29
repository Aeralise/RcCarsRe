/* The stone wind's forces (RCCARS.exe 0x50d560, called by the stone's forces 0x50d7e0 for a stone with ExtForces /
 * fWindBlow; src\game\stone.c). The arithmetic is the x87's at 53 bits (double); harness\noisetest.c compares it
 * with the original bit for bit. */
#include <math.h>
#include <string.h>
#include "noise.h"

void mtxSetRotY(float *m, float deg);   /* 0x40cc60 (src\math\vec.c) */

/* @ 0x50d560 */
void stoneWind(const NOISE *g, float *time, float dt, float mass, const float *point, const float *home,
               const float *matrix, int *n, float (*pts)[3], float (*forces)[3])
{
    static const float ahead[3] = {0.0f, 0.0f, 1.0f};      /* 0x55e9b0 */
    float p[3], rot[16], v[3], d, ey, ez, len;
    double x, k, ex, inv, sum;
    int i;
    *time = (float)((double)dt * (double)0.03f + (double)*time);
    p[0] = 0.0f, p[1] = *time, p[2] = 0.0f;
    mtxSetRotY(rot, (float)(noiseValue(g, p) * (double)360.0f));
    for (i = 0; i < 3; i++) {                               /* ahead through the rotation's 3 x 3 part */
        v[i] = (float)((double)rot[i] * (double)ahead[0]);
        sum = (double)v[i] + (double)rot[4 + i] * (double)ahead[1];
        sum = sum + (double)rot[8 + i] * (double)ahead[2];
        v[i] = (float)sum;
    }
    memcpy(pts[*n], point, 12);                             /* (data + 0x180: the body's place) */
    forces[*n][0] = (float)((double)v[0] * (double)mass);
    forces[*n][1] = (float)((double)v[1] * (double)mass);
    forces[*n][2] = (float)((double)v[2] * (double)mass);
    (*n)++;
    /* towards home (data + 0x4c: the stone's place at its init): the x / z distance d, the strength 0 below 3,
     * full above 5 */
    x = (double)home[0] - (double)matrix[12];
    {
        double z = (double)home[2] - (double)matrix[14];
        d = (float)sqrt(z * z + x * x);
    }
    if (!(d >= 3.0f))                                       /* (fcomp: C0 also when unordered) */
        k = 0.0;
    else if (d > 5.0f)
        k = (double)mass;
    else
        k = (double)mass * ((double)d - 3.0f) * 0.5f;      /* (0x554710's 2.0 is never below 1e-6) */
    ex = (double)home[0] - (double)matrix[12];
    ey = (float)((double)home[1] - (double)matrix[13]);
    {
        double z = (double)home[2] - (double)matrix[14];
        ez = (float)z;
        sum = z * (double)ez + (double)ey * (double)ey;
        sum = sum + ex * ex;
        sum = sqrt(sum);
        len = (float)sum;
    }
    if (sum >= 1e-06f && fabs((double)len - 1.0f) >= 1e-06f) {
        inv = 1.0f / (double)len;
        ex = ex * inv;
        ey = (float)((double)ey * inv);
        ez = (float)((double)ez * inv);
    }
    memcpy(pts[*n], point, 12);
    forces[*n][0] = (float)(ex * k);
    forces[*n][1] = (float)((double)ey * k);
    forces[*n][2] = (float)((double)ez * k);
    (*n)++;
}
