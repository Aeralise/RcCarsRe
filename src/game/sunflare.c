/* The sun and the lens flare: the address 'SUN$' (handler 0x478cd0; two of them, one per view, made by 0x478bf0 at
 * game event 0xb, 0x4a2a99: name "SUN_AF", flags 1, priority 0x51; the functions 0x478b70 .. 0x479e80; rebuilt
 * 2026-11-17, research\CUT_CONTENT.md A7).
 *  - The level's MARK `SUN_AF` (all four beach and four country levels) is the sun (0x478fd0 at the map's start,
 *    message 0x6b): its position, only when the configuration's Video/VIDEO_Sun is not 0 (a missing variable counts
 *    as on). The quality switches 0x4acec0 always set VIDEO_Sun = 1, so in the shipped game the sun is on.
 *  - In each view's pass (0x68, the address whose number is the view's index): the sun disc (0x479070 / 0x4791e0):
 *    the mark in camera space; in front of the near plane it is projected (0x406f20, 0x479b20) and a quad of half
 *    width vpW x SizeSun / 2 and half height that / (0x48f600's 4/3 x 0.75 = 1) is drawn there at the sun's depth
 *    with the texture `sun_disc`, colour 0xff << 24 | ColorRSun / G / B, material 0xa0000003 (sorted, alpha blended,
 *    the points already on the screen with their depth).
 *  - The flare (0x479250 / 0x4797c0): every TimeShootRay seconds a segment from the camera to the sun is tested
 *    against the level (0x456260, query flags 0x1804: no instances, no CONSTR meshes, no meshes with flag 4); a
 *    clear line fades the flare in, a blocked one out, over FadeTime (states 0 hidden, 1 fading in, 3 shown, 2
 *    fading out; a change half way turns the timer round). While the sun is in front of the camera, four elements
 *    lie on the line from a point CamOffset beyond the near plane on the view's axis through the sun, at Dist1 ..
 *    Dist4 along it (Dist1 / Dist2 negated: before that point, i.e. on the far side of the screen's centre), and the
 *    fifth on the sun; each a square of half side vpW x Size<n> / 2 at the near plane (material 0xa0200005: sorted,
 *    additive, on the screen over everything), textures lens_flare_1, lens_flare_3, lens_flare_2, lens_flare_3,
 *    shine, colours (ColorR1, G1, B1), white, (ColorR3, G3, B3), white, white; alpha = the flare's alpha x the
 *    fade, where the flare's alpha (0 .. 255) falls linearly with the sun's distance from the view's centre
 *    (0x479538, sunmath.c); 0 hides the flare.
 *  - The 22 sliders of Settings\LENS_FLARE.ini (0x479b70: read at the address's creation, again with message 0x85;
 *    0x479e80 = sfxSlider: the value / 100, the colours / 1).
 * Rebuild only: the textures are looked up again at the map's start when they were missing at 0x69; "SUN$: ..." log
 * lines (the mark, the textures, the flare's state changes). In VR each eye's pass runs the address, so the flare's
 * timers run twice a frame there. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "mem.h"
#include "mod.h"
#include "tex.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dscene.h"
#include "collide.h"
#include "gmview.h"
#include "gmload.h"
#include "carsfx.h"
#include "sunflare.h"
#include "weather.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nsun.h"
#endif
#ifdef RC_NATIVE_RENDER
int natmoSunDrawn(void);            /* src\native\natmo.c */
#endif

void mtxGetPos(const float *m, float *out);         /* 0x40cbb0 */
float gmScreenAspect(void);                         /* 0x48f600 (gmrender.c) */

#define SUN_VIEWS 2                 /* 0x4a2a87: the count passed to 0x478bf0 */

typedef struct SUNDATA {            /* 0x22c bytes (0x478ea0); offsets of the original, the vertices are the rebuild's */
    int visible;                    /* +0x000 the disc is drawn in this pass (0x479070) */
    int on;                         /* +0x004 the level has the mark and VIDEO_Sun is on (0x478fd0) */
    float pos[3];                   /* +0x008 the mark's position */
    float view[3];                  /* +0x014 in camera space */
    float win[2];                   /* +0x020 on the near-plane window */
    float scr[2];                   /* +0x028 on the screen */
    RENDVERTEX disc[4];             /* +0x030 the disc's quad (4 x 0x50 bytes there) */
    TEXTURE *texDisc;               /* +0x174 sun_disc */
    int state;                      /* +0x178 the flare: 0 hidden, 1 fading in, 2 fading out, 3 shown */
    float timer;                    /* +0x17c the fade's time left */
    int clear;                      /* +0x180 the line to the sun was clear at the last test */
    float shoot;                    /* +0x184 the time to the next test */
    float elemView[5][3];           /* +0x188 the elements in camera space (the fifth: the sun) */
    float elemWin[5][2];            /* +0x1c4 on the near-plane window (the fifth: 0, 0) */
    float elemScr[5][2];            /* +0x1ec on the screen */
    unsigned char alpha;            /* +0x214 the flare's alpha */
    TEXTURE *tex[5];                /* +0x218 the elements' textures */
} SUNDATA;

/* the sliders (0x479b70) */
static float s_sizeSun;             /* 0x147c46c SizeSun / 100 */
static unsigned char s_sunRGB[3];   /* 0x147c470 ColorRSun / G / B */
static float s_timeShootRay;        /* 0x147c474 / 100 */
static float s_camOffset;           /* 0x147c478 / 100 */
static float s_dist[4];             /* 0x147c428 -Dist1, -Dist2, Dist3, Dist4 (/ 100) */
static float s_size[5];             /* 0x147c458 Size1 .. Size5 / 100 */
static unsigned char s_r[5], s_g[5], s_b[5];    /* 0x147c414 / 0x147c40c / 0x147c41c the elements' colours */
static float s_fadeTime;            /* 0x147c47c FadeTime / 100 */
static int s_logged[SUN_VIEWS];     /* rebuild only: the last logged flare state */
static double s_rayUs;              /* rebuild only: the last line test's time (RCCARSRE_SUNLOG) */
static float s_markPos[3];          /* (modern Night) the mark, for the moon (night.c) */
static int s_markOn;

#define SECT "LENS_FLARE"           /* 0x5649e0 */

/* @ 0x479e80 = sfxSlider (0x532580: the same steps)  a slider / div; with reload a missing key gives 1 / div */
static float slider(int reload, const char *key, float div)
{
    return sfxSlider(reload, SECT, key, 1, div);
}

/* @ 0x479b70  the sliders (reload: at the creation, 0x404310(3, "LENS_FLARE") first) */
static void sunSliders(int reload)
{
    int i;
    s_sizeSun = slider(reload, "SizeSun", 100.0f);
    s_sunRGB[0] = (unsigned char)(int)slider(reload, "ColorRSun", 1.0f);
    s_sunRGB[1] = (unsigned char)(int)slider(reload, "ColorGSun", 1.0f);
    s_sunRGB[2] = (unsigned char)(int)slider(reload, "ColorBSun", 1.0f);
    s_timeShootRay = slider(reload, "TimeShootRay", 100.0f);
    s_camOffset = slider(reload, "CamOffset", 100.0f);
    s_dist[0] = -slider(reload, "Dist1", 100.0f);
    s_dist[1] = -slider(reload, "Dist2", 100.0f);
    s_dist[2] = slider(reload, "Dist3", 100.0f);
    s_dist[3] = slider(reload, "Dist4", 100.0f);
    s_size[0] = slider(reload, "Size1", 100.0f);
    s_size[1] = slider(reload, "Size2", 100.0f);
    s_size[2] = slider(reload, "Size3", 100.0f);
    s_size[3] = slider(reload, "Size4", 100.0f);
    s_size[4] = slider(reload, "Size5", 100.0f);
    s_r[0] = (unsigned char)(int)slider(reload, "ColorR1", 1.0f);
    s_g[0] = (unsigned char)(int)slider(reload, "ColorG1", 1.0f);
    s_b[0] = (unsigned char)(int)slider(reload, "ColorB1", 1.0f);
    s_r[1] = s_g[1] = s_b[1] = 0xff;
    s_r[2] = (unsigned char)(int)slider(reload, "ColorR3", 1.0f);
    s_g[2] = (unsigned char)(int)slider(reload, "ColorG3", 1.0f);
    s_b[2] = (unsigned char)(int)slider(reload, "ColorB3", 1.0f);
    for (i = 3; i < 5; i++)
        s_r[i] = s_g[i] = s_b[i] = 0xff;
    s_fadeTime = slider(reload, "FadeTime", 100.0f);
}

/* @ 0x478ea0  GMP_CREATE: the address's record, the sliders, the disc's texture coordinates */
static int sunCreate(GMPADDR *self)
{
    SUNDATA *d;
    if (!self)
        return 0;
    d = (SUNDATA *)memCalloc(1, sizeof(SUNDATA));
    self->user = d;
    if (!d)
        return 0;
    sunSliders(1);
    d->on = 0;
    d->disc[0].u0 = 0.0f, d->disc[0].v0 = 0.0f;
    d->disc[1].u0 = 1.0f, d->disc[1].v0 = 0.0f;
    d->disc[2].u0 = 1.0f, d->disc[2].v0 = 1.0f;
    d->disc[3].u0 = 0.0f, d->disc[3].v0 = 1.0f;
    d->state = 0;
    d->clear = 0;
    d->shoot = 0.0f;
    return 1;
}

/* @ 0x478f60  GMP_INIT_APP: the textures */
static int sunTextures(SUNDATA *d)
{
    d->texDisc = texFind("sun_disc");
    d->tex[0] = texFind("lens_flare_1");
    d->tex[1] = texFind("lens_flare_3");
    d->tex[2] = texFind("lens_flare_2");
    d->tex[3] = texFind("lens_flare_3");
    d->tex[4] = texFind("shine");
    return 1;
}

/* @ 0x478fd0  GMP_INIT_MAP: the level model's MARK SUN_AF (the address's name), when VIDEO_Sun is not 0 */
static int sunMapInit(const GMMAP *map, SUNDATA *d, int nmb)
{
    MODOBJ *mark;
    int v;
    d->on = 0;
#ifdef RC_NATIVE_RENDER
    nsunLevel();                    /* (native renderer: the track's one sun, nsun.c) */
#endif
    if (cfgGetInt("VIDEO", "VIDEO_Sun", &v) && v == 0) {       /* 0x404770(0, "VIDEO", "VIDEO_Sun") */
        if (nmb == 0)
            logLevel(5, "SUN$: VIDEO_Sun is 0: no sun\n");
        return 1;
    }
    if (!map || !map->model || !(mark = modFindName(map->model, "SUN_AF", MOD_MARK, 0))) {
        if (nmb == 0)
            logLevel(5, "SUN$: the level has no SUN_AF mark: no sun\n");
#ifdef RC_NATIVE_RENDER
        if (map && nsunLevelDir(d->pos)) {      /* (native renderer: a sun without a mark, its place set in each view) */
            d->on = 1;
            s_markOn = 1;
            memset(s_markPos, 0, sizeof(s_markPos));
            if (!d->texDisc || !d->tex[0] || !d->tex[4])
                sunTextures(d);
        }
#endif
        return 1;
    }
    memcpy(d->pos, modMarkPos(mark), sizeof(d->pos));         /* mark + 0x90 */
    d->on = 1;
    memcpy(s_markPos, d->pos, sizeof(s_markPos));
    s_markOn = 1;
    if (!d->texDisc || !d->tex[0] || !d->tex[4])               /* (rebuild only: again, see the header) */
        sunTextures(d);
    if (nmb == 0)
        logLevel(5, "SUN$: SUN_AF at %.1f %.1f %.1f; textures sun_disc %s, lens_flare_1 / 2 / 3 %s / %s / %s, shine "
                 "%s\n", d->pos[0], d->pos[1], d->pos[2], d->texDisc ? "ok" : "MISSING", d->tex[0] ? "ok" : "MISSING",
                 d->tex[2] ? "ok" : "MISSING", d->tex[1] ? "ok" : "MISSING", d->tex[4] ? "ok" : "MISSING");
    return 1;
}

/* @ 0x479070  the disc in this view: the mark in camera space, projected when it is in front of the near plane */
static void sunDisc(SUNDATA *d, R3D_CAMERA *cam)
{
    float x, y, hw, hh;
    unsigned c;
    int i;
    d->visible = 0;
    if (!d->on)
        return;
    camPointToView(cam, d->pos, d->view);                       /* 0x406680 */
    if (!(cam->zn <= d->view[2]))
        return;
    camViewToWin(cam, d->view, d->win);                         /* 0x406f20 */
    sunWinToScreen(cam, d->scr, d->win);                        /* 0x479b20 */
    x = d->scr[0];
    y = d->scr[1];
    hw = (float)((double)cam->vpW * (double)s_sizeSun * 0.5);
    hh = (float)((double)cam->vpW * (double)s_sizeSun * 0.5 / ((double)gmScreenAspect() * 0.75));
    d->disc[0].x = x - hw, d->disc[0].y = y - hh;
    d->disc[1].x = x + hw, d->disc[1].y = y - hh;
    d->disc[2].x = x + hw, d->disc[2].y = y + hh;
    d->disc[3].x = x - hw, d->disc[3].y = y + hh;
    c = 0xff000000u | (unsigned)s_sunRGB[0] << 16 | (unsigned)s_sunRGB[1] << 8 | s_sunRGB[2];
    for (i = 0; i < 4; i++) {
        d->disc[i].z = d->view[2];
        d->disc[i].color = c;
    }
    d->visible = 1;
}

/* @ 0x4791e0  the disc drawn: material 0xa0000003 with sun_disc (0x4570a0, then 0x45b300) */
static void sunDiscDraw(R3D_CAMERA *cam, SUNDATA *d)
{
    RENDMAT m;
    if (!d->visible)
        return;
    memset(&m, 0, sizeof(m));
    m.flags = 0xa0000003u;
    m.modern = REND_MOD_CUTDEPTH;   /* (modern AlphaCutout: the solid texels of foliage and fences in front hide the
                                     * disc, as the original's opaque level does; without it the disc showed through
                                     * them - "the sun shines through the level", a PS2 level's fence, 2026-12-10) */
    m.nLayers = 1;
    m.layer[0] = d->texDisc;
    m.slot[0] = 0;
    rendSetState(&m);
    rendPolyWorld(cam, 4, d->disc, 0, &m);
}

/* @ 0x479250  the flare's state and its elements' places in this view */
static void sunFlare(SUNDATA *d, R3D_CAMERA *cam, int nmb)
{
    float eye[3], off, p0[3], dir[3], len;
    int i;
    if (!d->on) {
        d->state = 0;
        return;
    }
    mtxGetPos(cam->world, eye);                                 /* 0x40cbb0 */
    d->shoot -= g_gmp.dt;
    if (d->shoot < 0.0f) {                                      /* every TimeShootRay s: the line to the sun */
        d->shoot = s_timeShootRay;
        int64_t t0 = platCounter();
        d->clear = collSegmentClear(g_scene, eye, d->pos, 0x1804, NULL);   /* 0x456260 */
        s_rayUs = (double)(platCounter() - t0) * 1e6 / (double)platCounterFreq();   /* (rebuild only: the log) */
    }
    if (!d->clear) {
        switch (d->state) {
        case 0:
            return;
        case 1:                     /* fading in: fade out from where it got to */
            d->state = 2;
            d->timer = s_fadeTime - d->timer;
            break;
        case 2:
            d->timer -= g_gmp.dt;
            if (d->timer < 0.0f)
                d->state = 0;
            break;
        case 3:
            d->state = 2;
            d->timer = s_fadeTime;
            break;
        }
    } else if (d->state == 0) {
        d->state = 1;
        d->timer = s_fadeTime;
    } else if (d->state == 1) {
        d->timer -= g_gmp.dt;
        if (d->timer < 0.0f)
            d->state = 3;
    } else if (d->state == 2) {     /* fading out: fade in from where it got to */
        d->state = 1;
        d->timer = s_fadeTime - d->timer;
    }
    if (cam->zn <= d->view[2]) {
        off = cam->nearZ + s_camOffset;
        p0[0] = 0.0f * off;                                     /* 0x55e9b0 (0, 0, 1) */
        p0[1] = 0.0f * off;
        p0[2] = 1.0f * off;
        dir[0] = d->view[0] - p0[0];
        dir[1] = d->view[1] - p0[1];
        dir[2] = d->view[2] - p0[2];
        len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (1e-06f <= len) {
            if (1e-06f <= fabsf(len - 1.0f)) {
                len = 1.0f / len;
                dir[0] *= len, dir[1] *= len, dir[2] *= len;
            }
            for (i = 0; i < 4; i++) {
                d->elemView[i][0] = s_dist[i] * dir[0] + p0[0];
                d->elemView[i][1] = dir[1] * s_dist[i] + p0[1];
                d->elemView[i][2] = dir[2] * s_dist[i] + p0[2];
                camViewToWin(cam, d->elemView[i], d->elemWin[i]);
                sunWinToScreen(cam, d->elemScr[i], d->elemWin[i]);
            }
            memcpy(d->elemView[4], d->view, sizeof(d->view));
            d->elemWin[4][0] = d->elemWin[4][1] = 0.0f;         /* 0x70c9a8 */
            d->elemScr[4][0] = d->scr[0];
            d->elemScr[4][1] = d->scr[1];
            d->alpha = (unsigned char)sunFlareAlpha(cam, d->scr, s_sizeSun);   /* 0x479538 */
            if ((float)d->alpha < 1e-06f)
                d->state = 0;
            if (d->state != s_logged[nmb] && (d->state == 0 || d->state == 3)) {    /* (rebuild only: the log) */
                s_logged[nmb] = d->state;
                logLevel(5, "SUN$: view %i: the flare %s (sun on the screen at %.0f %.0f, alpha %u)\n", nmb,
                         d->state ? "shown" : "hidden", d->scr[0], d->scr[1], d->alpha);
            }
            return;
        }
    }
    d->state = 0;
}

/* @ 0x4799a0  an element: a square of half side vpW x size / 2 about xy at the near plane, material 0xa0200005 */
static void flareQuad(R3D_CAMERA *cam, TEXTURE *tex, const float *xy, float size, unsigned color)
{
    RENDVERTEX v[4];
    RENDMAT m;
    float h = cam->vpW * size * 0.5f, z = cam->zn + 1e-06f;
    int i;
    memset(v, 0, sizeof(v));
    v[0].x = xy[0] - h, v[0].y = xy[1] - h, v[0].u0 = 0.0f, v[0].v0 = 0.0f;
    v[1].x = h + xy[0], v[1].y = xy[1] - h, v[1].u0 = 1.0f, v[1].v0 = 0.0f;
    v[2].x = h + xy[0], v[2].y = h + xy[1], v[2].u0 = 1.0f, v[2].v0 = 1.0f;
    v[3].x = xy[0] - h, v[3].y = h + xy[1], v[3].u0 = 0.0f, v[3].v0 = 1.0f;
    for (i = 0; i < 4; i++) {
        v[i].z = z;
        v[i].color = color;
    }
    memset(&m, 0, sizeof(m));
    m.flags = 0xa0200005u;
    m.nLayers = 1;
    m.layer[0] = tex;
    rendSetState(&m);
    rendPolyWorld(cam, 4, v, 0, &m);
}

/* @ 0x4797c0  the five elements, alpha = the flare's alpha x the fade, while the state is 1, 2 or 3 */
static void sunFlareDraw(R3D_CAMERA *cam, SUNDATA *d)
{
    float fade;
    int i;
    if (d->state != 1 && d->state != 2 && d->state != 3)
        return;
    fade = sunFlareFade(d->state, d->timer, s_fadeTime);
    {   /* rebuild only, a test aid: RCCARSRE_SUNLOG=1 logs the flare once a second (state, alpha, fade, the
         * elements' places and half sizes on the screen) */
        static int on = -1;
        static double last;
        if (on < 0)
            on = getenv("RCCARSRE_SUNLOG") != NULL;
        if (on && platTicksMs() * 0.001 - last >= 1.0) {
            last = platTicksMs() * 0.001;
            logLevel(5, "SUN$: flare state %i alpha %u fade %.2f; disc at %.0f %.0f (depth %.1f); elements %.0f %.0f "
                     "(%.0f), %.0f %.0f (%.0f), %.0f %.0f (%.0f), %.0f %.0f (%.0f), %.0f %.0f (%.0f); viewport %.0f x "
                     "%.0f; the last line test %.1f us\n", d->state, d->alpha, fade, d->scr[0], d->scr[1], d->view[2], d->elemScr[0][0],
                     d->elemScr[0][1], cam->vpW * s_size[0] * 0.5f, d->elemScr[1][0], d->elemScr[1][1],
                     cam->vpW * s_size[1] * 0.5f, d->elemScr[2][0], d->elemScr[2][1], cam->vpW * s_size[2] * 0.5f,
                     d->elemScr[3][0], d->elemScr[3][1], cam->vpW * s_size[3] * 0.5f, d->elemScr[4][0],
                     d->elemScr[4][1], cam->vpW * s_size[4] * 0.5f, cam->vpW, cam->vpH, s_rayUs);
        }
    }
    for (i = 0; i < 5; i++) {
        unsigned a = (unsigned)(unsigned char)(int)((float)d->alpha * fade);
        flareQuad(cam, d->tex[i], d->elemScr[i], s_size[i],
                  a << 24 | (unsigned)s_r[i] << 16 | (unsigned)s_g[i] << 8 | s_b[i]);
    }
}

/* @ 0x478cd0  'SUN$' */
static int sunProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    SUNDATA *d = (SUNDATA *)user;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 100:
    case 0x6a:
        return 1;
    case GMP_CREATE:
        return sunCreate(self);
    case GMP_DESTROY:               /* 0x478f30 */
        if (self && self->user) {
            memFree(self->user);
            self->user = NULL;
        }
        return 1;
    case 0x68:                      /* a view's pass: the address of that view */
        if (d && param && ((GMVIEW *)param)->index == (self ? self->nmb : 0) &&
            !weatherOvercast() && !weatherNight()) {    /* (modern Weather: no sun in rain, storm, fog; the night's
                                                         * moon is night.c's) */
            R3D_CAMERA *cam = (R3D_CAMERA *)param;
#ifdef RC_NATIVE_RENDER
            if (d->on) {            /* (native renderer: the disc, the flare and its line test at the track's one sun) */
                float eye[3];
                mtxGetPos(cam->world, eye);
                if (!nsunPlace(eye, d->pos))
                    memcpy(d->pos, s_markPos, sizeof(d->pos));
            }
#endif
            sunDisc(d, cam);
#ifdef RC_NATIVE_RENDER
            if (!natmoSunDrawn())       /* (native renderer Sky: the sun is on the dome, natmo.c) */
#endif
                sunDiscDraw(cam, d);
            sunFlare(d, cam, self && self->nmb >= 0 && self->nmb < SUN_VIEWS ? self->nmb : 0);
            sunFlareDraw(cam, d);
        }
        return 1;
    case 0x6d:
    case 0x6e:
    case 0x7d:
    case 0x80:
        return 1;
    case 0x85:                      /* the sliders again */
        sunSliders(0);
        return 1;
    case GMP_INIT_APP:
        return d ? sunTextures(d) : 1;
    case GMP_INIT_MAP:
        return d ? sunMapInit((const GMMAP *)param, d, self ? self->nmb : 0) : 1;
    case GMP_TERM_MAP:              /* 0x479050 */
        if (d)
            d->on = 0;
        s_markOn = 0;
        return 1;
    }
    return 0;
}

/* (modern Night) the level's sun mark and the disc's size (SizeSun / 100): 0 none */
int sunMark(float pos[3], float *size)
{
    if (!s_markOn)
        return 0;
    memcpy(pos, s_markPos, sizeof(s_markPos));
    *size = s_sizeSun;
    return 1;
}

/* (native renderer Sky) the disc's colour (the sliders) */
void sunDiscColor(float rgb[3])
{
    int k;
    for (k = 0; k < 3; k++)
        rgb[k] = (float)s_sunRGB[k] / 255.0f;
}

/* @ 0x478bf0  game event 0xb (0x4a2a99): 'SUN$' for each of the two views, flags 1, priority 0x51 (the name
 * "SUN_AF" is the mark's) */
int sunCreateAddress(void)
{
    int i;
    for (i = 0; i < SUN_VIEWS; i++)
        if (!gmpCreateAddress(GMP_FOURCC('S', 'U', 'N', '$'), i, GMPA_CLASS_TICK, sunProc, NULL, 0x51))
            return 0;
    return 1;
}
