/* The RoadCar class ('RDCR' 0x5167c0, registered by 0x4a37a0 with priority 0x3b): the traffic of beach_2 and beach_3
 * (Truck x 3, Trailer x 2, Hammer), beach_4 (Btr) and urban_1 (Hammer). Every vehicle of a level waits hidden
 * ("idle"); once the race runs the class's spawner (0x516260) sends a free one off every Freq x (1 +- Disp) seconds
 * (Settings\rdc_<level>.ini), alternately along the level's two recorded paths Profiles\rdc_<level>_forw.gpf and
 * _back.gpf (0x472f70). A vehicle replays its path (8 channels: position, direction, steer, pitch) at Accel x 0.1
 * times the race clock until its end and is idle again. While a view's camera is within 60 (x / z) it is drawn:
 * the wheels turn (Wheel degrees per second, the front wheels of the cars steer up to 30 degrees), the body pitches
 * by the path's slope, the head lights are lit inside the level's `roadcar_*` volumes (their texture halves switch;
 * two additive light spots 2 ahead of them), the wheels cast the projected `wheel_shd` blobs on the Slow levels
 * (beach_4, urban_1), and it takes the light map's tint. The Btr's tower (beach_4) sweeps 50 degrees each way and
 * aims at a car in a 20 m wedge ahead of it. The wheels are the class's collision spheres: a car touching one is
 * kicked away (6 along / 1.5 up, 2 / 0.5 on the Slow levels) with the chat line 0x4e88; a stone touching one gets an
 * impulse of its mass along the contact normal. Sounds: the channel `Roadcar` (0 engine, 1 siren: one of them at
 * random when nothing plays and a player's car is within 20 (x / z)) or, on the Slow levels, `Roadcar_slow` (sound 0
 * all the time). Read from the disassembly 0x5165f0 - 0x518990, 0x516020 - 0x5165e4, 0x472d40 - 0x472f29,
 * 0x5349f0 - 0x534b33 and the decompiles of the same functions.
 *
 * Rebuilt: the handler 0x5167c0, the class's init 0x516bb0 / term 0x516c70, init map 0x516c90 (0x516070, 0x516420,
 * 0x5164a0, 0x518910) / term map 0x516cc0 (0x518930), the spawner 0x516260 / 0x516390 / 0x516040 / 0x516030, the
 * slots 0x5161e0 / 0x516230, create 0x516ce0, destroy 0x516d70, init 0x516dd0 (0x517ab0 the model, 0x517e40 the
 * textures, 0x518080 the tower), term 0x516ec0, the path start 0x262, the tick 0x516f20, the look 0x5170c0 (shadows,
 * spots, wheels, pitch, light map tint), the lights 0x5175d0 / 0x518940, the sound 0x5176a0, the settings 0x5177d0,
 * the tower 0x5181c0 / 0x518620, the spheres 0x5165f0 and the responses 0x5349f0 / 0x516710 / 0x534a40; the path
 * file 0x472f70 / 0x472f30 here, its leaves 0x472d40 / 0x472d70 / 0x472db0 in lvlmath.c (bit-exact).
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *  - (rebuilt 2026-11-15, the network game: the host's starts as net id 5 -> 0x3f4 (0x516260 / 0x5161b0, the class
 *    registered by 0x491ec0 / removed by 0x491f50), a client has no spawner; the tower's component (0x4a0b90 /
 *    0x4a0bc0, + 0x3cc, 0x517f30 / 0x517f80) in src\net\netobj.c's table instead of + 0x3c4)
 *  - (the AI emulation's entry 0x517940 / 0x510a90 is src\game\aiemu.c's: near a hidden road car an AI car gets the
 *    chat line 0x4e88 now and then, nothing else);
 *  - (the tower's shot, watch result 3, is the message 0x261 to the burst manager 'BRMN' with the tower's place and
 *    the car: src\game\burst.c; the manager works only on a map with a Guard, 0x52d6e0, as in the original);
 *  - the debug switch: 0x47b0a0("roadcar") and the console command "road" (0x47a660 -> 0x5177b0, which toggles the
 *    spheres 0x5744a4) are not registered; the spheres are on;
 *  - the object is listed for the collisions at GMP_INIT (collRegAddObject) instead of 0x533220's scene walk;
 *  - the script keys Model / body and box are read from the INST's SCRI text at GMP_CREATE (the original:
 *    0x448f40 at init through the converted script);
 *  - the wheels' centres and heights: the original takes the world box of each wheel (0x44f920, filled by
 *    0x448d50(inst, 2)) into the instance's frame by its inverse (+ 0x138, 0x448d50(inst, 0x40)); the rebuild's
 *    objects keep their mesh box only, so the world box of the wheel's subtree is made here as 0x44f920 makes it
 *    (its own vertices merged with its children's boxes: the wheel nodes cube2 .. cube5 / Box01 .. Box04 have no
 *    vertices, their meshes are children; before, only the node's own box was taken, which left some wheels with
 *    radius 0) and the inverse by 0x40b1f0;
 *  - Video/VIDEO_RoadCarShadow is set by 0x4acec0 from Video/SFXQual (>= 1; menuoptvideo.c, at the start); should
 *    it still be missing it is taken from SFXQual here, and 1 without it (as carshadow.c does).
 * In the original the Truck / Trailer / Hammer of beach_2 / beach_3 (Slow 0) cast no projected shadow: the wheel
 * blobs need Slow (0x516020 in 0x5170c0); with [Lighting] Shadows=realtime every road car is a caster of the shadow
 * map (src\modern\rtshadow.c). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "tio.h"
#include "rend.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmload.h"
#include "gmview.h"
#include "collreg.h"
#include "carphys.h"
#include "carcoll.h"
#include "burst.h"
#include "aiemu.h"
#include "racers.h"
#include "racelogic.h"
#include "players.h"
#include "chat.h"
#include "settings.h"
#include "volume.h"
#include "lmtint.h"
#include "shd.h"
#include "snd.h"
#include "stone.h"
#include "weather.h"
#include "lvlobj.h"
#include "roadcar.h"
#include "gamepad.h"
#include "net.h"
#include "gmnet.h"
#include "netobj.h"
#include "muzzle.h"
#include "luamod.h"                 /* (modern Lua: onCollision, rc.mode.holdStart) */
#include "night.h"

void mtxRotX(float *m, float deg, int mode);                        /* 0x40ca30 */
void mtxRotY(float *m, float deg, int mode);                        /* 0x40cab0 */
void mtxRotZ(float *m, float deg, int mode);                        /* 0x40cb30 */
void mtxTranslate(float *m, float x, float y, float z, int mode);   /* 0x40c880 */
void mtxSetRotY(float *m, float deg);                               /* 0x40cc60 */
void mtxSetRotZ(float *m, float deg);                               /* 0x40ccb0 */
int mtxInverse(const float *m, float *out);                         /* 0x40b1f0 */
double angleWrap180(float a);                                       /* 0x40c550 */
double angleApproach(float cur, float target, float step);          /* 0x40c580 */
void instSwapTex(R3DINST *inst, const char *prefix, TEXTURE *tex);  /* 0x535410 (carsetup.c) */
int rendObjMark(R3DOBJ *o, unsigned what);                          /* 0x457190 */

#define CLS_RDCR GMP_FOURCC('R', 'D', 'C', 'R')          /* 0x52444352 */
#define CLS_CAR GMP_FOURCC('$', 'C', 'A', 'R')
#define CLS_STON GMP_FOURCC('S', 'T', 'O', 'N')

#define RDC_SLOTS 0x40              /* 0x14eef90: 64 {instance, free} pairs */

/* the model table 0x574588 (4 entries of 0x1b0 bytes), found by the prototype's name */
typedef struct RDCMODEL {
    const char *name;               /* +0x000 */
    const char *body;               /* +0x020 its tree gets flag 4 (0x4516b0) */
    const char *wheel[8];           /* +0x040 */
    const char *fara[2];            /* +0x140 the head lights */
    const char *tower;              /* +0x180 */
    float unk1a0;                   /* +0x1a0 -> data + 0x18 (no reader found) */
    int uvAxis;                     /* +0x1a4 -> data + 0x32c: the lights' texture halves are in v (1) or u (0) */
    int lights;                     /* +0x1a8 -> data + 0x328: the model is made with the lights on */
    int steered;                    /* +0x1ac -> data + 0x324: a car (front wheels steer, wheels turn about z);
                                     * 0: the Btr (wheels turn about x) */
} RDCMODEL;

static const RDCMODEL s_models[4] = {
    {"Trailer", "cube1", {"cube2", "cube5", "cube3", "cube4", "", "", "", ""}, {"fara01_body", "fara02_body"}, "",
     -0.7f, 1, 1, 1},
    {"Truck", "cube1", {"cube2", "cube5", "cube3", "cube4", "", "", "", ""}, {"fara01_body", "fara02_body"}, "",
     -0.7f, 1, 1, 1},
    {"Hammer", "Box00", {"Box01", "Box02", "Box03", "Box04", "", "", "", ""}, {"Fara01_body", "Fara02_body"}, "",
     -0.7f, 0, 0, 1},
    {"Btr", "cube1", {"cyl1_3", "cyl1_1", "cyl1_2", "cyl1", "cyl2", "cyl3", "cyl4", "cyl5"}, {"", ""},
     "Cylinder02_1", -0.7f, 0, 0, 0},
};

/* the table's entry of a prototype: its name is the entry's, or (modern, for the models of mods: the name must be
 * new to the game's database) the entry's name with "_<anything>" after it, e.g. `Hammer_tricycle`: a model built
 * on the Hammer's node names (Box00 the hidden body box, Box01 .. Box04 the wheels, optional Fara01_body /
 * Fara02_body lights) */
static const RDCMODEL *rdcModelOf(const char *name)
{
    int i;
    if (!name)
        return NULL;
    for (i = 0; i < 4; i++)
        if (!_stricmp(name, s_models[i].name))
            return &s_models[i];
    for (i = 0; i < 4; i++) {
        size_t n = strlen(s_models[i].name);
        if (!_strnicmp(name, s_models[i].name, n) && name[n] == '_')
            return &s_models[i];
    }
    return NULL;
}

typedef struct ROADCAR {            /* 0x620 bytes in the original (0x516ce0); its offsets */
    int ready;                      /* +0x000 set by the init */
    int visible;                    /* +0x004 a view's camera within 60 (x / z) this frame: drawn */
    short slot;                     /* +0x008 its place in the spawner's table */
    int idle;                       /* +0x00c waiting for the spawner: not drawn, no spheres */
    GPF *path;                      /* +0x010 its copy of the path record (0x28 bytes) */
    float unk014;                   /* +0x014 -1 (no reader found) */
    float unk018;                   /* +0x018 the table's -0.7 (no reader found) */
    float wheelAngle;               /* +0x01c degrees */
    float accel;                    /* +0x020 the path's seconds per race second (Accel x 0.1) */
    float wheelRate;                /* +0x024 the wheels' degrees per second (Wheel) */
    float prev[3];                  /* +0x028 the last frame's place */
    int nWheels;                    /* +0x034 */
    R3DOBJ *body;                   /* +0x038 */
    R3DOBJ *wheel[8];               /* +0x03c */
    R3DOBJ *fara[2];                /* +0x05c */
    float wheelLocal[8][16];        /* +0x064 the wheels' local matrices of the model */
    float wheelCentre[8][3];        /* +0x264 in the instance's frame */
    float wheelRadius[8];           /* +0x2c4 the wheel's height x 0.35 (cars) or 0.45 (Btr) */
    float start[16];                /* +0x2e4 the instance's matrix at the init */
    int steered;                    /* +0x324 */
    int lights;                     /* +0x328 the head lights are on */
    int uvAxis;                     /* +0x32c */
    float startTime;                /* +0x330 the race clock at the path's start */
    R3DOBJ *tower;                  /* +0x334 */
    float towerLocal[16];           /* +0x338 the tower's local matrix of the model */
    float towerAngle;               /* +0x378 degrees about y */
    float towerSweep;               /* +0x37c 50: the limit; its sign is the sweep's direction */
    float unk380;
    float towerOff[3];              /* +0x384 the tower's world place less the instance's at the init */
    float towerDir[3];              /* +0x390 the tower's world -z at the init */
    SNDCHAN *chan;                  /* +0x39c */
    LMTINT tint;                    /* +0x3a0 the light map tint's record (0x532e60), 0x20 bytes */
    NPCWATCH *watch;                /* +0x3c0 the tower's */
    /* + 0x3c4 .. : the network component (kept in src\net\netobj.c's table) */
    /* rebuild only */
    R3DINST *inst;
    COLLOBJ coll;                   /* the road car as the class-pair collisions see it */
    int listed;
    int body_, box;                 /* the script's Model / body and box: -1 no key */
    int logVisible, logIdle, logSound, logHits, logShot, logLights;
    int muted;                      /* (modern, Lua API 1.14 rc.roadcarSound(name, false)) the class's sound off */
    float speed, slow;              /* (modern, the traffic's lamps) m/s along the path, smoothed; smoothed again */
    int brake;                      /* (modern, the same) its brake lamps are on */
    float mbox[6];                  /* (modern, the same) the model in the instance's axes: min, max */
} ROADCAR;

static struct {
    R3DINST *inst;                  /* 0x14eef90 */
    int free;                       /* 0x14eef94 */
} s_slot[RDC_SLOTS];
static int s_dir;                   /* 0x14ef190 the next path: 1 forw, 0 back */
static int s_nSlots;                /* 0x14ef194 */
static char s_level[0x20];          /* 0x14ef198 the level's name; "" without paths */
static float s_next;                /* 0x14ef1b8 the spawner's interval */
static float s_timer;               /* 0x14ef1bc */
static GPF *s_forw, *s_back;        /* 0x14ef1c0 / 0x14ef1c4 */
static float s_disp = 0.1f;         /* 0x14ef1c8 Disp x 0.01 */
static int s_slow;                  /* 0x14ef1cc Slow */
static int s_running;               /* 0x14ef1d0 the race runs */
static TEXTURE *s_wheelShd;         /* 0x14ef1d4 `wheel_shd` */
static MODOBJ *s_snch, *s_snchSlow; /* 0x14ef1d8 / 0x14ef1dc */
static float s_deltaAlpha;          /* 0x14ef1e0 DeltaAlpha x 0.01 */
static float s_shadowY;             /* 0x14ef1e4 ShadowY x 0.01 */
static float s_shadowR;             /* 0x14ef1e8 ShadowR x 0.01 */
static float s_towerVel;            /* 0x14ef1ec TowerVel x 0.01 (degrees per second) */
static float s_towerShift;          /* 0x14ef1f0 (TowerShift - 200) x 0.01 */
static float s_towerShootT;         /* 0x14ef1f4 TowerShootT x 0.1 (no reader found) */
static MODOBJ *s_vols[10];          /* 0x14ef1f8 the level's `roadcar_*` volumes */
static int s_nVols;                 /* 0x14ef220 */
static float s_freq = 1.0f;         /* 0x5743e8 Freq x 0.01 (seconds) */
static float s_accel = 1.0f;        /* 0x5743ec Accel x 0.1 */
static float s_wheel = 3600.0f;     /* 0x5743f0 Wheel */
static int s_spheresOn = 1;         /* 0x5744a4 (the console's "road") */
static int s_logged;                /* (rebuild only) */

static const float s_axisX[3] = {1.0f, 0.0f, 0.0f};         /* 0x55e990 */

typedef struct RDCNET {             /* net id 5 (0x516260 / 0x5161b0): 0xc bytes */
    int nmb;                        /* +0x00 the road car's address number */
    unsigned dir;                   /* +0x04 1 the forw path, 0 the back one */
    float time;                     /* +0x08 the network clock at the start */
} RDCNET;

typedef struct RDCSTART {           /* the parameter of 0x262 (0x516390) */
    GPF *path;
    float time;                     /* the race clock */
    float accel;
    float wheel;
} RDCSTART;

/* ---- the recorded paths ---- */

/* @ 0x472f70  a path file of the owner's name (the header's), through the file layer; NULL when it is missing or
 * not the owner's */
GPF *gpfLoad(const char *path, const char *owner)
{
    struct {
        unsigned short magic;
        char name[18];
        int unk14, nKeys, channels, nFloats;
        float end;
    } h;
    TIOHANDLE *f;
    GPF *p;
    if (!path)
        return NULL;
    if (!(p = (GPF *)memCalloc(1, sizeof(GPF))))
        return NULL;
    if (!(f = tioInitFile(path, 5))) {
        memFree(p);
        return NULL;
    }
    if (tiohbRead(f, &h, 0x28, 1) != 1 || h.magic != 0x101 || strncmp(h.name, owner, sizeof(h.name)) ||
        h.unk14 != 0 || h.nFloats < 0 || h.nKeys < 0)
        goto fail;
    p->nFloats = h.nFloats;
    if (h.nFloats && !(p->data = (float *)memAlloc((size_t)h.nFloats * 4)))
        goto fail;
    if (tiohbRead(f, p->data, 4, p->nFloats) != p->nFloats)
        goto fail;
    p->nKeys = h.nKeys;
    if (h.nKeys && !(p->keys = (GPFKEY *)memAlloc((size_t)h.nKeys * 8)))
        goto fail;
    if (tiohbRead(f, p->keys, 8, p->nKeys) != p->nKeys)
        goto fail;
    p->stopped = 0;
    p->channels = h.channels;
    p->end = h.end;
    p->time = 0.0f;
    p->cursor = 0;
    tiohTermHandle(f);
    {                               /* (rebuild only) the keys' records must lie in the floats */
        int i;
        for (i = 0; i < p->nKeys; i++)
            if (p->keys[i].index < 0 || p->keys[i].index + p->channels > p->nFloats) {
                logErr("gpf %s: key %i outside the records", path, i);
                gpfFree(p);
                return NULL;
            }
    }
    return p;
fail:
    memFree(p->data);
    memFree(p->keys);
    memFree(p);
    tiohTermHandle(f);
    return NULL;
}

/* @ 0x472f30 */
void gpfFree(GPF *p)
{
    if (!p)
        return;
    memFree(p->data);
    memFree(p->keys);
    memFree(p);
}

/* ---- the class: settings, paths, the spawner ---- */

/* @ 0x5177d0  Settings\roadcar.ini (a missing key leaves its value) */
static void roadcarSettings(void)
{
    int v;
    if (setGetInt("roadcar", "DeltaAlpha", &v))
        s_deltaAlpha = (float)(unsigned)v * 0.01f;
    if (setGetInt("roadcar", "ShadowY", &v))
        s_shadowY = (float)(unsigned)v * 0.01f;
    if (setGetInt("roadcar", "ShadowR", &v))
        s_shadowR = (float)(unsigned)v * 0.01f;
    if (setGetInt("roadcar", "TowerVel", &v))
        s_towerVel = (float)(unsigned)v * 0.01f;
    if (setGetInt("roadcar", "TowerShift", &v))
        s_towerShift = ((float)(unsigned)v - 200.0f) * 0.01f;
    if (setGetInt("roadcar", "TowerShootT", &v))
        s_towerShootT = (float)(unsigned)v * 0.1f;
}

/* @ 0x5164a0  Settings\rdc_<level>.ini: Freq and Disp start from 1.0 / 0.1, Accel, Wheel and Slow keep the last
 * level's values when missing */
static void roadcarLevelSettings(void)
{
    char sec[0x40];
    int v;
    s_freq = 1.0f;
    s_disp = 0.1f;
    _snprintf(sec, sizeof(sec), "rdc_%s", s_level);
    sec[sizeof(sec) - 1] = 0;
    if (setGetInt(sec, "Freq", &v))
        s_freq = (float)(unsigned)v * 0.01f;
    if (setGetInt(sec, "Disp", &v))
        s_disp = (float)(unsigned)v * 0.01f;
    if (setGetInt(sec, "Accel", &v))
        s_accel = (float)(unsigned)v * 0.1f;
    if (setGetInt(sec, "Wheel", &v))
        s_wheel = (float)(unsigned)v;
    if (setGetInt(sec, "Slow", &v))
        s_slow = v != 0;
}

/* @ 0x516420  Profiles\rdc_<level>_<kind>.gpf of the owner "ROADCAR" */
static GPF *roadcarLoadPath(const char *kind)
{
    char name[0x400], path[MAX_PATH];
    _snprintf(name, sizeof(name), "rdc_%s_%s.gpf", s_level, kind);     /* (0x41a9c0 adds the extension) */
    name[sizeof(name) - 1] = 0;
    pathMake("Profiles", name, path);                                   /* 0x4893d0("ProfilesPath", name) */
    return gpfLoad(path, "ROADCAR");
}

/* Modern (not in the original; for the levels of mods): a road car whose instance has a path file of its own,
 * Profiles\rdc_<level>_<instance name>.gpf, always replays that one instead of the level's forw / back pair (the
 * converted PS2 tutorial yard: the kid on the tricycle and the two karts, each on its own loop). Looked up once an
 * instance and level; freed with the level's paths. */
#define RDC_OWN 16
static struct {
    char name[0x40];
    GPF *path;
} s_own[RDC_OWN];
static int s_nOwn;

static void roadcarOwnFree(void)
{
    int i;
    for (i = 0; i < s_nOwn; i++)
        gpfFree(s_own[i].path);
    s_nOwn = 0;
}

static GPF *roadcarOwnPath(const char *inst)
{
    int i;
    if (!inst || !inst[0])
        return NULL;
    for (i = 0; i < s_nOwn; i++)
        if (!_stricmp(s_own[i].name, inst))
            return s_own[i].path;
    if (s_nOwn >= RDC_OWN)
        return NULL;
    strncpy(s_own[s_nOwn].name, inst, sizeof(s_own[0].name) - 1);
    s_own[s_nOwn].name[sizeof(s_own[0].name) - 1] = 0;
    s_own[s_nOwn].path = roadcarLoadPath(inst);
    if (s_own[s_nOwn].path)
        logLevel(5, "ROADCAR: %s has its own path: %i keys, %.2f s\n", inst, s_own[s_nOwn].path->nKeys,
                 s_own[s_nOwn].path->end);
    return s_own[s_nOwn++].path;
}

/* @ 0x516040  the spawner stopped, its timer and interval 0, the first path at random */
static void roadcarSpawnReset(void)
{
    s_running = 0;
    s_dir = rand() & 1;
    s_timer = 0.0f;
    s_next = 0.0f;
}

/* @ 0x516070  the level's paths (both needed: else "", no traffic) and settings; "" frees them (term map) */
static void roadcarInitLevel(const char *level)
{
    s_nSlots = 0;
    roadcarSpawnReset();
    roadcarOwnFree();
    gpfFree(s_forw);
    s_forw = NULL;
    gpfFree(s_back);
    s_back = NULL;
    strncpy(s_level, level ? level : "", sizeof(s_level) - 1);
    s_level[sizeof(s_level) - 1] = 0;
    if (!s_level[0]) {
        if (gsGetMode() == 7 || gsGetMode() == 8)
            gmNetUnregisterClass((int)CLS_RDCR);    /* 0x491f50 */
        return;
    }
    s_forw = roadcarLoadPath("forw");
    s_back = roadcarLoadPath("back");
    if (s_forw && s_back) {
        roadcarLevelSettings();
        if (gsGetMode() == 7 || gsGetMode() == 8)   /* the host's starts (net id 5) to the class as 0x3f4 */
            gmNetRegisterClass(5, 0x3f4, (int)CLS_RDCR);
        logLevel(5, "ROADCAR: level %s: paths forw %i keys %.2f s, back %i keys %.2f s; Freq %.2f Disp %.2f "
                    "Accel %.2f Wheel %.0f Slow %i\n", s_level, s_forw->nKeys, s_forw->end, s_back->nKeys,
                 s_back->end, s_freq, s_disp, s_accel, s_wheel, s_slow);
        return;
    }
    logErr("can't load roadcar profiles for this level");
    gpfFree(s_forw);                /* (the original drops the pointers only) */
    gpfFree(s_back);
    s_forw = s_back = NULL;
    s_level[0] = 0;
}

/* @ 0x5161e0  a slot for the instance (busy); 0 when the table is full; nothing without paths */
static int roadcarSlotAdd(R3DINST *inst, short *slot)
{
    if (!s_level[0])
        return 1;
    if (s_nSlots > RDC_SLOTS - 1)
        return 0;
    s_slot[s_nSlots].inst = inst;
    s_slot[s_nSlots].free = 0;
    *slot = (short)s_nSlots;
    s_nSlots++;
    return 1;
}

/* @ 0x516230 */
static void roadcarSlotFree(short slot)
{
    if (s_level[0] && slot < s_nSlots)
        s_slot[(unsigned short)slot].free = 1;
}

/* @ 0x516390  the path start (0x262) to the road car of that number: the forw path (dir 1) or the back one */
static void roadcarSend(int nmb, int dir, float time)
{
    GMPADDR *a = gmpFindAddress(CLS_RDCR, nmb);
    RDCSTART st;
    R3DINST *inst;
    if (!a || !(inst = (R3DINST *)a->user)) {
        logLevel(5, "can't find roadcar with given adrNmb: %d", nmb);
        return;
    }
    st.path = dir ? s_forw : s_back;
    {
        GPF *own = roadcarOwnPath(inst->name);  /* (modern, see roadcarOwnPath) */
        if (own)
            st.path = own;
    }
    st.time = time;
    st.accel = s_accel;
    st.wheel = s_wheel;
    gmpSendMsg(inst->addr, 0x262, &st, NULL);
}

/* @ 0x516260 (the class's GMP_TIMER_CLASS)  while the race runs: after the interval the first free road car is
 * sent off; the next path the other one, the next interval Freq x (1 + Disp x (2 r - 1)) */
static void roadcarSpawn(float dt)
{
    int i, r;
    R3DINST *inst;
    /* (modern, Lua API 1.13: while a mod's script holds the start's countdown, rc.mode.holdStart, the level's road
     * cars already drive, as in the PS2 tutorial's intro; never in the original game, which holds no start) */
    if (gsGetMode() == 8 || s_nSlots < 1 || !(s_running || luaModeStartHeld()))
        return;
    s_timer = s_timer + dt;
    if (!(s_next < s_timer))
        return;
    for (i = 0; i < s_nSlots && !s_slot[i].free; i++)
        ;
    if (i >= s_nSlots)
        return;
    s_slot[i].free = 0;
    if (!(inst = s_slot[i].inst))
        return;
    logLevel(5, "ROADCAR: %s sent off along %s at %.2f s (slot %i)\n", inst->name, s_dir ? "forw" : "back",
             raceClock(), i);
    {
        RDCNET m;                   /* {number, path, the network clock 0x4a0e90} */
        m.nmb = inst->nmb;
        m.dir = (unsigned)s_dir;
        m.time = raceClock();
        if (gsGetMode() == 7)       /* to the clients, guaranteed, no loop-back (0x28) */
            gmNetSend0(NET_TO_ALL, 5, &m, 0xc, NETSEND_GUARANTEED | NETSEND_NOLOOPBACK);
        roadcarSend(m.nmb, (int)m.dir, m.time);
    }
    s_timer = 0.0f;
    s_dir = s_dir == 0;
    r = rand();
    s_next = (float)((double)s_disp * s_freq * ((double)r * 3.051851e-05f * 2.0 - 1.0f) + s_freq);
}

/* @ 0x516bb0 (the class's 0x69) */
static int roadcarClassInit(void)
{
    MODOBJ *db = modGetDBRoot();
    roadcarSettings();
    /* (0x47b0a0("roadcar", 0, 0) and, in the debug mode, the console command "road" (0x5177b0): not rebuilt) */
    if (!(s_wheelShd = texFind("wheel_shd")))
        logErr("can't find wheel shadow texture for roadcar\n");
    if (!(s_snch = db ? modFindName(db, "Roadcar", MOD_SNCH, 0) : NULL))
        logLevel(5, "can't find roadcar channel");
    if (!(s_snchSlow = db ? modFindName(db, "Roadcar_slow", MOD_SNCH, 0) : NULL))
        logLevel(5, "can't find roadcar_slow channel");
    logLevel(5, "ROADCAR: class: DeltaAlpha %.2f ShadowY %.2f ShadowR %.2f TowerVel %.2f TowerShift %.2f; wheel_shd "
                "%s, channels Roadcar %s, Roadcar_slow %s\n", s_deltaAlpha, s_shadowY, s_shadowR, s_towerVel,
             s_towerShift, s_wheelShd ? "ok" : "missing", s_snch ? "ok" : "missing", s_snchSlow ? "ok" : "missing");
    return 1;
}

/* ---- an instance ---- */

typedef struct NODEFIND {
    const char *name;
    R3DOBJ *found;
} NODEFIND;

static int findNode(R3DOBJ *o, void *param)
{
    NODEFIND *f = (NODEFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findNode, param);
}

/* @ 0x4513e0  an object of the instance's tree by its name */
static R3DOBJ *roadcarNode(R3DINST *inst, const char *name)
{
    NODEFIND f;
    f.name = name;
    f.found = NULL;
    if (inst->root)
        findNode(inst->root, &f);
    return f.found;
}

/* the world box of an object (interim for 0x44f920: the rebuild's objects keep the mesh's box only): its vertices
 * by its world matrix (already world with flag 0x10); without vertices the mesh box's corners */
static void objWorldBox(const R3DOBJ *o, float *box)
{
    float c[8][3], p[3];
    const float (*v)[3] = o->verts;
    int n = o->nVerts, i, k;
    if (!v || n < 1) {
        boxCorners(o->bbox, &c[0][0]);
        v = (const float (*)[3])c;
        n = 8;
    }
    for (i = 0; i < n; i++) {
        if (o->flags & 0x10 && v != (const float (*)[3])c) {
            p[0] = v[i][0], p[1] = v[i][1], p[2] = v[i][2];
        } else {
            for (k = 0; k < 3; k++)
                p[k] = o->world[k] * v[i][0] + o->world[4 + k] * v[i][1] + o->world[8 + k] * v[i][2] +
                       o->world[12 + k];
        }
        for (k = 0; k < 3; k++) {
            if (i == 0 || p[k] < box[k])
                box[k] = p[k];
            if (i == 0 || p[k] > box[3 + k])
                box[3 + k] = p[k];
        }
    }
}

/* @ 0x44f920 (its box part, for one subtree)  the world box of an object and its children: the children's first;
 * an object with vertices and faces gets the box of its own vertices (only those of the index list + 0x204 when
 * it has one; already world with flag 0x10), else it counts as empty (flag 0x2000) and keeps its box; an axis of
 * no extent gets 0.01; then every non-empty child's box is merged in (an empty object takes the first one's).
 * So a wheel node without vertices of its own (the steered front wheels of Truck / Trailer / Hammer: the mesh is
 * a child) has its child mesh's box. Returns 1 when the box is not empty. (Rebuild: computed here, the rebuild's
 * objects keep the mesh file's box; r3dobj.c does not do this part.) */
static int objTreeBox(const R3DOBJ *o, float *box)
{
    float cb[6];
    int empty = 1, i, k, n;
    const R3DOBJ *ch;
    memcpy(box, o->bbox, sizeof(cb));
    n = o->unk204 ? (int)o->unk200 : o->nVerts;
    if (o->nVerts && o->nFaces && o->verts && n > 0) {
        for (i = 0; i < n; i++) {
            const float *v = o->verts[o->unk204 ? ((const unsigned short *)o->unk204)[i] : i];
            float p[3];
            if (o->flags & 0x10)
                p[0] = v[0], p[1] = v[1], p[2] = v[2];
            else
                for (k = 0; k < 3; k++)
                    p[k] = o->world[k] * v[0] + o->world[4 + k] * v[1] + o->world[8 + k] * v[2] + o->world[12 + k];
            for (k = 0; k < 3; k++) {
                if (i == 0 || p[k] < box[k])
                    box[k] = p[k];
                if (i == 0 || p[k] > box[3 + k])
                    box[3 + k] = p[k];
            }
        }
        empty = 0;
    }
    for (k = 0; k < 3; k++)
        if (fabsf(box[3 + k] - box[k]) < 1e-06f)
            box[3 + k] = box[k] + 0.01f;
    /* the children as 0x44f780 walks them: a circular list from o->child (those flagged 0x41 skipped) */
    for (ch = o->child; ch; ch = ch->next == o->child ? NULL : ch->next) {
        if ((ch->flags & 0x41) || !objTreeBox(ch, cb))
            continue;
        if (empty) {
            memcpy(box, cb, sizeof(cb));
            empty = 0;
            continue;
        }
        for (k = 0; k < 3; k++) {
            if (cb[k] < box[k])
                box[k] = cb[k];
            if (cb[3 + k] > box[3 + k])
                box[3 + k] = cb[3 + k];
        }
    }
    return !empty;
}

/* @ 0x518620  the tower's watch volumes: A a cylinder of radius 25, 10 high, from 5 below the instance's place; B
 * a 20 long wedge of +-15 degrees along the tower's direction (turned by its angle) from the tower, 5 below to 5
 * above it */
static void roadcarTowerVolumes(R3DINST *inst, ROADCAR *d, VOLUME *a, VOLUME *b)
{
    const float *m = inst->matrix;
    float pos[3], tp[3], td[3], dd[3], ra[3], rb[3], r[16];
    int k;
    if (!d->tower)
        return;
    mtxGetPos(m, pos);
    for (k = 0; k < 3; k++) {
        tp[k] = m[k] * d->towerOff[0];
        tp[k] = d->towerOff[1] * m[4 + k] + tp[k];
        tp[k] = d->towerOff[2] * m[8 + k] + tp[k];
    }
    tp[0] = pos[0] + tp[0], tp[1] = pos[1] + tp[1], tp[2] = pos[2] + tp[2];
    for (k = 0; k < 3; k++) {
        td[k] = m[k] * d->towerDir[0];
        td[k] = m[4 + k] * d->towerDir[1] + td[k];
        td[k] = m[8 + k] * d->towerDir[2] + td[k];
    }
    mtxSetRotY(r, d->towerAngle);
    for (k = 0; k < 3; k++)
        dd[k] = td[0] * r[k] + td[1] * r[4 + k] + td[2] * r[8 + k];
    mtxSetRotY(r, 15.0f);
    for (k = 0; k < 3; k++)
        ra[k] = r[k] * dd[0] + r[4 + k] * dd[1] + r[8 + k] * dd[2];
    mtxSetRotY(r, -15.0f);
    for (k = 0; k < 3; k++)
        rb[k] = r[k] * dd[0] + r[4 + k] * dd[1] + r[8 + k] * dd[2];
    memset(b, 0, sizeof(*b));
    b->type = VOL_PRISM;
    b->u.prism.base.count = 4;
    b->u.prism.base.pt[0][0] = ra[0] + tp[0];
    b->u.prism.base.pt[0][1] = ra[2] + tp[2];
    b->u.prism.base.pt[1][0] = ra[0] * 20.0f + tp[0];
    b->u.prism.base.pt[1][1] = ra[2] * 20.0f + tp[2];
    b->u.prism.base.pt[2][0] = rb[0] * 20.0f + tp[0];
    b->u.prism.base.pt[2][1] = rb[2] * 20.0f + tp[2];
    b->u.prism.base.pt[3][0] = rb[0] + tp[0];
    b->u.prism.base.pt[3][1] = rb[2] + tp[2];
    b->u.prism.y1 = tp[1] + 5.0f;
    b->u.prism.y0 = tp[1] - 5.0f;
    memset(a, 0, sizeof(*a));
    a->type = VOL_CYLINDER;
    a->u.cyl[3] = 25.0f;
    a->u.cyl[4] = 10.0f;
    a->u.cyl[0] = pos[0];
    a->u.cyl[1] = pos[1];
    a->u.cyl[2] = pos[2];
    a->u.cyl[1] = a->u.cyl[1] - 5.0f;
}

/* @ 0x518080  the tower: its model matrix, its place against the instance's, its direction (world -z), the sweep's
 * limit 50 and the watcher (volumes 0x518620, watch times 0.33 / 1.25, three times, 60 degrees) */
static void roadcarTowerInit(R3DINST *inst, ROADCAR *d)
{
    VOLUME a, b;
    float p[3];
    if (!d->tower)
        return;
    mtxGetPos(inst->matrix, p);
    memcpy(d->towerLocal, d->tower->local, sizeof(d->towerLocal));
    mtxGetPos(d->tower->world, d->towerOff);                            /* 0x44e610 */
    d->towerOff[0] = d->towerOff[0] - p[0];
    d->towerOff[1] = d->towerOff[1] - p[1];
    d->towerOff[2] = d->towerOff[2] - p[2];
    d->towerDir[0] = -d->tower->world[8];                               /* 0x44e6e0: the world z axis */
    d->towerDir[1] = -d->tower->world[9];
    d->towerDir[2] = -d->tower->world[10];
    d->towerSweep = 50.0f;
    if (netObjRemote(inst))         /* 0x4a0b90: a client's tower follows the host's (no watcher) */
        return;
    roadcarTowerVolumes(inst, d, &a, &b);
    d->watch = npcWatchCreate(inst, &a, 0.33f, 1.25f, &b, 3, 60.0f);
}

/* the road car has a tower (data + 0x334: the network component of 0x4a0b00 needs it) */
int roadcarHasTower(R3DINST *inst)
{
    ROADCAR *d = (ROADCAR *)inst->data;
    return d && d->tower != NULL;
}

/* @ 0x517f30  the tower's angle (data + 0x378) */
int roadcarNetPack(R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len)
{
    ROADCAR *d = (ROADCAR *)inst->data;
    if (!d || !d->tower || cap < 4)
        return 0;
    *len = 4;
    memcpy(out, &d->towerAngle, 4);
    return 1;
}

/* @ 0x517f80  the angle between items i and i + 1 at the ring's clock (linear, clamped) */
void roadcarNetApply(R3DINST *inst, NETRING *r, int i, float dt)
{
    ROADCAR *d = (ROADCAR *)inst->data;
    float a, b, f;
    if (!(1e-06f <= dt) || !d || !d->tower)
        return;
    memcpy(&a, netRingData(r, i), 4);
    memcpy(&b, netRingData(r, i + 1), 4);
    f = netRingFrac(r, i, r->clock);
    if (f < 0.0f) {
        d->towerAngle = a;
        return;
    }
    if (f <= 1.0f)
        b = (b - a) * f + a;
    d->towerAngle = b;
}

/* rebuild only (the test aid RCCARSRE_NETOBJLOG): the tower's angle */
const char *roadcarNetLogState(R3DINST *inst)
{
    static char s[32];
    ROADCAR *d = (ROADCAR *)inst->data;
    if (!d || !d->tower)
        return d && !d->idle ? " driving" : " idle";
    sprintf(s, " %s tower %.1f", d->idle ? "idle" : "driving", d->towerAngle);
    return s;
}

/* @ 0x5181c0  the tower's step: no car in A: nothing; a car in A only: the sweep (vel per second, the direction
 * turns at the limit); a car in B: the tower turns towards it at twice vel, kept within the limit, and when its
 * watch time is up (3) it shoots. Then the tower's matrix: the model's turned by the angle about the point shift
 * along its z. */
static void roadcarTowerStep(R3DINST *inst, ROADCAR *d, float vel, float shift, float dt)
{
    int res;
    if (d->watch) {                 /* (0x4a0b90: not a client's copy; it has no watcher) */
        VOLUME a, b;
        if (netObjServer(inst))     /* 0x4a0bc0: the host's component on (+ 0x3cc = 0) */
            netObjSetOff(inst, 0);
        roadcarTowerVolumes(inst, d, &a, &b);
        npcWatchSetVolumes(d->watch, &a, &b);
        res = npcWatchStep(d->watch, 0, dt);
        if (res == 0) {
            if (netObjServer(inst)) /* no car in A: the component off (+ 0x3cc = 1) */
                netObjSetOff(inst, 1);
            return;
        }
        if (res == 1) {
            float f = (d->towerSweep < 0.0f ? -1.0f : 1.0f) * vel * dt + d->towerAngle;
            d->towerAngle = f;
            if (fabsf(d->towerSweep) - 1e-06f < fabsf(f))
                d->towerSweep = -d->towerSweep;
        } else {
            COLLOBJ *car = npcWatchCar(d->watch);
            const float *m = inst->matrix;
            float lim = fabsf(d->towerSweep), pos[3], tp[3], td[3], dd[3], r[16], c[3], v[3], a, lo, hi;
            int k;
            mtxGetPos(m, pos);
            for (k = 0; k < 3; k++) {
                tp[k] = m[k] * d->towerOff[0];
                tp[k] = d->towerOff[1] * m[4 + k] + tp[k];
                tp[k] = d->towerOff[2] * m[8 + k] + tp[k];
            }
            tp[0] = pos[0] + tp[0], tp[1] = pos[1] + tp[1], tp[2] = pos[2] + tp[2];
            for (k = 0; k < 3; k++) {
                td[k] = m[k] * d->towerDir[0];
                td[k] = m[4 + k] * d->towerDir[1] + td[k];
                td[k] = m[8 + k] * d->towerDir[2] + td[k];
            }
            mtxSetRotY(r, d->towerAngle);
            for (k = 0; k < 3; k++)
                dd[k] = td[0] * r[k] + td[1] * r[4 + k] + td[2] * r[8 + k];
            if (car) {
                mtxGetPos(car->matrix, c);
                v[0] = c[0] - tp[0], v[1] = c[1] - tp[1], v[2] = c[2] - tp[2];
                a = (float)angleWrap180((float)vecYawAngle(dd, v));
                a = (float)angleWrap180((float)angleApproach(d->towerAngle, d->towerAngle + a, vel * dt + vel * dt));
                d->towerAngle = a;
                lo = -lim, hi = lim;
                if (a < lo)
                    a = lo;
                else if (a > hi)
                    a = hi;
                else if (fabsf(hi - lo) < 1e-06f)
                    a = 0.0f;
                else
                    a = (hi - lo) * (a - lo) / (hi - lo) + lo;
                d->towerAngle = a;
            }
            if (res == 3) {             /* 0x440390('BRMN', 0, 0x261, {tower, car}), src\game\burst.c */
                if (d->logShot < 8) {   /* (rebuild only) */
                    logLevel(5, "ROADCAR: %s shoots from %.2f %.2f %.2f at %s\n", inst->name, tp[0], tp[1], tp[2],
                             car ? racerName(car) : "-");
                    d->logShot++;
                }
                burstShootFrom(tp, car, inst);  /* (burstShoot with the shooter for the modern MuzzleFlash) */
            }
        }
    }
    memcpy(d->tower->local, d->towerLocal, sizeof(d->towerLocal));
    mtxRotY(d->tower->local, d->towerAngle, MTX_POST);
    mtxTranslate(d->tower->local, 0.0f, 0.0f, -shift, MTX_PRE);
    mtxTranslate(d->tower->local, 0.0f, 0.0f, shift, MTX_POST);
}

/* @ 0x5175d0  the head lights on / off: the lights' objects' texture coordinates move by half the texture (u or v
 * by the model) */
static void roadcarLights(ROADCAR *d, int on)
{
    int i, k;
    if (d->lights && !on) {
        d->lights = 0;
    } else {
        if (d->lights || !on)
            return;
        d->lights = 1;
    }
    for (i = 0; i < 2; i++) {
        R3DOBJ *o = d->fara[i];
        if (!o)
            continue;
        for (k = 0; k < o->nUVs; k++)
            o->uvs[k][d->uvAxis ? 1 : 0] = on ? o->uvs[k][d->uvAxis ? 1 : 0] - 0.5f : o->uvs[k][d->uvAxis ? 1 : 0] + 0.5f;
        rendObjMark(o, 4);
    }
}

/* @ 0x518940  the instance's place, 0.2 higher, in one of the level's `roadcar_*` volumes */
static int roadcarInLightVolume(R3DINST *inst)
{
    float p[3];
    mtxGetPos(inst->matrix, p);
    p[1] = p[1] + 0.2f;
    return volIndexAtPoint(p, s_nVols, s_vols) != -1;
}

/* Video/VIDEO_RoadCarShadow (see the file's comment) */
static int shadowOption(void)
{
    int v = 0, q;
    if (cfgGetInt("Video", "VIDEO_RoadCarShadow", &v))
        return v;
    return cfgGetInt("Video", "SFXQual", &q) ? q >= 1 : 1;     /* (rebuild only: a missing variable) */
}

/* @ 0x5170c0  the road car's look. steer / pitch: the path's channels 6 / 7; moved: it moved 0.01 or more */
static void roadcarLook(R3DINST *inst, ROADCAR *d, float steer, float pitch, float dt, int moved)
{
    float p[3], c[3], w[3], ax[3], uv[16], deg;
    int i, n;
    if (moved)
        d->wheelAngle = dt * d->wheelRate + d->wheelAngle;
    mtxGetPos(inst->matrix, p);
    d->visible = 0;
    n = viewCount();
    for (i = 0; i < n; i++) {
        R3D_CAMERA *cam = viewGet(i);
        if (!cam)
            continue;
        mtxGetPos(cam->world, c);
        if (sqrt((p[0] - c[0]) * (p[0] - c[0]) + (p[2] - c[2]) * (p[2] - c[2])) < 60.0f) {
            d->visible = 1;
            break;
        }
    }
    if (!d->visible) {              /* (rebuild only: the car the test aid RCCARSRE_NIGHTCAM_INST looks at, night.c) */
        static const char *aid = (const char *)-1;
        if (aid == (const char *)-1)
            aid = getenv("RCCARSRE_NIGHTCAM_INST");
        d->visible = aid && !_stricmp(aid, inst->name);
    }
    if (!d->visible)
        return;
    if (moved) {                    /* the wheels from the model's matrices */
        for (i = 0; i < 8; i++) {
            R3DOBJ *o = d->wheel[i];
            if (!o)
                continue;
            memcpy(o->local, d->wheelLocal[i], sizeof(o->local));
            if (d->steered) {
                if (i == 0 || i == 1) {
                    if (steer < -0.2f)
                        deg = -30.0f;
                    else if (steer > 0.2f)
                        deg = 30.0f;
                    else
                        deg = (float)(((double)steer - -0.2f) * 150.0f - 30.0f);   /* (0.4: the range's check) */
                    mtxRotY(o->local, deg, MTX_PRE);
                }
                mtxRotZ(o->local, d->wheelAngle, MTX_PRE);
            } else {
                mtxRotX(o->local, i < 4 ? -d->wheelAngle : d->wheelAngle, MTX_PRE);
            }
        }
    }
    /* the pitch by the path's slope (0x44c840), then down by 3.15 / sqrt(pitch^2 + 4.2^2) (0x44c8a0) */
    mtxRotX(inst->matrix, (float)-(atan((double)pitch * 0.23809525f) * 57.295776f), MTX_PRE);
    instMark(inst, 0x144);
    instTranslate(inst, 0.0f, (float)(-3.1499999f / sqrt((double)pitch * pitch + 17.639997f)), 0.0f, MTX_POST);
    if (d->tower)
        roadcarTowerStep(inst, d, s_towerVel, s_towerShift, dt);
    instMark(inst, 4);
    if (shadowOption() && d->lights) {      /* the head lights' spots: 2 ahead of each light, radius 2, additive */
        instUpdate(inst, 4);
        for (i = 0; i < 2; i++) {
            if (!d->fara[i])
                continue;
            mtxGetPos(d->fara[i]->world, w);
            mtxGetAxisZ(inst->matrix, ax);
            w[0] = ax[0] + ax[0] + w[0];
            w[1] = ax[1] + ax[1] + w[1];
            w[2] = ax[2] + ax[2] + w[2];
            shdAddSource(inst, w, 2.0f, 0xffffffffu, SHD_SPOT, 0, NULL, NULL);
        }
    }
    if (shadowOption() && s_slow) {         /* the wheels' blobs (the Slow levels only) */
        instUpdate(inst, 4);
        for (i = 0; i < 8; i++) {
            R3DOBJ *o = d->wheel[i];
            float up[3];
            if (!o)
                continue;
            mtxGetPos(o->world, w);
            mtxGetAxisY(inst->matrix, up);
            if (d->steered)
                ax[0] = o->world[8], ax[1] = o->world[9], ax[2] = o->world[10];     /* 0x44e6e0 */
            else
                ax[0] = o->world[0], ax[1] = o->world[1], ax[2] = o->world[2];      /* 0x44e680 */
            w[0] = up[0] * -s_shadowY + w[0];
            w[1] = up[1] * -s_shadowY + w[1];
            w[2] = up[2] * -s_shadowY + w[2];
            mtxSetRotZ(uv, (float)(90.0f - vecYawAngle(s_axisX, ax)));
            mtxTranslate(uv, 0.5f, 0.5f, 0.0f, MTX_POST);
            mtxTranslate(uv, -0.5f, -0.5f, 0.0f, MTX_PRE);
            shdAddSource(inst, w, s_shadowR, 0xffffffffu, SHD_SHADOW, 0, s_wheelShd, uv);
        }
    }
    if (moved) {
        lmTintUpdate(&d->tint, inst, NULL, dt);     /* mode 2: the ray down, every frame */
        if (d->lights) {            /* (the original writes both without a check: the Btr has none) */
            if (d->fara[0])
                d->fara[0]->color = 0xffffffffu;
            if (d->fara[1])
                d->fara[1]->color = 0xffffffffu;
        }
        roadcarLights(d, roadcarInLightVolume(inst) || weatherLamps() || nightRoadHaze());   /* (modern weather with lamps: the
                                                                                     * night, the storm: always on) */
    }
}

/* (modern Night, 2026-12-03) road car i's lit head lights: their places and the car's forward axis; 0 none (idle,
 * not drawn, off), -1 past the slots */
int roadcarLamps(int i, float pos[2][3], float fwd[3])
{
    R3DINST *inst;
    ROADCAR *d;
    int k, n = 0;
    if (i < 0 || i >= s_nSlots)
        return -1;
    inst = s_slot[i].inst;
    d = inst ? (ROADCAR *)inst->data : NULL;
    if (!d || !d->ready || d->idle || !d->visible || !d->lights)
        return 0;
    for (k = 0; k < 2; k++)
        if (d->fara[k])
            mtxGetPos(d->fara[k]->world, pos[n++]);
    mtxGetAxisZ(inst->matrix, fwd);
    return n;
}

/* (modern, the traffic's lamps) see roadcar.h */
int roadcarState2(int i, ROADCARSTATE *st)
{
    ROADCAR *d;
    if (i < 0 || i >= s_nSlots)
        return -1;
    d = s_slot[i].inst ? (ROADCAR *)s_slot[i].inst->data : NULL;
    if (!d || !d->ready || d->idle || !d->visible || !s_slot[i].inst->proto)
        return 0;
    st->inst = s_slot[i].inst;
    st->proto = st->inst->proto->name;
    st->model = rdcModelOf(st->proto) ? rdcModelOf(st->proto)->name : "";
    st->lit = d->lights;
    st->nodes = d->fara[0] != NULL;
    st->braking = d->brake;
    memcpy(st->box, d->mbox, sizeof(st->box));
    return 1;
}

/* (modern, the same) the drawn meshes' box in the instance's axes (inv: the instance's inverse matrix) */
static void roadcarMeasure(R3DOBJ *o, const float *inv, float *box, int *n)
{
    R3DOBJ *ch;
    int i, k;
    if (!(o->flags & 4))
        for (i = 0; o->verts && i < o->nVerts; i++) {
            const float *v = o->verts[i];
            float w[3], p;
            for (k = 0; k < 3; k++)
                w[k] = o->flags & 0x10 ? v[k] : o->world[k] * v[0] + o->world[4 + k] * v[1] + o->world[8 + k] * v[2] +
                                                o->world[12 + k];
            for (k = 0; k < 3; k++) {
                p = w[0] * inv[k] + w[1] * inv[4 + k] + w[2] * inv[8 + k] + inv[12 + k];
                if (!*n || p < box[k])
                    box[k] = p;
                if (!*n || p > box[3 + k])
                    box[3 + k] = p;
            }
            *n = 1;
        }
    for (ch = o->child; ch; ch = ch->next == o->child ? NULL : ch->next)
        roadcarMeasure(ch, inv, box, n);
}

/* (modern, the same) the speed along the path and the brake lamps: on from 1.0 m/s2 of slowing, off under 0.4. The speed
 * is smoothed twice (0.5 s each; the slowing: their difference): the recorded paths' own speed jumps from key to key
 * (beach_2: 2 .. 9 m/s about 6.5) */
static void roadcarBrake(ROADCAR *d, const float *pos, float dt)
{
    float x = pos[0] - d->prev[0], y = pos[1] - d->prev[1], z = pos[2] - d->prev[2], v, k = dt < 0.25f ? dt * 2.0f : 0.5f;
    if (!(dt > 1e-4f))
        return;
    v = sqrtf(x * x + y * y + z * z) / dt;
    if (v > 60.0f || d->speed < 0.0f) {     /* (sent off again from another place) */
        d->speed = d->slow = v > 60.0f ? -1.0f : v;
        d->brake = 0;
        return;
    }
    d->speed += (v - d->speed) * k;
    d->slow += (d->speed - d->slow) * k;
    d->brake = (d->slow - d->speed) * 2.0f > (d->brake ? 0.4f : 1.0f);
}

/* @ 0x5176a0  the channel at the road car; Slow: sound 0 all the time; else, when nothing plays and a player's car
 * is within 20 (x / z) and not 0.25 below it: sound 0 or 1 at random (0x40c4c0(50)) */
static void roadcarSound(R3DINST *inst, ROADCAR *d)
{
    SNDCHAN *ch = d->chan;
    COLLOBJ *car;
    float p[3], c[3];
    int i;
    if (!ch || !collActiveCar(0))
        return;
    if (d->muted) {                 /* (modern, Lua API 1.14: a mod's script gives this one its own sound) */
        if (sndChannelPlaying(ch))
            sndChannelStopNow(ch);
        return;
    }
    mtxGetPos(inst->matrix, p);
    sndChannelSetPos(ch, p, NULL, NULL);
    if (s_slow) {
        sndChannelPlay(ch, 0);
        return;
    }
    if (sndChannelPlaying(ch))
        return;
    for (i = 0; (car = collActiveCar(i)) != NULL; i++) {
        mtxGetPos(car->matrix, c);
        c[0] = c[0] - p[0], c[1] = c[1] - p[1], c[2] = c[2] - p[2];
        if (sqrt(c[0] * c[0] + c[2] * c[2]) < 20.0f && -0.25f < c[1]) {
            int idx = (float)rand() * 3.051851e-05f * 100.0f < 50.0f;
            sndChannelPlay(ch, idx);
            if (d->logSound < 8) {  /* (rebuild only: the log) */
                logLevel(5, "ROADCAR: %s sound %s (a car %.1f away)\n", inst->name, sndChannelSoundName(ch, idx),
                         sqrt(c[0] * c[0] + c[2] * c[2]));
                d->logSound++;
            }
            return;
        }
    }
}

/* @ 0x516f20  the path's time from the race clock; past its end: idle again (its slot free); else the record:
 * the matrix from its position and direction with the start matrix's up, the look, the sound */
static void roadcarTick(R3DINST *inst, ROADCAR *d, float dt)
{
    float rec[8], up[3];
    int still;
    if (!d->ready || d->idle)
        return;
    gpfSetTime(d->path, (float)(((double)raceClock() - d->startTime) * d->accel));
    if (!gpfRunning(d->path, 1)) {
        d->idle = 1;
        roadcarSlotFree(d->slot);
        return;
    }
    if (!gpfEval(d->path, 8, rec, 0.0f))
        return;                     /* (rebuild only: at the very end the original goes on with stale values) */
    memcpy(inst->matrix, d->start, sizeof(d->start));
    mtxGetAxisY(inst->matrix, up);
    mtxFromAxes(rec, NULL, up, rec + 3, inst->matrix);     /* 0x44c960 */
    instMark(inst, 0x144);
    still = fabsf(d->prev[0] - rec[0]) < 0.01f && fabsf(d->prev[1] - rec[1]) < 0.01f &&
            fabsf(d->prev[2] - rec[2]) < 0.01f;
    roadcarLook(inst, d, rec[6], rec[7], dt, !still);
    roadcarSound(inst, d);
    roadcarBrake(d, rec, dt);       /* (modern, the traffic's lamps) */
    d->prev[0] = rec[0], d->prev[1] = rec[1], d->prev[2] = rec[2];
}

/* (modern, the developer mode's model viewer devview.c) the helper geometry a road car model hides as 0x517ab0 does:
 * flag 4 on the body's tree (Box00 / cube1: the body's collision box, and under the Btr's cube1 the wheels' boxes)
 * and on each wheel's "<wheel>_body" box; 0 when the instance is not one of the table's models */
int roadcarHideHelpers(R3DINST *inst)
{
    const RDCMODEL *m = inst && inst->proto ? rdcModelOf(inst->proto->name) : NULL;
    R3DOBJ *b;
    char name[0x20];
    int i;
    if (!m)
        return 0;
    if ((b = roadcarNode(inst, m->body)) != NULL)
        objOrFlags(b, 4);
    for (i = 0; i < 8; i++) {
        if (!m->wheel[i][0])
            continue;
        _snprintf(name, sizeof(name), "%s_body", m->wheel[i]);
        name[sizeof(name) - 1] = 0;
        if ((b = roadcarNode(inst, name)) != NULL)
            b->flags |= 4;
    }
    return 1;
}

/* @ 0x517ab0  the model by the prototype's name (one of the table's): the start matrix, the table's values, the
 * body (flag 4 on its tree), the wheels (their model matrices, centres in the instance's frame, sphere radii; their
 * "<wheel>_body" objects get flag 4), the lights, the tower */
static int roadcarModel(R3DINST *inst, ROADCAR *d)
{
    const RDCMODEL *m = inst->proto ? rdcModelOf(inst->proto->name) : NULL;
    float inv[16], box[6], c[3];
    int i, k;
    if (!m) {
        logErr("Animation instance %s is not roadcar", inst->name);
        return 0;
    }
    memcpy(d->start, inst->matrix, sizeof(d->start));
    d->unk018 = m->unk1a0;
    d->lights = m->lights;
    d->uvAxis = m->uvAxis;
    d->steered = m->steered;
    if ((d->body = roadcarNode(inst, m->body)) != NULL)
        objOrFlags(d->body, 4);
    instMark(inst, 4);              /* (rebuild only: the world matrices are made now whatever the update bits say) */
    instUpdate(inst, 2);
    mtxInverse(inst->matrix, inv);  /* (0x448d50(inst, 0x40): + 0x138) */
    d->nWheels = 0;
    for (i = 0; i < 8; i++) {
        R3DOBJ *o, *b;
        char name[0x20];
        if (!m->wheel[i][0])
            continue;
        if (!(o = roadcarNode(inst, m->wheel[i]))) {
            logErr("bad roadcar model - can't find object=%s in pInst=%s\n", m->wheel[i], inst->name);
            continue;
        }
        k = d->nWheels;
        d->wheel[k] = o;
        memcpy(d->wheelLocal[k], o->local, sizeof(o->local));
        if (!objTreeBox(o, box)) {          /* (rebuild only: nothing in the subtree) the mesh box by the world matrix */
            R3DOBJ tmp = *o;
            tmp.verts = NULL;
            tmp.nVerts = 0;
            objWorldBox(&tmp, box);
        }
        c[0] = (box[0] + box[3]) * 0.5f;
        c[1] = (box[4] + box[1]) * 0.5f;
        c[2] = (box[5] + box[2]) * 0.5f;
        {
            int j;
            for (j = 0; j < 3; j++)
                d->wheelCentre[k][j] = c[0] * inv[j] + c[1] * inv[4 + j] + c[2] * inv[8 + j] + inv[12 + j];
        }
        logLevel(5, "ROADCAR: %s: wheel %s: %i vertices, subtree world box %.2f %.2f %.2f .. %.2f %.2f %.2f\n",
                 inst->name, o->name, o->nVerts, box[0], box[1], box[2], box[3], box[4], box[5]);   /* (the log) */
        d->wheelRadius[k] = box[4] - box[1];
        d->wheelRadius[k] = d->wheelRadius[k] * (d->steered ? 0.35f : 0.45f);
        _snprintf(name, sizeof(name), "%s_body", m->wheel[i]);
        name[sizeof(name) - 1] = 0;
        if ((b = roadcarNode(inst, name)) != NULL)
            b->flags |= 4;
        d->nWheels++;
    }
    for (i = 0; i < 2; i++)
        if (m->fara[i][0])
            d->fara[i] = roadcarNode(inst, m->fara[i]);
    d->tower = roadcarNode(inst, m->tower);
    {                               /* (modern, the traffic's lamps: the model's box) */
        int n = 0;
        if (inst->root)
            roadcarMeasure(inst->root, inv, d->mbox, &n);
        nightRoadInit();
        logLevel(5, "ROADCAR: %s: the model in its own axes %.2f %.2f %.2f .. %.2f %.2f %.2f\n", inst->name, d->mbox[0],
                 d->mbox[1], d->mbox[2], d->mbox[3], d->mbox[4], d->mbox[5]);
    }
    roadcarTowerInit(inst, d);
    logLevel(5, "ROADCAR: %s: model %s, %i wheel(s) (radius %.2f), lights %s%s, tower %s\n", inst->name, m->name,
             d->nWheels, d->nWheels ? d->wheelRadius[0] : 0.0f, d->fara[0] ? "yes" : "no",
             d->fara[0] && d->lights ? " (made lit)" : "", d->tower ? "yes" : "no");
    return 1;
}

/* @ 0x517e40  the script's Model / body: the trailer's textures (1 "_01", 2 "_02", else the plain ones); Model /
 * box: the box's texture, chosen by the body's value (the original reads body's variable there) */
static void roadcarTextures(R3DINST *inst, ROADCAR *d)
{
    TEXTURE *a, *b;
    if (d->body_ != -1) {
        if (d->body_ == 1) {
            a = texFind("trailer_mashineria_01");
            b = texFind("trailer_txt_01");
        } else if (d->body_ == 2) {
            a = texFind("trailer_mashineria_02");
            b = texFind("trailer_txt_02");
        } else {
            a = texFind("trailer_mashineria");
            b = texFind("trailer_txt");
        }
        if (a)
            instSwapTex(inst, "trailer_mashineria", a);
        if (b)
            instSwapTex(inst, "trailer_txt", b);
    }
    if (d->box != -1) {
        a = texFind(d->body_ == 1 ? "treiler_box_02" : "treiler_box_01");
        if (a)
            instSwapTex(inst, "treiler_box", a);
    }
}

/* @ 0x516ce0  the data, its path record, the channel (Roadcar_slow on the Slow levels, else Roadcar) */
static int roadcarCreate(R3DINST *inst, const INSTSTART *st)
{
    ROADCAR *d = (ROADCAR *)memCalloc(1, sizeof(ROADCAR));
    MODOBJ *src = st ? st->inst : NULL, *snch;
    char val[32];
    if (!d)
        return 0;
    inst->data = d;
    if (!(d->path = (GPF *)memCalloc(1, sizeof(GPF)))) {
        memFree(d);
        inst->data = NULL;
        return 0;
    }
    snch = s_slow ? s_snchSlow : s_snch;
    if (snch)
        d->chan = sndChannelCreate(snch);
    d->inst = inst;
    d->coll.cls = CLS_RDCR;
    d->coll.data = d;
    d->coll.matrix = inst->matrix;
    d->body_ = d->box = -1;
    if (src && npcScriptString(src, "Model", "body", val, sizeof(val)))
        d->body_ = atoi(val);
    if (src && npcScriptString(src, "Model", "box", val, sizeof(val)))
        d->box = atoi(val);
    d->logVisible = d->logIdle = d->logLights = -1;
    return 1;
}

/* @ 0x516d70 */
static void roadcarDestroy(R3DINST *inst, ROADCAR *d)
{
    if (d->chan) {
        sndChannelDestroy(d->chan);
        d->chan = NULL;
    }
    memFree(d->path);
    d->path = NULL;
    npcWatchFree(d->watch);         /* (rebuild only: the term 0x516ec0 frees it; here when the term was missed) */
    memFree(d);
    inst->data = NULL;
}

/* @ 0x517970  the AI emulation's entry works while the road car is not drawn (data + 4) */
static int roadcarAiActive(void *owner)
{
    ROADCAR *d = (ROADCAR *)((R3DINST *)owner)->data;
    return d && !d->visible;
}

/* @ 0x5179b0  10 s after the car's last road car event (car data + 0x44c4), within 3.5, a ProbCheck draw */
static int roadcarAiPred(void *owner, COLLOBJ *car)
{
    return aiEmuNearCheck((R3DINST *)owner, car, &racerPhys(car)->aiEmuRoadcar, 10.0f);
}

/* @ 0x517a90  the chat line 0x4e88 only */
static int roadcarAiReset(void *owner, COLLOBJ *car)
{
    (void)owner;
    chatLine(1, 0x4e88, racerName(car));
    return 1;
}

/* @ 0x516dd0  ready, hidden, a slot (none free: the data goes), idle with the slot free, the model, the textures,
 * the light map tint (mode 2: the ray down; 2 per second, threshold DeltaAlpha, every frame), the lights off */
static int roadcarInit(R3DINST *inst, ROADCAR *d)
{
    d->ready = 1;
    d->visible = 0;
    d->unk014 = -1.0f;
    if (!roadcarSlotAdd(inst, &d->slot)) {
        roadcarDestroy(inst, d);    /* (the original frees the data only) */
        return 0;
    }
    d->idle = 1;
    roadcarSlotFree(d->slot);
    if (!roadcarModel(inst, d))
        return 0;
    roadcarTextures(inst, d);
    lmTintInit(&d->tint, 2);
    lmTintSet(&d->tint, 2.0f, s_deltaAlpha, -1.0f, NULL);
    roadcarLights(d, 0);
    aiEmuRegister(inst, roadcarAiActive, roadcarAiPred, roadcarAiReset, 0.7f);    /* 0x517940 */
    return 1;
}

/* (rebuild only) the log of the changes */
static void roadcarLog(R3DINST *inst, ROADCAR *d)
{
    if (d->idle != d->logIdle) {
        logLevel(5, "ROADCAR: %s %s at %.2f s\n", inst->name, d->idle ? "idle" : "drives", raceClock());
        d->logIdle = d->idle;
    }
    if (!d->idle && d->visible != d->logVisible) {
        float p[3];
        mtxGetPos(inst->matrix, p);
        logLevel(5, "ROADCAR: %s %s at %.2f %.2f %.2f\n", inst->name, d->visible ? "in sight" : "out of sight",
                 p[0], p[1], p[2]);
        d->logVisible = d->visible;
    }
    if (!d->idle && d->lights != d->logLights) {
        logLevel(5, "ROADCAR: %s lights %s\n", inst->name, d->lights ? "on" : "off");
        d->logLights = d->lights;
    }
}

/* @ 0x5167c0 'RDCR' */
int roadcarProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    ROADCAR *d;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {                  /* the class's messages */
    case 5:
    case 6:
        return 1;
    case GMP_TIMER_CLASS:
        if (!gmpIsGMPIdle()) {
            roadcarSpawn(g_gmp.dt);
            return 1;
        }
        break;
    case GMP_INIT_APP:
        return roadcarClassInit();
    case GMP_TERM_APP:              /* 0x516c70 */
        s_snch = s_snchSlow = NULL;
        s_wheelShd = NULL;
        return 1;
    case GMP_INIT_MAP: {            /* 0x516c90: the level's paths (its model's name), its `roadcar_*` volumes */
        GMMAP *map = (GMMAP *)param;
        MODOBJ *model = map ? map->model : NULL;
        roadcarInitLevel(model ? model->name : "");
        volRegLoad(model);          /* (the volume table of this broadcast, see volreg.c) */
        s_nVols = volFindByPrefix("roadcar_", 10, s_vols);      /* 0x518910 */
        if (!s_logged++ || s_nVols)
            logLevel(5, "ROADCAR: %i roadcar_* volume(s)\n", s_nVols);
        return 1;
    }
    case GMP_TERM_MAP:              /* 0x516cc0 */
        roadcarInitLevel("");
        s_nVols = 0;                /* 0x518930 */
        return 1;
    case 0x3f4:                     /* 0x5161b0: a client: the host's start {number, path, clock} (net id 5) */
        if (gsGetMode() == 8 && param) {
            const GMNETMSG *m = (const GMNETMSG *)param;
            RDCNET v;
            if (m->data && m->size >= sizeof(v)) {
                memcpy(&v, m->data, sizeof(v));
                logLevel(5, "ROADCAR: the host's start of road car %d along %s at %.2f s\n", v.nmb,
                         v.dir ? "forw" : "back", v.time);
                roadcarSend(v.nmb, (int)v.dir, v.time);
            }
        }
        break;
    }
    if (!self)
        return 0;
    d = g_scene ? (ROADCAR *)inst->data : NULL;      /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return roadcarCreate(inst, (const INSTSTART *)param);
    case GMP_DESTROY:
        muzzleRemoveShooter(inst);
        if (g_scene && inst->magic && d)
            roadcarDestroy(inst, d);
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:
        if (d && !gmpIsGMPIdle()) {
            roadcarTick(inst, d, g_gmp.dt);
            roadcarLog(inst, d);
        }
        netObjPost(msg, param, inst);       /* (0x4a4680's network part, src/net/netobj.c) */
        return 1;
    case 0x68:                      /* drawn while it drives and a camera is near */
        if (d && !d->idle && d->visible)
            rendInstDraw(inst, NULL);
        return 1;
    case GMP_INIT:
        r = d ? roadcarInit(inst, d) : 0;
        if (r && (d = (ROADCAR *)inst->data) != NULL && !d->listed) {     /* interim place of 0x533220 */
            collRegAddObject(&d->coll);
            d->listed = 1;
        }
        if (r && d && d->tower)     /* (modern MuzzleFlash: the tower with its barrel) */
            muzzleAddShooter(inst, d->tower);
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x516ec0 (with 0x510a90: the AI emulation's entry removed) */
        aiEmuUnregister(inst);
        muzzleRemoveShooter(inst);
        if (d) {
            npcWatchFree(d->watch);
            d->watch = NULL;
            d->ready = 0;
        }
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, 1);
    case 0x25b:                     /* a client: the host's tower in the GSRV bundle (0x4a4680 -> 0x4ec100) */
        netObjPost(msg, param, inst);
        return 1;
    case 0x262:                     /* the path start (0x516390) */
        if (param && d) {
            const RDCSTART *st = (const RDCSTART *)param;
            d->idle = 0;
            d->accel = st->accel;
            d->wheelRate = st->wheel;
            if (st->path)
                *d->path = *st->path;
            d->startTime = st->time;
            return 1;
        }
        return 0;
    case 0x85:
        roadcarSettings();
        return 1;
    case 0x259:                     /* the race runs: the spawner starts (modes 7 / 8: the network's) */
        if (gsGetMode() != 7 && gsGetMode() != 8)
            s_running = 1;
        return 1;
    case 0x27e:                     /* the race's reset: the spawner stops, the road car is idle */
        roadcarSpawnReset();
        if (d && !d->idle) {
            d->idle = 1;
            roadcarSlotFree(d->slot);
        }
        if (gsGetMode() == 7 || gsGetMode() == 8)
            s_running = 1;
        return 1;
    case 0x3f7:                     /* (the network's) */
        if (gsGetMode() == 7 || gsGetMode() == 8)
            s_running = 1;
        return 1;
    }
    return 0;
}

/* (modern, Lua API 1.14) a road car of the level by its instance's name: its data, NULL when there is none */
static ROADCAR *roadcarByName(const char *name)
{
    int i;
    for (i = 0; name && i < s_nSlots; i++)
        if (s_slot[i].inst && s_slot[i].inst->data && !_stricmp(s_slot[i].inst->name, name))
            return (ROADCAR *)s_slot[i].inst->data;
    return NULL;
}

/* rc.roadcarSound(name, on): the class's sound of that road car on / off; 0 when the level has no such one */
int roadcarSetSound(const char *name, int on)
{
    ROADCAR *d = roadcarByName(name);
    if (!d)
        return 0;
    d->muted = !on;
    logLevel(5, "ROADCAR: %s: its own sound %s by a script\n", name, on ? "on" : "off");
    return 1;
}

/* rc.object(name): 1 when that is a road car, *driving set (0 idle / hidden) */
int roadcarState(const char *name, int *driving)
{
    ROADCAR *d = roadcarByName(name);
    if (!d)
        return 0;
    *driving = d->ready && !d->idle;
    return 1;
}

/* ---- the class-pair collisions ---- */

/* @ 0x5165f0  while it drives (and the switch 0x5744a4 is on): a sphere per wheel, its centre by the instance's
 * matrix, its radius */
static void roadcarSpheres(COLLOBJ *obj, int *n, float (*s)[4])
{
    ROADCAR *d = (ROADCAR *)obj->data;
    const float *m = obj->matrix;
    int i, k;
    *n = 0;
    if (!s_spheresOn || d->idle)
        return;
    for (i = 0; i < 8; i++) {
        const float *c = d->wheelCentre[i];
        if (!d->wheel[i])
            continue;
        for (k = 0; k < 3; k++) {
            s[*n][k] = m[k] * c[0];
            s[*n][k] = m[4 + k] * c[1] + s[*n][k];
            s[*n][k] = m[8 + k] * c[2] + s[*n][k];
            s[*n][k] = m[12 + k] + s[*n][k];
        }
        s[*n][3] = d->wheelRadius[i];
        *n = *n + 1;
    }
}

/* @ 0x5349f0 / 0x516710  a car against a road car's wheel: nothing for a car whose + 0x4c is set; the car leaves
 * its path (0x4fdb40); unless its mode (+ 0x50) is 4 it is kicked away from the wheel's sphere (0x4f3790: 6 along,
 * 1.5 up; 2 / 0.5 on the Slow levels) and, with + 0x5704 over 2 s, gets the chat line 0x4e88 with its name
 * (0x4a4dc0(car, 1, 1)), + 0x5704 = 0. The car's sound event (+ 0xe7f4 = 1) comes first. */
static int carRoadcarHit(COLLOBJ *car, COLLOBJ *rdc, int ia, int ib, const float *sa, const float *sb,
                         const float *point, const float *normal)
{
    CARPHYS *c = racerPhys(car);
    ROADCAR *d = (ROADCAR *)rdc->data;
    (void)ia, (void)sa, (void)point, (void)normal;
    if (c->noHit)
        return 1;
    c->hitObject = 1;               /* 0x5349f0: the car's sound event + 0xe7f4 */
    racerOffPath(car);
    if (c->mode == 4)
        return 1;
    padContact(c, PADHIT_ROADCAR, -1.0f);   /* (modern) the pad's rumble (the kick follows) */
    luaEvRoadcarHit(car, sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[1] * c->rb.vel[1] + c->rb.vel[2] *
                    c->rb.vel[2]) * 3.6f);  /* (modern Lua: onCollision, the car's own speed) */
    if (d->logHits < 8) {           /* (rebuild only: the log) */
        logLevel(5, "ROADCAR: %s runs into %s (wheel %i, 0x5349f0)\n", d->inst->name, racerName(car), ib);
        d->logHits++;
    }
    if (s_slow)
        carKick(car, sb, 2.0f, 0.5f);
    else
        carKick(car, sb, 6.0f, 1.5f);
    if (2.0f < c->roadcarChatTime) {
        if (chatGate(c->mode, 1, 1))
            chatLine(1, 0x4e88, racerName(car));
        c->roadcarChatTime = 0.0f;
    }
    return 1;
}

/* @ 0x534a40  a stone against a road car's wheel: the stone wakes (its hit sound, + 0x2c / + 0x30 cleared) and
 * gets the impulse mass x the contact normal at its centre (0x4756c0) */
static int stoneRoadcarHit(COLLOBJ *stone, COLLOBJ *rdc, int ia, int ib, const float *sa, const float *sb,
                           const float *point, const float *normal)
{
    RBODY *rb = stoneBody(stone);
    CARCONTACT ct;
    float p[3], J[3];
    (void)rdc, (void)ia, (void)ib, (void)sa, (void)sb, (void)point;
    stoneHitMark(stone);
    mtxGetPos(stone->matrix, p);
    J[0] = normal[0] * rb->mass;
    J[1] = normal[1] * rb->mass;
    J[2] = normal[2] * rb->mass;
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = rb;
    ct.point[0] = p[0], ct.point[1] = p[1], ct.point[2] = p[2];
    ct.hit[0] = p[0], ct.hit[1] = p[1], ct.hit[2] = p[2];
    contactApply(&ct, J);
    return 1;
}

/* the RoadCar's part of 0x534e70: the class's sphere getter, car-RDCR and STON-RDCR (no pre-filters) */
int roadcarCollRegister(void)
{
    return collRegClass(CLS_RDCR, roadcarSpheres) && collRegPair(CLS_CAR, CLS_RDCR, NULL, carRoadcarHit) &&
           collRegPair(CLS_STON, CLS_RDCR, NULL, stoneRoadcarHit);
}

int roadcarIsWheel(const R3DINST *inst, const R3DOBJ *o)
{
    const ROADCAR *d = inst && inst->clsId == CLS_RDCR ? (const ROADCAR *)inst->data : NULL;
    int i;
    for (; d && o; o = o->parent)
        for (i = 0; i < 8; i++)
            if (d->wheel[i] == o)
                return 1;
    return 0;
}
