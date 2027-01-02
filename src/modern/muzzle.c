/* MuzzleFlash=1 (RcCarsRe.ini [Graphics], default 1; added 2026-11-15; not in the original, whose guards and Btr fire
 * their bursts (src\game\burst.c, 0x52d6f0) with no flash at all: 0 keeps that).
 *  - at each shot of a burst that makes a shot record (the host / a single game: 0x52db70's shot whose ray met the
 *    level; a client: each host's shot of net id 3, 0x3f3) a flash at the muzzle: the vertex of the shooter's barrel
 *    part furthest towards the shot's point (the guard: his mesh `gun` in the right hand, people.sb 'Guard'; the
 *    Btr: its tower with its barrel, ROADCAR tower), in world space from the part's last drawn matrix. A client does
 *    not get the shooter in net id 3's record (0x30 bytes, kept): the registered shooter nearest to the shot's point.
 *  - drawn by the particle system (src\game\part.c) as additive, camera-facing sprites of the texture `muzzleflash`
 *    (made here at the map's start unless a file of that name is found - a mod's Textures\muzzleflash.png / .dds /
 *    .csi replaces it): one at the muzzle, turned and sized at random, and two smaller ones further along the
 *    shot's direction (the flame's length along the barrel); 0.06 s, fading out (2 - 3 frames at 60 fps). Their
 *    size is in world units (the camera's own projection), 0.45 of the barrel part's reach, 0.06 .. 0.6 m.
 *  - every view draws them (split screen, VR, the realtime reflections where particles are drawn); no shadow.
 *  - with PointLights=1 a warm light of 2.5 m for 0.06 s at the muzzle (src\modern\ptlight.c ptLightFlash).
 *  - its own random numbers: the game's rand() sequence is not touched.
 * Test aid (rebuild only, off unless set): RCCARSRE_MUZZLESHOT=<dir>, the first frame that draws each of the
 * first 24 flashes to <dir>\muzzle_NN.bmp (RCCARSRE_MUZZLEWHO=<instance name>: only that shooter's, e.g. Btr). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "csi.h"
#include "rhw.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collmath.h"
#include "part.h"
#include "modern.h"
#include "ptlight.h"
#include "d3d8emu.h"
#include "muzzle.h"
#include "racelogic.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */

#define MZ_SHOOTERS 32
#define MZ_PARTS 48                 /* the pool: 3 sprites a shot */
#define MZ_LIFE 0.06f
#define MZ_TEX 64

typedef struct SHOOTER {
    R3DINST *inst;
    R3DOBJ *part;
} SHOOTER;

static SHOOTER s_sh[MZ_SHOOTERS];
static EMITTER *s_em;
static R3D_CAMERA *s_cam;           /* the pass's camera (preDrawCb) */
static unsigned s_seed = 0x6d2b79f5u;
static int s_log;
static char s_dumpPath[260];        /* (the test aid RCCARSRE_MUZZLESHOT: the next frame drawing a flash) */

static float rnd(void)              /* 0 .. 1 */
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) * (1.0f / 16777216.0f);
}

void muzzleAddShooter(R3DINST *inst, R3DOBJ *part)
{
    int i, free = -1;
    if (!inst || !part)
        return;
    for (i = 0; i < MZ_SHOOTERS; i++) {
        if (s_sh[i].inst == inst) {
            s_sh[i].part = part;
            return;
        }
        if (!s_sh[i].inst && free < 0)
            free = i;
    }
    if (free >= 0) {
        s_sh[free].inst = inst;
        s_sh[free].part = part;
    }
}

void muzzleRemoveShooter(R3DINST *inst)
{
    int i;
    for (i = 0; i < MZ_SHOOTERS; i++)
        if (s_sh[i].inst == inst)
            s_sh[i].inst = NULL, s_sh[i].part = NULL;
}

R3DOBJ *muzzleFindPart(R3DOBJ *root, const char *name)
{
    R3DOBJ *ch, *r;
    if (!root)
        return NULL;
    if (!_stricmp(root->name, name))
        return root;
    if ((ch = root->child) != NULL)     /* (the siblings are a ring) */
        do {
            if ((r = muzzleFindPart(ch, name)) != NULL)
                return r;
            ch = ch->next;
        } while (ch && ch != root->child);
    return NULL;
}

/* ---- the texture ---- */

/* a warm star: a soft core and six spikes of uneven length, alpha = brightness (works additive either way) */
static csiPICTURE *makePicture(void)
{
    csiHEADER h;
    csiPICTURE *pic;
    unsigned *px;
    float len[6];
    int x, y, k;
    memset(&h, 0, sizeof(h));
    h.width = MZ_TEX;
    h.height = MZ_TEX;
    h.mips = 1;
    csiHeaderApplyFormat(&h, CSI_ARGB8888);
    if (!(pic = csiCreateImage(&h)))
        return NULL;
    px = (unsigned *)pic->mip[0];
    for (k = 0; k < 6; k++)
        len[k] = 0.7f + 0.3f * (float)((k * 7) % 5) / 4.0f;
    for (y = 0; y < MZ_TEX; y++)
        for (x = 0; x < MZ_TEX; x++) {
            float dx = (x + 0.5f) / (MZ_TEX * 0.5f) - 1.0f, dy = (y + 0.5f) / (MZ_TEX * 0.5f) - 1.0f;
            float r = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx) + 3.14159265f, core, ray, v, g, b;
            int s = (int)(a / (6.2831853f / 6.0f)) % 6;
            float c = cosf(a * 3.0f);
            unsigned ia, ir, ig, ib;
            core = expf(-r * r * 14.0f);
            c = c * c;
            c = c * c * c * c;                      /* the spikes: cos^16 of 3 x the angle */
            ray = r < len[s] ? c * (1.0f - r / len[s]) : 0.0f;
            v = core + 0.85f * ray + 0.25f * expf(-r * r * 4.0f);
            if (r > 0.98f)
                v = 0.0f;
            if (v > 1.0f)
                v = 1.0f;
            g = 0.55f + 0.4f * core;                /* white-yellow core, orange rays */
            b = 0.12f + 0.6f * core * core;
            ia = (unsigned)(v * 255.0f + 0.5f);
            ir = (unsigned)(v * 255.0f + 0.5f);
            ig = (unsigned)(v * g * 255.0f + 0.5f);
            ib = (unsigned)(v * b * 255.0f + 0.5f);
            px[y * MZ_TEX + x] = ia << 24 | ir << 16 | ig << 8 | ib;
        }
    return pic;
}

/* the texture `muzzleflash`: one already there, else a file of that name (a mod's), else the picture made here */
static TEXTURE *flashTexture(void)
{
    TEXTURE *t = texFind("muzzleflash");
    const char *path;
    csiPICTURE *pic = NULL;
    int file = 0;
    if (t && t->pic)
        return t;
    if ((path = texFindFile("muzzleflash", NULL)) != NULL && (pic = csiLoadPicture(path)) != NULL)
        file = 1;
    if (!pic && !(pic = makePicture()))
        return NULL;
    if (!t)
        t = texCreate("muzzleflash", 3, 0);
    if (!t || !texSetPicture(t, pic, 1)) {
        csiDestroyImage(pic);
        return NULL;
    }
    csiDestroyImage(pic);
    if (rhwIsActive())
        texLoad(t, NULL);
    logMsg("MuzzleFlash: texture muzzleflash %s (%ix%i, state %x, driver %s)", file ? path : "made (no file of that name)",
           t->width, t->height, t->state, rhwIsActive() ? "on" : "off");
    return t;
}

/* ---- the emitter ---- */

static int noEmit(EMITTER *e, float dt)
{
    (void)e, (void)dt;
    return 1;
}

static int keepParticle(EMITTER *e, PARTICLE *p, float *dt)
{
    (void)e, (void)p, (void)dt;
    return 1;
}

static int preDraw(R3D_CAMERA *cam, PARTICLE *p)
{
    TEXTURE *t = p->emitter ? p->emitter->tex : NULL;
    s_cam = cam;
    if (s_dumpPath[0]) {                /* (the test aid RCCARSRE_MUZZLESHOT) */
        d8DumpNextFrame(s_dumpPath);
        s_dumpPath[0] = 0;
    }
    if (t && t->pic && !(t->state & TEXS_UPLOADED))     /* (made while the driver was off: uploaded at its first use) */
        texLoad(t, NULL);
    return 1;
}

/* the half sizes from the world size kept in scaleX / scaleY by the camera's own projection */
static int drawSize(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    (void)e, (void)color;
    if (s_cam && p->depth > 1e-4f) {
        *hx = p->scaleX * s_cam->nearZ * s_cam->scaleX / p->depth;
        *hy = p->scaleY * s_cam->nearZ * s_cam->scaleY / p->depth;
    }
    return 1;
}

void muzzleMapInit(void)
{
    EMITTER d;
    TEXTURE *t;
    s_em = NULL;
    s_log = 0;
    if (!g_modern.muzzleFlash)
        return;
    if (!(t = flashTexture())) {
        logErr("MuzzleFlash: no texture, off on this map");
        return;
    }
    memset(&d, 0, sizeof(d));
    d.flags = EMF_KEEP | EMF_ADDITIVE;
    d.rate = (float)MZ_PARTS;           /* (only the pool's size: noEmit spawns nothing by itself) */
    d.life = -1.0f;
    d.tex = t;
    d.alpha = 255.0f;
    d.r = 255.0f, d.g = 236.0f, d.b = 200.0f;
    d.sizeXMin = d.sizeYMin = 1.0f;     /* (replaced by drawSize) */
    d.bias = -0.15f;                    /* (a little in front of the barrel's own faces) */
    d.view = -1;
    d.emitFn = noEmit;
    d.update = keepParticle;
    d.preDrawCb = preDraw;
    d.drawCb = drawSize;
    if (!(s_em = partCreate(&d, 1.0f, 0)))
        logErr("MuzzleFlash: the emitter could not be made");
}

void muzzleMapTerm(void)
{
    s_em = NULL;                        /* (the emitter goes with the map's objects, as the burst's own) */
    s_cam = NULL;
}

/* ---- the shot ---- */

/* the vertex of o's subtree furthest along dir from pivot (skinned meshes left out: their vertices are not in the
 * part's frame); 1 when one was found */
static void tipSearch(const R3DOBJ *o, const float *pivot, const float *dir, float *best, float *bestDot, int *found,
                      int depth)
{
    const R3DOBJ *ch;
    int i;
    if (!o || depth > 8)
        return;
    if (o->verts && o->nVerts > 0 && !o->vertW)
        for (i = 0; i < o->nVerts; i++) {
            float w[3], dd;
            vecXform(o->verts[i], w, o->world);
            dd = (w[0] - pivot[0]) * dir[0] + (w[1] - pivot[1]) * dir[1] + (w[2] - pivot[2]) * dir[2];
            if (!*found || dd > *bestDot) {
                *bestDot = dd;
                memcpy(best, w, 12);
                *found = 1;
            }
        }
    if ((ch = o->child) != NULL)        /* (the siblings are a ring) */
        do {
            tipSearch(ch, pivot, dir, best, bestDot, found, depth + 1);
            ch = ch->next;
        } while (ch && ch != o->child);
}

static const SHOOTER *nearest(const float *target)
{
    const SHOOTER *best = NULL;
    float bd = 80.0f * 80.0f;
    int i;
    for (i = 0; i < MZ_SHOOTERS; i++) {
        float p[3], d;
        if (!s_sh[i].inst)
            continue;
        mtxGetPos(s_sh[i].part->world, p);
        d = (p[0] - target[0]) * (p[0] - target[0]) + (p[1] - target[1]) * (p[1] - target[1]) +
            (p[2] - target[2]) * (p[2] - target[2]);
        if (d < bd)
            bd = d, best = &s_sh[i];
    }
    return best;
}

static void spawn(const float *pos, float half, float angle)
{
    PARTICLE t;
    memset(&t, 0, sizeof(t));
    t.flags = PF_PRESET;
    memcpy(t.pos, pos, 12);
    t.life = t.lifeLeft = MZ_LIFE;
    t.scaleX = t.scaleY = half;
    t.angle = angle;
    partSpawn(s_em, &t);
}

R3DINST *muzzleNearestShooter(const float *p)
{
    const SHOOTER *sh = p ? nearest(p) : NULL;
    return sh ? sh->inst : NULL;
}

float muzzleReach(R3DINST *inst, const float *target)
{
    float pivot[3], dir[3], tip[3], l, dot = 0.0f;
    int i, found = 0;
    for (i = 0; i < MZ_SHOOTERS; i++)
        if (s_sh[i].inst == inst && inst)
            break;
    if (i == MZ_SHOOTERS || !target)
        return -1.0f;
    mtxGetPos(s_sh[i].part->world, pivot);
    dir[0] = target[0] - pivot[0], dir[1] = target[1] - pivot[1], dir[2] = target[2] - pivot[2];
    l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l < 1e-4f)
        return -1.0f;
    dir[0] /= l, dir[1] /= l, dir[2] /= l;
    tipSearch(s_sh[i].part, pivot, dir, tip, &dot, &found, 0);
    return found ? dot : -1.0f;
}

void muzzleShot(R3DINST *shooter, const float *target)
{
    const SHOOTER *sh = NULL;
    float pivot[3], dir[3], tip[3], l, dot = 0.0f, reach, half, p[3];
    int i, found = 0;
    if (!g_modern.muzzleFlash || !s_em || !target)
        return;
    if (shooter) {
        for (i = 0; i < MZ_SHOOTERS; i++)
            if (s_sh[i].inst == shooter)
                sh = &s_sh[i];
    } else
        sh = nearest(target);
    if (!sh)
        return;
    mtxGetPos(sh->part->world, pivot);
    dir[0] = target[0] - pivot[0], dir[1] = target[1] - pivot[1], dir[2] = target[2] - pivot[2];
    l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l < 1e-4f)
        return;
    dir[0] /= l, dir[1] /= l, dir[2] /= l;
    tipSearch(sh->part, pivot, dir, tip, &dot, &found, 0);
    if (!found || !(dot > 0.0f) || dot > 4.0f) {    /* (no barrel towards the point: the part's place) */
        memcpy(tip, pivot, 12);
        dot = 0.3f;
    }
    reach = dot;
    half = reach * 0.45f;
    half = half < 0.06f ? 0.06f : half > 0.6f ? 0.6f : half;
    half *= 0.8f + 0.5f * rnd();
    spawn(tip, half, rnd() * 160.0f - 80.0f);       /* (the renderer's turn takes -90 .. 90 degrees) */
    for (i = 1; i <= 2; i++) {          /* the flame along the shot's direction */
        float k = half * (0.75f * (float)i);
        p[0] = tip[0] + dir[0] * k, p[1] = tip[1] + dir[1] * k, p[2] = tip[2] + dir[2] * k;
        spawn(p, half * (i == 1 ? 0.7f : 0.45f), rnd() * 160.0f - 80.0f);
    }
    if (g_modern.pointLights) {
        static const float warm[3] = {1.6f, 0.95f, 0.4f};
        ptLightFlash(tip, warm, 2.5f, MZ_LIFE);
    }
    {   /* test aid (rebuild only, off unless set): RCCARSRE_MUZZLESHOT=<dir> dumps the frame after each of the first
         * 24 flashes to <dir>\muzzle_NN.bmp */
        static int n;
        const char *dir = getenv("RCCARSRE_MUZZLESHOT"), *who = getenv("RCCARSRE_MUZZLEWHO");
        if (dir && *dir && n < 24 && (!who || !*who || !_stricmp(who, sh->inst->name))) {
            char path[260];
            _snprintf(path, sizeof(path), "%s\\muzzle_%02d.bmp", dir, n++);
            path[sizeof(path) - 1] = 0;
            strcpy(s_dumpPath, path);   /* (dumped by preDraw: the frame that draws the flash) */
        }
    }
    if (s_log < 60) {                   /* (rebuild only: the log) */
        logLevel(5, "MuzzleFlash: t %.3f %s at %.2f %.2f %.2f (part %s at %.2f %.2f %.2f, reach %.2f, half size %.2f)%s\n",
                 raceClock(), sh->inst->name, tip[0], tip[1], tip[2], sh->part->name, pivot[0], pivot[1], pivot[2], reach, half,
                 shooter ? "" : " (nearest to the host's shot)");
        s_log++;
    }
}
