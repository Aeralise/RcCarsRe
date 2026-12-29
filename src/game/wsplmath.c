/* The arithmetic of the ambient water splashes ('WSPL', 0x526eb0 - 0x527bb0) and of the hatch smoke (0x530f00 -
 * 0x531430), ported from the disassembly (scripts\disasm.py 0x526eb0 0x527010, 0x527010 0x5271f0, 0x5271f0
 * 0x5273a0, 0x527bb0 0x527db0, 0x530f00 0x530fa3, 0x530ff0 0x5310b0, 0x531430 0x5314f0). The x87 code runs at
 * double precision (the CRT's default); a value it keeps on the stack is a double here, a value it stores is a
 * float. Compared with the original by harness\wspltest.c. The splash's alpha (0x5273a0) is burstExplodeAlpha
 * (burstmath.c: the same code as 0x52cde0), the hatch smoke's particle step (0x5310b0) burstDustStep (0x52c860). */
#include <math.h>
#include "rc_base.h"
#include "part.h"
#include "wspl.h"

double x87_tan(double x);
void mtxGetPos(const float *m, float *out);                     /* 0x40cbb0 */
void vecRandomUnit(float *out, int (*rnd)(void));               /* 0x4105f0 (burstmath.c) */

#define RAND_K 3.051851e-05f        /* 0x554478 */

/* @ 0x526eb0 (message 2: an emit step)  while the emitter runs (time left not below 0): the camera's place, the
 * side direction up x (emitter - camera) normalised, and the emitter moved 0.3 % of the way to the camera */
void wsplStep(EMITTER *e, WSPLUSER *u, const float *camWorld)
{
    double dx, inv;
    float dy, dz, len;
    if (e->timeLeft < 0.0f)
        return;
    mtxGetPos(camWorld, u->camPos);
    u->up[0] = 0.0f;                /* 0x55e9a0 */
    u->up[1] = 1.0f;
    u->up[2] = 0.0f;
    dx = (double)e->pos[0] - u->camPos[0];
    dy = (float)((double)e->pos[1] - u->camPos[1]);
    dz = (float)((double)e->pos[2] - u->camPos[2]);
    u->side[0] = (float)((double)dy * u->up[2] - (double)dz * u->up[1]);
    u->side[1] = (float)((double)dz * u->up[0] - dx * u->up[2]);
    u->side[2] = (float)(dx * u->up[1] - (double)dy * u->up[0]);
    len = (float)sqrt(((double)u->side[2] * u->side[2] + (double)u->side[1] * u->side[1]) +
                      (double)u->side[0] * u->side[0]);
    if (len >= 1e-06f && fabs((double)len - 1.0f) >= 1e-06f) {
        inv = 1.0f / (double)len;
        u->side[0] = (float)(inv * u->side[0]);
        u->side[1] = (float)(inv * u->side[1]);
        u->side[2] = (float)(inv * u->side[2]);
    }
    e->pos[0] = (float)((double)e->pos[0] - dx * 0.003f);              /* 0x554988 */
    e->pos[1] = (float)((double)e->pos[1] - (double)dy * 0.003f);
    e->pos[2] = (float)((double)e->pos[2] - (double)dz * 0.003f);
}

/* @ 0x527010 (message 5: a new particle)  a random angle 0 .. 180; the place moved along the side by up to
 * +-SplashLen; the velocity up x SplashLen / tan(AngleSpan) plus that offset, normalised (unless shorter than 1e-6
 * or of unit length) and times VelLen +- VelLenDisp (not for a velocity shorter than 1e-6); kept in the particle's
 * extra bytes (+0x70) */
void wsplParticle(PARTICLE *p, float *ext, const EMITTER *e, const WSPLUSER *u, const WSPLSET *s, int (*rnd)(void))
{
    float up[3], side[3], sx, sy, ux, uy, len;
    double r, sz, t, uz, inv, k;
    p->angle = (float)((double)rnd() * RAND_K * 180.0f);
    up[0] = u->up[0], up[1] = u->up[1], up[2] = u->up[2];
    side[0] = u->side[0], side[1] = u->side[1], side[2] = u->side[2];
    r = ((double)rnd() * RAND_K * 2.0 - 1.0f) * u->len;
    sx = (float)(side[0] * r);
    sy = (float)(side[1] * r);
    sz = r * side[2];
    t = u->len / x87_tan((double)s->angleSpan * 0.017453292f);        /* 0x5543a4 */
    ux = (float)(up[0] * t);
    uy = (float)(up[1] * t);
    uz = t * up[2];
    p->pos[0] = (float)((double)sx + e->pos[0]);
    p->pos[1] = (float)((double)sy + e->pos[1]);
    p->pos[2] = (float)(sz + e->pos[2]);
    p->vel[0] = (float)((double)ux + sx);
    p->vel[1] = (float)((double)uy + sy);
    p->vel[2] = (float)(uz + sz);
    len = (float)sqrt(((double)p->vel[2] * p->vel[2] + (double)p->vel[1] * p->vel[1]) +
                      (double)p->vel[0] * p->vel[0]);
    if (len >= 1e-06f) {
        if (fabs((double)len - 1.0f) >= 1e-06f) {
            inv = 1.0f / (double)len;
            p->vel[0] = (float)(inv * p->vel[0]);
            p->vel[1] = (float)(inv * p->vel[1]);
            p->vel[2] = (float)(inv * p->vel[2]);
        }
        k = ((double)rnd() * RAND_K * 2.0 - 1.0f) * s->velLenDisp + s->velLen;
        p->vel[0] = (float)(k * p->vel[0]);
        p->vel[1] = (float)(k * p->vel[1]);
        p->vel[2] = (float)(k * p->vel[2]);
    }
    ext[0] = p->vel[0];
    ext[1] = p->vel[1];
    ext[2] = p->vel[2];
}

/* @ 0x5271f0  a particle's step: one behind the camera's near plane ends (except in the game modes 9 and 10: its
 * life left -1e-6, 0); the scale 1 .. Scale over TimeScale s of age; the place moved by the velocity; the velocity
 * the start one (the extra bytes) times 1 .. VelAttenuation over the particle's life */
int wsplUpdate(PARTICLE *p, const float *ext, float dt, const WSPLSET *s, int mode)
{
    float age, life, len;
    double f;
    if (mode != 9 && mode != 10 && (p->flags & PF_BEHIND)) {
        p->lifeLeft = -1e-06f;      /* 0xb58637bd */
        return 0;
    }
    age = p->life - p->lifeLeft;
    if (age < 0.0f)
        f = 1.0f;
    else if (age > s->timeScale)
        f = s->scale;
    else if (fabsf(s->timeScale) < 1e-06f)
        f = 0.0f;
    else
        f = ((double)s->scale - 1.0f) * age / s->timeScale + 1.0f;
    p->scaleY = (float)f;
    p->scaleX = (float)f;
    p->pos[0] = (float)((double)dt * p->vel[0] + p->pos[0]);
    p->pos[1] = (float)((double)dt * p->vel[1] + p->pos[1]);
    p->pos[2] = (float)((double)dt * p->vel[2] + p->pos[2]);
    p->vel[0] = ext[0];
    p->vel[1] = ext[1];
    p->vel[2] = ext[2];
    len = (float)sqrt(((double)p->vel[2] * p->vel[2] + (double)p->vel[1] * p->vel[1]) +
                      (double)p->vel[0] * p->vel[0]);
    if (!(len > 1e-06f))
        return 1;
    age = p->life - p->lifeLeft;
    life = p->life;
    if (age < 0.0f)
        f = 1.0f;
    else if (age > life)
        f = s->velAtt;
    else if (fabsf(life) < 1e-06f)
        f = 0.0f;
    else
        f = ((double)s->velAtt - 1.0f) * age / life + 1.0f;
    p->vel[0] = (float)(f * p->vel[0]);
    p->vel[1] = (float)(f * p->vel[1]);
    p->vel[2] = (float)(f * p->vel[2]);
    return 1;
}

/* @ 0x527bb0 (0x527c10 .. 0x527cc9)  a random direction (0x4105f0) flattened to x / z and normalised there (the
 * reciprocal kept as a float), Radius along it from the mark (the height the mark's) */
void wsplPoint(const float *mark, float radius, float *out, int (*rnd)(void))
{
    float d[3], len, inv;
    double y = 0.0f;
    vecRandomUnit(d, rnd);
    len = (float)sqrt((double)d[2] * d[2] + (double)d[0] * d[0]);
    if (len >= 1e-06f && fabs((double)len - 1.0f) >= 1e-06f) {
        inv = (float)(1.0f / (double)len);
        d[0] = (float)((double)d[0] * inv);
        d[2] = (float)((double)d[2] * inv);
    }
    d[0] = (float)((double)radius * d[0]);
    y = y * radius;
    d[2] = (float)((double)radius * d[2]);
    out[0] = (float)((double)d[0] + mark[0]);
    out[1] = (float)(y + mark[1]);
    out[2] = (float)((double)d[2] + mark[2]);
}

/* @ 0x527bb0 (0x527d3b .. 0x527d69)  the time to the next splash: TimeDelay +- TimeDelayDisp */
double wsplDelay(float delay, float disp, int (*rnd)(void))
{
    return ((double)rnd() * RAND_K * 2.0 - 1.0f) * disp + delay;
}

/* @ 0x531430  a random direction in x / z (y 0), normalised (the reciprocal kept on the x87 stack) */
void hatchRandomXZ(float *out, int (*rnd)(void))
{
    float z, len;
    double inv;
    out[1] = 0.0f;
    out[0] = (float)((double)rnd() * RAND_K - 0.5f);
    z = (float)((double)rnd() * RAND_K - 0.5f);
    out[2] = z;
    len = (float)sqrt(((double)z * z + (double)out[1] * out[1]) + (double)out[0] * out[0]);
    if (len >= 1e-06f && fabs((double)len - 1.0f) >= 1e-06f) {
        inv = 1.0f / (double)len;
        out[0] = (float)(inv * out[0]);
        out[1] = (float)(inv * out[1]);
        out[2] = (float)((double)z * inv);
    }
}

/* @ 0x530ff0 (message 5: a new particle)  a random angle 0 .. 180, the twist +-TwistSpeed (a 50 % draw,
 * 0x40c4c0(50)), the place moved by ShiftXZ in a random x / z direction, the velocity (0, SpeedY, 0) */
void hatchParticle(PARTICLE *p, const HATCHSET *s, int (*rnd)(void))
{
    float d[3];
    p->angle = (float)((double)rnd() * RAND_K * 180.0f);
    p->twist = s->twist;
    if ((double)rnd() * RAND_K * 100.0f < 50.0f)                    /* 0x40c4c0 */
        p->twist = -p->twist;
    hatchRandomXZ(d, rnd);
    p->pos[0] = (float)((double)s->shiftXZ * d[0] + p->pos[0]);
    p->pos[1] = (float)((double)d[1] * s->shiftXZ + p->pos[1]);
    p->pos[2] = (float)((double)d[2] * s->shiftXZ + p->pos[2]);
    p->vel[0] = 0.0f;
    p->vel[2] = 0.0f;
    p->vel[1] = s->speedY;
}

/* @ 0x530f00  the draw callback's size factor: 1 before, DynamicScale after (TimePart + TimePartDisp) x
 * DynamicScaleTime s of age, linear in between (0 for a zero time) */
double hatchGrow(float life, float lifeLeft, const HATCHSET *s)
{
    float age = life - lifeLeft;
    float t = (float)(((double)s->timePartDisp + s->timePart) * s->dynScaleTime);
    if (age < 0.0f)
        return 1.0f;
    if (age > t)
        return s->dynScale;
    if (fabsf(t) < 1e-06f)
        return 0.0f;
    return ((double)s->dynScale - 1.0f) * age / t + 1.0f;
}
