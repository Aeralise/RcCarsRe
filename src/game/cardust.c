/* The cars' dust (0x52e170 - 0x52eff0; config VIDEO / VIDEO_DustEff, sliders `car_dustx` and `surf_*`, splines
 * dust_int / dust_speed; research\reimpl\car_effects.md section 2). One particle emitter per wheel (0x5317c0: the
 * wheels 0 .. 3 of a player's car, 2 and 3 of the others): flags 4 (sub-steps), flags2 0x800, texture `dust`, 300 s
 * x rate 1 = 304 particles, the scale module, an emit module and a particle module of its own (id 0x3e9), draw /
 * pre-draw callbacks, an emit function and an update function. Ported from the disassembly.
 *
 * The emit module also keeps the car's dirt level (the effects' record + 0x10, 0 .. 3000): a wheel in water
 * lowers it by 350 a second, the dust raises it by rate x 0.6 (levels with water) or x 0.1 a second. Nothing
 * shows the level yet (the dirt pass 0x531d90 / 0x508060 is not rebuilt).
 *
 * Interim: "the level has water" (0x51b7a0 = 0x14efa38, set by the water module's map start) is taken from the
 * level's name here (it holds "beach", or is country_1 / country_3: car_effects.md); the config switch VIDEO /
 * VIDEO_DustEff counts as on when the variable is missing (the original needs it present and not 0; the rebuild's
 * config store has no registered defaults); "a player's car" is the rebuild's racers'. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "spline.h"
#include "splfile.h"
#include "collide.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmview.h"
#include "players.h"
#include "carphys.h"
#include "carsnd.h"
#include "carsfx.h"
#include "snow.h"
#include "weather.h"
#ifdef RC_NATIVE_RENDER
#include "nsnow.h"
#include "ndirt.h"
#include "nrain.h"
#include "nsmoke.h"
#endif
#include "racers.h"
#include "part.h"
#include "cardust.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */

static float s_gravityY = 1.0f;     /* 0x576370 */
static float s_dx = 15.0f;          /* 0x576374 */
static float s_dy = 15.0f;          /* 0x576378 */
static float s_twist = 1.08f;       /* 0x57637c */
static float s_scale[4] = {1.0f, 1.0f, 1.0f, 1.0f};    /* 0x576380 ScaleX, ScaleXDisp, ScaleY, ScaleYDisp */
static float s_dynScale = 5.0f;     /* 0x576390 */
static float s_dynScaleForw = 4.0f; /* 0x576394 */
static float s_speedAtt = 0.1f;     /* 0x576398 */
static float s_spinThresh;          /* 0x165c840 */
static float s_spinScale;           /* 0x165c844 */
static float s_spinSpeed;           /* 0x165c848 */
static float s_shiftX;              /* 0x165c84c */
static float s_zIgnore;             /* 0x165c850 */
static DUSTSURF s_surf[5];          /* 0x165c7a0 default, sand, wet sand, dune sand, gravel */
static SPLENTRY *s_splInt;          /* 0x165c854 dust_int */
static SPLENTRY *s_splSpeed;        /* 0x165c858 dust_speed */
static int s_logged;

/* @ 0x52eea0  a surface's dust record from its sliders (the sections surf_<name>, shipped as .crs) */
static void surfLoad(DUSTSURF *s, int id, const char *section, int reload)
{
    memset(s, 0, sizeof(*s));
    s->id = id;
    s->intScale = sfxSlider(reload, section, "DustX_IntScale", 1, 100.0f);
    s->r = sfxSlider(reload, section, "DustX_ColorR", 1, 1.0f);
    s->g = sfxSlider(reload, section, "DustX_ColorG", 1, 1.0f);
    s->b = sfxSlider(reload, section, "DustX_ColorB", 1, 1.0f);
    s->a = sfxSlider(reload, section, "DustX_ColorA", 1, 1.0f);
    s->timeLife = sfxSlider(reload, section, "DustX_TimeLife", 1, 100.0f);
    s->timeLifeDisp = sfxSlider(reload, section, "DustX_TimeLifeDisp", 1, 100.0f);
}

/* @ 0x52ebd0  the sliders `car_dustx`, the surfaces, the two splines; then the emitter's part: the acceleration
 * (0, GravityY, 0), the size DX / DY and the scale module's values */
static void dustSettings(EMITTER *e, int reload)
{
    s_gravityY = sfxSlider(reload, "car_dustx", "GravityY", 1, -100.0f);
    s_dx = sfxSlider(reload, "car_dustx", "DX", 1, 10.0f);
    s_dy = sfxSlider(reload, "car_dustx", "DY", 1, 10.0f);
    s_twist = sfxSlider(reload, "car_dustx", "TwistSpeed", 1, 100.0f);
    s_scale[0] = sfxSlider(reload, "car_dustx", "ScaleX", 1, 100.0f);
    s_scale[1] = sfxSlider(reload, "car_dustx", "ScaleXDisp", 1, 100.0f);
    s_scale[2] = sfxSlider(reload, "car_dustx", "ScaleY", 1, 100.0f);
    s_scale[3] = sfxSlider(reload, "car_dustx", "ScaleYDisp", 1, 100.0f);
    s_dynScale = sfxSlider(reload, "car_dustx", "DynamicScale", 1, 10.0f);
    s_dynScaleForw = sfxSlider(reload, "car_dustx", "DynamicScaleForw", 1, 10.0f);
    s_speedAtt = sfxSlider(reload, "car_dustx", "SpeedAtt", 1, 100.0f);
    s_spinThresh = sfxSlider(reload, "car_dustx", "WheelSpinThresh", 1, 100.0f);
    s_spinScale = sfxSlider(reload, "car_dustx", "WheelSpinScale", 1, 100.0f);
    s_spinSpeed = sfxSlider(reload, "car_dustx", "WheelSpinSpeed", 1, 100.0f);
    s_shiftX = sfxSlider(reload, "car_dustx", "ShiftX", 1, 100.0f);
    s_zIgnore = sfxSlider(reload, "car_dustx", "ZIgnoreRad", 1, 10.0f);
    surfLoad(&s_surf[0], 0, "surf_default", reload);
    surfLoad(&s_surf[1], 1, "surf_sand", reload);
    surfLoad(&s_surf[2], 2, "surf_wetsand", reload);
    surfLoad(&s_surf[3], 3, "surf_dunesand", reload);
    surfLoad(&s_surf[4], 5, "surf_gravel", reload);
    s_splInt = splFind("dust_int");
    s_splSpeed = splFind("dust_speed");
    e->accel[1] = s_gravityY;
    e->accel[2] = 0.0f;
    e->accel[0] = 0.0f;
    e->sizeXMin = s_dx;
    e->sizeYMin = s_dy;
    partScaleSet(e, s_scale[0], s_scale[1], s_scale[2], s_scale[3]);
    if (!s_logged) {                /* rebuild only */
        s_logged = 1;
        logLevel(5, "DUST: size %.2f x %.2f, scale %.2f +- %.2f, grow %.1f / %.1f, twist %.2f, speed att %.2f, spin "
                 "%.2f / %.2f / %.2f, shift %.2f, z ignore %.1f; sand %.2f (%.0f %.0f %.0f %.0f, life %.2f +- "
                 "%.2f); splines dust_int %s, dust_speed %s\n", s_dx, s_dy, s_scale[0], s_scale[1], s_dynScale,
                 s_dynScaleForw, s_twist, s_speedAtt, s_spinThresh, s_spinScale, s_spinSpeed, s_shiftX, s_zIgnore,
                 s_surf[1].intScale, s_surf[1].r, s_surf[1].g, s_surf[1].b, s_surf[1].a, s_surf[1].timeLife,
                 s_surf[1].timeLifeDisp, s_splInt && s_splInt->spline ? "ok" : "missing",
                 s_splSpeed && s_splSpeed->spline ? "ok" : "missing");
    }
}

/* @ 0x52ef80  the record of a surface id (jump table 0x52efd0): 1 sand, 2 wet sand, 3 dune sand, 5 gravel, the
 * others (4 too) the default one, whose IntScale is 0: no dust */
static int s_snowHere = 1;          /* (native renderer: snow lies where this wheel is, nfield.h) */
static void surfSet(DUSTUSER *u, int surface)
{
    static DUSTSURF snow;
    unsigned col;
    if (s_snowHere && snowDust(&col)) {             /* (modern Snow, src\modern\snow.c: every surface throws white snow - the sand's
                                     * amount and life, a snow white) */
        snow = s_surf[1];
        snow.r = (float)(col >> 16 & 0xff), snow.g = (float)(col >> 8 & 0xff), snow.b = (float)(col & 0xff);
        if (snow.a < 170.0f)
            snow.a = 170.0f;
        u->surf = &snow;
        return;
    }
    switch (surface) {
    case 1: u->surf = &s_surf[1]; break;
    case 2: u->surf = &s_surf[2]; break;
    case 3: u->surf = &s_surf[3]; break;
    case 5: u->surf = &s_surf[4]; break;
    default: u->surf = &s_surf[0]; break;
    }
}

/* @ 0x51b7a0 (0x14efa38)  the level has water; interim: by the level's name */
static int levelHasWater(void)
{
    const char *n = g_scene ? g_scene->name : "";
    return strstr(n, "beach") != NULL || !_stricmp(n, "country_1") || !_stricmp(n, "country_3");
}

/* @ 0x52e2f0  the draw callback: the half sizes x the growth by the particle's age (dustGrow; the rear wheels'
 * DynamicScale, the front ones' DynamicScaleForw) */
static int dustDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    const DUSTUSER *u = (const DUSTUSER *)e->user;
    double f = dustGrow(p->life, p->lifeLeft, u->wheel >= 2 ? s_dynScale : s_dynScaleForw);
    (void)color;
    *hx = (float)(f * *hx);
    *hy = (float)(f * *hy);
    return 1;
}

/* @ 0x52e3e0  the pre-draw callback: no depth test (particle flag 2) for the dust of the view's own car
 * (0x4870c0(view + 0x23c)) and for a particle within ZIgnoreRad of the view's camera; else the flag is cleared */
static int dustPreDrawCb(R3D_CAMERA *cam, PARTICLE *p)
{
    const DUSTUSER *u = (const DUSTUSER *)p->emitter->user;
    float eye[3], dx, dy, dz;
    if (u->car->race && u->car->race == racersPlayerCar(((GMVIEW *)cam)->index)) {
        p->flags |= PF_NO_DEPTH;
        return 1;
    }
    mtxGetPos((const float *)cam, eye);
    dx = p->pos[0] - eye[0];
    dy = p->pos[1] - eye[1];
    dz = p->pos[2] - eye[2];
    if ((double)s_zIgnore * s_zIgnore > (double)dz * dz + (double)dy * dy + (double)dx * dx)
        p->flags |= PF_NO_DEPTH;
    else
        p->flags &= ~PF_NO_DEPTH;
    return 1;
}

/* @ 0x52e490  the emit module. Message 5 (an object is destroyed): 0 for the emitter's car. Message 2 (a step,
 * arg &dt): the rate is 0 unless
 *  - the wheel has the ground under it (0x501990) and is not in water (0x531c80; then the dirt is washed),
 *  - a view's camera is within 12 of the contact point,
 *  - the surface has dust (IntScale).
 * The emitter goes to the contact point. With Forw or Back held and the wheel slipping more than WheelSpinThresh
 * the dust is thrown back along the car (-WheelSpinSpeed x the wheel's speed), scaled WheelSpinScale (half with
 * Video / SFXQual not 2), x = |wheel speed|; else it starts with the car's velocity, x = the speed in km/h. Off
 * the dune sand only the rear wheels raise dust forwards and the front ones backwards; backwards the scale is x
 * 0.25 (rear) / x 0.5 (front). The front wheels' point is shifted ShiftX of the way to the other front wheel.
 * rate = dust_int(x) x scale x 0.66667 for |x| > 0.25; the emitter's colour and alpha from the surface, the rate
 * x its IntScale; the dirt level gains. */
static int dustEmitCb(int msg, PARTMOD *m, EMITTER *e, void *arg)
{
    DUSTUSER *u = (DUSTUSER *)e->user;
    CARPHYS *c = u->car;
    COLLHIT hit;
    float dt, fwd[3], x, scale, wheelSpeed = 0.0f;
    int forw, back, reverse = 0, i, n, seen = 0;
    (void)m;
    if (msg == 5)
        return u->car == (CARPHYS *)arg ? 0 : 1;
    if (msg != 2)
        return 1;
    dt = *(float *)arg;
    forw = (int)(c->ctrl[CTRL_FORW].flags & 1);
    back = (int)(c->ctrl[CTRL_BACK].flags & 1);
    e->rate = 0.0f;
    if (!carPhysWheelGround(c, u->wheel, &hit))
        return 1;
    if (carPhysWaterRec(c, u->wheel, NULL)) {
        if (c->sfx)
            c->sfx->dirt = dustDirtWash(c->sfx->dirt, dt);
        return 1;
    }
    n = viewCount();
    for (i = 0; i < n && !seen; i++) {
        float dx, dy, dz;
        mtxGetPos((const float *)viewGet(i), u->eye);
        dx = u->eye[0] - hit.point[0];
        dy = u->eye[1] - hit.point[1];
        dz = u->eye[2] - hit.point[2];
        if (sqrt((double)dz * dz + (double)dy * dy + (double)dx * dx) < 12.0f)
            seen = 1;
    }
    if (!seen)
        return 1;
#ifdef RC_NATIVE_RENDER                 /* (native renderer, not in the original: the snow's powder is white, nsnow.c; under a roof
                                         * lies none: the ground's own dust) */
    s_snowHere = snowDust(NULL) && nskyOpen(hit.point) > 0.3f;
    surfSet(u, carPhysSurfaceAt(hit.obj, hit.face));
    if (s_snowHere || (e->tex && strstr(e->tex->name, "_snow")))
        e->tex = s_snowHere ? nsnowTex(texFind("dust"), 0) : texFind("dust");
#else
    surfSet(u, carPhysSurfaceAt(hit.obj, hit.face));
#endif
    if (u->surf && u->surf->intScale < 1e-06f)
        return 1;
    memcpy(e->pos, hit.point, 12);
    mtxGetAxisZ(c->inst->matrix, fwd);
    if ((forw || back) &&
        carSndWheelSlip(c->w[u->wheel].roll, c->w[u->wheel].rollTarget, c->w[u->wheel].slip) > s_spinThresh) {
        double k;
        int q;
        wheelSpeed = c->w[u->wheel].slip + c->w[u->wheel].roll;     /* 0x501b10's second result */
        k = -((double)s_spinSpeed * wheelSpeed);
        u->vel[0] = (float)(fwd[0] * k);
        u->vel[1] = (float)(fwd[1] * k);
        u->vel[2] = (float)(fwd[2] * k);
        scale = s_spinScale;
        if (wheelSpeed < 0.0f)
            reverse = 1;
        x = (float)fabs(wheelSpeed);
        if (cfgGetInt("Video", "SFXQual", &q) && q != 2)
            scale = scale * 0.5f;
    } else {
        memcpy(u->vel, c->rb.vel, 12);                              /* 0x50b810 */
        x = (float)(sqrt((double)u->vel[0] * u->vel[0] + (double)u->vel[1] * u->vel[1] +
                         (double)u->vel[2] * u->vel[2]) * 3.6);
        scale = 1.0f;
        if (fwd[2] * u->vel[2] + fwd[1] * u->vel[1] + fwd[0] * u->vel[0] < 0.0f)
            reverse = 1;
    }
    if (!(u->surf && u->surf->id == 3)) {
        if (!reverse) {
            if (u->wheel < 2)
                return 1;
        } else if (u->wheel >= 2)
            return 1;
    }
    if (reverse)
        scale = scale * (u->wheel >= 2 ? 0.25f : 0.5f);
    if (u->wheel == 0 || u->wheel == 1) {
        float a[3], b[3], dy, dz;
        double dx;
        carPhysWheelCentre(c, u->wheel, 1, a);                      /* 0x4efb20 */
        carPhysWheelCentre(c, u->wheel == 0 ? 1 : 0, 1, b);
        dx = b[0] - a[0];
        dy = b[1] - a[1];
        dz = b[2] - a[2];
        dy = dy * s_shiftX;
        dz = dz * s_shiftX;
        e->pos[0] = (float)(dx * s_shiftX + e->pos[0]);
        e->pos[1] = dy + e->pos[1];
        e->pos[2] = dz + e->pos[2];
    }
    if (fabs(x) > 0.25f && s_splInt && s_splInt->spline)
        e->rate = dustRate(splEvalD(s_splInt->spline, x, NULL), scale);
    if (u->surf) {
        e->b = u->surf->b;
        e->g = u->surf->g;
        e->r = u->surf->r;
        e->alpha = u->surf->a;
#ifdef RC_NATIVE_RENDER                 /* (native renderer DepthParticles, not in the original: the ground's colour) */
        if (!s_snowHere)
            nsmokeGround(hit.obj, hit.face, hit.point, &e->r, &e->g, &e->b);
#endif
        e->rate = u->surf->intScale * e->rate;
    }
#ifdef RC_NATIVE_RENDER                 /* (native renderer DepthDirt, not in the original: the ground the dirt is of, ndirt.c) */
    if (c->sfx)
        ndirtCollect(c, hit.obj, hit.face, hit.point, u->surf ? u->surf->id : 0,
                     dustDirtGain(c->sfx->dirt, e->rate, dt, levelHasWater()) - c->sfx->dirt);
#endif
    if (c->sfx)
        c->sfx->dirt = dustDirtGain(c->sfx->dirt, e->rate, dt, levelHasWater());
    return 1;
}

/* @ 0x52e980  the particle module, message 5 (a new particle): the life from the surface (TimeLife + (2 rand - 1)
 * TimeLifeDisp; half of it for a car that is not a player's; 1e-6 without a surface), a random angle 0 .. 180,
 * the twist +- TwistSpeed (a 50 % draw, 0x40c4c0(50)), the velocity = the emitter's start velocity x
 * dust_speed(|v|) x 0.01 for |v| >= 0.25, else 0 */
static int dustInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    const DUSTUSER *u = (const DUSTUSER *)e->user;
    float len;
    (void)m, (void)arg;
    if (msg != 5)
        return 1;
    if (u->surf) {
        double life = (partRand() * 2.0 - 1.0f) * u->surf->timeLifeDisp + u->surf->timeLife;
        p->life = (float)life;
        if (!u->player)
            p->life = (float)(life * 0.5f);
    } else
        p->life = 1e-06f;
    p->angle = (float)(partRand() * 180.0f);
    p->twist = s_twist;
    if (partRand() * 100.0f < 50.0f)
        p->twist = -p->twist;
    memcpy(p->vel, u->vel, 12);
    len = (float)sqrt((double)p->vel[2] * p->vel[2] + (double)p->vel[1] * p->vel[1] + (double)p->vel[0] * p->vel[0]);
    if (!(len < 0.25f) && s_splSpeed && s_splSpeed->spline) {
        double k = splEvalD(s_splSpeed->spline, len, NULL) * 0.01f;
        p->vel[0] = (float)(k * p->vel[0]);
        p->vel[1] = (float)(k * p->vel[1]);
        p->vel[2] = (float)(k * p->vel[2]);
        return 1;
    }
    p->vel[0] = p->vel[1] = p->vel[2] = 0.0f;
    return 1;
}

/* @ 0x52ead0 */
static int dustUpdateCb(EMITTER *e, PARTICLE *p, float *dt)
{
    return dustUpdate(p, e->accel, *dt, s_speedAtt, gsGetMode());
}

/* @ 0x52eff0  the emit function: nothing with a rate under 1e-6; else as the default one (0x4776e0), but an
 * emitter that did not move since the last step makes one particle at most */
static int dustEmitFn(EMITTER *e, float dt)
{
    float base[3], dx, dy, dz;
    int n, i;
    if (e->rate < 1e-06f)
        return 1;
    /* (modern: wet ground gives no dust - the weather's rain.dust; the car's dirt, dustEmitCb's, is not touched) */
    if (weatherDust() < 1.0f && !(e->rate * weatherDust() >= 1e-06f))
        return 1;
    n = partEmitCount(weatherDust() < 1.0f ? e->rate * weatherDust() : e->rate, dt, &e->frac, e->timeLeft);
    dx = e->pos[0] - e->prev[0];
    dy = e->pos[1] - e->prev[1];
    dz = e->pos[2] - e->prev[2];
    memcpy(base, e->prev, 12);
    if (fabs(sqrt((double)dz * dz + (double)dy * dy + (double)dx * dx)) < 1e-06f && n >= 1)
        n = 1;
    e->emitted = n;
    if (n > 0 && ((DUSTUSER *)e->user)->car->sfx)      /* (rebuild only: the count of the test log) */
        ((DUSTUSER *)e->user)->car->sfx->dustMade += n;
    for (i = 0; i < n; i++) {
        PARTICLE t;
        memset(&t, 0, sizeof(t));
        partEmitPoint(base, e->pos, i, n, t.pos);
        if (!partSpawn(e, &t))
            return 0;
    }
    return 1;
}

/* @ 0x52e170  the dust emitter of a car's wheel: nothing without VIDEO / VIDEO_DustEff */
int dustCreateEmitter(CARPHYS *c, int player, int wheel)
{
    EMITTER d;
    DUSTUSER *u;
    PARTMOD *m;
    int v = 1;
    if (cfgGetInt("VIDEO", "VIDEO_DustEff", &v) && !v)
        return 1;
    memset(&d, 0, sizeof(d));
    d.flags = EMF_SUBSTEP;
    d.flags2 = 0x800;
    d.life = 2000000.0f;
    d.rate = 1.0f;
    d.tex = texFind("dust");
    d.drawCb = dustDrawCb;
    d.preDrawCb = dustPreDrawCb;
    d.emitFn = dustEmitFn;
    d.view = -1;
    u = (DUSTUSER *)memCalloc(1, sizeof(DUSTUSER));
    if (!u)
        return 0;
    d.user = u;
    u->wheel = wheel;
    u->car = c;
    u->player = player;
    u->surf = &s_surf[0];
    if ((m = partScaleModule(&d, 0.0f, 0.0f, 0.0f, 0.0f)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partEmitModCreate(&d, 0x3e9, dustEmitCb, 0, NULL)) != NULL)
        partEmitModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, dustInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = dustUpdateCb;
    dustSettings(&d, 1);
    return partCreate(&d, 300.0f, 0) != NULL;
}

/* the car's object is destroyed: the class's message 0x7d reaches the emit modules as message 5, and the car's
 * emitters destroy themselves */
void dustCarGone(CARPHYS *c)
{
    partOwnerGone(c);
}
