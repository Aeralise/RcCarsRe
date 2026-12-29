/* The "follow" library (0x471b20 - 0x4722c0) and the scalar / vector helpers it uses (0x49d830, 0x49d8d0, 0x40ba70 -
 * 0x40bae0, 0x4507a0, 0x415890, 0x40b4c0). Ported from the disassembly (research\reimpl\camera_R2.md); the x87
 * code keeps intermediate values in registers, here a double stands for a register value and every (float) cast is a
 * store of the original. All of it is in the bit-exact harness (harness\camtest.c). */
#include <math.h>
#include <string.h>
#include "follow.h"
#include "geom.h"

void quatFromAxisAngle(float deg, const float *axis, float *q);        /* 0x407cf0 (math\mtx.c) */
void quatToMatrix(const float *q, float *m);                            /* 0x407d40 (math\quat.c) */
void mtxSetRotY(float *m, float deg);                                   /* 0x40cc60 (math\vec.c) */
int vecNormalize(float *v);                                             /* 0x40cd00 (math\vec.c) */
int mtxRotOnto(const float *a, const float *b, float *out);             /* 0x407620 (math\mtx.c) */
int mtxInverse(const float *m, float *out);                             /* 0x40b1f0 (phys\rbody.c) */

static const SMOOTHER s_defaults = {0.0f, 0.0f, 2e6f, 2e6f, 2e6f, 2e6f, 0.0f};  /* 0x564860 */
static const float s_zero[3] = {0.0f, 0.0f, 0.0f};                      /* 0x70c998 */
static const float s_axisX[3] = {1.0f, 0.0f, 0.0f};                     /* 0x55e990 */
static const float s_axisY[3] = {0.0f, 1.0f, 0.0f};                     /* 0x55e9a0 */
static const float s_axisZ[3] = {0.0f, 0.0f, 1.0f};                     /* 0x55e9b0 */
static const float s_back[3] = {0.0f, 0.0f, -1.0f};                     /* 0x55e9e0 */

/* @ 0x49d8d0  cur moved towards target by at most rate * dt; the result stays in ST0 (not rounded to float) */
double moveTowards(float cur, float target, float rate, float dt)
{
    double step = (double)rate * dt;
    if (fabs((double)cur - target) < step)
        return target;
    return cur < target ? step + cur : cur - step;
}

/* @ 0x49d830  clamp(|a - b| / range, 0, 1) ^ power; 0 when range < 1e-6 (0x547a70 is the CRT's pow) */
double ratioPow(float a, float range, float power, float b)
{
    double v;
    float q;
    if (range < 1e-06f)
        return 0.0f;
    v = fabs((double)a - b);
    if (v < 0.0f)
        v = 0.0f;
    else if (v > range)
        v = range;
    v = v / range;
    q = (float)v;
    if (v < 0.0f)
        q = 0.0f;
    else if (q > 1.0f)
        q = 1.0f;
    return pow((double)q, (double)power);
}

/* @ 0x4722c0  one step of a smoother: *out = the change of x. Outside [goal - below, goal + above] x is pulled to
 * the band's edge at clampRate per second; inside (1e-6 slack) it goes on to the goal by gain (x the power term) x
 * dt, less what the clamp moved. The default record jumps to the goal. */
void smootherStep(float x, float dt, const SMOOTHER *p, float *out)
{
    double lo, hi, r, g;
    float t, rf, d, s;
    if (!out)
        return;
    *out = 0.0f;
    if ((double)p->deadZone + 1e-06f > fabs((double)x - p->goal))
        return;
    lo = (double)p->goal - p->below;
    if (x < lo)
        t = (float)lo;
    else {
        hi = (double)p->above + p->goal;
        t = x <= hi ? x : (float)hi;
    }
    r = moveTowards(x, t, p->clampRate, dt);
    rf = (float)r;
    d = (float)fabs(r - x);
    if (r < ((double)p->above + p->goal) + 1e-06f && r > ((double)p->goal - p->below) - 1e-06f) {
        g = p->gain;
        if (!(fabs((double)p->power) < 1e-06f))
            g = ratioPow(p->goal, x < p->goal ? p->below : p->above, p->power, rf) * p->gain;
        g = g * dt - d;
        s = g < 0.0f ? 0.0f : g > 2e6f ? 2e6f : (float)g;
        r = moveTowards(rf, p->goal, s, 1.0f);
    }
    *out = (float)(r - x);
}

/* @ 0x40ba70  v mapped from [i0, i1] to [o0, o1]; 0 when |i1 - i0| < 1e-6 */
double mapRange(float o0, float o1, float i0, float i1, float v)
{
    double d = (double)i1 - i0;
    if (fabs(d) < 1e-06f)
        return 0.0f;
    return (((double)o1 - o0) * ((double)v - i0)) / d + o0;
}

/* @ 0x40bab0 */
double vecLength(const float *v)
{
    return sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]);
}

/* @ 0x40bae0 */
void vecScale(float *v, float s)
{
    v[0] = (float)((double)s * v[0]);
    v[1] = (float)((double)s * v[1]);
    v[2] = (float)((double)s * v[2]);
}

/* @ 0x4507a0  out = a x b */
void vecCross(const float *a, const float *b, float *out)
{
    out[0] = (float)((double)b[2] * a[1] - (double)a[2] * b[1]);
    out[1] = (float)((double)a[2] * b[0] - (double)a[0] * b[2]);
    out[2] = (float)((double)a[0] * b[1] - (double)b[0] * a[1]);
}

/* normalise as the inlined code does: left alone below 1e-6 (tested on the unrounded root) or at length 1 */
static void normInline(float *v)
{
    double l = sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]), k;
    float lf = (float)l;
    if (!(l < 1e-06f) && !(fabs((double)lf - 1.0f) < 1e-06f)) {
        k = (double)1.0f / lf;
        v[0] = (float)(v[0] * k);
        v[1] = (float)(v[1] * k);
        v[2] = (float)(v[2] * k);
    }
}

/* @ 0x415890  out = v turned by deg degrees about the axis (normalised here): v times the matrix of the axis-angle
 * quaternion (0x407cf0 / 0x407d40), every partial sum stored. Nothing is written when |axis| < 1e-6. out is written
 * component by component while v is read, as in the original (callers pass separate vectors). */
void vecRotateAxis(const float *v, const float *axis, float deg, float *out)
{
    float n[3], q[4], m[16], lf;
    double l, k;
    int j;
    n[0] = axis[0], n[1] = axis[1], n[2] = axis[2];
    l = sqrt(((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0]);
    lf = (float)l;
    if (l < 1e-06f)
        return;
    if (!(fabs((double)lf - 1.0f) < 1e-06f)) {
        k = (double)1.0f / lf;
        n[0] = (float)(n[0] * k);
        n[1] = (float)(n[1] * k);
        n[2] = (float)(n[2] * k);
    }
    quatFromAxisAngle(deg, n, q);
    quatToMatrix(q, m);
    for (j = 0; j < 3; j++) {
        out[j] = (float)((double)m[j] * v[0]);
        out[j] = (float)((double)m[4 + j] * v[1] + out[j]);
        out[j] = (float)((double)m[8 + j] * v[2] + out[j]);
    }
}

/* @ 0x40b4c0  out = a turned towards b by at most deg degrees, its length between |a| and |b| by the part of the
 * angle done; b itself when the angle is under 0.1 degrees. In the frame x = a, y = a x b, z = a x y (0x408540)
 * the result is the x axis turned about y by the limited angle (0x40cc60), taken back through the frame's inverse
 * (0x40b1f0). Returns 1 when b is reached (within 0.0001 degrees). (0x471ca0 pushes two more zero arguments that
 * this function does not read.) */
int vecRotateTowards(const float *a, const float *b, float deg, float *out)
{
    float na[3], nb[3], c[3], d[3], v[3], V[16], R[16], I[16], angf, lim, len;
    double ang, acc;
    int j;
    na[0] = a[0], na[1] = a[1], na[2] = a[2];
    nb[0] = b[0], nb[1] = b[1], nb[2] = b[2];
    normInline(na);
    normInline(nb);
    c[0] = (float)((double)nb[2] * na[1] - (double)nb[1] * na[2]);
    c[1] = (float)((double)na[2] * nb[0] - (double)nb[2] * na[0]);
    c[2] = (float)((double)nb[1] * na[0] - (double)na[1] * nb[0]);
    ang = vecAngle(na, nb);
    angf = (float)ang;
    if (ang < 0.1f) {
        out[0] = b[0], out[1] = b[1], out[2] = b[2];
        return 1;
    }
    if (angf < 0.0f)
        lim = 0.0f;
    else if (angf > deg)
        lim = deg;
    else
        lim = angf;
    normInline(c);
    d[0] = (float)((double)c[2] * na[1] - (double)c[1] * na[2]);
    d[1] = (float)((double)na[2] * c[0] - (double)c[2] * na[0]);
    d[2] = (float)((double)c[1] * na[0] - (double)na[1] * c[0]);
    memset(I, 0, sizeof(I));                /* (the original's is an uninitialised local when the frame is singular) */
    mtxViewFromAxes(s_zero, na, c, d, V);
    mtxSetRotY(R, lim);
    for (j = 0; j < 3; j++) {               /* (1, 0, 0) through the turn */
        v[j] = (float)((double)R[j] * s_axisX[0]);
        acc = v[j];
        acc = (double)s_axisX[1] * R[4 + j] + acc;
        acc = (double)s_axisX[2] * R[8 + j] + acc;
        v[j] = (float)acc;
    }
    mtxInverse(V, I);
    for (j = 0; j < 3; j++) {
        out[j] = (float)((double)I[j] * v[0]);
        acc = out[j];
        acc = (double)I[4 + j] * v[1] + acc;
        acc = (double)I[8 + j] * v[2] + acc;
        out[j] = (float)acc;
    }
    len = (float)mapRange((float)vecLength(a), (float)vecLength(b), 0.0f, angf, lim);
    vecScale(out, len);
    return (double)angf - 0.0001f > lim ? 0 : 1;
}

/* @ 0x471b20 */
int followInit(FOLLOW *f)
{
    f->dist = s_defaults;
    f->height = s_defaults;
    f->azimuth = s_defaults;
    f->look = s_defaults;
    memcpy(f->pos, s_zero, sizeof(s_zero));
    memcpy(f->right, s_axisX, sizeof(s_axisX));
    memcpy(f->up, s_axisY, sizeof(s_axisY));
    memcpy(f->dir, s_axisZ, sizeof(s_axisZ));
    memset(f->prevM, 0, sizeof(f->prevM));
    return 1;
}

/* @ 0x471c00  the four records; NULL leaves the defaults */
void followSetParams(FOLLOW *f, const SMOOTHER *a, const SMOOTHER *b, const SMOOTHER *c, const SMOOTHER *d)
{
    f->dist = s_defaults;
    f->height = s_defaults;
    f->azimuth = s_defaults;
    f->look = s_defaults;
    if (a)
        f->dist = *a;
    if (b)
        f->height = *b;
    if (c)
        f->azimuth = *c;
    if (d)
        f->look = *d;
}

/* out = v times the 3 x 3 part of m, one register sum per component starting from 0 */
static void rotRows(const float *m, const float *v, float *out)
{
    float t[3];
    double acc;
    int j, k;
    for (j = 0; j < 3; j++) {
        acc = 0.0f;
        for (k = 0; k < 3; k++)
            acc = (double)m[4 * k + j] * v[k] + acc;
        t[j] = (float)acc;
    }
    out[0] = t[0], out[1] = t[1], out[2] = t[2];
}

/* @ 0x471ca0  the step: the position in the target frame m (through its inverse 0x40b1f0) as height, horizontal
 * distance and azimuth about (0, 0, -1); the three eased (B, A, C in this order); back to the world; then the
 * direction: its heading snapped to the target's (0x410150), the rest of the angle eased by D (0x40b4c0); right =
 * dir x (0, 1, 0), up = right x dir; looking straight up the old up / right are turned with the direction
 * (0x407620). Returns 0 (direction and prevM untouched, the position already moved) when the position is on the
 * target. dt >= 2e6: prevM is set first. */
int followStep(FOLLOW *f, const float *m, float dt)
{
    float inv[16], L[3], P2[3], R[16], T[3], D[3], old[3], U[3], tmp[3];
    float dxz, y, a, dy, dd, da, lf, a2;
    double l, k, acc, d2;
    int j, i;
    if (!(dt < 2e6f))
        memcpy(f->prevM, m, sizeof(f->prevM));
    memset(inv, 0, sizeof(inv));            /* (an uninitialised local in the original when m is singular) */
    mtxInverse(m, inv);
    for (j = 0; j < 3; j++) {
        L[j] = (float)((double)inv[j] * f->pos[0]);
        L[j] = (float)((double)inv[4 + j] * f->pos[1] + L[j]);
        L[j] = (float)((double)inv[8 + j] * f->pos[2] + L[j]);
        L[j] = (float)((double)inv[12 + j] + L[j]);
    }
    l = sqrt((double)L[0] * L[0] + (double)L[2] * L[2]);
    dxz = (float)l;
    y = L[1];
    a = l > 1e-06f ? (float)vecYawAngle(s_back, L) : 0.0f;
    smootherStep(y, dt, &f->height, &dy);
    smootherStep(dxz, dt, &f->dist, &dd);
    smootherStep(a, dt, &f->azimuth, &da);
    L[0] = 0.0f;
    L[2] = (float)-((double)dd + dxz);
    L[1] = (float)((double)dy + y);
    mtxSetRotY(R, (float)((double)da + a));
    for (j = 0; j < 3; j++) {
        acc = 0.0f;
        for (i = 0; i < 3; i++)
            acc = (double)R[4 * i + j] * L[i] + acc;
        P2[j] = (float)acc;
        P2[j] = (float)((double)R[12 + j] + P2[j]);
    }
    for (j = 0; j < 3; j++) {
        f->pos[j] = (float)((double)m[j] * P2[0]);
        f->pos[j] = (float)((double)P2[1] * m[4 + j] + f->pos[j]);
        f->pos[j] = (float)((double)P2[2] * m[8 + j] + f->pos[j]);
        f->pos[j] = (float)((double)m[12 + j] + f->pos[j]);
    }
    mtxGetPos(m, T);
    D[0] = (float)((double)T[0] - f->pos[0]);
    D[1] = (float)((double)T[1] - f->pos[1]);
    d2 = (double)T[2] - f->pos[2];          /* stays in the register for the first factor of its square */
    D[2] = (float)d2;
    l = sqrt((d2 * D[2] + (double)D[1] * D[1]) + (double)D[0] * D[0]);
    lf = (float)l;
    if (l < 1e-06f)
        return 0;
    if (!(fabs((double)lf - 1.0f) < 1e-06f)) {
        k = (double)1.0f / lf;
        D[0] = (float)(k * D[0]);
        D[1] = (float)(D[1] * k);
        D[2] = (float)(D[2] * k);
    }
    old[0] = f->dir[0], old[1] = f->dir[1], old[2] = f->dir[2];
    if (vecAngle(D, f->dir) > 1e-06f) {
        mtxSetRotY(R, (float)vecYawAngle(f->dir, D));
        rotRows(R, f->dir, f->dir);
        l = vecAngle(D, f->dir);
        a2 = (float)l;
        if (l > 1e-06f) {
            smootherStep(a2, dt, &f->look, &a2);
            vecRotateTowards(f->dir, D, (float)fabs(a2), tmp);
            f->dir[0] = tmp[0], f->dir[1] = tmp[1], f->dir[2] = tmp[2];
        }
    }
    U[0] = s_axisY[0], U[1] = s_axisY[1], U[2] = s_axisY[2];   /* (0x40cbd0(m) is called first; its result is
                                                                 * overwritten with the world's up) */
    if (vecAngle(U, f->dir) < 0.0001f) {
        mtxRotOnto(old, f->dir, R);
        rotRows(R, f->up, f->up);
        rotRows(R, f->right, f->right);
    } else {
        f->right[0] = (float)((double)U[2] * f->dir[1] - (double)U[1] * f->dir[2]);
        f->right[1] = (float)((double)U[0] * f->dir[2] - (double)U[2] * f->dir[0]);
        f->right[2] = (float)((double)U[1] * f->dir[0] - (double)U[0] * f->dir[1]);
        if (vecNormalize(f->right)) {
            vecCross(f->right, f->dir, f->up);
            vecNormalize(f->up);
        }
    }
    memcpy(f->prevM, m, sizeof(f->prevM));
    return 1;
}

/* @ 0x472200  the camera takes the block: copies of pos / right / up / dir, the callback on the copies, then
 * camSetBasis 0x4067f0 (the block itself is not changed) */
void followToCamera(const FOLLOW *f, R3D_CAMERA *cam, FOLLOWCB cb, void *user)
{
    float pos[3], right[3], up[3], dir[3];
    memcpy(pos, f->pos, sizeof(pos));
    memcpy(right, f->right, sizeof(right));
    memcpy(up, f->up, sizeof(up));
    memcpy(dir, f->dir, sizeof(dir));
    if (cb)
        cb(pos, right, up, dir, user);
    camSetBasis(cam, pos, up, right, dir);
}
