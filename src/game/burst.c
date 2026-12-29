/* The burst manager 'BRMN' (0x52d6f0, created by 0x4a26b0 event 0xb with priority 0x37) and the footprints' pool
 * 'FOOT' (0x4783c0, priority 0x5e): the machine-gun bursts of the Guard (0x51aac0) and of the Btr's tower
 * (0x5181c0), message 0x261 {place, car}. Ported from the disassembly 0x52c620 - 0x52e165, 0x4783c0 - 0x478be0,
 * 0x508400 - 0x5086c2, 0x5086d0 - 0x508769; the leaves are src\game\burstmath.c.
 *
 * A burst: the manager works only on a map where a Guard was created (0x52d6e0 -> 0x165c778; the map's init
 * 0x52d9b0 reads it). 0x261 (0x52dfa0): the burst's origin and target car, a random direction v (0x4105f0) and
 * its shots' points from Radius x v to -Radius x v; the channel `burst` plays at the origin. Every frame (0x52db70)
 * while its time (BURST_MNG: NShoots 6 shots TimeShoot 0.1 s apart, (NShoots - 1) x TimeShoot + 1e-6 in all) runs,
 * a new shot (t / TimeShoot truncated, 0x52df40) aims at the car led by its speed x Offset x 0.5 along its z, plus
 * the shot's point (0x52ddc0), and casts the level ray (0x455890, flags 0x804) from the origin, at least 10 long
 * (1.5 x the distance). Only a ray that hits the level makes a shot: its face normal (0x455480, else up), the car
 * hit test 0x508400 (the segment from the hit point back to the shooter through twice the car's body box,
 * 0x508fe0; then a chance: player 0's car 20 % (Overkill, Hummer) / 10 % (Buggy), the others 15 %, 0x40c4c0), and
 * the hit's effects 0x52dcd0: an idle one of 8 bullet explode (0x52cbb0) and of 8 bullet dust (0x52c620) emitters
 * restarted at the point (0x52c720), a footprint `bullet_footprint` of 0.05 for 8 s fading out over the last 4 s
 * (0x478440, the 'FOOT' pool of 256), and for a car that was hit (not of mode 4) 0x5086d0; the channel `bullet` at
 * the point, its sound 0 on the burst's first shot. There is no tracer and no muzzle flash in the original (the
 * modern [Graphics] MuzzleFlash=1 adds one at each shot record, src\modern\muzzle.c; burstShootFrom gives it the
 * shooter, a client takes the shooter nearest to the host's shot).
 * The bullet hit on a car (0x5086d0): car data + 0x5724 counts the hits (the first: + 0x5720 = 0 and the car's
 * burst smoke, the effects' record + 0x14, starts: 0x52d240), + 0xe7fc = 1 (the car's channel 3 plays its sound 6,
 * 0x50a790), the kick 0x4f3790 (6.5 along, 3.25 up) and the chat line 0x4e86. While + 0x5724 is set the car's
 * controls are cleared and its brake held (0x4f6c90), and after 2 s it is put back (0x508c50, racers.c).
 *
 * Interim / not rebuilt:
 *  - (rebuilt 2026-11-15, the network game: net id 3 registered at the map's init, the host's shot sent from
 *    0x52db70, a client replays it with 0x52dcd0 (0x3f3), removed at the map's end)
 *  - the target is given as the car's collision object; the original sends the car's game object and, for the hit,
 *    its address number (+ 0xf0, looked up again with 0x43e730('$CAR'));
 *  - Video / VIDEO_Burst counts as on when the variable is missing (the original's default, 0x4e27d0, is 1;
 *    0x4acec0, gmrVideoQuality at the start, sets it from SFXQual), as for the dust;
 *  - the shot's ray asks for no instance pass (query flags 0x804, as every ray of the original: its 0x455950 is
 *    never reached), so the bullets pass through the level's objects; modern [Fixes] ShotsHitObjects=1 (default)
 *    runs the original's instance pass (src\phys\collinst.c) between the origin and the level's point: the first
 *    object stops the bullet (the effects there, its box side's normal); the target car's own object keeps the
 *    original car test (0x508400 with the level's point), another object means no car hit;
 *  - the debug switch 0x147d594 (no car hits) is not rebuilt (off);
 *  - BURST_MNG CollisionLen is read (0x165c798) but has no reader. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "mod.h"
#include "tex.h"
#include "rend.h"
#include "snd.h"
#include "settings.h"
#include "players.h"
#include "collide.h"
#include "r3dscene.h"
#include "r3dobj.h"
#include "collreg.h"
#include "carphys.h"
#include "snow.h"
#include "weather.h"
#include "carsfx.h"
#include "carwater.h"
#include "racers.h"
#include "modern.h"
#include "chat.h"
#include "lvlobj.h"
#include "part.h"
#include "burst.h"
#include "gamepad.h"
#include "net.h"
#include "gmnet.h"
#include "muzzle.h"
#include "racelogic.h"
#include "netobj.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */

#define CLS_BRMN GMP_FOURCC('B', 'R', 'M', 'N')                     /* 0x42524d4e */
#define CLS_FOOT GMP_FOURCC('F', 'O', 'O', 'T')                     /* 0x464f4f54 */
#define BURST_FX 8
#define FOOT_MAX 0x100

typedef struct BURST {              /* 0x7c bytes (0x52d970) */
    float origin[3];                /* +0x00 */
    COLLOBJ *car;                   /* +0x0c the target (the original: its game object) */
    float timer;                    /* +0x10 the time left; below 0: no burst */
    int shot;                       /* +0x14 the last shot's number, -1 */
    float from[3];                  /* +0x18 the shots' points about the led target: from .. */
    float to[3];                    /* +0x24 .. to */
    TEXTURE *footprint;             /* +0x30 `bullet_footprint` */
    EMITTER *explode[BURST_FX];     /* +0x34 (0x52cbb0) */
    EMITTER *dust[BURST_FX];        /* +0x54 (0x52c620) */
    SNDCHAN *bullet;                /* +0x74 */
    SNDCHAN *burst;                 /* +0x78 */
    R3DINST *shooter;               /* (rebuild only: MuzzleFlash's shooter, src\modern\muzzle.c) */
} BURST;

typedef struct BURSTHIT {           /* the shot's record of 0x52db70 (the network's message 0x3f3, 0x28 bytes) */
    float point[3];                 /* +0x00 the level's hit point */
    float normal[3];                /* +0x0c its face's normal */
    int first;                      /* +0x18 the burst's first shot */
    int carHit;                     /* +0x1c 0x508400 */
    COLLOBJ *car;                   /* +0x20 (the original: the car's address number) */
    float carPoint[3];              /* +0x24 the point given to 0x5086d0 */
} BURSTHIT;

typedef struct BURSTNET {           /* net id 3 (0x52db70 -> 0x3f3): the shot's record as sent, 0x30 bytes */
    float point[3];                 /* +0x00 */
    float normal[3];                /* +0x0c */
    int first;                      /* +0x18 */
    int carHit;                     /* +0x1c */
    int carNmb;                     /* +0x20 the car's '$CAR' address number */
    float carPoint[3];              /* +0x24 */
} BURSTNET;

typedef struct BURSTMSG {           /* the 0x261 message's parameter (0x10 bytes in the original) */
    float pos[3];                   /* +0x00 the burst's origin */
    COLLOBJ *car;                   /* +0x0c the target (the original: the car's game object) */
    R3DINST *shooter;               /* (rebuild only: MuzzleFlash's shooter) */
} BURSTMSG;

typedef struct BULLETSET {          /* BULLET_DUST (0x5761ac ..) / BULLET_SMOKE (0x5762a4 ..) */
    float intensity, timeEmit, timePart, speedY, speedDecay, dx, dy, twist;
    float scale[4];                 /* ScaleX, ScaleXDisp, ScaleY, ScaleYDisp */
    float dynScale, dynTime;
    float r, g, b, a;
} BULLETSET;

typedef struct EXPLODESET {         /* BULLET_EXPLODE (0x57626c .., 0x165c744 ..) */
    float a, r, g, b, dx, dy, timeLife, timeLifeDisp, angleSpan, velLen, velLenDisp, scale, timeScale;
    float intensity, emitLife, alphaAtt;
} EXPLODESET;

static int s_enabled;               /* 0x165c778 a Guard was created on this map (0x52d6e0) */
static int s_ready;                 /* 0x165c77c the manager is initialised (0x52d9b0) */
static int s_fxReady;               /* 0x165c780 the hit effects exist */
static int s_nShoots = 0;           /* 0x165c784 */
static float s_timeShoot;           /* 0x165c788 */
static float s_offset;              /* 0x165c78c */
static float s_radius;              /* 0x165c790 */
static float s_total;               /* 0x165c794 (NShoots - 1) x TimeShoot + 1e-6 */
static float s_collLen;             /* 0x165c798 (no reader) */
static MODOBJ *s_snchBurst;         /* 0x165c770 the channel `burst` */
static MODOBJ *s_snchBullet;        /* 0x165c774 the channel `bullet` */
static GMPADDR *s_brmn;             /* (rebuild only: the address burstShoot sends to) */
static BULLETSET s_dust = {1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 15.0f, 15.0f, 1.08f, {1.0f, 1.0f, 1.0f, 1.0f}, 5.0f, 5.0f};
static BULLETSET s_smoke = {1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 15.0f, 15.0f, 1.08f, {1.0f, 1.0f, 1.0f, 1.0f}, 5.0f, 5.0f};
static EXPLODESET s_expl = {200.0f, 200.0f, 200.0f, 200.0f, 15.0f, 15.0f, 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f};
static int s_logShots;              /* (rebuild only: the log) */
#define BURST_LATE 16
static struct {
    BURSTHIT h;
    float due;
} s_late[BURST_LATE];               /* (modern GuardShotSync: the host's shots waiting for the shooter's delay) */
static int s_nLate;
static float s_lateClock;

static GMPADDR *s_foot;             /* 0x5648b8 / 0x147c404 the pool's address */

/* @ 0x40c4c0  rand x RAND_K x 100 < percent */
static int randPercent(float percent)
{
    return (double)rand() * 3.051851e-05f * 100.0f < percent;
}

/* ---- the settings ---- */

/* @ 0x52e090 */
static void burstSettings(int reload)
{
    s_nShoots = (int)sfxSlider(reload, "BURST_MNG", "NShoots", 1, 1.0f);       /* 0x547e2c */
    s_timeShoot = sfxSlider(reload, "BURST_MNG", "TimeShoot", 1, 100.0f);
    s_offset = sfxSlider(reload, "BURST_MNG", "Offset", 1, 100.0f);
    s_radius = sfxSlider(reload, "BURST_MNG", "Radius", 1, 100.0f);
    s_collLen = sfxSlider(reload, "BURST_MNG", "CollisionLen", 1, 100.0f);
    s_total = (float)((double)(s_nShoots - 1) * s_timeShoot + 1e-06f);
}

/* @ 0x52c910 / 0x52d440  the sliders BULLET_DUST / BULLET_SMOKE; the descriptor's rate, time, size and colour */
static void bulletSettings(BULLETSET *s, const char *sect, EMITTER *e, int reload)
{
    s->intensity = sfxSlider(reload, sect, "Intensity", 1, 1.0f);
    s->timeEmit = sfxSlider(reload, sect, "TimeEmit", 1, 100.0f);
    s->timePart = sfxSlider(reload, sect, "TimePart", 1, 100.0f);
    s->speedY = sfxSlider(reload, sect, "SpeedY", 1, 100.0f);
    s->speedDecay = sfxSlider(reload, sect, "SpeedDecay", 1, 100.0f);
    s->dx = sfxSlider(reload, sect, "DX", 1, 10.0f);
    s->dy = sfxSlider(reload, sect, "DY", 1, 10.0f);
    s->twist = sfxSlider(reload, sect, "TwistSpeed", 1, 100.0f);
    s->scale[0] = sfxSlider(reload, sect, "ScaleX", 1, 100.0f);
    s->scale[1] = sfxSlider(reload, sect, "ScaleXDisp", 1, 100.0f);
    s->scale[2] = sfxSlider(reload, sect, "ScaleY", 1, 100.0f);
    s->scale[3] = sfxSlider(reload, sect, "ScaleYDisp", 1, 100.0f);
    s->dynScale = sfxSlider(reload, sect, "DynamicScale", 1, 10.0f);
    s->dynTime = sfxSlider(reload, sect, "DynamicScaleTime", 1, 100.0f);
    s->r = sfxSlider(reload, sect, "ColorR", 1, 1.0f);
    s->g = sfxSlider(reload, sect, "ColorG", 1, 1.0f);
    s->b = sfxSlider(reload, sect, "ColorB", 1, 1.0f);
    s->a = sfxSlider(reload, sect, "ColorA", 1, 1.0f);
    e->rate = s->intensity;
    e->life = s->timeEmit;
    e->sizeXMin = s->dx;
    e->sizeYMin = s->dy;
    e->r = s->r;
    e->g = s->g;
    e->b = s->b;
    e->alpha = s->a;
}

/* @ 0x52cea0  the sliders BULLET_EXPLODE; the descriptor's time, rate, colour and size */
static void explodeSettings(EMITTER *e, int reload)
{
    const char *sect = "BULLET_EXPLODE";
    s_expl.a = sfxSlider(reload, sect, "ColorA", 1, 1.0f);
    s_expl.b = sfxSlider(reload, sect, "ColorB", 1, 1.0f);
    s_expl.g = sfxSlider(reload, sect, "ColorG", 1, 1.0f);
    s_expl.r = sfxSlider(reload, sect, "ColorR", 1, 1.0f);
    s_expl.dx = sfxSlider(reload, sect, "DX", 1, 10.0f);
    s_expl.dy = sfxSlider(reload, sect, "DY", 1, 10.0f);
    s_expl.timeLife = sfxSlider(reload, sect, "TimeLife", 1, 100.0f);
    s_expl.timeLifeDisp = sfxSlider(reload, sect, "TimeLifeDisp", 1, 100.0f);
    s_expl.angleSpan = sfxSlider(reload, sect, "AngleSpan", 1, 1.0f);
    s_expl.velLen = sfxSlider(reload, sect, "VelLen", 1, 100.0f);
    s_expl.velLenDisp = sfxSlider(reload, sect, "VelLenDisp", 1, 100.0f);
    s_expl.scale = sfxSlider(reload, sect, "Scale", 1, 10.0f);
    s_expl.timeScale = sfxSlider(reload, sect, "TimeScale", 1, 100.0f);
    s_expl.intensity = sfxSlider(reload, sect, "Intensity", 1, 1.0f);
    s_expl.emitLife = sfxSlider(reload, sect, "EmitLife", 1, 100.0f);
    s_expl.alphaAtt = sfxSlider(reload, sect, "AlphaAttenuation", 1, 100.0f);
    e->life = s_expl.emitLife;
    e->rate = s_expl.intensity;
    e->alpha = s_expl.a;
    e->r = s_expl.r;
    e->g = s_expl.g;
    e->b = s_expl.b;
    e->sizeXMin = s_expl.dx;
    e->sizeYMin = s_expl.dy;
}

/* ---- the emitters ---- */

/* @ 0x530ce0  the exhaust's emit function (shared): nothing with a rate under 1e-6; else the default one's count
 * (0x4776e0), every particle at the emitter's place. (carexh.c / carwater.c keep their own static copies.) */
static int burstEmitFn(EMITTER *e, float dt)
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

/* @ 0x52c7f0 / 0x52d320  the particle module (message 5): the life TimePart, a random angle 0 .. 180, the twist
 * +- TwistSpeed (a 50 % draw, 0x40c4c0(50)), the velocity (0, SpeedY, 0) */
static void bulletInit(const BULLETSET *s, PARTICLE *p)
{
    p->life = s->timePart;
    p->angle = (float)((double)rand() * 3.051851e-05f * 180.0f);
    p->twist = s->twist;
    if (randPercent(50.0f))
        p->twist = -p->twist;
    p->vel[1] = s->speedY;
    p->vel[0] = 0.0f;
    p->vel[2] = 0.0f;
}

static int dustInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)        /* 0x52c7f0 */
{
    (void)m, (void)e, (void)arg;
    if (msg == 5)
        bulletInit(&s_dust, p);
    return 1;
}

static int smokeInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)       /* 0x52d320 */
{
    (void)m, (void)e, (void)arg;
    if (msg == 5)
        bulletInit(&s_smoke, p);
    return 1;
}

/* @ 0x52c750 */
static int dustDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    double f = burstGrow(p->life, p->lifeLeft, s_dust.dynScale, s_dust.dynTime);
    (void)e, (void)color;
#ifdef RC_NATIVE_RENDER                 /* (native renderer, not in the original: a shot into the snow throws snow, not sand) */
    {
        unsigned white;
        if (snowDust(&white))
            *color = (*color & 0xff000000u) | (white & 0xffffffu);
    }
#endif
    *hx = (float)(f * *hx);
    *hy = (float)(f * *hy);
    return 1;
}

/* @ 0x52d280 */
static int smokeDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    double f = burstGrow(p->life, p->lifeLeft, s_smoke.dynScale, s_smoke.dynTime);
    (void)e, (void)color;
    *hx = (float)(f * *hx);
    *hy = (float)(f * *hy);
    return 1;
}

static int dustUpdateCb(EMITTER *e, PARTICLE *p, float *dt)                           /* 0x52c860 */
{
    (void)e;
    burstDustStep(p, *dt, s_dust.speedDecay);
    return 1;
}

static int smokeUpdateCb(EMITTER *e, PARTICLE *p, float *dt)                          /* 0x52d390 */
{
    (void)e;
    burstDustStep(p, *dt, s_smoke.speedDecay);
    return 1;
}

/* @ 0x52ccb0  the explode's particle module (message 5): a random angle 0 .. 10, the velocity (the velocity
 * module's) x VelLen + (2 rand - 1) VelLenDisp */
static int explodeInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    double k;
    (void)m, (void)e, (void)arg;
    if (msg != 5)
        return 1;
    p->angle = (float)((double)rand() * 3.051851e-05f * 10.0f);
    k = ((double)rand() * 3.051851e-05f * 2.0 - 1.0f) * s_expl.velLenDisp + s_expl.velLen;
    p->vel[0] = (float)(k * p->vel[0]);
    p->vel[1] = (float)(k * p->vel[1]);
    p->vel[2] = (float)(k * p->vel[2]);
    return 1;
}

static int explodeUpdateCb(EMITTER *e, PARTICLE *p, float *dt)                        /* 0x52cd30 */
{
    (void)e;
    burstExplodeStep(p, *dt, s_expl.scale, s_expl.timeScale);
    return 1;
}

static int explodeDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)  /* 0x52cde0 */
{
    (void)e, (void)hx, (void)hy;
    *color = burstExplodeAlpha(p->life, p->lifeLeft, s_expl.alphaAtt, *color);
    return 1;
}

/* @ 0x52c620  a bullet dust emitter: flags 2 (kept), flags2 0x800, texture `dust`, the scale module, its particle
 * module (id 0x3e9), 3 s of particles; created idle (time -1) */
static EMITTER *dustCreate(void)
{
    EMITTER d, *e;
    PARTMOD *m;
    memset(&d, 0, sizeof(d));
    bulletSettings(&s_dust, "BULLET_DUST", &d, 1);
    d.flags = EMF_KEEP;
    d.flags2 = 0x800;
    d.tex = texFind("dust");
    d.drawCb = dustDrawCb;
    d.emitFn = burstEmitFn;
    d.view = -1;
    if ((m = partScaleModule(&d, s_dust.scale[0], s_dust.scale[1], s_dust.scale[2], s_dust.scale[3])) != NULL)
        partPartModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, dustInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = dustUpdateCb;
    if (!(e = partCreate(&d, 3.0f, 0)))
        return NULL;
    e->timeLeft = -1.0f;
    return e;
}

/* @ 0x52cbb0  a bullet explode emitter: flags 2, flags2 0x800, the default texture, the life module (TimeLife +-
 * TimeLifeDisp), the velocity module (up, AngleSpan), its particle module (id 0x3e9), 1 s of particles; idle */
static EMITTER *explodeCreate(void)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f};          /* 0x55e9a0 */
    EMITTER d, *e;
    PARTMOD *m;
    memset(&d, 0, sizeof(d));
    explodeSettings(&d, 1);
    d.flags = EMF_KEEP;
    d.flags2 = 0x800;
    d.tex = NULL;
    d.emitFn = burstEmitFn;
    d.drawCb = explodeDrawCb;
    d.view = -1;
    if ((m = partLifeModule(&d, s_expl.timeLife, s_expl.timeLifeDisp)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partVelocityModule(&d, up, s_expl.angleSpan)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, explodeInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = explodeUpdateCb;
    if (!(e = partCreate(&d, 1.0f, 0)))
        return NULL;
    e->timeLeft = -1.0f;
    return e;
}

/* @ 0x52e060  the first idle emitter (time below 0) of the eight, else the first */
static EMITTER *fxPick(EMITTER *const *list)
{
    int i;
    for (i = 0; i < BURST_FX; i++)
        if (list[i]->timeLeft < 0.0f)
            return list[i];
    return list[0];
}

/* @ 0x52c720  the emitter restarted at the point: its time is its life again */
static void fxRestart(EMITTER *e, const float *p)
{
    memcpy(e->pos, p, 12);
    e->timeLeft = e->life;
}

/* @ 0x52d100  a car's burst smoke: nothing with Video / VIDEO_Burst present and 0; flags 2, flags2 0x1800, texture
 * `dust`, the follow module (the car), the scale module, its particle module (id 0x3e9), 1000 s of particles;
 * created idle */
EMITTER *burstSmokeCreate(CARPHYS *c)
{
    EMITTER d, *e;
    PARTMOD *m;
    int v;
    if (cfgGetInt("VIDEO", "VIDEO_Burst", &v) && !v)
        return NULL;
    if (!c || !c->inst)
        return NULL;
    memset(&d, 0, sizeof(d));
    bulletSettings(&s_smoke, "BULLET_SMOKE", &d, 1);
    d.flags = EMF_KEEP;
    d.flags2 = 0x1800;
    d.tex = texFind("dust");
    d.drawCb = smokeDrawCb;
    d.emitFn = burstEmitFn;
    d.view = -1;
    if ((m = partFollowModule(&d, 0, 0, c, c->inst->matrix)) != NULL)
        partEmitModAdd(&d, m);
    if ((m = partScaleModule(&d, s_smoke.scale[0], s_smoke.scale[1], s_smoke.scale[2], s_smoke.scale[3])) != NULL)
        partPartModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, smokeInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = smokeUpdateCb;
    if (!(e = partCreate(&d, 1000.0f, 0)))
        return NULL;
    e->timeLeft = -1.0f;
    return e;
}

/* @ 0x52d240 */
void burstSmokeStart(EMITTER *e)
{
    if (e)
        e->timeLeft = e->life;
}

/* @ 0x52d260 */
void burstSmokeStop(EMITTER *e)
{
    if (e)
        e->timeLeft = -1.0f;
}

/* ---- the footprints 'FOOT' ---- */

/* @ 0x478440  the first free slot of the pool gets the quad (0x478770) */
DECAL *decalAdd(const float *pos, const float *normal, float size, const float *dir, int alpha, TEXTURE *tex,
                DECALCB cb, float life, float fadeIn, float fadeOut, void *cbArg)
{
    DECAL *pool = s_foot ? (DECAL *)s_foot->user : NULL;
    int i;
    if (!pool)
        return NULL;
    for (i = 0; i < FOOT_MAX; i++)
        if (!pool[i].used) {
            decalSet(&pool[i], pos, normal, size, dir, alpha, tex, cb, life, fadeIn, fadeOut, cbArg);
            return &pool[i];
        }
    return NULL;
}

/* @ 0x478b70  a footprint in the view's pass: material 0x80000003 (sorted, alpha blended) with its texture, the
 * callback, then the world quad through 0x45b300 */
static void decalDraw(R3D_CAMERA *cam, DECAL *d)
{
    RENDVERTEX v[4];
    RENDMAT m;
    int i;
    memset(&m, 0, sizeof(m));
    m.flags = 0x80000003u;
    m.layer[0] = d->tex;
    m.nLayers = 1;
    m.slot[0] = 0;
    if (d->cb)
        d->cb(d->cbArg, d->v, &m);
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4; i++) {
        v[i].x = d->v[i].pos[0];
        v[i].y = d->v[i].pos[1];
        v[i].z = d->v[i].pos[2];
        v[i].color = d->v[i].color;
        v[i].u0 = d->v[i].u;
        v[i].v0 = d->v[i].v;
    }
    rendPolyWorld(cam, 4, v, 0, &m);
}

/* @ 0x4784e0 'FOOT': create 0x478680 (the 256 slots), destroy 0x4786c0, 0x8a the step of every used slot (0x478710
 * -> 0x4789f0, not while the gmp is idle), 0x68 their draw (0x478740 -> 0x478b70), 0x6c every slot freed
 * (0x4786e0) */
static int footProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    DECAL *pool = (DECAL *)user;
    int res = 0, i;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
        return 1;
    case GMP_TERM_MAP:
        if (pool)
            for (i = 0; i < FOOT_MAX; i++)
                pool[i].used = 0;       /* 0x4789e0 */
        return 1;
    }
    if (!self)
        return 0;
    switch (msg) {
    case GMP_CREATE:
        self->user = memCalloc(FOOT_MAX, sizeof(DECAL));
        return self->user != NULL;
    case GMP_DESTROY:
        if (self->user) {
            memFree(self->user);
            self->user = NULL;
        }
        if (s_foot == self)
            s_foot = NULL;
        return 1;
    case 0x8a:
        if (pool && !gmpIsGMPIdle())
            for (i = 0; i < FOOT_MAX; i++)
                if (pool[i].used)
                    decalStep(&pool[i], g_gmp.dt);
        return 1;
    case 0x68:
        if (pool && param)
            for (i = 0; i < FOOT_MAX; i++)
                if (pool[i].used)
                    decalDraw((R3D_CAMERA *)param, &pool[i]);
        return 1;
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    }
    return 0;
}

/* ---- the bullet hit on a car ---- */

/* @ 0x5086d0  a car hit by a bullet: the hits counted (car data + 0x5724; the first one also + 0x5720 = 0 and the
 * burst smoke 0x52d240), the car's sound event + 0xe7fc, the kick 0x4f3790(car, point, 6.5, 3.25), the chat line
 * 0x4e86 (0x4a4dc0(car, 1, 1)) */
static void carShotHit(COLLOBJ *car, const float *point)
{
    CARPHYS *c = racerPhys(car);
    if (!c->timedResetOn) {
        c->timedResetOn = 1;
        c->timedReset = 0.0f;
        burstSmokeStart(c->sfx ? (EMITTER *)c->sfx->burst : NULL);
    } else
        c->timedResetOn++;
    c->hitShot = 1;
    padContact(c, PADHIT_BULLET, 0.0f);         /* (modern) the pad's rumble */
    carKick(car, point, 6.5f, 3.25f);
    logLevel(5, "BURST: %s hit by a bullet at %.2f %.2f %.2f (hit %i, 0x5086d0)\n", racerName(car), point[0], point[1],
             point[2], c->timedResetOn);
    if (chatGate(c->mode, 1, 1))
        chatLine(1, 0x4e86, racerName(car));
}

/* @ 0x508400  the car's hit test: the segment from the level's hit point back to the shooter through the car's box
 * (burstCarBoxHit), then the chance (0x40c4c0): player 0's active car by its model 20 % (0, 2) / 10 % (1), none for
 * another model; the other cars 15 %. The point is copied out. (The debug switch 0x147d594 is not rebuilt.) */
static int carShotTest(COLLOBJ *car, const float *hit, const float *origin, float *out)
{
    CARPHYS *c = racerPhys(car);
    float chance;
    if (!burstCarBoxHit(hit, origin, car->matrix, c->shotHalf, c->shotOff))
        return 0;
    if (car == collActiveCar(0)) {
        switch (c->model) {
        case 0:
        case 2:
            chance = 20.0f;
            break;
        case 1:
            chance = 10.0f;
            break;
        default:
            return 0;
        }
    } else
        chance = 15.0f;
    if (!randPercent(chance))
        return 0;
    out[0] = hit[0], out[1] = hit[1], out[2] = hit[2];
    return 1;
}

/* @ 0x52dcd0  a shot's effects: an idle explode and dust emitter restarted at the point (the effects exist), a
 * footprint (0.05, alpha 255, 8 s, fading out over the last 4 s); a car that was hit and is not of mode 4: 0x5086d0;
 * the channel `bullet` at the point, its sound 0 on the burst's first shot */
static void burstApply(BURST *b, const BURSTHIT *h)
{
    if (s_fxReady) {
        fxRestart(fxPick(b->explode), h->point);
        if (weatherDust() > 0.0f)   /* (modern: a shot into wet ground throws no dust) */
            fxRestart(fxPick(b->dust), h->point);
        decalAdd(h->point, h->normal, 0.05f, NULL, 0xff, b->footprint, NULL, 8.0f, 0.0f, 4.0f, NULL);
    }
    if (h->carHit) {
        if (!h->car)
            logErr("ERROR: _bmngApplyNetMsg(): adrNmb is not valid: %d", -1);
        else if (racerPhys(h->car)->mode != 4)
            carShotHit(h->car, h->carPoint);
    }
    if (b->bullet) {
        sndChannelSetPos(b->bullet, h->point, NULL, NULL);
        if (h->first)
            sndChannelPlay(b->bullet, 0);
    }
    padSpeakerShot(b->bullet, h->first, h->point, h->carHit ? h->car : NULL, b->shooter);  /* (modern PadHaptics) */
}

/* @ 0x52ddc0  the shot's ray: aimed at the car (burstAim with its speed 0x50b810), from the origin against the
 * level (0x455890, flags 0x804); 1 when it hits */
static float s_rayDir[3];           /* (the last shot's direction, for the instance pass below) */

static int burstRay(BURST *b, const float *shot, COLLHIT *hit)
{
    float p[3], z[3], len;
    mtxGetPos(b->car->matrix, p);
    mtxGetAxisZ(b->car->matrix, z);
    burstAim(b->origin, p, z, sfxSpeedKmh(racerPhys(b->car)->rb.vel), s_offset, shot, s_rayDir, &len);
    return collRay(g_scene, b->origin, s_rayDir, len, 0x804, hit);
}

/* modern ([Fixes] ShotsHitObjects=1, not in the original): the shot's ray from the origin to the level's hit point
 * through the instances (the original's own instance pass 0x455950, src\phys\collinst.c, which no caller of the
 * original reaches: they all pass query flag 4); 1 when an object is nearer: its point and normal (0x44a910) in
 * the record, *inst the object (the shooter's own volume, which the origin is inside, does not count) */
static int burstRayObjects(BURST *b, const COLLHIT *level, BURSTHIT *h, R3DINST **inst)
{
    COLLHIT ih;
    *inst = NULL;
    if (!g_modern.shotsHitObjects ||
        !collRayInstances(g_scene, b->origin, s_rayDir, level->dist, COLLQ_MODERN_ALL | 0x800, &ih))
        return 0;
    memcpy(h->point, ih.point, 12);
    if (!collInstHitNormal(&ih, h->normal))
        h->normal[0] = 0.0f, h->normal[1] = 1.0f, h->normal[2] = 0.0f;     /* (0x55e9a0, as without a face) */
    *inst = ih.inst;
    return 1;
}

/* @ 0x52db70  the burst's frame: no burst: shot -1; else a new shot number makes a shot (its ray must hit the
 * level): the record of the hit point, its face's normal (0x455480; up without one), the first-shot flag, the car
 * test 0x508400, then 0x52dcd0. The time left falls by dt. */
static void burstTimer(BURST *b, float dt)
{
    float shot[3];
    COLLHIT hit;
    int n;
    if (b->timer < 0.0f) {
        b->shot = -1;
        return;
    }
    n = burstShotPoint(b->from, b->to, s_total - b->timer, s_timeShoot, s_nShoots, shot);
    if (n != b->shot) {
        b->shot = n;
        if (b->car && burstRay(b, shot, &hit)) {
            BURSTHIT h;
            memset(&h, 0, sizeof(h));
            h.first = n == 0;
            h.car = b->car;
            memcpy(h.point, hit.point, 12);
            if (hit.obj && hit.obj->normals && hit.face >= 0 && hit.face < hit.obj->nFaces)
                memcpy(h.normal, hit.obj->normals[hit.face], 12);
            else
                h.normal[0] = 0.0f, h.normal[1] = 1.0f, h.normal[2] = 0.0f;     /* 0x55e9a0 */
            {   /* modern ShotsHitObjects: an object before the level's point stops the bullet there (its effects);
                 * the target car's own object keeps the original's car test (0x508400 with the level's point),
                 * any other object means the target is not hit */
                R3DINST *obj = NULL;
                int stopped = burstRayObjects(b, &hit, &h, &obj);
                if (!stopped || racerOfInst(obj) == b->car)
                    h.carHit = carShotTest(b->car, hit.point, b->origin, h.carPoint);
                if (s_logShots < 400) {      /* (rebuild only) */
                    if (stopped)
                        logLevel(5, "BURST: t %.3f shot %i at %s hits the object %s (%s) at %.2f %.2f %.2f (the level "
                                    "at %.2f %.2f %.2f)%s\n", raceClock(), n, racerName(b->car), obj ? obj->name : "?",
                                 racerOfInst(obj) == b->car ? "the target car" : "in the way", h.point[0], h.point[1],
                                 h.point[2], hit.point[0], hit.point[1], hit.point[2], h.carHit ? " and the car" : "");
                    else
                        logLevel(5, "BURST: t %.3f shot %i at %s hits the level at %.2f %.2f %.2f%s\n", raceClock(), n,
                                 racerName(b->car),
                                 hit.point[0], hit.point[1], hit.point[2], h.carHit ? " and the car" : "");
                    s_logShots++;
                }
            }
            if (gsGetMode() == 7) {     /* the host: the shot to the clients (net id 3; guaranteed when the car was
                                         * hit, no loop-back) */
                BURSTNET w;
                memcpy(w.point, h.point, 12);
                memcpy(w.normal, h.normal, 12);
                w.first = h.first;
                w.carHit = h.carHit;
                w.carNmb = racerNumber(b->car);
                memcpy(w.carPoint, h.carPoint, 12);
                gmNetSend0(NET_TO_ALL, 3, &w, 0x30, (h.carHit ? NETSEND_GUARANTEED : 0) | NETSEND_NOLOOPBACK);
            }
            muzzleShot(b->shooter, h.point);    /* (modern MuzzleFlash; nothing with 0) */
            burstApply(b, &h);
        }
    }
    b->timer = b->timer - dt;
}

/* @ 0x52dfa0  a burst begins: its shots' points about the led target are from Radius x a random direction to
 * its opposite (0x4105f0), the time (NShoots - 1) x TimeShoot, the origin and the car; the channel `burst` plays
 * at the origin */
static void burstStart(BURST *b, const float *pos, COLLOBJ *car, R3DINST *shooter)
{
    b->shooter = shooter;
    float v[3];
    vecRandomUnit(v, rand);
    b->from[0] = s_radius * v[0], b->from[1] = s_radius * v[1], b->from[2] = s_radius * v[2];
    b->to[0] = -s_radius * v[0], b->to[1] = -s_radius * v[1], b->to[2] = -s_radius * v[2];
    b->shot = -1;
    b->timer = s_total;
    memcpy(b->origin, pos, 12);
    b->car = car;
    if (b->burst) {
        sndChannelSetPos(b->burst, b->origin, NULL, NULL);
        sndChannelPlay(b->burst, 0);
    }
    logLevel(5, "BURST: t %.3f from %.2f %.2f %.2f at %s, %i shots %.2f s apart (0x52dfa0)\n", raceClock(), pos[0],
             pos[1], pos[2], car ? racerName(car) : "-", s_nShoots, s_timeShoot);
}

/* @ 0x52d9b0  the map's init: no burst; nothing more unless a Guard was created; with Video / VIDEO_Burst the
 * footprint texture and the 8 + 8 emitters (any missing: the init fails); the channels; ready */
static int burstInit(BURST *b)
{
    int v = 1, i;
    b->timer = -1.0f;
    s_ready = 0;
    s_fxReady = 0;
    if (!s_enabled)
        return 1;
    if (!cfgGetInt("VIDEO", "VIDEO_Burst", &v) || v) {     /* (interim: a missing variable counts as on) */
        if (!(b->footprint = texFind("bullet_footprint"))) {
            logErr("BURST: texture bullet_footprint not found");
            return 0;
        }
        for (i = 0; i < BURST_FX; i++) {
            if (!(b->dust[i] = dustCreate()) || !(b->explode[i] = explodeCreate())) {
                logErr("BURST: the hit effects could not be made");
                return 0;
            }
        }
        s_fxReady = 1;
    }
    if (s_snchBullet)
        b->bullet = sndChannelCreate(s_snchBullet);
    if (s_snchBurst)
        b->burst = sndChannelCreate(s_snchBurst);
    if (gsGetMode() == 7 || gsGetMode() == 8)
        gmNetRegister(3, 0x3f3, s_brmn);    /* the host's shots (0x491d60) */
    muzzleMapInit();                /* (modern MuzzleFlash, src\modern\muzzle.c) */
    s_ready = 1;
    s_logShots = 0;
    logLevel(5, "BURST: ready: %i shots %.2f s apart, offset %.2f, radius %.2f; effects %s, channels burst %s, "
             "bullet %s\n", s_nShoots, s_timeShoot, s_offset, s_radius, s_fxReady ? "on" : "off",
             b->burst ? "ok" : "missing", b->bullet ? "ok" : "missing");
    return 1;
}

/* @ 0x52dac0  the map's end: off; the channels; the effects' pointers (the emitters go with the map's objects) */
static void burstTerm(BURST *b)
{
    int i;
    if (gsGetMode() == 7 || gsGetMode() == 8)
        gmNetUnregister(s_brmn);    /* 0x491e00 */
    s_enabled = 0;
    s_ready = 0;
    s_fxReady = 0;
    b->timer = -1.0f;
    b->shooter = NULL;
    s_nLate = 0;
    muzzleMapTerm();
    if (b->burst) {
        sndChannelDestroy(b->burst);
        b->burst = NULL;
    }
    if (b->bullet) {
        sndChannelDestroy(b->bullet);
        b->bullet = NULL;
    }
    b->footprint = NULL;
    for (i = 0; i < BURST_FX; i++)
        b->dust[i] = b->explode[i] = NULL;
}

/* ---- a client's shots (net id 3) ---- */


/* the host's shot replayed (0x52dcd0) with its flash (MuzzleFlash). Modern GuardShotSync (not in the original,
 * which applies it when it comes): the shooter's copy (a guard, a Btr tower) plays the host's moves netObjLag
 * seconds late (the netAnim ring's delay), so the shot waits as long and comes with the pose it was fired in */
static void burstLateApply(BURST *b, const BURSTHIT *h)
{
    muzzleShot(NULL, h->point);     /* (modern MuzzleFlash: the shooter nearest to the shot) */
    burstApply(b, h);               /* (its own "adrNmb is not valid" for a car that is not found) */
}

static void burstClientShot(BURST *b, const BURSTHIT *h)
{
    float lag = 0.0f;
    if (g_modern.guardShotSync)
        lag = netObjLag(muzzleNearestShooter(h->point));
    if (lag < 0.005f || s_nLate >= BURST_LATE) {
        burstLateApply(b, h);
        return;
    }
    s_late[s_nLate].h = *h;
    s_late[s_nLate].due = s_lateClock + lag;
    s_nLate++;
    if (s_logShots < 400)           /* (rebuild only) */
        logLevel(5, "BURST: t %.3f the host's shot waits %.3f s for the shooter's delay\n", raceClock(), lag);
}

static void burstLateStep(BURST *b, float dt)
{
    int i = 0;
    s_lateClock += dt;
    while (i < s_nLate) {
        if (s_late[i].due <= s_lateClock) {
            BURSTHIT h = s_late[i].h;
            memmove(&s_late[i], &s_late[i + 1], sizeof(s_late[0]) * (size_t)(s_nLate - i - 1));
            s_nLate--;
            burstLateApply(b, &h);
        } else
            i++;
    }
}

/* @ 0x52d6f0 'BRMN' */
static int burstProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    BURST *b = (BURST *)user;
    MODOBJ *db;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_TIMER_CLASS:
    case GMP_INIT_MAP:
        return 1;
    case GMP_INIT_APP:              /* the channels `burst` and `bullet` of the database */
        db = modGetDBRoot();
        s_snchBurst = db ? modFindName(db, "burst", MOD_SNCH, 0) : NULL;
        s_snchBullet = db ? modFindName(db, "bullet", MOD_SNCH, 0) : NULL;
        return 1;
    case GMP_TERM_APP:
        s_snchBurst = s_snchBullet = NULL;
        return 1;
    case GMP_TERM_MAP:
    case 0x7d:
    case 0x27e:
        s_nLate = 0;
        if (b)
            b->timer = -1.0f;
        return 1;
    }
    if (!self)
        return 0;
    switch (msg) {
    case GMP_CREATE:                /* 0x52d970 */
        self->user = memCalloc(1, sizeof(BURST));
        if (!self->user)
            return 0;
        ((BURST *)self->user)->timer = -1.0f;
        burstSettings(1);
        return 1;
    case GMP_DESTROY:               /* 0x478f30 */
        if (self->user) {
            memFree(self->user);
            self->user = NULL;
        }
        if (s_brmn == self)
            s_brmn = NULL;
        return 1;
    case GMP_TIMER:
        if (b && !gmpIsGMPIdle() && gsGetMode() != 8)
            burstTimer(b, g_gmp.dt);
        else if (b && !gmpIsGMPIdle())
            burstLateStep(b, g_gmp.dt);     /* (a client: modern GuardShotSync's delayed shots) */
        return 1;
    case GMP_INIT:
        return b ? burstInit(b) : 1;
    case GMP_TERM:
        if (b)
            burstTerm(b);
        return 1;
    case 0x261:                     /* 0x52db50 */
        if (b && param && s_ready && !gmpIsGMPIdle())
            burstStart(b, ((const BURSTMSG *)param)->pos, ((const BURSTMSG *)param)->car,
                       ((const BURSTMSG *)param)->shooter);
        return 1;
    case 0x3f3:                     /* a client: the host's shot (net id 3) replayed (0x52dcd0) */
        if (b && param && gsGetMode() == 8) {
            const GMNETMSG *m = (const GMNETMSG *)param;
            BURSTNET w;
            BURSTHIT h;
            if (m->data && m->size >= sizeof(w)) {
                memcpy(&w, m->data, sizeof(w));
                memset(&h, 0, sizeof(h));
                memcpy(h.point, w.point, 12);
                memcpy(h.normal, w.normal, 12);
                h.first = w.first;
                h.carHit = w.carHit;
                h.car = racerByNumber(w.carNmb);
                memcpy(h.carPoint, w.carPoint, 12);
                if (s_logShots < 400) {  /* (rebuild only) */
                    logLevel(5, "BURST: t %.3f the host's shot at car %d hits the level at %.2f %.2f %.2f%s (0x3f3)\n",
                             raceClock(), w.carNmb, w.point[0], w.point[1], w.point[2], w.carHit ? " and the car" : "");
                    s_logShots++;
                }
                burstClientShot(b, &h);     /* 0x52dcd0 (modern GuardShotSync: maybe later) */
            }
        }
        return 1;
    }
    return 0;
}

/* the sender's part of 0x51aac0 / 0x5181c0: 0x440390('BRMN', 0, 0x261, {pos, car}) */
void burstShoot(const float *pos, COLLOBJ *car)
{
    burstShootFrom(pos, car, NULL);
}

void burstShootFrom(const float *pos, COLLOBJ *car, R3DINST *shooter)
{
    BURSTMSG m;
    memset(&m, 0, sizeof(m));
    m.pos[0] = pos[0], m.pos[1] = pos[1], m.pos[2] = pos[2];
    m.car = car;
    m.shooter = shooter;
    if (s_brmn && car)
        gmpSendMsg(s_brmn, 0x261, &m, NULL);
}

float burstLength(void)
{
    return s_total;
}

/* @ 0x52d6e0 */
void burstEnable(void)
{
    s_enabled = 1;
}

/* the part of 0x4a26b0 event 0xb: 0x43e2c0('BRMN', 0, 1, 0x52d6f0, 0, 0x37) and 0x4783c0('FOOT', 0x5e) */
int burstCreateAddress(void)
{
    s_brmn = gmpCreateAddress(CLS_BRMN, 0, GMPA_CLASS_TICK, burstProc, NULL, 0x37);
    if (!s_brmn)
        return 0;
    if (!s_foot)
        s_foot = gmpCreateAddress(CLS_FOOT, 0, GMPA_CLASS_TICK, footProc, NULL, 0x5e);
    return s_foot != NULL;
}

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthParticles, not in the original) a burst's smoke */
int burstSmokeOwns(const EMITTER *e)
{
    return e->drawCb == smokeDrawCb;
}
#endif
