/* The race screen's map (GMR_MapRacer, class '&MPR', addresses 0x2716 / 0x2717; handler 0x4b77e0, draw 0x4b7a20,
 * 0x4b79e0 - 0x4b8a50; shown with the config value Cockpit / ShowMap).
 * A track has a picture `trackmap_<n>` (512 x 512, Textures: the level from above with the track's line and its
 * direction arrows painted in) and, in the exe, three reference points given both in the world (x, z; 0x56c6d0)
 * and on the picture (u, v; 0x56c7c0), which make the affine map world -> picture (0x4b8610) and back (0x4b87d0),
 * plus each checkpoint's place on the picture (0x56c8b0). The widget shows the window of the picture around the
 * viewed car (167 texels across, an octagon of three quads): the picture scrolls with the car and does not turn.
 * Over it: a mark (`map_cp`, right half, additive) on each checkpoint in the window with the alpha of the
 * checkpoint's marker ('A_CP' 0x25c: the next one blinks; at most 200), an arrow (`map_arrow`, right half) for
 * every other car in the window, turned to its heading, and the viewed car's arrow (left half) in the middle;
 * marks fade out towards the window's edge. The handler then draws the panel's frame (0x4acc30 kind 1).
 * The rectangle comes from the sliders `Map` mapPosX_0 / mapPosY_0 (pixels of the 800 x 600 layout) with the size
 * 0x56eff8 (0x4ca8d0). The split screen (modes 9 / 10): the second widget 0x2717 (mapPosX_1 / mapPosY_1, drawn only
 * in those modes) shows view 1's car and checkpoints.
 *
 * The followed object (viewedMatrix): the view's owner, the player's focused object, the active car. Interim: the
 * hidden cars' test (object flags & 2) is not rebuilt; the checkpoint alpha is asked by a call (cpMarkQuery), not
 * by the message 0x25c; the layout is read at the widget's creation and at the map's start (the original: by the
 * race screen, 0x4ca8d0). The third test of 0x4b8610's guard compares the first world point with the picture's
 * pointer (a slip in the original) and is left out.
 * Modern: the marks' pixel sizes (40 x 40, 24 x 32) times UiScale. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "tex.h"
#include "rend.h"
#include "rhw.h"
#include "geom.h"
#include "settings.h"
#include "players.h"
#include "racers.h"
#include "racelogic.h"
#include "modern.h"
#include "luafx.h"
#include "luamode.h"
#include "modtracks.h"
#include "mod.h"
#include "gmview.h"
#include "r3dscene.h"

#define GMR_MPR GMP_FOURCC('&', 'M', 'P', 'R')
#define PX(v) ((v) * g_modern.uiScale)

GMPADDR *g_mapRacer;                /* 0x149afcc '&MPR' 0x2716 */

static TEXTURE *s_texArrow;         /* 0x149ebc4 map_arrow */
static TEXTURE *s_texCp;            /* 0x149ebc8 map_cp */
static TEXTURE *s_texMap;           /* 0x149ebc0 trackmap_<n> */
static float s_world[6];            /* 0x149eba8 three points x, z */
static float s_pic[6];              /* 0x149eb90 the same points on the picture, u, v */
static float s_pos[2][2] = {{0.775f, 0.13166667f}, {0.775f, 0.63166667f}};    /* 0x56eff0 / 0x56f000 */
static const float s_size[2] = {0.2075f, 0.27666667f}; /* 0x56eff8 (0x56f008 the second's, the same) */
GMPADDR *g_mapRacer2;               /* 0x149afd0 '&MPR' 0x2717 */
static int s_logged;                /* rebuild only */

static const float s_trackWorld[10][6] = {     /* 0x56c6d0 */
    {-18.323f, -10.8970003f, -28.0279999f, 23.0160007f, -0.00200000009f, -9.41699982f},
    {-4.72900009f, -29.4020004f, -57.2550011f, -27.6520004f, 7.8579998f, 23.7479992f},
    {56.9939995f, -67.2720032f, -48.362999f, 11.0979996f, -37.4720001f, -37.0900002f},
    {19.0510006f, -72.2939987f, -36.9780006f, -36.6100006f, 64.6940002f, 23.4939995f},
    {-27.2290001f, 11.0270004f, 33.1279984f, 38.5859985f, 14.5059996f, -49.8190002f},
    {-16.7590008f, 39.2830009f, -79.6679993f, -14.8280001f, 18.3920002f, 11.4519997f},
    {-72.8889999f, -34.0999985f, -63.0470009f, 42.4109993f, 12.7049999f, 32.6669998f},
    {-48.9630013f, 15.0019999f, 37.4440002f, 13.4230003f, 43.375f, -59.480999f},
    {-23.3120003f, 41.3149986f, 36.8979988f, 30.0049992f, -25.3689995f, -41.3380013f},
    {41.9319992f, -56.7579994f, -80.3470001f, 12.0270004f, 4.38399982f, 54.5110016f}};
static const float s_trackPic[10][6] = {       /* 0x56c7c0 */
    {0.41015625f, 0.4921875f, 0.244140625f, 0.556640625f, 0.45703125f, 0.57421875f},
    {0.439453125f, 0.3515625f, 0.287109375f, 0.55078125f, 0.669921875f, 0.4609375f},
    {0.14453125f, 0.43359375f, 0.765625f, 0.4453125f, 0.59375f, 0.59375f},
    {0.212890625f, 0.3828125f, 0.30078125f, 0.68359375f, 0.6875f, 0.2734375f},
    {0.3203125f, 0.3671875f, 0.298828125f, 0.7421875f, 0.736328125f, 0.458984375f},
    {0.541015625f, 0.638671875f, 0.171875f, 0.619140625f, 0.5859375f, 0.43359375f},
    {0.14453125f, 0.53515625f, 0.4453125f, 0.73828125f, 0.650390625f, 0.435546875f},
    {0.177734375f, 0.603515625f, 0.703125f, 0.5859375f, 0.724609375f, 0.1484375f},
    {0.69921875f, 0.630859375f, 0.72265625f, 0.306640625f, 0.271484375f, 0.53125f},
    {0.447265625f, 0.77734375f, 0.7265625f, 0.166015625f, 0.306640625f, 0.275390625f}};
static const float s_trackCp[10][8][2] = {     /* 0x56c8b0 the checkpoints on the picture */
    {{0.6171875f, 0.416015625f}, {0.33984375f, 0.666015625f}, {0.32421875f, 0.544921875f}, {0.5078125f, 0.19921875f}},
    {{0.537109375f, 0.216796875f}, {0.267578125f, 0.779296875f}, {0.42578125f, 0.56640625f},
     {0.673828125f, 0.4921875f}},
    {{0.556640625f, 0.662109375f}, {0.603515625f, 0.662109375f}, {0.703125f, 0.33203125f},
     {0.49609375f, 0.361328125f}, {0.15234375f, 0.470703125f}},
    {{0.5390625f, 0.47265625f}, {0.673828125f, 0.25390625f}, {0.443359375f, 0.447265625f}, {0.19921875f, 0.359375f},
     {0.28125f, 0.72265625f}},
    {{0.3515625f, 0.513671875f}, {0.419921875f, 0.2421875f}, {0.333984375f, 0.4609375f}, {0.451171875f, 0.63671875f},
     {0.734375f, 0.455078125f}, {0.62109375f, 0.1640625f}},
    {{0.73046875f, 0.20703125f}, {0.21484375f, 0.517578125f}, {0.396484375f, 0.6875f}, {0.712890625f, 0.36328125f}},
    {{0.20703125f, 0.58203125f}, {0.3828125f, 0.662109375f}, {0.533203125f, 0.373046875f},
     {0.763671875f, 0.27734375f}, {0.48046875f, 0.580078125f}},
    {{0.607421875f, 0.20703125f}, {0.50390625f, 0.37109375f}, {0.60546875f, 0.5078125f}, {0.5703125f, 0.55859375f},
     {0.37109375f, 0.5234375f}, {0.330078125f, 0.6171875f}, {0.68359375f, 0.486328125f}},
    {{0.72265625f, 0.6015625f}, {0.423828125f, 0.541015625f}, {0.15234375f, 0.650390625f},
     {0.509765625f, 0.447265625f}, {0.740234375f, 0.232421875f}},
    {{0.263671875f, 0.607421875f}, {0.259765625f, 0.33984375f}, {0.724609375f, 0.154296875f},
     {0.58203125f, 0.521484375f}, {0.408203125f, 0.779296875f}}};
/* the window's eight corners in fractions of the widget (0x56dec8): three quads 0 1 3 2, 2 3 5 4, 4 5 7 6 */
static const float s_corner[8][2] = {{0.13173653f, 0.02994012f}, {0.8742515f, 0.02994012f},
                                     {0.04191617f, 0.11377245f}, {0.95808381f, 0.11377245f},
                                     {0.04191617f, 0.88023955f}, {0.95808381f, 0.88023955f},
                                     {0.10778443f, 0.95209581f}, {0.88622755f, 0.95209581f}};
static const float s_uvArrow[3][4] = {{0.0f, 0.0f, 0.5f, 1.0f}, {0.5f, 0.0f, 1.0f, 1.0f},
                                      {0.5f, 0.0f, 1.0f, 1.0f}};       /* 0x56df08 */
static const float s_uvCp[3][4] = {{0.0f, 0.0f, 0.5f, 1.0f}, {0.5f, 0.0f, 1.0f, 1.0f},
                                   {0.5f, 0.0f, 1.0f, 1.0f}};          /* 0x56df40 */

/* @ 0x410430  d = a e1 + b e2 */
static void solve2(const float *e1, const float *e2, const float *d, float *a, float *b)
{
    float det = e1[0] * e2[1] - e1[1] * e2[0];
    *a = (d[0] * e2[1] - e2[0] * d[1]) / det;
    *b = (e1[0] * d[1] - e1[1] * d[0]) / det;
}

/* @ 0x4b8610  a world point (x, z) on the picture; 0 when the reference points coincide */
static int mapFromWorld(const float *p, float *uv)
{
    float d[2], e1[2], e2[2], a, b;
    if (!((fabsf(s_world[0] - s_world[2]) >= 1e-06f || fabsf(s_world[1] - s_world[3]) >= 1e-06f) &&
          (fabsf(s_world[0] - s_world[4]) >= 1e-06f || fabsf(s_world[1] - s_world[5]) >= 1e-06f)))
        return 0;
    d[0] = p[0] - s_world[0];
    d[1] = p[1] - s_world[1];
    e1[0] = s_world[2] - s_world[0];
    e1[1] = s_world[3] - s_world[1];
    e2[0] = s_world[4] - s_world[0];
    e2[1] = s_world[5] - s_world[1];
    solve2(e1, e2, d, &a, &b);
    uv[0] = s_pic[0] + (s_pic[4] - s_pic[0]) * b + (s_pic[2] - s_pic[0]) * a;
    uv[1] = (s_pic[5] - s_pic[1]) * b + (s_pic[3] - s_pic[1]) * a + s_pic[1];
    return 1;
}

/* @ 0x4b87d0  a point of the picture in the world (x, z) */
static void mapToWorld(const float *uv, float *p)
{
    float d[2], e1[2], e2[2], a, b;
    d[0] = uv[0] - s_pic[0];
    d[1] = uv[1] - s_pic[1];
    e1[0] = s_pic[2] - s_pic[0];
    e1[1] = s_pic[3] - s_pic[1];
    e2[0] = s_pic[4] - s_pic[0];
    e2[1] = s_pic[5] - s_pic[1];
    solve2(e1, e2, d, &a, &b);
    p[0] = s_world[0] + (s_world[4] - s_world[0]) * b + (s_world[2] - s_world[0]) * a;
    p[1] = (s_world[3] - s_world[1]) * a + (s_world[5] - s_world[1]) * b + s_world[1];
}

static void mapVertex(RENDVERTEX *v, float x, float y, float tu, float tv, unsigned color)
{
    memset(v, 0, sizeof(*v));
    v->x = x;
    v->y = y;
    v->color = color;
    v->u0 = tu;
    v->v0 = tv;
}

static void mapMaterial(RENDMAT *m, TEXTURE *tex, unsigned flags)
{
    memset(m, 0, sizeof(*m));
    m->flags = flags;
    m->nLayers = 1;
    m->layer[0] = tex;
    m->slot[0] = 0;
}

/* @ 0x4b88d0 / 0x4b8a50  a quad of the window: the corners a b c d of the widget, the picture at the car's place
 * plus each corner's offset */
static void mapQuad(const float *rect, const float *uv, float (*off)[2], int a, int b, int c, int d)
{
    const int k[4] = {a, b, c, d};
    RENDVERTEX v[4];
    RENDMAT m;
    int i;
    for (i = 0; i < 4; i++)
        mapVertex(&v[i], (float)g_screenW * ((rect[2] - rect[0]) * s_corner[k[i]][0] + rect[0]),
                  (float)g_screenH * ((rect[3] - rect[1]) * s_corner[k[i]][1] + rect[1]),
                  off[k[i]][0] + uv[0], off[k[i]][1] + uv[1], 0xffffffffu);
    mapMaterial(&m, s_texMap, 0x200003);
    rendSetState(&m);
    rendPoly(4, v, NULL);
}

/* the part 0x4b7d40 and 0x4b8120 share: a picture point against the window around the car: 0 outside `outer` of
 * the half window; *fade = 1 inside `inner` of it, falling to 0 at `outer`; *pos = its place on the screen
 * (fractions) */
static int mapPlace(const float *q, const float *rect, const float *uv, float (*off)[2], float outer, float inner,
                    float *fade, float *pos)
{
    float hw = off[5][0], hh = off[7][1], du = fabsf(q[0] - uv[0]), dv = fabsf(q[1] - uv[1]), lo, span, fx, fy,
          f = 1.0f;
    int xOver, yOver;
    if (!(du < hw * outer) || !(dv < hh * outer))
        return 0;
    xOver = hw * inner < du;
    yOver = hh * inner < dv;
    if (xOver || yOver) {
        float a = hw * outer - du, b = hh * outer - dv;
        if (xOver && (!yOver || a < b))
            f = a / (hw * outer - hw * inner);
        else
            f = b / (hh * outer - hh * inner);
        if (f < 0.0f)
            f = 0.0f;
        else if (f > 1.0f)
            f = 1.0f;
    }
    *fade = f;
    lo = uv[0] - off[5][0];
    span = (uv[0] + off[5][0]) - lo;
    if (fabsf(span) >= 1e-06f)
        fx = ((s_corner[5][0] - s_corner[4][0]) * (q[0] - lo)) / span + s_corner[4][0];
    else
        fx = 0.0f;
    lo = uv[1] - off[6][1];
    span = (off[6][1] + uv[1]) - lo;
    if (fabsf(span) >= 1e-06f)
        fy = ((s_corner[6][1] - s_corner[0][1]) * (q[1] - lo)) / span + s_corner[0][1];
    else
        fy = 0.0f;
    pos[0] = (rect[2] - rect[0]) * fx + rect[0];
    pos[1] = fy * (rect[3] - rect[1]) + rect[1];
    return 1;
}

/* @ 0x4b7fd0  a checkpoint's mark: 40 x 40 pixels about pos, `map_cp`, additive */
static void mapCpQuad(const float *pos, int kind, unsigned color)
{
    const float *t = s_uvCp[kind];
    RENDVERTEX v[4];
    RENDMAT m;
    float x0 = (float)g_screenW * pos[0] - PX(20.0f), y0 = (float)g_screenH * pos[1] - PX(20.0f);
    float x1 = PX(40.0f) + x0, y1 = PX(40.0f) + y0;
    mapVertex(&v[0], x0, y0, t[0], t[1], color);
    mapVertex(&v[1], x1, y0, t[2], t[1], color);
    mapVertex(&v[2], x1, y1, t[2], t[3], color);
    mapVertex(&v[3], x0, y1, t[0], t[3], color);
    mapMaterial(&m, s_texCp, 0x200005);
    rendSetState(&m);
    rendPoly(4, v, NULL);
}

/* @ 0x4b7d40  a checkpoint (its place on the picture) when it is within 0.875 of the half window; faded beyond
 * 0.75 */
static void mapCpMark(const float *q, int kind, const float *rect, const float *uv, float (*off)[2], unsigned color)
{
    float fade, pos[2];
    if (!mapPlace(q, rect, uv, off, 0.875f, 0.75f, &fade, pos))
        return;
    if (fade < 1.0f)
        color = (unsigned)(int)((float)(color >> 24) * 0.003921569f * fade * 255.0f) << 24 | (color & 0xffffff);
    mapCpQuad(pos, kind, color);
}

/* @ 0x4b83a0  an arrow of 24 x 32 pixels about pos, turned by the angle from the picture's "up" (taken into the
 * world, 0x4b85c0) to the direction dir (x, z) (0x4105a0 -> 0x410150), `map_arrow` */
static void mapArrow(const float *pos, const float *dir, int kind, unsigned color)
{
    static const float zero[2] = {0.0f, 0.0f}, up[2] = {0.0f, -1.0f};      /* 0x70c9a8, 0x55ea38 */
    const float *t = s_uvArrow[kind];
    float p[4][2], w0[2], w1[2], a3[3], b3[3], m[9], rad, c, s, hw = PX(12.0f), hh = PX(16.0f);
    RENDVERTEX v[4];
    RENDMAT mat;
    int i, j;
    p[0][0] = -hw, p[0][1] = -hh;
    p[1][0] = hw, p[1][1] = -hh;
    p[2][0] = hw, p[2][1] = hh;
    p[3][0] = -hw, p[3][1] = hh;
    mapToWorld(zero, w0);
    mapToWorld(up, w1);
    a3[0] = w1[0] - w0[0], a3[1] = 0.0f, a3[2] = w1[1] - w0[1];
    b3[0] = dir[0], b3[1] = 0.0f, b3[2] = dir[1];
    rad = (float)vecYawAngle(a3, b3) * 0.017453292f;
    for (i = 0; i < 9; i++)             /* 0x408bd0 */
        m[i] = 0.0f;
    c = cosf(rad);
    s = sinf(rad);
    m[8] = 1.0f;
    m[0] = c;
    m[1] = -s;
    m[3] = s;
    m[4] = c;
    for (i = 0; i < 4; i++) {
        float o[2];
        for (j = 0; j < 2; j++)
            o[j] = m[6 + j] + (m[j] * p[i][0] + m[j + 3] * p[i][1]);
        mapVertex(&v[i], (float)g_screenW * pos[0] + o[0], (float)g_screenH * pos[1] + o[1],
                  i == 0 || i == 3 ? t[0] : t[2], i < 2 ? t[1] : t[3], color);
    }
    mapMaterial(&mat, s_texArrow, 0x200003);
    rendSetState(&mat);
    rendPoly(4, v, NULL);
}

/* @ 0x4b8120  another car (world x, z and heading) when it is within 0.8333 of the half window; faded beyond
 * 0.6667 */
static void mapCarMark(const float *world, const float *dir, int kind, const float *rect, const float *uv,
                       float (*off)[2], unsigned color)
{
    float q[2], fade, pos[2];
    mapFromWorld(world, q);
    if (!mapPlace(q, rect, uv, off, 0.8333333f, 0.6666667f, &fade, pos))
        return;
    if (fade < 1.0f)
        color = (color & 0xffffff) | (unsigned)(int)(fade * 255.0f) << 24;
    mapArrow(pos, dir, kind, color);
}

/* the instance of a game object's address: a car's (racers.c), else the user data of an address with flag 8 that
 * is an instance ('GMPS' + 0xc & 8, + 0x1c) */
static R3DINST *addrInst(GMPADDR *a)
{
    R3DINST *i;
    if (!a)
        return NULL;
    if ((i = racersInstOf(a)) != NULL)
        return i;
    return (a->flags & 8) && a->user && ((R3DINST *)a->user)->magic == MOD_FOURCC('S', 'N', 'I', 'A') ?
           (R3DINST *)a->user : NULL;
}

/* 0x4b7a20's object (its + 0xf8 matrix): the owner of the view (0x487300 -> 0x487370) when it has an instance, else
 * the player's focused object (0x487050: focus slot 4 + view), else the player's active car (0x4870c0) */
static const float *viewedMatrix(int view)
{
    R3DINST *in = addrInst(viewGetOwner(viewGet(view), NULL));
    const RACECAR *car;
    if (!in)
        in = addrInst(gmpGetFocus(view + 4));
    if (in)
        return in->matrix;
    car = racersPlayerCar(view);
    return car ? car->matrix : NULL;
}

/* @ 0x4b7a20  the map of the widget's view (0x2716 view 0, 0x2717 view 1) in its rectangle */
static void mapDraw(const float *rect, int view)
{
    const float *ownM = viewedMatrix(view);
    float w[2], uv[2], off[8][2], d[2], pos[2], fwd[3];
    int i, n, track = gsGetTrack();
    if (!s_texMap || !ownM)
        return;
    w[0] = ownM[12];
    w[1] = ownM[14];
    if (!mapFromWorld(w, uv))
        return;
    for (i = 0; i < 8; i++) {
        off[i][0] = (s_corner[i][0] * 167.0f - 83.5f) * 0.001953125f;
        off[i][1] = (s_corner[i][1] * 167.0f - 83.5f) * 0.001953125f;
    }
    mapQuad(rect, uv, off, 0, 1, 3, 2);
    mapQuad(rect, uv, off, 2, 3, 5, 4);
    mapQuad(rect, uv, off, 4, 5, 7, 6);
    n = raceCpCount();
    for (i = 0; i < n && (i < 8 || track >= 10); i++) {
        int a;
        float cpUv[2], cpPos[3], cpW[2];
        if (track < 0 || (track >= 10 && !modTrackValid(track)))       /* 0x4a9db0 */
            continue;
        if (track >= 10) {          /* (modern: an added track's checkpoints on its map from their places) */
            if (!raceCpGet(i, cpPos, NULL))
                continue;
            cpW[0] = cpPos[0], cpW[1] = cpPos[2];
            if (!mapFromWorld(cpW, cpUv))
                continue;
        } else
            cpUv[0] = s_trackCp[track][i][0], cpUv[1] = s_trackCp[track][i][1];
        a = cpMarkQuery(i, view) & 0xff;    /* 'A_CP' 0x25c {checkpoint, view} */
        if (a != 0) {
            if (a >= 200)
                a = 200;
            mapCpMark(cpUv, 2, rect, uv, off, (unsigned)a << 24 | 0xffffff);
        }
    }
    n = racersCarCount();                   /* 0x4f3360 */
    for (i = 0; i < n; i++) {
        const RACECAR *car = racersCar(i);
        if (!car || car->matrix == ownM)    /* (the followed object itself) */
            continue;
        mtxGetAxisZ(car->matrix, fwd);
        d[0] = fwd[0];
        d[1] = fwd[2];
        w[0] = car->matrix[12];
        w[1] = car->matrix[14];
        mapCarMark(w, d, 2, rect, uv, off, 0xffffffffu);
    }
    pos[0] = (rect[2] + rect[0]) * 0.5f;
    pos[1] = (rect[3] + rect[1]) * 0.5f;
    mtxGetAxisZ(ownM, fwd);
    d[0] = fwd[0];
    d[1] = fwd[2];
    mapArrow(pos, d, 0, 0xffffffffu);
    if (!s_logged) {                        /* rebuild only */
        s_logged = 1;
        logLevel(5, "MAP: drawn: track %i, car at %.2f %.2f -> picture %.4f %.4f\n", track + 1, ownM[12],
                 ownM[14], uv[0], uv[1]);
    }
}

/* @ 0x4ca8d0 (the widgets' part)  the rectangle: the sliders `Map` mapPosX_0 / mapPosY_0 (0x2716), mapPosX_1 /
 * mapPosY_1 (0x2717) */
static void mapLayout(GMPADDR *self)
{
    float r[4];
    int x, y, k = self && self->nmb == 0x2717;
    if (setGetInt("Map", k ? "mapPosX_1" : "mapPosX_0", &x) && setGetInt("Map", k ? "mapPosY_1" : "mapPosY_0", &y)) {
        s_pos[k][0] = (float)((double)(unsigned)x * 0.00125f);
        s_pos[k][1] = (float)((double)(unsigned)y * 0.0016666667f);
    }
    r[0] = s_pos[k][0];
    r[1] = s_pos[k][1];
    r[2] = s_size[0] + s_pos[k][0];
    r[3] = s_size[1] + s_pos[k][1];
    gmpSetRect(self, r);
}

/* @ 0x4b79e0 / 0x4a9950  the track's picture and reference points (each widget's 0x6b runs it; rebuild: the
 * picture of the first is dropped when the second loads it again) */
static void mapInitMap(void)
{
    char name[0x20];
    int track = gsGetTrack();
    if (s_texMap)
        texDestroy(s_texMap);
    s_texMap = NULL;
    s_logged = 0;
    if (track >= 10) {              /* (modern, Lua API 1.14: an added track's own map, rc.registerTrack{map =}) */
        if (!modTrackMap(track, name, s_world, s_pic))
            return;
    } else if (track < 0)
        return;
    else
        sprintf(name, "trackmap_%i", track + 1);
    s_texMap = texCreate(name, 3, 0);
    if (!s_texMap)
        return;
    if (!texLoad(s_texMap, NULL)) {
        texDestroy(s_texMap);
        s_texMap = NULL;
        logLevel(2, "MAP: can't load %s\n", name);
        return;
    }
    if (track < 10) {
        memcpy(s_world, s_trackWorld[track], sizeof(s_world));
        memcpy(s_pic, s_trackPic[track], sizeof(s_pic));
    }
}

/* @ 0x4b77e0  GMR_MapRacer */
static int mapProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    float r[4];
    (void)from, (void)param, (void)user;
    switch (msg) {
    case GMP_CREATE:
        mapLayout(self);
        return 1;
    case GMP_DESTROY:
    case GMP_TIMER_CLASS:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    case GMP_RENDER_ITEM:
        if (luaFxHudHidden() || hudPartHidden(HUDP_MAP))   /* (modern Lua rc.hud(false), rc.hudParts{map}) */
            return 1;
        if (self == g_mapRacer2 && gsGetMode() != 9 && gsGetMode() != 10)
            return 1;                       /* 0x4b78cb: the second map only in the split screen */
        if (cockpitSwitch("ShowMap")) {
            if (!s_texArrow)        /* (the original: at 0x69) */
                s_texArrow = texFind("map_arrow");
            if (!s_texCp)
                s_texCp = texFind("map_cp");
            if (!s_texArrow || !s_texCp)
                return 1;
            gmpGetRect(self, r);
            hudScaleBegin(1.0f, self == g_mapRacer2 ? 0.5f : 0.0f);    /* modern, HudScale: the map hangs on the
                                                                         * (half's) top right corner */
            mapDraw(r, self == g_mapRacer2 ? 1 : 0);
            g_gmrPanelFit = 1;      /* (modern, GaugeFix: cockpit.c gmrPanelFrame) */
            gmrPanelFrame(r, 1, 0xffffffffu, 4);
            hudScaleEnd();
        }
        return 1;
    case GMP_INIT_APP:
        s_texArrow = texFind("map_arrow");
        s_texCp = texFind("map_cp");
        return 1;
    case GMP_TERM_APP:
        s_texCp = NULL;
        s_texArrow = NULL;
        return 1;
    case GMP_INIT_MAP:
        mapLayout(self);
        mapInitMap();
        return 1;
    case GMP_TERM_MAP:              /* 0x4b7a00 */
        if (s_texMap)
            texDestroy(s_texMap);
        s_texMap = NULL;
        return 1;
    }
    return 0;
}

/* the '&MPR' 0x2716 / 0x2717 part of 0x4a5f60 */
int mapRacerCreate(void)
{
    g_mapRacer = gmpCreateAddress(GMR_MPR, 0x2716, 2, mapProc, NULL, 99);
    g_mapRacer2 = gmpCreateAddress(GMR_MPR, 0x2717, 2, mapProc, NULL, 99);
    return g_mapRacer != NULL && g_mapRacer2 != NULL;
}

void mapRacerDestroy(void)
{
    if (gmpFindAddress(GMR_MPR, 0x2716))
        gmpDestroyAddress(GMR_MPR, 0x2716);
    if (gmpFindAddress(GMR_MPR, 0x2717))
        gmpDestroyAddress(GMR_MPR, 0x2717);
    g_mapRacer = g_mapRacer2 = NULL;
}
