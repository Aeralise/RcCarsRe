/* The checkpoint markers: the address 'A_CP' (handler 0x52a870, made at game event 0xb with flags 1, priority
 * 0x14; 0x52ab20 - 0x52b610).
 * A level marks each checkpoint with a flat mesh on the track whose name has a part `ACP<n>` between its
 * underscores (beach_1: NOSHDW_LM0_NC_TRANSPB_ACP1 .. ACP4; n - 1 is the checkpoint's index, ACP1 the start /
 * finish line). At the map's start the level's object tree is searched for them (0x52b430, list 0x165c4f0 of
 * {object, checkpoint}, count 0x165c4dc). In every view's 0x68:
 *  - each marker's object gets the colour alpha << 24 | 0xffffff with the draw flag 0x100 (0x52b2e0): alpha 50
 *    for all but the next checkpoint of the view's player, whose alpha swings between 50 and 250 (0x52b340; the
 *    timer 0x165c530 runs 0.4 -> 0 in message 3 and flips the phase 0x575f8c: 0.8 s a cycle);
 *  - over the next checkpoint's marker stands a quad facing the camera about the vertical axis (0x52ad30): its
 *    centre is the mean of the object's vertices raised by `Shift`, its half size `Size`, the texture one of three
 *    frames changing every `BlinkDelta` seconds (cp_ar_2_f1 .. 3; for checkpoint 0 cp_ar_3_f1 .. 3), blended
 *    additively (material 0x80000005), alpha = the marker's (at most 220) times a distance factor: 0 nearer than
 *    `MinDist` to the camera (x / z), 1 beyond `MaxDist`. Settings: sliders `anim_cp` x 0.01 (0x52b4e0).
 * Passing a checkpoint needs nothing here: the racer's next checkpoint changes, so the next frame lights the
 * following marker. There is no wrong-way state in the markers.
 *
 * Interim: the address's sound messages (0x25d / 0x25e / 0x25f / 0x27c, channels made at 0x6d) stay the functions
 * raceCpSound / raceCpSoundsCreate of racelogic.c, called directly; the query 0x25c ({checkpoint, player, out
 * alpha byte}) is answered but nothing sends it yet (the map widget is its sender in the original, not verified).
 * Modern: in a game mode with checkpoints = false (luamode.c) every marker gets alpha 0 and no arrow is drawn.
 * Rebuild only: the textures and the settings are looked up again at the map's start when they were missing at
 * 0x69 (the original fails 0x69 instead); a marker without vertices is skipped. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "tex.h"
#include "rend.h"
#include "settings.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmview.h"
#include "racers.h"
#include "racelogic.h"
#include "modern.h"
#include "luamode.h"

void mtxGetPos(const float *m, float *out);     /* 0x40cbb0 */

typedef struct CPMARK {             /* 0x165c4f0, 8 bytes each */
    R3DOBJ *obj;                    /* +0x00 */
    int cp;                         /* +0x04 the checkpoint's index */
} CPMARK;

#define CPMARK_MAX 256              /* the original clears 8 entries and does not check the count; 256 as the race's
                                     * checkpoint table (racelogic.c RACECP_MAX, modern: added tracks) */

static CPMARK s_mark[CPMARK_MAX];   /* 0x165c4f0 */
static int s_nMarks;                /* 0x165c4dc */
static TEXTURE *s_texCommon[3];     /* 0x165c4d0 cp_ar_2_f1 .. 3 */
static TEXTURE *s_texFirst[3];      /* 0x165c4e0 cp_ar_3_f1 .. 3: checkpoint 0 */
static float s_blink;               /* 0x165c530 */
static int s_phase = 1;             /* 0x575f8c */
static float s_size;                /* 0x165c544 Size */
static float s_shift;               /* 0x165c548 Shift */
static float s_minDist;             /* 0x165c54c MinDist */
static float s_maxDist;             /* 0x165c550 MaxDist */
static float s_blinkDelta;          /* 0x165c554 BlinkDelta */
static int s_logged;                /* rebuild only */
static float s_pausedTime;          /* (modern, PauseFreeze) the gmp time spent paused: the quad's frames stand */

/* @ 0x52b4e0  the sliders `anim_cp`: hundredths */
static void cpMarkSettings(void)
{
    int v;
    if (setGetInt("anim_cp", "Size", &v))
        s_size = (float)((double)(unsigned)v * 0.01f);
    if (setGetInt("anim_cp", "Shift", &v))
        s_shift = (float)((double)(unsigned)v * 0.01f);
    if (setGetInt("anim_cp", "MinDist", &v))
        s_minDist = (float)((double)(unsigned)v * 0.01f);
    if (setGetInt("anim_cp", "MaxDist", &v))
        s_maxDist = (float)((double)(unsigned)v * 0.01f);
    if (setGetInt("anim_cp", "BlinkDelta", &v))
        s_blinkDelta = (float)((double)(unsigned)v * 0.01f);
}

/* @ 0x52ab20 (the textures' part)  the arrows' frames: "common" for every checkpoint, "custom" for the first */
static int cpMarkTextures(void)
{
    char name[0x20];
    int i;
    for (i = 0; i < 3; i++) {
        if (!s_texCommon[i]) {
            sprintf(name, "cp_ar_2_f%d", i + 1);
            s_texCommon[i] = texFind(name);
            if (!s_texCommon[i]) {
                logErr("Can't load common checkpoint arrow texture %s", name);
                return 0;
            }
        }
    }
    for (i = 0; i < 3; i++) {
        if (!s_texFirst[i]) {
            sprintf(name, "cp_ar_3_f%d", i + 1);
            s_texFirst[i] = texFind(name);
            if (!s_texFirst[i]) {
                logErr("Can't load custom checkpoint arrow texture %s", name);
                return 0;
            }
        }
    }
    return 1;
}

/* @ 0x52b430  an object of the level's tree: every part of its name (between underscores) that begins with
 * "ACP" adds a marker for checkpoint atoi(the rest) - 1; then its children */
static int cpMarkCollect(R3DOBJ *o, void *param)
{
    char name[0x40];
    const char *p;
    strcpy(name, o->name);
    p = name;
    for (;;) {
        if (!_strnicmp(p, "ACP", 3) && s_nMarks < CPMARK_MAX) {
            s_mark[s_nMarks].obj = o;
            s_mark[s_nMarks].cp = atoi(p + 3) - 1;
            s_nMarks++;
        }
        p = strchr(p, '_');
        if (!p)
            break;
        p++;
    }
    return objForAllChild(o, cpMarkCollect, param);
}

/* @ 0x52acf0  (message 3, with markers) the blink timer: 0.4 -> 0, then the phase turns. (The original's message 3
 * comes also while the gmp is idle, so the blink goes on under the pause; modern PauseFreeze stops it, and with it
 * the map's blinking checkpoint.) */
static void cpMarkTimer(void)
{
    if (modernPaused())
        s_pausedTime += g_gmp.dt;
    s_blink = s_blink - modernGameDt();
    if (s_blink < 0.0f) {
        s_phase = s_phase == 0;
        s_blink = 0.4f;
    }
}

/* @ 0x52b2e0  every marker's colour for a view whose next checkpoint is `next` */
static void cpMarkColors(int next)
{
    int i;
    for (i = 0; i < s_nMarks; i++) {
        R3DOBJ *o = s_mark[i].obj;
        o->color = (unsigned)(cpMarkerAlpha(s_mark[i].cp, next, s_blink, s_phase) & 0xff) << 24 | 0xffffff;
        o->draw |= 0x100;
    }
}

/* @ 0x52ad30  (0x68, a view) the markers' colours and the arrow quad over the view's next checkpoint */
static void cpMarkDraw(R3D_CAMERA *cam)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f};         /* 0x55e9a0 */
    GMVIEW *view = (GMVIEW *)cam;
    RACECAR *car;
    const RACERREC *rec;
    R3DOBJ *o;
    RENDVERTEX v[4];
    RENDMAT m;
    float c[3], eye[3], dx, dz, r[3], len, k, s, ms, dist, f;
    int next, i, a, alpha, frame;
    unsigned color;
    if (!cam)
        return;
    car = racersPlayerCar(view->index);            /* 0x4870c0(view + 0x23c) */
    if (!car || !(rec = raceFindRacer(car)))        /* 0x4ea310 */
        return;
    if (modeNoCheckpoints()) {      /* modern (game modes with checkpoints = false): no markers and no arrow */
        for (i = 0; i < s_nMarks; i++) {
            s_mark[i].obj->color = 0x00ffffff;
            s_mark[i].obj->draw |= 0x100;
        }
        return;
    }
    next = rec->nextCp;
    if (next == -1)
        return;
    cpMarkColors(next);
    for (i = 0; i < s_nMarks; i++)
        if (s_mark[i].cp == next)
            break;
    if (i >= s_nMarks)
        return;
    o = s_mark[i].obj;
    if (!o || o->nVerts <= 0)
        return;
    c[0] = c[1] = c[2] = 0.0f;                      /* 0x70c998: the zero vector */
    for (i = 0; i < o->nVerts; i++) {
        c[0] += o->verts[i][0];
        c[1] += o->verts[i][1];
        c[2] += o->verts[i][2];
    }
    k = 1.0f / (float)o->nVerts;
    c[0] = c[0] * k;
    c[2] = c[2] * k;
    c[1] = s_shift + c[1] * k;
    mtxGetPos(cam->world, eye);
    dx = c[0] - eye[0];
    dz = c[2] - eye[2];
    r[0] = -(up[1] * dz);                           /* the quad's side: across the line from the camera */
    r[1] = dz * up[0] - up[2] * dx;
    r[2] = up[1] * dx;
    len = sqrtf(r[2] * r[2] + r[1] * r[1] + r[0] * r[0]);
    if (len < 1e-06f)
        return;
    if (!(fabsf(len - 1.0f) < 1e-06f)) {
        k = 1.0f / len;
        r[0] = r[0] * k;
        r[1] = r[1] * k;
        r[2] = r[2] * k;
    }
    s = s_size;
    ms = -s_size;
    memset(v, 0, sizeof(v));
    for (i = 0; i < 3; i++) {
        float *p0 = &v[0].x + i, *p1 = &v[1].x + i, *p2 = &v[2].x + i, *p3 = &v[3].x + i;
        *p0 = ms * up[i] + (ms * r[i] + c[i]);      /* lower, the side's far end: uv 0 1 */
        *p1 = ms * up[i] + (r[i] * s + c[i]);       /* lower: uv 1 1 */
        *p2 = up[i] * s + (r[i] * s + c[i]);        /* upper: uv 1 0 */
        *p3 = up[i] * s + (r[i] * ms + c[i]);       /* upper: uv 0 0 */
    }
    v[0].u0 = 0.0f, v[0].v0 = 1.0f;
    v[1].u0 = 1.0f, v[1].v0 = 1.0f;
    v[2].u0 = 1.0f, v[2].v0 = 0.0f;
    v[3].u0 = 0.0f, v[3].v0 = 0.0f;
    a = cpMarkerAlpha(next, next, s_blink, s_phase);
    if (a > 0xdc)
        a = 0xdc;
    dist = sqrtf(dz * dz + dx * dx);
    if (dist < s_minDist)
        f = 0.0f;
    else if (dist > s_maxDist)
        f = 1.0f;
    else if (fabsf(s_maxDist - s_minDist) < 1e-06f)
        f = 0.0f;
    else
        f = (dist - s_minDist) / (s_maxDist - s_minDist);
    alpha = (int)((float)a * f) & 0xff;
    color = (unsigned)alpha << 24 | 0xffffff;
    v[0].color = v[1].color = v[2].color = v[3].color = color;
    if (o->nFaces <= 0)
        return;
    /* (rebuild: no division by 0; modern PauseFreeze: the time spent paused left out) */
    frame = s_blinkDelta > 0.0f ? (int)((g_gmp.time - s_pausedTime) / s_blinkDelta) % 3 : 0;
    if (frame < 0)
        frame = 0;
    memset(&m, 0, sizeof(m));
    m.flags = 0x80000005u;
    m.modern = REND_MOD_CUTDEPTH;   /* (modern AlphaCutout: a tree's leaves in front hide the arrow; 2026-11-20, the
                                     * user's screenshot: the arrow over beach_2's foliage) */
    m.nLayers = 1;
    m.layer[0] = next != 0 ? s_texCommon[frame] : s_texFirst[frame];
    m.slot[0] = 0;
    if (!m.layer[0])
        return;
    rendPolyWorld(cam, 4, v, 0, &m);
    if (!s_logged) {                /* rebuild only */
        s_logged = 1;
        logLevel(5, "A_CP: arrow over cp_%i at %.2f %.2f %.2f (half size %.2f), %.2f from the camera, alpha %i, "
                 "frame %i\n", next + 1, c[0], c[1], c[2], s_size, dist, alpha, frame);
    }
}

/* @ 0x52a870 message 0x25c  a checkpoint's marker alpha for a player (param: {checkpoint, player, out byte}) */
int cpMarkQuery(int cp, int player)
{
    RACECAR *car = racersPlayerCar(player);
    const RACERREC *rec = car ? raceFindRacer(car) : NULL;
    if (!rec)
        return 0;
    return cpMarkerAlpha(cp, rec->nextCp, s_blink, s_phase);
}

/* @ 0x52a870  'A_CP' */
static int cpMarkProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_TIMER_CLASS:
        return 1;
    case GMP_TIMER:
        if (s_nMarks > 0)
            cpMarkTimer();
        return 1;
    case 0x68:
        cpMarkDraw((R3D_CAMERA *)param);
        return 1;
    case GMP_INIT_APP:              /* 0x52ab20 (rebuild: a missing texture is looked up again at the map's start) */
        cpMarkSettings();
        cpMarkTextures();
        return 1;
    case GMP_TERM_APP:              /* 0x52ac30 */
        memset(s_texCommon, 0, sizeof(s_texCommon));
        memset(s_texFirst, 0, sizeof(s_texFirst));
        return 1;
    case GMP_INIT_MAP:
        memset(s_mark, 0, sizeof(s_mark));
        s_logged = 0;
        cpMarkSettings();           /* rebuild only, see the header */
        cpMarkTextures();
        if (g_scene && g_scene->env && !objForAllChild(g_scene->env, cpMarkCollect, NULL))
            return 0;
        logLevel(5, "A_CP: %i checkpoint marker(s) in the level; Size %.2f Shift %.2f MinDist %.2f MaxDist %.2f "
                 "BlinkDelta %.2f\n", s_nMarks, s_size, s_shift, s_minDist, s_maxDist, s_blinkDelta);
        return 1;
    case GMP_TERM_MAP:
        s_nMarks = 0;
        return 1;
    case GMP_INIT:                  /* (0x52ac60 / 0x52acb0: the sound channels, see the header) */
    case GMP_TERM:
        return 1;
    case 0x25c:
        if (param) {
            int *q = (int *)param;
            *(unsigned char *)(q + 2) = (unsigned char)cpMarkQuery(q[0], q[1]);
        }
        return 1;
    }
    return 0;
}

/* game event 0xb (0x4a29d0): 'A_CP' (flags 1, priority 0x14) */
int cpMarkCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('A', '_', 'C', 'P'), 0, GMPA_CLASS_TICK, cpMarkProc, NULL, 0x14) != NULL;
}
