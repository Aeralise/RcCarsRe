/* The cars' exhaust smoke (0x5302f0 - 0x530ce0; config VIDEO / VIDEO_ExhaustGas, sliders `exhausted_gas`, spline
 * eg_int; research\reimpl\car_effects.md section 4). One particle emitter per player's car (0x5317c0): flags 4
 * (sub-steps), flags2 0x800, texture `dust`, 100 s x rate 1 = 102 particles, the scale module, an emit module and
 * a particle module of its own (id 0x3e9), a draw callback, an emit function (every particle at the emitter's
 * place) and an update function. The emitter sits at the end of the car's resonator (0x50be30: CARUPG endPos /
 * endDir of the engine upgrade through the car's matrix). It is also the booster's visible effect: while the
 * booster fires the rate is 1.5 x eg_int(speed) and the particles live 1.5 x as long. Ported from the disassembly
 * (0x5302f0, 0x5304a0, 0x530530, 0x530840, 0x530970, 0x530a60, 0x530ce0, 0x50be30).
 *
 * Interim: the config switch VIDEO / VIDEO_ExhaustGas counts as on when the variable is missing, as the original
 * (0x530311: only a present 0 switches it off). 0x50be30's test "car data + 0x80 == -1" (the main model is drawn
 * in some view this frame, not a LOD) reads CARPHYS.lodMin (racers.c, 0x501d20). */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "spline.h"
#include "splfile.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "players.h"
#include "carphys.h"
#include "carsnd.h"
#include "carsfx.h"
#include "part.h"
#include "cardust.h"
#include "carexh.h"
#include "modern.h"

static float s_gravityY = 1.0f;     /* 0x576540 */
static float s_dx = 15.0f;          /* 0x576544 */
static float s_dy = 15.0f;          /* 0x576548 */
static float s_twist = 1.08f;       /* 0x57654c */
static float s_scale[4] = {1.0f, 1.0f, 1.0f, 1.0f};    /* 0x576550 ScaleX, ScaleXDisp, ScaleY, ScaleYDisp */
static float s_dynScale = 5.0f;     /* 0x576560 */
static float s_speed = 0.1f;        /* 0x576564 */
static float s_speedAtt = 0.1f;     /* 0x576568 */
static float s_timeLife;            /* 0x165ca88 */
static float s_timeLifeDisp;        /* 0x165ca8c */
static float s_explodeColor;        /* 0x165ca90 */
static float s_explodeAlpha;        /* 0x165ca94 */
static float s_explodeTime;         /* 0x165ca98 */
static float s_wheelSpin;           /* 0x165ca9c */
static SPLENTRY *s_splInt;          /* 0x165caa0 eg_int */
static int s_logged, s_loggedOn;

/* @ 0x530a60  the sliders `exhausted_gas` and the spline; then the emitter's part: the acceleration (0, GravityY,
 * 0), the size DX / DY and the scale module's values */
static void exhaustSettings(EMITTER *e, int reload)
{
    s_gravityY = sfxSlider(reload, "exhausted_gas", "GravityY", 1, -100.0f);
    s_dx = sfxSlider(reload, "exhausted_gas", "DX", 1, 10.0f);
    s_dy = sfxSlider(reload, "exhausted_gas", "DY", 1, 10.0f);
    s_twist = sfxSlider(reload, "exhausted_gas", "TwistSpeed", 1, 100.0f);
    s_scale[0] = sfxSlider(reload, "exhausted_gas", "ScaleX", 1, 100.0f);
    s_scale[1] = sfxSlider(reload, "exhausted_gas", "ScaleXDisp", 1, 100.0f);
    s_scale[2] = sfxSlider(reload, "exhausted_gas", "ScaleY", 1, 100.0f);
    s_scale[3] = sfxSlider(reload, "exhausted_gas", "ScaleYDisp", 1, 100.0f);
    s_dynScale = sfxSlider(reload, "exhausted_gas", "DynamicScale", 1, 10.0f);
    s_speed = sfxSlider(reload, "exhausted_gas", "Speed", 1, 100.0f);
    s_speedAtt = sfxSlider(reload, "exhausted_gas", "SpeedAtt", 1, 100.0f);
    s_timeLife = sfxSlider(reload, "exhausted_gas", "TimeLife", 1, 100.0f);
    s_timeLifeDisp = sfxSlider(reload, "exhausted_gas", "TimeLifeDisp", 1, 100.0f);
    s_explodeTime = sfxSlider(reload, "exhausted_gas", "ExplodeTime", 1, 100.0f);
    s_explodeColor = sfxSlider(reload, "exhausted_gas", "ExplodeColor", 1, 100.0f);
    s_explodeAlpha = sfxSlider(reload, "exhausted_gas", "ExplodeAlpha", 1, 100.0f);
    s_wheelSpin = sfxSlider(reload, "exhausted_gas", "WheelSpin", 1, 100.0f);
    s_splInt = splFind("eg_int");
    e->accel[1] = s_gravityY;
    e->accel[2] = 0.0f;
    e->accel[0] = 0.0f;
    e->sizeXMin = s_dx;
    e->sizeYMin = s_dy;
    partScaleSet(e, s_scale[0], s_scale[1], s_scale[2], s_scale[3]);
    if (!s_logged) {                /* rebuild only */
        s_logged = 1;
        logLevel(5, "EXHAUST: size %.2f x %.2f, scale %.2f +- %.2f, grow %.1f, twist %.2f, speed %.2f, speed att "
                 "%.2f, life %.2f +- %.2f, burst %.2f s colour %.2f alpha %.2f, wheel spin %.2f; spline eg_int %s\n",
                 s_dx, s_dy, s_scale[0], s_scale[1], s_dynScale, s_twist, s_speed, s_speedAtt, s_timeLife,
                 s_timeLifeDisp, s_explodeTime, s_explodeColor, s_explodeAlpha, s_wheelSpin,
                 s_splInt && s_splInt->spline ? "ok" : "missing");
    }
}

/* @ 0x5304a0  the draw callback: the half sizes x the growth by the particle's age (1 + (DynamicScale - 1) x
 * age); a burst's particle gets the alpha ExplodeAlpha x 255 */
static int exhaustDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    double f = exhaustGrow(p->life, p->lifeLeft, s_dynScale);
    (void)e;
    *hx = (float)(f * *hx);
    *hy = (float)(f * *hy);
    if (p->flags & PF_EXH_BURST)
        *color = exhaustAlpha(*color, s_explodeAlpha);
    return 1;
}

/* @ 0x530530  the emit module. Message 5 (an object is destroyed): 0 for the emitter's car. Message 2 (a step,
 * arg &dt): the rate is 0 without the resonator's end (0x50be30), which also gives the smoke's direction; the
 * car's velocity and speed (km/h, 0x50b810) are taken. Then
 *  - while the burst's timer runs it counts down and x = 50;
 *  - else the rising edge of Jump at more than 10 km/h starts it (ExplodeTime; x stays the speed in this step);
 *  - else with Forw or Back held and the larger slip of the rear wheels 2 / 3 (0x501b10) over WheelSpin: the
 *    spin flag, x = 2 |that wheel's speed|; otherwise, with the booster firing (car data + 0x573c) at more than
 *    5 km/h: the boost flag.
 * The emitter goes to the end's place. rate = eg_int(x) x 2 in the burst, x 1 with the spin flag, and for x >
 * 0.25 x 1.5 with the boost flag or x 0.75 with Forw held, else 0. The grey level falls towards ExplodeColor in
 * the burst and recovers after it (exhaustGrey); it is the emitter's colour, the alpha is 255. */
/* Modern ([Graphics] AiExhaust): an AI car on its recorded path holds no keys (its state comes from the recording),
 * so above 1 km/h it counts as holding Forw for its smoke. A player's car: never (its own keys decide). */
static int exhaustAiForw(const EXHUSER *u, float kmh)
{
    return !u->player && g_modern.aiExhaust && kmh > 1.0f;
}

static int exhaustEmitCb(int msg, PARTMOD *m, EMITTER *e, void *arg)
{
    EXHUSER *u = (EXHUSER *)e->user;
    CARPHYS *c = u->car;
    float dt, pos[3], x;
    (void)m;
    if (msg == 5)
        return u->car == (CARPHYS *)arg ? 0 : 1;
    if (msg != 2)
        return 1;
    dt = *(float *)arg;
    e->rate = 0.0f;
    if (!c->exhOk || !c->inst)                  /* 0x50be30 */
        return 1;
    /* 0x50be5a: only while the car's main model is drawn in some view (car data + 0x80 == -1). Modern AiExhaust:
     * an AI car is never the main model (0x501d80), so its smoke skips the test */
    if (c->lodMin != -1 && (u->player || !g_modern.aiExhaust))
        return 1;
    exhaustPoint(c->inst->matrix, c->exhPos, c->exhDir, pos, u->dir);
    u->spin = 0;
    u->boost = 0;
    memcpy(u->vel, c->rb.vel, 12);              /* 0x50b810 */
    x = (float)(sqrt((double)u->vel[0] * u->vel[0] + (double)u->vel[1] * u->vel[1] +
                     (double)u->vel[2] * u->vel[2]) * 3.6);
    if (u->burst > 0.0f) {
        u->burst = u->burst - dt;
        x = 50.0f;
    } else {
        int jump = (int)(c->ctrl[CTRL_JUMP].flags & 1);
        if (!u->jumpWas && jump && x > 10.0f) {
            u->burst = s_explodeTime;
        } else {
            int forw = (int)(c->ctrl[CTRL_FORW].flags & 1) || exhaustAiForw(u, x),
                back = (int)(c->ctrl[CTRL_BACK].flags & 1);
            float slip2 = (float)carSndWheelSlip(c->w[2].roll, c->w[2].rollTarget, c->w[2].slip);
            double slip3 = carSndWheelSlip(c->w[3].roll, c->w[3].rollTarget, c->w[3].slip);    /* (stays in ST0) */
            double slip;
            float speed;
            if (slip2 < slip3) {
                slip = slip3;
                speed = c->w[3].slip + c->w[3].roll;        /* 0x501b10's second result */
            } else {
                slip = slip2;
                speed = c->w[2].slip + c->w[2].roll;
            }
            if ((forw || back) && slip > s_wheelSpin) {
                u->spin = 1;
                x = (float)(fabs(speed) * 2.0);
            } else if (c->boost.firing && x > 5.0f) {
                u->boost = 1;
            }
        }
        u->jumpWas = jump;
    }
    memcpy(e->pos, pos, 12);
    if (s_splInt && s_splInt->spline) {
        double v = splEvalD(s_splInt->spline, x, NULL);
        if (u->burst > 0.0f)
            e->rate = (float)(v + v);
        else if (u->spin)
            e->rate = (float)v;
        else if (x > 0.25f) {
            if (u->boost)
                e->rate = (float)(v * 1.5f);
            else if ((c->ctrl[CTRL_FORW].flags & 1) || exhaustAiForw(u, x))
                e->rate = (float)(v * 0.75f);
        }
    }
    u->grey = exhaustGrey(u->grey, dt, u->burst > 0.0f, s_explodeColor);
    e->b = u->grey;
    e->g = u->grey;
    e->r = u->grey;
    e->alpha = 255.0f;
    if (!s_loggedOn && e->rate > 0.0f) {        /* rebuild only */
        s_loggedOn = 1;
        logLevel(5, "EXHAUST: first smoke: rate %.1f (x %.1f%s%s%s) at %.2f %.2f %.2f, direction %.2f %.2f %.2f\n",
                 e->rate, x, u->burst > 0.0f ? ", burst" : "", u->spin ? ", wheel spin" : "",
                 u->boost ? ", boost" : "", pos[0], pos[1], pos[2], u->dir[0], u->dir[1], u->dir[2]);
    }
    return 1;
}

/* @ 0x530840  the particle module, message 5 (a new particle): the life TimeLife + (2 rand - 1) TimeLifeDisp, x 3
 * in the burst (and the particle's flag 0x10), else x 2.5 with the spin flag, else x 1.5 with the boost flag;
 * half of it for a car that is not a player's; a random angle 0 .. 180, the twist +- TwistSpeed (a 50 % draw,
 * 0x40c4c0(50)), the velocity Speed x the end's direction + the car's velocity */
static int exhaustInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    const EXHUSER *u = (const EXHUSER *)e->user;
    double life;
    (void)m, (void)arg;
    if (msg != 5)
        return 1;
    life = (partRand() * 2.0 - 1.0f) * s_timeLifeDisp + s_timeLife;
    p->life = (float)life;
    if (u->burst > 0.0f) {
        p->flags |= PF_EXH_BURST;
        p->life = (float)(life * 3.0f);
    } else if (u->spin)
        p->life = (float)(life * 2.5f);
    else if (u->boost)
        p->life = (float)(life * 1.5f);
    if (!u->player)
        p->life = p->life * 0.5f;
    p->angle = (float)(partRand() * 180.0f);
    p->twist = s_twist;
    if (partRand() * 100.0f < 50.0f)
        p->twist = -p->twist;
    p->vel[0] = s_speed * u->dir[0];
    p->vel[1] = s_speed * u->dir[1];
    p->vel[2] = s_speed * u->dir[2];
    p->vel[0] = p->vel[0] + u->vel[0];
    p->vel[1] = u->vel[1] + p->vel[1];
    p->vel[2] = u->vel[2] + p->vel[2];
    return 1;
}

/* @ 0x530970 */
static int exhaustUpdateCb(EMITTER *e, PARTICLE *p, float *dt)
{
    return exhaustUpdate(p, e->accel, *dt, s_speedAtt, gsGetMode());
}

/* @ 0x530ce0  the emit function: nothing with a rate under 1e-6; else the count of the default one (0x4776e0),
 * every particle at the emitter's place */
static int exhaustEmitFn(EMITTER *e, float dt)
{
    int n, i;
    if (e->rate < 1e-06f)
        return 1;
    n = partEmitCount(e->rate, dt, &e->frac, e->timeLeft);
    e->emitted = n;
    for (i = 0; i < n; i++) {
        PARTICLE t;
        memset(&t, 0, sizeof(t));
        memcpy(t.pos, e->pos, 12);
        if (!partSpawn(e, &t))
            return 0;
    }
    return 1;
}

/* @ 0x5302f0  the exhaust emitter of a car: nothing with VIDEO / VIDEO_ExhaustGas present and 0 */
int exhaustCreateEmitter(CARPHYS *c, int player)
{
    EMITTER d;
    EXHUSER *u;
    PARTMOD *m;
    int v;
    if (cfgGetInt("VIDEO", "VIDEO_ExhaustGas", &v) && !v)
        return 1;
    memset(&d, 0, sizeof(d));
    d.flags = EMF_SUBSTEP;
    d.flags2 = 0x800;
    d.life = 2000000.0f;
    d.rate = 1.0f;
    d.tex = texFind("dust");
    d.drawCb = exhaustDrawCb;
    d.emitFn = exhaustEmitFn;
    d.view = -1;
    u = (EXHUSER *)memCalloc(1, sizeof(EXHUSER));
    if (!u)
        return 0;
    d.user = u;
    u->car = c;
    u->player = player;
    u->grey = 255.0f;
    u->unk24 = 255.0f;
    u->jumpWas = 0;
    u->burst = -1.0f;
    u->vel[0] = u->vel[1] = u->vel[2] = 0.0f;   /* 0x70c998 */
    u->dir[0] = 0.0f, u->dir[1] = 0.0f, u->dir[2] = 1.0f;   /* 0x55e9b0 */
    if ((m = partScaleModule(&d, 0.0f, 0.0f, 0.0f, 0.0f)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partEmitModCreate(&d, 0x3e9, exhaustEmitCb, 0, NULL)) != NULL)
        partEmitModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, exhaustInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = exhaustUpdateCb;
    exhaustSettings(&d, 1);
    return partCreate(&d, 100.0f, 0) != NULL;
}

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthParticles, not in the original) an exhaust's emitter */
int exhaustOwns(const EMITTER *e)
{
    return e->drawCb == exhaustDrawCb;
}
#endif
