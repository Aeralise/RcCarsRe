/* The level's ambient water splashes: the gmp address 'WSPL' (handler 0x527720, made by game event 0xb at 0x4a2a48:
 * flags 1, priority 0x15). Ported from the decompiles and the disassembly of 0x527720 - 0x527f80 and 0x526d30 -
 * 0x5273a0; the arithmetic is in wsplmath.c (bit-exact harness, harness\wspltest.c). Original behaviour, no new
 * switch: Video / VIDEO_Stream 0 turns it off as in the original (the Visual options page's row of that switch).
 *
 *  - GMP_INIT_APP (0x69): the sound channel template = the database's SNCH `water_splash`; the sliders
 *    WATER_SPLASH_MNG (Settings\water_splash_mng.ini: TimeDelay, TimeDelayDisp, Radius, ActiveRad, all / 100;
 *    0x527ef0). GMP_TERM_APP: the template forgotten.
 *  - GMP_INIT_MAP (0x527910): unless Video / VIDEO_Stream is 0, the level's marks water_splash_1, _2, .. (the
 *    model's MARK objects, "water_splash_%d" 0x575d44, until one is missing; a 17th fails the map's start), each
 *    a record {on, place, timer, channel} (0x165b548, 0x18 bytes) with a channel of the template. The shipped
 *    levels: beach_1 5, beach_3 3, country_3 7 marks. GMP_TERM_MAP (0x527a20): the channels destroyed.
 *  - GMP_INIT (0x527aa0): 2 x marks splash emitters (0x526d30), kept in the address's data {count, emitters}.
 *    GMP_TERM (0x527b10): the list dropped (the particle class destroys its emitters at GMP_TERM itself).
 *  - GMP_TIMER, not while the gmp is idle (0x527b50 -> 0x527bb0): with VIDEO / VIDEO_Stream 0 every record is off;
 *    else a record is on while one of the views sees its mark (0x527db0: in front of the near plane, within
 *    ActiveRad of the camera in camera x / z, inside the viewport); a record that comes on starts with its timer at
 *    0. The timer runs down by the frame's time; at or below 0: a place Radius from the mark in a random x / z
 *    direction, for every view a free emitter (time left below 0; none free: nothing more this frame) started there
 *    for that view (0x526e40), the next time TimeDelay +- TimeDelayDisp, the channel moved to the place. While on,
 *    the channel is asked for its sound 0 every frame.
 *  - A splash emitter (0x526d30): flags 2 (kept), flags2 0x800, the default texture `particle`, view-bound; the
 *    life module, the emit module 0x526eb0 (wsplStep: the side direction to its camera, the emitter drawn 0.3 % of
 *    the way to the camera every step), the particle module 0x527010 (wsplParticle: a fan of drops up and to the
 *    sides), the update 0x5271f0 (wsplUpdate), the draw callback 0x5273a0 (the alpha: burstExplodeAlpha), the
 *    exhaust's emit function 0x530ce0; the sliders WATER_SPLASH (Settings\water_splash.crs) at every creation
 *    (0x527460); TimeLife + TimeLifeDisp s of pool, 0xc extra bytes a particle; it waits with its time left -1.
 *
 * Rebuild only: log lines (level 5) at the map's start and for the first splashes. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "mod.h"
#include "gmload.h"
#include "gmview.h"
#include "r3d_camera.h"
#include "snd.h"
#include "players.h"
#include "carsfx.h"
#include "part.h"
#include "burst.h"
#include "wspl.h"

void camViewToWin(const R3D_CAMERA *cam, const float *p, float *out);  /* 0x406f20 (sunmath.c) */

#define WSPL_MAX 16

typedef struct WSPLREC {            /* 0x165b548: 0x18 bytes */
    int on;                         /* +0x00 a view sees the mark */
    float pos[3];                   /* +0x04 the mark */
    float timer;                    /* +0x10 to the next splash */
    SNDCHAN *ch;                    /* +0x14 */
} WSPLREC;

typedef struct WSPLDATA {           /* the address's data (0x527a70: 8 bytes) */
    int count;                      /* +0x00 2 x marks */
    EMITTER **emitters;             /* +0x04 */
} WSPLDATA;

static WSPLREC s_rec[WSPL_MAX];     /* 0x165b548 */
static int s_n;                     /* 0x165b6c8 */
static MODOBJ *s_snch;              /* 0x165b6cc SNCH water_splash */
static float s_delay;               /* 0x165b6d0 TimeDelay */
static float s_delayDisp;           /* 0x165b6d4 TimeDelayDisp */
static float s_radius;              /* 0x165b6d8 Radius */
static float s_activeRad;           /* 0x165b6dc ActiveRad */
/* the sliders WATER_SPLASH (0x527460) */
static float s_colA, s_colR, s_colG, s_colB;    /* 0x575c44, 0x575c48, 0x575c4c, 0x575c50 */
static float s_dx, s_dy;            /* 0x575c54, 0x575c58 */
static float s_life, s_lifeDisp;    /* 0x575c5c, 0x575c60 */
static float s_intensity;           /* 0x165b534 */
static float s_splashLen;           /* 0x165b538 */
static float s_emitLife;            /* 0x165b540 */
static WSPLSET s_set;
static int s_logged;                /* rebuild only */

/* @ 0x527ef0  the sliders WATER_SPLASH_MNG */
static void mngSettings(int reload)
{
    s_delay = sfxSlider(reload, "WATER_SPLASH_MNG", "TimeDelay", 1, 100.0f);
    s_delayDisp = sfxSlider(reload, "WATER_SPLASH_MNG", "TimeDelayDisp", 1, 100.0f);
    s_radius = sfxSlider(reload, "WATER_SPLASH_MNG", "Radius", 1, 100.0f);
    s_activeRad = sfxSlider(reload, "WATER_SPLASH_MNG", "ActiveRad", 1, 100.0f);
}

/* @ 0x527460  the sliders WATER_SPLASH and the emitter's part of them */
static void splashSettings(int reload, EMITTER *e)
{
    WSPLUSER *u = (WSPLUSER *)e->user;
    s_colA = sfxSlider(reload, "WATER_SPLASH", "ColorA", 1, 1.0f);
    s_colB = sfxSlider(reload, "WATER_SPLASH", "ColorB", 1, 1.0f);
    s_colG = sfxSlider(reload, "WATER_SPLASH", "ColorG", 1, 1.0f);
    s_colR = sfxSlider(reload, "WATER_SPLASH", "ColorR", 1, 1.0f);
    s_dx = sfxSlider(reload, "WATER_SPLASH", "DX", 1, 10.0f);
    s_dy = sfxSlider(reload, "WATER_SPLASH", "DY", 1, 10.0f);
    s_life = sfxSlider(reload, "WATER_SPLASH", "TimeLife", 1, 100.0f);
    s_lifeDisp = sfxSlider(reload, "WATER_SPLASH", "TimeLifeDisp", 1, 100.0f);
    s_set.angleSpan = sfxSlider(reload, "WATER_SPLASH", "AngleSpan", 1, 1.0f);
    s_set.velLen = sfxSlider(reload, "WATER_SPLASH", "VelLen", 1, 100.0f);
    s_set.velLenDisp = sfxSlider(reload, "WATER_SPLASH", "VelLenDisp", 1, 100.0f);
    s_set.scale = sfxSlider(reload, "WATER_SPLASH", "Scale", 1, 10.0f);
    s_set.timeScale = sfxSlider(reload, "WATER_SPLASH", "TimeScale", 1, 100.0f);
    s_intensity = sfxSlider(reload, "WATER_SPLASH", "Intensity", 1, 1.0f);
    s_splashLen = sfxSlider(reload, "WATER_SPLASH", "SplashLen", 1, 100.0f);
    s_set.velAtt = sfxSlider(reload, "WATER_SPLASH", "VelAttenuation", 1, 100.0f);
    s_emitLife = sfxSlider(reload, "WATER_SPLASH", "EmitLife", 1, 100.0f);
    s_set.alphaAtt = sfxSlider(reload, "WATER_SPLASH", "AlphaAttenuation", 1, 100.0f);
    e->alpha = s_colA;
    e->r = s_colR;
    e->g = s_colG;
    e->b = s_colB;
    e->unk090 = 0.0f;
    e->rate = s_intensity;
    e->life = s_emitLife;
    e->sizeXMin = s_dx;
    e->sizeYMin = s_dy;
    if (u)
        u->len = s_splashLen;
    partLifeSet(e, s_life, s_lifeDisp);
}

/* the extra bytes of a splash particle (particle + 0x70 in the original) */
static float *splashExt(PARTICLE *p)
{
    return (float *)&p->unk70;
}

/* @ 0x526eb0  the emit module: message 2 (a step) */
static int splashEmitCb(int msg, PARTMOD *m, EMITTER *e, void *arg)
{
    WSPLUSER *u = (WSPLUSER *)e->user;
    (void)m, (void)arg;
    if (msg == 2 && u && u->cam)
        wsplStep(e, u, u->cam->world);
    return 1;
}

/* @ 0x527010  the particle module: message 5 (a new particle) */
static int splashInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    (void)m, (void)arg;
    if (msg == 5 && e->user)
        wsplParticle(p, splashExt(p), e, (const WSPLUSER *)e->user, &s_set, rand);
    return 1;
}

/* @ 0x5271f0  the update function */
static int splashUpdateCb(EMITTER *e, PARTICLE *p, float *dt)
{
    (void)e;
    return wsplUpdate(p, splashExt(p), *dt, &s_set, gsGetMode());
}

/* @ 0x5273a0  the draw callback: the alpha (255 until life x AlphaAttenuation, then down to 0) */
static int splashDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    (void)e, (void)hx, (void)hy;
    *color = burstExplodeAlpha(p->life, p->lifeLeft, s_set.alphaAtt, *color);
    return 1;
}

/* @ 0x530ce0  the exhaust's emit function (shared; carexh.c and carwater.c keep their own copies too): nothing
 * with a rate under 1e-6; else the count of the default one (0x4776e0), every particle at the emitter's place */
static int splashEmitFn(EMITTER *e, float dt)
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

/* @ 0x526d30  a splash emitter, waiting (time left -1) */
static EMITTER *splashCreate(void)
{
    EMITTER d, *e;
    PARTMOD *m;
    memset(&d, 0, sizeof(d));
    d.flags = EMF_KEEP;
    d.flags2 = 0x800;
    d.tex = NULL;
    d.drawCb = splashDrawCb;
    d.emitFn = splashEmitFn;
    d.user = memCalloc(1, sizeof(WSPLUSER));
    if ((m = partLifeModule(&d, 0.0f, 0.0f)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partEmitModCreate(&d, 0x3e9, splashEmitCb, 0, NULL)) != NULL)
        partEmitModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, splashInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = splashUpdateCb;
    splashSettings(1, &d);
    e = partCreate(&d, s_lifeDisp + s_life, 0xc);
    if (!e)
        return NULL;
    e->timeLeft = -1.0f;
    return e;
}

/* @ 0x526e40  a splash emitter started at a place for a view */
static void splashStart(EMITTER *e, R3D_CAMERA *cam, const float *pos)
{
    WSPLUSER *u = (WSPLUSER *)e->user;
    e->pos[0] = pos[0];
    e->pos[1] = pos[1];
    e->pos[2] = pos[2];
    e->timeLeft = e->life;
    u->camPos[0] = u->camPos[1] = u->camPos[2] = 0.0f;     /* 0x70c998 */
    u->cam = cam;
    e->view = ((GMVIEW *)cam)->index;                       /* + 0x23c */
}

/* @ 0x527910  GMP_INIT_MAP: the level's marks; 0 with more than 16 */
static int splashMapInit(const GMMAP *map)
{
    char name[0x100];
    MODOBJ *mark;
    int v;
    s_n = 0;
    memset(s_rec, 0, sizeof(s_rec));
    if (cfgGetInt("Video", "VIDEO_Stream", &v) && !v) {
        logLevel(5, "WSPL: Video / VIDEO_Stream is 0: no ambient splashes\n");
        return 1;
    }
    for (;;) {
        _snprintf(name, sizeof(name), "water_splash_%d", s_n + 1);   /* 0x575d44 */
        name[sizeof(name) - 1] = 0;
        mark = map && map->model ? modFindName(map->model, name, MOD_MARK, 0) : NULL;
        if (!mark)
            break;
        if (s_n > 15)
            return 0;
        memcpy(s_rec[s_n].pos, modMarkPos(mark), sizeof(s_rec[s_n].pos));     /* mark + 0x90 */
        s_rec[s_n].on = 0;
        if (s_snch)
            s_rec[s_n].ch = sndChannelCreate(s_snch);
        logLevel(5, "WSPL: %s at %.2f %.2f %.2f\n", name, s_rec[s_n].pos[0], s_rec[s_n].pos[1], s_rec[s_n].pos[2]);
        s_n++;
    }
    s_logged = 0;
    if (s_n)
        logLevel(5, "WSPL: %d water_splash marks; SNCH water_splash %s; TimeDelay %.2f +- %.2f s, Radius %.2f, "
                 "ActiveRad %.1f (0x527910)\n", s_n, s_snch ? "ok" : "missing", s_delay, s_delayDisp, s_radius,
                 s_activeRad);
    return 1;
}

/* @ 0x527a20  GMP_TERM_MAP: the channels */
static void splashMapTerm(void)
{
    int i;
    for (i = 0; i < s_n; i++)
        if (s_rec[i].ch) {
            sndChannelDestroy(s_rec[i].ch);
            s_rec[i].ch = NULL;
        }
    s_n = 0;
}

/* @ 0x527db0  does a view see the place: in front of the near plane, within ActiveRad (camera x / z) and inside
 * the viewport */
static int splashSeen(const float *pos)
{
    int i;
    for (i = 0; i < viewCount(); i++) {
        R3D_CAMERA *cam = viewGet(i);
        float v[3], w[2];
        double x, y;
        if (!cam)
            continue;
        camPointToView(cam, pos, v);                        /* 0x406680 */
        if (!(cam->zn <= v[2]))
            continue;
        if (!(sqrt((0.0 - v[0]) * (0.0 - v[0]) + (0.0 - v[2]) * (0.0 - v[2])) <= s_activeRad))
            continue;
        camViewToWin(cam, v, w);                            /* 0x406f20 */
        x = ((double)w[0] - cam->winX) * cam->scaleX + cam->vpX;
        y = (((double)cam->winH + cam->winY) - w[1]) * cam->scaleY + cam->vpY;
        if (cam->vpX <= x && cam->vpY <= y && x <= (double)cam->vpW + cam->vpX && y <= (double)cam->vpH + cam->vpY)
            return 1;
    }
    return 0;
}

/* @ 0x527bb0  the records' frame */
static void splashFrame(WSPLDATA *d)
{
    int i, v, k;
    for (i = 0; i < s_n; i++) {
        WSPLREC *r = &s_rec[i];
        if (!splashSeen(r->pos)) {
            r->on = 0;
            continue;
        }
        if (!r->on) {
            r->on = 1;
            r->timer = 0.0f;
        }
        r->timer = (float)((double)r->timer - g_gmp.dt);   /* 0x710ed8 */
        if (r->timer < 0.0f) {
            float p[3];
            wsplPoint(r->pos, s_radius, p, rand);
            for (v = 0; v < viewCount(); v++) {
                EMITTER *e = NULL;
                if (!d || d->count <= 0)
                    return;
                for (k = 0; k < d->count; k++)
                    if (d->emitters[k] && d->emitters[k]->timeLeft < 0.0f)
                        break;
                if (k >= d->count || !(e = d->emitters[k]))
                    return;                 /* (0x527da8: no free emitter, nothing more this frame) */
                splashStart(e, viewGet(v), p);
            }
            r->timer = (float)wsplDelay(s_delay, s_delayDisp, rand);
            if (r->ch)
                sndChannelSetPos(r->ch, p, NULL, NULL);
            if (s_logged < 3) {             /* rebuild only */
                s_logged++;
                logLevel(5, "WSPL: splash at mark %d: %.2f %.2f %.2f, next in %.2f s\n", i + 1, p[0], p[1], p[2],
                         r->timer);
            }
        }
        if (r->ch)
            sndChannelPlay(r->ch, 0);
    }
}

/* @ 0x527b50  GMP_TIMER */
static void splashTick(WSPLDATA *d)
{
    int v, i;
    if (!s_n)
        return;
    if (!cfgGetInt("VIDEO", "VIDEO_Stream", &v) || v) {
        splashFrame(d);
        return;
    }
    for (i = 0; i < s_n; i++)
        s_rec[i].on = 0;
}

/* @ 0x527aa0  GMP_INIT: two emitters a mark */
static int splashInit(WSPLDATA *d)
{
    int i;
    if (!d)
        return 1;
    if (!s_n) {
        d->count = 0;
        d->emitters = NULL;
        return 1;
    }
    d->count = s_n * 2;
    d->emitters = (EMITTER **)memCalloc((size_t)d->count, sizeof(EMITTER *));
    if (!d->emitters) {
        logErr("CAN'T ALLOCATE MEMORY FOR SPLASH");             /* 0x575d54 */
        return 0;
    }
    for (i = 0; i < d->count; i++)
        d->emitters[i] = splashCreate();
    return 1;
}

/* @ 0x527b10  GMP_TERM */
static void splashTerm(WSPLDATA *d)
{
    if (!d)
        return;
    if (d->emitters) {
        memFree(d->emitters);
        d->emitters = NULL;
    }
    d->count = 0;
}

/* @ 0x527720  'WSPL' */
static int wsplProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    WSPLDATA *d = (WSPLDATA *)user;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:                /* 0x527a70 */
        if (!self)
            return 0;
        self->user = memCalloc(1, sizeof(WSPLDATA));
        return self->user != NULL;
    case GMP_DESTROY:               /* 0x478f30 */
        if (self && self->user) {
            splashTerm((WSPLDATA *)self->user);
            memFree(self->user);
            self->user = NULL;
        }
        return 1;
    case GMP_TIMER:
        if (!gmpIsGMPIdle())
            splashTick(d);
        return 1;
    case GMP_TIMER_CLASS:
    case 0x68:
    case 0x7d:
        return 1;
    case GMP_INIT_APP:
        s_snch = modFindName(modGetDBRoot(), "water_splash", MOD_SNCH, 0);
        mngSettings(1);
        return 1;
    case GMP_TERM_APP:
        s_snch = NULL;
        return 1;
    case GMP_INIT_MAP:
        return splashMapInit((const GMMAP *)param) != 0;
    case GMP_TERM_MAP:
        splashMapTerm();
        return 1;
    case GMP_INIT:
        return splashInit(d);
    case GMP_TERM:
        splashTerm(d);
        return 1;
    }
    return 0;
}

/* @ 0x4a2a48 (game event 0xb)  'WSPL': flags 1, priority 0x15 */
int wsplCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('W', 'S', 'P', 'L'), 0, GMPA_CLASS_TICK, wsplProc, NULL, 0x15) != NULL;
}
