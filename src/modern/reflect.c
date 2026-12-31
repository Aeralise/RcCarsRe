/* Reflections=realtime and WaterFx (RcCarsRe.ini [Graphics]; not in the original, which reflects one fixed cube,
 * `cubemap_racer`, on every environment mapped part: research\graphics\rendering_pipeline.md sections 10 / 11).
 *
 * The cube: around the player's car (view 0's player, racersPlayerCar(0)) a cube of ReflectCubeSize texels a face
 * (d3d8emu d8CreateRenderCube) is drawn: all six faces on its first frame, then ReflectCubeRate faces a frame in
 * turn, then its smaller levels made again. A face is a camera pass of its own (90 degrees, the face's direction
 * and up as Direct3D's cube faces want them, the projection not mirrored: drv3d.c's camBegin mirrors x, so x is
 * turned back here and the triangles' winding flipped): the level's static environment, the sea's meshes, every
 * other car (racersCastExcept: the cars' 0x68 as the shadow map's casters' pass draws them, without the tyre traces
 * and the dirt) and the dynamic objects' 0x68 (stones, people, seagulls, crabs, dogs, road cars, guards). No
 * particles, sorted screen polygons, mist or HUD (the pre-transformed 2D path is off in these passes), no projected
 * sources (rend.c rendReflectPass), no realtime shadows. While the player's car is drawn its environment stages take
 * this cube with world space coordinates (drv3d.c envCube); the strengths, stages and blends are the original's, so
 * only what is reflected changes. ReflectAiCars (default 3): the nearest AI cars, at most that many, within the
 * LOD fade's end + 2 m of the nearest view camera (0x507d10 fades an AI car's reflection out between the LOD
 * distances, DVD 2 .. 7.96 m, so a farther cube would not be seen) get a cube of their own: 128 texels, one face a
 * frame, used once its six faces exist (the original's cube until then and for the other AI cars); each cube leaves
 * out its own car and has the player's car in it. ReflectAiCars=0: the AI cars keep `cubemap_racer`.
 * The split screen (modes 9 / 10): player 2's car (racersPlayerCar(1), view 1's) has a cube of its own with the same
 * rules as player 1's (ReflectCubeSize, ReflectCubeRate, all six faces on its first frame), drawn before view 1's
 * pass with view 1's camera and layer; it leaves out its own car and has player 1's car in it (and player 1's has
 * player 2's). A cube belongs to its car, not to a view (reflCubeFor): both views draw each car with its own cube.
 *
 * The water (WaterFx with Reflections=realtime): before a view's pass, when its eye is above the sea's mean level
 * (water.c waterLevelNear: the wave grids' mean height now; with water at several heights, a converted PS2 level,
 * the nearest water's) and the view showed the sea in its last frame, the
 * scene is drawn mirrored about that level into a texture of ReflectWater x the screen (the view's camera reflected,
 * its x turned back and the winding flipped, a clip plane 2 cm under the level keeps only what is above the water):
 * the environment and every car and dynamic object, not the water itself. Then drv3d.c draws the water pass
 * (d3d8emu pswater) over each of the sea's meshes after the original's passes; its constants are set here per view.
 * The streams, the coast strips and the waterfalls keep the original's look (they are not on the sea's plane).
 */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmload.h"
#include "rend.h"
#include "rhw.h"
#include "drv.h"
#include "d3d8emu.h"
#include "racers.h"
#include "racelogic.h"
#include "water.h"
#include "modern.h"
#include "reflect.h"
#include "carenv.h"
#include "gmview.h"
#include "luafx.h"

#define SKY_CLEAR 0xff8fb4d4u       /* what a reflection shows where nothing is drawn */
#define CUBE_ZN 0.1f
#define CUBE_ZF 250.0f
#define MAX_VIEWS 10

#define AI_CUBES 5                  /* ReflectAiCars at the most (the racers are 6) */
#define AI_CUBE_SIZE 128            /* the AI cars' cubes: smaller, one face a frame */
/* an AI car farther than this from view 0's camera keeps the original's cube: its reflection is faded out by
 * 0x507d10 between the LOD distances anyway (carenv.c, DVD: 2 .. 7.96 m), so a cube beyond would not be seen */
#define AI_CUBE_DIST (g_carLodDist[1] < 14.0f ? g_carLodDist[1] + 2.0f : 16.0f)    /* (CarDetail) */

typedef struct REFLCUBE {           /* a realtime cube and the car it is drawn around */
    D8TEXTURE *tex;
    int size, faces, next;          /* faces: drawn since the car took it (6: complete, usable) */
    const RACECAR *car;
    int keep;                       /* (the AI's choice of this frame) */
} REFLCUBE;

static REFLCUBE s_player;           /* the player's car's */
static REFLCUBE s_player2;          /* player 2's car's (the split screen) */
static REFLCUBE s_ai[AI_CUBES];     /* the nearest AI cars' (ReflectAiCars) */
static D8TEXTURE *s_water;
static int s_waterW, s_waterH;
static R3D_CAMERA s_rcam;
static int s_seaSeen[MAX_VIEWS] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
static float s_time;
static int s_logged;

/* the dynamic objects drawn in the reflections (as the shadow map's casters, rtshadow.c) */
static const unsigned s_classes[] = {
    GMP_FOURCC('S', 'T', 'O', 'N'), GMP_FOURCC('P', 'E', 'O', 'P'), GMP_FOURCC('G', 'U', 'L', 'L'),
    GMP_FOURCC('C', 'R', 'A', 'B'), GMP_FOURCC('D', 'O', 'G', '$'), GMP_FOURCC('R', 'D', 'C', 'R'),
    GMP_FOURCC('G', 'U', 'A', 'M')};

/* the face directions and ups of Direct3D's cube (+X, -X, +Y, -Y, +Z, -Z) */
static const float s_faceDir[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
static const float s_faceUp[6][3] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};

static void cross(const float *a, const float *b, float *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

/* one camera pass into the target begun by the caller: the environment, the sea (cube), the cars (without the
 * player's for the cube), the dynamic objects, the blended queue */
static void drawScene(R3D_CAMERA *cam, int layer, const RACECAR *skip, int sea)
{
    float p[16];
    int i, k, cull = 0, recv = g_drvShadowRecv;
    g_drvShadowRecv = 0;
    g_drvReflPass = 1;
    rendReflectPass(1);
    rendCamBegin(cam);
    rendSetLayer(layer);
    d8GetTransform(D8TS_PROJECTION, p);     /* camBegin's projection mirrors x: not here */
    p[0] = -p[0];
    d8SetTransform(D8TS_PROJECTION, p);
    d8FlipWinding(1);
    if (g_scene && g_scene->env) {          /* as gmscene.c drawEnv (0x45a000) */
        g_scene->env->flags |= 0x200;
        rendTreeUpdate(g_scene->env);
        rendTreeDraw(g_scene->env, &cull);
    }
    if (sea)
        waterDrawSea();
    racersCastExcept(cam, skip);
    if (g_scene)
        for (i = 0; i < R3D_INSTANCES; i++) {
            R3DINST *inst = &g_scene->instances[i];
            if (!inst->magic || !inst->addr)
                continue;
            for (k = 0; k < (int)(sizeof(s_classes) / sizeof(s_classes[0])); k++)
                if (inst->clsId == s_classes[k]) {
                    gmpSendMsg(inst->addr, 0x68, cam, NULL);
                    break;
                }
        }
    rhwSetOptions(0x1000000, 0);            /* as 0x480830 around the blended objects */
    rendFlushBlended();
    rendCamEnd();
    rhwSetOptions(0x1000000, 1);
    d8FlipWinding(0);
    rendReflectPass(0);
    g_drvReflPass = 0;
    g_drvShadowRecv = recv;
}

/* a cube's faces of this frame around its car (size: its face; rate: faces a frame once complete; all: the first
 * six in one frame, else one a frame until complete and the car keeps the original's cube meanwhile) */
static void cubeFaces(REFLCUBE *cb, const float *pos, const RACECAR *skip, int rate, int all, const R3D_CAMERA *view,
                      int layer);

static void cubeFrame(REFLCUBE *cb, const RACECAR *car, int size, int rate, int all, const R3D_CAMERA *view,
                      int layer)
{
    float pos[3], up[3];
    int k;
    if (!car || !car->matrix) {
        cb->car = NULL;
        return;
    }
    if (!cb->tex || cb->size != size) {
        d8ReleaseTexture(cb->tex);
        cb->tex = d8CreateRenderCube(size);
        cb->size = size;
        cb->faces = 0;
        if (!cb->tex) {
            if (!s_logged++)
                logErr("reflect: no %i x %i realtime cube", size, size);
            return;
        }
        logMsg("reflect: realtime cube %i x %i for %s, %i face(s) a frame", size, size, car->name ? car->name : "?",
               rate);
    }
    if (cb->car != car)
        cb->faces = 0;
    cb->car = car;
    mtxGetPos(car->matrix, pos);
    mtxGetAxisY(car->matrix, up);
    for (k = 0; k < 3; k++)
        pos[k] += up[k] * 0.2f;            /* about the middle of the body */
    cubeFaces(cb, pos, car, rate, all, view, layer);   /* the car itself is not in its own cube */
}

/* the cube's faces of this frame around pos (skip: a car left out) */
static void cubeFaces(REFLCUBE *cb, const float *pos, const RACECAR *skip, int rate, int all, const R3D_CAMERA *view,
                      int layer)
{
    float right[3], vx[3], vy[3], vz[3], c[3], s, zf;
    int n, k, size = cb->size;
    /* the view camera's handedness (right x up against dir), kept by the faces' cameras for the frustum */
    vx[0] = view->world[0], vx[1] = view->world[1], vx[2] = view->world[2];
    vy[0] = view->world[4], vy[1] = view->world[5], vy[2] = view->world[6];
    vz[0] = view->world[8], vz[1] = view->world[9], vz[2] = view->world[10];
    cross(vx, vy, c);
    s = c[0] * vz[0] + c[1] * vz[1] + c[2] * vz[2] < 0.0f ? -1.0f : 1.0f;
    zf = view->zf < CUBE_ZF ? view->zf : CUBE_ZF;
    if (cb->faces < 6)
        n = all ? 6 - cb->faces : 1;
    else
        n = rate;
    for (k = 0; k < n; k++) {
        int f = cb->faces < 6 ? cb->faces : cb->next;
        cross(s_faceUp[f], s_faceDir[f], right);
        right[0] *= s, right[1] *= s, right[2] *= s;
        camInit(&s_rcam);
        camSetFovY(&s_rcam, 90.0f, 1.0f);
        camSetZn(&s_rcam, CUBE_ZN);
        camSetZf(&s_rcam, zf);
        camSetViewport(&s_rcam, 0.0f, 0.0f, (float)size, (float)size);
        camSetBasis(&s_rcam, pos, s_faceUp[f], right, s_faceDir[f]);
        if (!d8TargetBegin(cb->tex, f, SKY_CLEAR))
            break;
        drawScene(&s_rcam, layer, skip, 1);
        d8TargetEnd();
        if (cb->faces < 6)
            cb->faces++;
        else
            cb->next = (cb->next + 1) % 6;
    }
    d8GenerateMips(cb->tex);
}

/* ReflectAiCars: the nearest AI cars (at most that many, within AI_CUBE_DIST of the nearest view's eye: view 0's
 * alone, or both split views') keep or take a cube; the cubes of cars no longer chosen are freed for others */
static void aiCubes(const R3D_CAMERA *view, int layer)
{
    const RACECAR *pick[8], *tc;
    float d2[8], eye[MAX_VIEWS][3], p[3], td, d;
    int n = 0, want = g_modern.reflectAiCars, i, k, j, nEye = 0;
    if (want > AI_CUBES)
        want = AI_CUBES;
    mtxGetPos(view->world, eye[nEye++]);
    for (i = 0; i < viewCount() && nEye < MAX_VIEWS; i++) {    /* (the other views' eyes: the split screen) */
        const R3D_CAMERA *v = viewGet(i);
        if (v && v != view)
            mtxGetPos(v->world, eye[nEye++]);
    }
    for (i = 0; i < racersCarCount() && n < 8; i++) {  /* the AI cars within the distance */
        const RACECAR *car = racersCar(i);
        if (!car || !car->matrix || car == racersPlayerCar(0) || car == racersPlayerCar(1))
            continue;
        mtxGetPos(car->matrix, p);
        for (k = 0; k < nEye; k++) {
            d = (p[0] - eye[k][0]) * (p[0] - eye[k][0]) + (p[1] - eye[k][1]) * (p[1] - eye[k][1]) +
                (p[2] - eye[k][2]) * (p[2] - eye[k][2]);
            if (k == 0 || d < d2[n])
                d2[n] = d;
        }
        if (d2[n] > AI_CUBE_DIST * AI_CUBE_DIST)
            continue;
        pick[n++] = car;
    }
    for (i = 0; i < n; i++)             /* nearest first */
        for (k = i + 1; k < n; k++)
            if (d2[k] < d2[i]) {
                td = d2[i], d2[i] = d2[k], d2[k] = td;
                tc = pick[i], pick[i] = pick[k], pick[k] = tc;
            }
    if (n > want)
        n = want;
    for (j = 0; j < AI_CUBES; j++)
        s_ai[j].keep = 0;
    for (i = 0; i < n; i++)             /* a chosen car that has its cube keeps it */
        for (j = 0; j < AI_CUBES; j++)
            if (s_ai[j].car == pick[i]) {
                s_ai[j].keep = 1;
                pick[i] = NULL;
                break;
            }
    for (j = 0; j < AI_CUBES; j++)      /* the others go */
        if (!s_ai[j].keep)
            s_ai[j].car = NULL;
    for (i = 0; i < n; i++)             /* the new ones take a free record */
        for (j = 0; pick[i] && j < AI_CUBES; j++)
            if (!s_ai[j].car && !s_ai[j].keep) {
                s_ai[j].keep = 1;
                s_ai[j].faces = 0;
                s_ai[j].car = pick[i];
                break;
            }
    for (j = 0; j < AI_CUBES; j++)
        if (s_ai[j].car)
            cubeFrame(&s_ai[j], s_ai[j].car, AI_CUBE_SIZE, 1, 0, view, layer);
}

/* The environment mapped level meshes (no instance, R3DF_ENV: the database's MESH flag 0x20000; the converted PS2
 * AREA51's saucer, 2026-12-10, the user: "the original's look, but in the realtime one"): one cube of
 * LEVEL_CUBE_SIZE texels at the middle of the group nearest view 0's eye (the meshes whose middles are within
 * LEVEL_GROUP m of the nearest one's: one object's parts), all six faces when the group changes, then one a frame.
 * Its pass leaves those meshes out (drv3d.c objDraw: from inside they would reflect themselves); every car is in
 * it. The strengths, stages and blends stay the original's (drv3d.c envCube), only what is reflected changes. */
#define LEVEL_CUBE_SIZE 256
#define LEVEL_ENV_MAX 64
#define LEVEL_GROUP 15.0f

static REFLCUBE s_level;
static float s_levelPos[3];

typedef struct LEVELENV {
    int n;
    float mid[LEVEL_ENV_MAX][3], lo[LEVEL_ENV_MAX][3], hi[LEVEL_ENV_MAX][3];
} LEVELENV;

static int levelEnvFind(R3DOBJ *o, void *param)
{
    LEVELENV *e = (LEVELENV *)param;
    if ((o->flags & R3DF_ENV) && !o->inst && o->nVerts > 0 && e->n < LEVEL_ENV_MAX) {
        const float *m = o->world, *b = o->bbox;
        int k, j;
        for (k = 0; k < 3; k++) {       /* the local box's corners through the world matrix: its world box */
            e->lo[e->n][k] = 1e30f;
            e->hi[e->n][k] = -1e30f;
        }
        for (j = 0; j < 8; j++) {
            float p[3], w;
            p[0] = b[(j & 1) ? 3 : 0], p[1] = b[(j & 2) ? 4 : 1], p[2] = b[(j & 4) ? 5 : 2];
            for (k = 0; k < 3; k++) {
                w = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
                if (w < e->lo[e->n][k])
                    e->lo[e->n][k] = w;
                if (w > e->hi[e->n][k])
                    e->hi[e->n][k] = w;
            }
        }
        for (k = 0; k < 3; k++)
            e->mid[e->n][k] = (e->lo[e->n][k] + e->hi[e->n][k]) * 0.5f;
        e->n++;
    }
    return objForAllChild(o, levelEnvFind, param);
}

static float dist2(const float *a, const float *b)
{
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

static void levelCube(const R3D_CAMERA *view, int layer)
{
    static LEVELENV e;
    float eye[3], lo[3], hi[3], pos[3], best = 1e30f;
    int i, k, ni = 0, moved;
    g_drvLevelEnvCube = NULL;
    e.n = 0;
    if (g_scene && g_scene->env)
        levelEnvFind(g_scene->env, &e);
    if (!e.n)
        return;
    mtxGetPos(view->world, eye);
    for (i = 0; i < e.n; i++)
        if (dist2(e.mid[i], eye) < best) {
            best = dist2(e.mid[i], eye);
            ni = i;
        }
    for (k = 0; k < 3; k++)
        lo[k] = 1e30f, hi[k] = -1e30f;
    for (i = 0; i < e.n; i++)
        if (dist2(e.mid[i], e.mid[ni]) <= LEVEL_GROUP * LEVEL_GROUP)
            for (k = 0; k < 3; k++) {
                if (e.lo[i][k] < lo[k])
                    lo[k] = e.lo[i][k];
                if (e.hi[i][k] > hi[k])
                    hi[k] = e.hi[i][k];
            }
    for (k = 0; k < 3; k++)
        pos[k] = (lo[k] + hi[k]) * 0.5f;
    if (!s_level.tex) {
        s_level.tex = d8CreateRenderCube(LEVEL_CUBE_SIZE);
        s_level.size = LEVEL_CUBE_SIZE;
        s_level.faces = 0;
        if (!s_level.tex) {
            if (!s_logged++)
                logErr("reflect: no %i x %i realtime cube", LEVEL_CUBE_SIZE, LEVEL_CUBE_SIZE);
            return;
        }
        logMsg("reflect: level cube %i x %i for %i environment mapped level mesh(es), at %.1f %.1f %.1f",
               LEVEL_CUBE_SIZE, LEVEL_CUBE_SIZE, e.n, pos[0], pos[1], pos[2]);
    }
    moved = dist2(pos, s_levelPos) > 0.25f;
    if (moved) {
        s_level.faces = 0;
        memcpy(s_levelPos, pos, sizeof(pos));
    }
    g_drvReflSkipLevelEnv = 1;
    cubeFaces(&s_level, pos, NULL, 1, 1, view, layer);
    g_drvReflSkipLevelEnv = 0;
    if (s_level.faces >= 6)
        g_drvLevelEnvCube = s_level.tex;
}

/* the view's water: its mirror (when it can be seen) and the water pass's constants */
static void waterFrame(R3D_CAMERA *view, int index)
{
    float h, eye[3], dir[3], l, plane[4];
    int w, ht, valid = 0;
    g_drvWaterOn = 0;
    g_drvWaterRefl = NULL;
    if (!g_modern.waterFx)
        return;
    mtxGetPos(view->world, eye);
    if (!waterLevelNear(eye, &h))   /* (one sea: its mean height; water at several heights: the nearest one's) */
        return;
    g_drvIsSea = waterIsSea;
    camGetDir(view, dir);
    l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l > 1e-6f)
        dir[0] /= l, dir[1] /= l, dir[2] /= l;
    if (g_modern.reflectWater > 0.0f && eye[1] > h + 0.02f && (index < 0 || index >= MAX_VIEWS || s_seaSeen[index])) {
        w = (int)((float)d8Width() * g_modern.reflectWater);
        ht = (int)((float)d8Height() * g_modern.reflectWater);
        if (!s_water || s_waterW != w || s_waterH != ht) {
            d8ReleaseTexture(s_water);
            s_water = d8CreateRenderTexture(w, ht);
            s_waterW = w;
            s_waterH = ht;
            if (s_water)
                logMsg("reflect: water mirror %i x %i", w, ht);
        }
        if (s_water) {
            float sx = (float)w / (float)d8Width(), sy = (float)ht / (float)d8Height();
            memcpy(&s_rcam, view, sizeof(s_rcam));
            /* the rows mirrored about y = h: right -> -(x, -y, z) (turned back: the handedness of the frustum's
             * corners), up and dir -> (x, -y, z), the eye -> (x, 2h - y, z) */
            s_rcam.world[0] = -s_rcam.world[0];
            s_rcam.world[2] = -s_rcam.world[2];
            s_rcam.world[5] = -s_rcam.world[5];
            s_rcam.world[9] = -s_rcam.world[9];
            s_rcam.world[13] = 2.0f * h - s_rcam.world[13];
            camUpdate(&s_rcam);
            camSetViewport(&s_rcam, view->vpX * sx, view->vpY * sy, view->vpW * sx, view->vpH * sy);
            if (d8TargetBegin(s_water, 0, SKY_CLEAR)) {
                plane[0] = 0.0f, plane[1] = 1.0f, plane[2] = 0.0f, plane[3] = -(h - 0.02f);
                d8SetClipPlane(plane);
                drawScene(&s_rcam, index, NULL, 0);
                d8SetClipPlane(NULL);
                d8TargetEnd();
                valid = 1;
            }
        }
    }
    g_drvWater.eye[0] = eye[0], g_drvWater.eye[1] = eye[1], g_drvWater.eye[2] = eye[2];
    g_drvWater.eye[3] = s_time;
    g_drvWater.fwd[0] = dir[0], g_drvWater.fwd[1] = dir[1], g_drvWater.fwd[2] = dir[2], g_drvWater.fwd[3] = 0.0f;
    g_drvWater.screen[0] = 1.0f / (float)d8Width();
    g_drvWater.screen[1] = 1.0f / (float)d8Height();
    g_drvWater.screen[2] = (float)d8Width();
    g_drvWater.screen[3] = (float)d8Height();
    g_drvWater.depth[0] = view->zn;
    g_drvWater.depth[1] = view->zf;
    g_drvWater.depth[2] = 0.08f;            /* the shore's soft line: 8 cm of depth */
    g_drvWater.depth[3] = 1.5f;             /* 1.5 m of the light's way turns the water to the original's sea */
    g_drvWater.color[0] = 0.80f, g_drvWater.color[1] = 0.97f, g_drvWater.color[2] = 1.0f;
    g_drvWater.color[3] = valid ? 1.0f : 0.0f;
    luaFxWaterFx(g_drvWater.color);         /* (the mods' Lua rc.water: the tint) */
    g_drvWater.params[0] = 0.02f;           /* F0 of water */
    g_drvWater.params[1] = 0.6f;            /* the mirror's strength at the most */
    g_drvWater.params[2] = 0.35f;           /* the ripples from the sea texture */
    g_drvWater.params[3] = 0.25f;           /* the screen distortion */
    g_drvWaterRefl = valid ? s_water : NULL;
    g_drvWaterOn = 1;
}

void reflView(R3D_CAMERA *cam, int index)
{
    reflViewEye(cam, index, 1);
}

/* VR (src\modern\vr.c): the second eye of view 0 takes the cubes of the first (cubes 0); its water mirror is its
 * own (the mirror is sampled in the eye's screen space) */
void reflViewEye(R3D_CAMERA *cam, int index, int cubes)
{
    g_drvWaterOn = 0;
    g_drvWaterRefl = NULL;
    if (g_modern.reflections != REFL_REALTIME || !g_scene || !cam) {
        g_drvLevelEnvCube = NULL;
        return;
    }
    if (index == 0 && cubes) {
        int v = 0;
        s_time = (float)modernClock();      /* the water fx's ripples: the modern clock, standing while paused */
        if (viewCount() < 2 || !racersPlayerCar(1))
            s_player2.car = NULL;           /* (no split view 1: its cube is not anyone's; the racers' records are
                                             * reused by the next race) */
        if (cfgGetInt("Video", "VIDEO_EnvMap", &v) && v) {
            cubeFrame(&s_player, racersPlayerCar(0), g_modern.reflectCubeSize, g_modern.reflectCubeRate, 1, cam,
                      index);
            if (g_modern.reflectAiCars > 0)
                aiCubes(cam, index);
            levelCube(cam, index);
        } else
            g_drvLevelEnvCube = NULL;
    } else if (index == 1 && cubes) {       /* the split screen's view 1: player 2's car's cube (modern) */
        int v = 0;
        if (cfgGetInt("Video", "VIDEO_EnvMap", &v) && v)
            cubeFrame(&s_player2, racersPlayerCar(1), g_modern.reflectCubeSize, g_modern.reflectCubeRate, 1, cam,
                      index);
    }
    waterFrame(cam, index);
}

void reflViewEnd(int index)
{
    if (index >= 0 && index < MAX_VIEWS)
        s_seaSeen[index] = g_drvSeaDrawn;
    g_drvSeaDrawn = 0;
    g_drvWaterOn = 0;
    g_drvWaterRefl = NULL;
}

static int cubeOf(const REFLCUBE *cb, const R3DINST *car)
{
    return cb->tex && cb->faces >= 6 && cb->car && cb->car->matrix == car->matrix;
}

D8TEXTURE *reflCubeFor(const R3DINST *car)
{
    int j;
    if (g_modern.reflections != REFL_REALTIME || !car)
        return NULL;
    if (cubeOf(&s_player, car))
        return s_player.tex;
    if (cubeOf(&s_player2, car)) {
        static const RACECAR *s_usedLogged;
        if (s_usedLogged != s_player2.car) {    /* (rebuild only: the log, once per car) */
            s_usedLogged = s_player2.car;
            logMsg("reflect: %s's car is drawn with its realtime cube", s_player2.car->name ? s_player2.car->name : "?");
        }
        return s_player2.tex;
    }
    for (j = 0; j < AI_CUBES && g_modern.reflectAiCars > 0; j++)
        if (cubeOf(&s_ai[j], car))
            return s_ai[j].tex;
    return NULL;
}
