/* The menus' 3D scene (modern, not in the original game; the user's wish 2026-12-13 for a "remake" mod pack: a 3D
 * menu, new cars, rebuilt tracks). Off unless a mod's script asks for it (Lua API 1.27 rc.menu3d) and
 * RcCarsRe.ini has [Modern] Menu3d=1 (added by hand, the default is 0); without both nothing here runs and the menus
 * are the original's, pixel for pixel.
 *
 * What a mod declares (rc.menu3d{...}, docs\modding\LUA_SCRIPTING.en.md):
 *  - level: a level of the game's database by its model name (e.g. "Beach_1") or a level file of the mod (a path
 *    ending in .sb). Since 2026-12-15 (the user: the menu's track lacked the race's texture layers and water
 *    animation, "load it exactly as during the race") it is loaded by the race's own load steps into the game's
 *    scene (gmload.c gmLoadWorld: ANALYZE .. LOAD_TEXTURES, the world systems' GMP_INIT_MAP: the water, the fog, the
 *    sun flare, the splashes), runs their frame (gmWorldTick: the menus keep the gmp idle) and is drawn by the
 *    race's view draw (gmscene.c drawView through gmSceneDrawMenuView, a view of the menu's own: the environment,
 *    the detail pass, the game objects' 0x68, the blended pass, the post effects); props = true also places the
 *    level's INST objects whose prototypes are static (no sequences; not the class Car) at their start values
 *    (modInstToStart 0x436b10, instCreate 0x452300) - the level's game objects themselves (classes, sounds,
 *    scripts) are not made;
 *  - models: prototypes by name (the database's MODLs, Car1 .. Car3 with carSetup's look, or a MODL of a mod's own
 *    .sb file) at a place, turn and scale, optionally playing one of their sequences (instSetSeq / instAdvance, the
 *    engine's own animation) or driving round a closed path (Catmull-Rom through the points, upright, facing along
 *    it: the "AI cars" of a backdrop are such models);
 *  - sky (a clear colour and / or a picture stretched behind the scene), fog (rhwSetFog; without it the level's own,
 *    FOG$), lights (point / spot lights
 *    through the point-light shader of src\modern\ptlight.c, ptLightViewCustom);
 *  - cameras by menu screen (the names of onMenu: main, quickrace, garage, options, multiplayer, ...; default for the
 *    rest) and the move between them when the screen changes (time, easing; a camera's via point makes the eye's way
 *    a quadratic Bezier curve);
 *  - the car: the car the screens' preview shows (gmrApvSet: the garage's and Quick race's choice as it changes;
 *    elsewhere the player's chosen car) on a turntable at a place, turning, optionally instead of the screens' own
 *    preview widget;
 *  - ui: the dialogs' background pictures under / over the widgets made see-through or left out, the light beams.
 * The 2D menus stay as they are: their widgets, input and sounds are the original's; only their background is
 * changed while a scene shows.
 *
 * Drawing (menu3dDraw, gmwin.c, after the back buffer's clear and before GMP_RENDER): the sky colour and picture,
 * then the race's view draw of the menu's view; its hooks add the scene's lights (before the environment), its fog
 * when the scene declares one (over the level's), the props, the models and the car (after the game objects).
 * It is the engine's own 3D path, so Direct3D 11, Vulkan and the native renderer's native renderer draw it alike. The menus keep
 * their 60 fps pacing (gmwin.c modernPaceLimit).
 *
 * The scene lives while the menus do: loaded at the first frame a menu shows with a scene declared, let go before a
 * race (gmLoadMap / gmrUnloadInterface) and loaded again when the menus come back (gmrLoadInterface). Interim /
 * not done: the level's game objects (people, animals, stones, road cars: LOAD_INST makes them for a race only),
 * the race's checkpoint markers and weather; the
 * models' rc.anim clips of the Blender add-on (their own API) are not wired to the scene's models yet. A camera's
 * clip can be a table in the RcCarsRe-Blender add-on's clip format (RCB.anim.cams[name]: fps, keys of x, y, z,
 * target x, y, z, fov, roll; played here with the camera's mode / speed; roll and car-relative clips not used), or
 * clip = "<name>" through menu3dSetClipSampler (no module registers one yet: the camera's pos / target / fov).
 * A car-relative clip (car = true) follows a car only as a race shot (race.clips).
 *
 * The background race (race = {...}, 2026-12-14): the original demo race's (or a track's AI racers') recorded
 * cars replayed in the scene behind the chosen screens, followed by a camera director (see "the background race"
 * below); silent unless race.engines.
 * The lobby's cars (lobby = {...}, 2026-12-15): every player of the network session's lobby in a row, each in the
 * car and paint its record carries (see "the lobby's cars" below).
 *
 * The page menu (menu = {pages = ...}): the main menu's slots show a page's entries instead of its eight buttons
 * (src\game\menumain.c maps the entries' actions onto the original buttons' handlers and screens); the camera
 * follows the page as it follows a screen. */
#ifdef RC_NATIVE_RENDER  /* (2026-12-13, the user: "in the test exe first": the Vulkan build has none of this) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lua.h"
#include "lauxlib.h"
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "tio.h"
#include "rhw.h"
#include "rend.h"
#include "mod.h"
#include "modern.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmrapv.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "race.h"
#include "players.h"
#include "modcars.h"
#include "carsetup.h"
#include "ptlight.h"
#include "luamod.h"
#include "menu3d.h"
#include "racers.h"
#include "snd.h"
#include "net.h"
#include "gmnet.h"
#include "chat.h"
#include "font.h"
#include "gamefont.h"
#include "gmload.h"
#include "gmview.h"

int gmDbTexture(MODOBJ *o, int msg, void *param);                  /* 0x48e430 (gmdb.c) */
void mtxTranslate(float *m, float x, float y, float z, int mode);   /* 0x40c9d0 (mtx.c) */
void mtxScale(float *m, float x, float y, float z, int mode);
void mtxRotX(float *m, float deg, int mode);
void mtxRotY(float *m, float deg, int mode);                        /* 0x40cab0 */
void mtxRotZ(float *m, float deg, int mode);
void mtxFromPosDirXZ(const float *pos, const float *dir, float *out);   /* 0x408690 */

#define M3_MODELS 64
#define M3_LIGHTS 16
#define M3_CAMS 24
#define M3_PATH 32
#define M3_FILES 16
#define M3_LOBBY 6                  /* the lobby's places (the session's records at most) */
#define M3_PROPS 400                /* of the scene's R3D_INSTANCES (500) */

typedef struct M3MODEL {
    char id[32];                    /* the script's name for it (rc.menu3dModel); "" = its index */
    char model[64];                 /* the prototype (MODL) */
    char file[128];                 /* a .sb of the mod holding it, "" = the game's database */
    float pos[3], rot[3], scale;    /* rot: pitch, yaw, roll in degrees (x, y, z) */
    int car;                        /* Car1 .. Car3: 0 .. 2 (carSetup), else -1 */
    int paint;
    char anim[32];                  /* a sequence by name, "" none */
    int animIndex;                  /* or by number (1 ..), 0 none */
    float animSpeed;
    int visible;
    char screens[6][24];            /* shown only on these screens / pages ("" none: on every one) */
    int nScreens;
    int nPath;
    float path[M3_PATH][3];
    float pathSpeed;                /* m/s along the path */
    float pathS;                    /* the distance driven */
    R3DINST *inst;
    int seq;                        /* the sequence playing, -1 none */
} M3MODEL;

typedef struct M3CAM {
    char screen[24];
    float pos[3], target[3], fov;
    int hasVia;
    float via[3];
    char clip[64];                  /* a camera clip (menu3dSetClipSampler) played instead of pos / target / fov */
    /* or a clip of the RcCarsRe-Blender add-on's format given as a table (clip = RCB.anim.cams["<name>"]: fps,
     * keys = {{x, y, z, tx, ty, tz, fov, roll}, ...}), its keys in M3CFG.keys */
    int key0, nKeys;
    float fps, speed;
    int mode;                       /* 0 loop, 1 once, 2 pingpong */
    int carRel;                     /* the clip's car = true: its keys are in the followed car's frame (the
                                     * background race's shots; elsewhere played in world coordinates) */
} M3CAM;

/* the scene's own main menu: pages of entries (menumain.c puts them into the main menu's button slots) */
typedef struct M3ITEM {
    char text[4][64];               /* UTF-8 by language: en, hu, ru, pl */
    char page[24];                  /* opens that page */
    char action[32];                /* or an action of menumain.c (quickrace, host, options.sound, exit, ...) */
    int ref;                        /* or a function of the mod (luaL_ref, LUA_NOREF none) */
} M3ITEM;

typedef struct M3PAGE {
    char name[24];
    char title[4][64];              /* "" all: the main menu's own header text */
    M3ITEM items[MENU3D_ITEMS];
    int n;
} M3PAGE;

#define M3_PAGES 12
#define M3_KEYS 8192                /* the cameras' clip keys, all together */

typedef struct M3CFG {
    char owner[MAX_PATH];
    int active;
    char level[128];
    int props;
    M3MODEL models[M3_MODELS];
    int nModels;
    unsigned skyColor;              /* 0xRRGGBB */
    char skyTex[64];
    int fog;
    unsigned fogColor;
    float fogNear, fogFar;
    float light[M3_LIGHTS][3][4];   /* pos + range, colour, dir + cos(the cone's edge) */
    int nLights;
    M3CAM cams[M3_CAMS];
    int nCams;
    float moveTime;
    int ease;                       /* 0 smooth, 1 linear, 2 in, 3 out */
    float zFar;
    struct {
        int on;
        float pos[3], yaw, spin, scale;
        char screens[16][24];
        int nScreens;               /* 0: every screen */
        int hidePreview;
    } car;
    float uiBack, uiFrame;
    int uiBeams;
    M3PAGE pages[M3_PAGES];
    int nPages;
    float keys[M3_KEYS][7];         /* x, y, z, tx, ty, tz, fov (the clips' roll is not used: the menu camera has none) */
    int nKeys;
    int shots;                      /* menu.shots: the main menu's track shots / car preview stay */
    struct {                        /* race = {...}: the background race (racers.c racersReplay*) */
        int on;
        int track;                  /* the track whose AIRace<n> data the cars take (0 .. 9, a mod track's number) */
        int source;                 /* 0 the demo race's cars (Demo<n>), 1 the AI racers (AI<n>) */
        int cars;                   /* 1 .. M3_RACERS */
        char screens[8][24];        /* where the race is shown and followed (default: main) */
        int nScreens;
        float shot, blend;          /* seconds a shot lasts; seconds the camera glides into the next one */
        char shots[8][12];          /* the shots' order: chase, tv, heli, side, front, clip */
        int nShots;
        M3CAM clips[4];             /* the shots of kind clip, in turn (Blender clips: car = true follows the car) */
        int nClips;
        int engines;                /* the cars' carAI_motor channel (off: silent, as the original's demo race) */
        float volume;               /* their volume in dB (0 = the sound's own; below: quieter) */
    } race;
    struct {                        /* lobby = {...}: the network players' cars in a row (the lobby's cars below) */
        int on;
        float pos[3];               /* the middle place (this machine's player) */
        float yaw;                  /* the row's direction in degrees (0: along +z) */
        float carYaw;               /* the cars' heading in degrees */
        float spacing, scale;
        char screens[4][24];        /* default: lobby */
        int nScreens;
        int labels;                 /* the names and ready states under the cars */
        float labelHeight;          /* the labels' point above the cars' place (m; the labels end there) */
    } lobby;
} M3CFG;

static M3CFG s_cfg;
static int s_suspended;             /* between gmrUnloadInterface and gmrLoadInterface */
static R3DSCENE *s_scene;           /* our own scene: the level's environment, props, models */
static char s_loadedLevel[128];     /* what s_scene holds ("" + s_haveLevel 0: nothing) */
static int s_loadedProps, s_haveLevel, s_levelFailed;
static struct { char path[128]; MODOBJ *root; } s_files[M3_FILES];   /* the mods' model files */
static int s_nFiles;
static int s_built, s_buildFailed;  /* the models are made */
static int s_nProps;
static R3DINST *s_props[M3_PROPS];
static R3D_CAMERA *s_cam;          /* the menu's view (gmscene.c viewCreate, view 0 while a scene shows) */
static float s_unwanted;            /* seconds the scene has not been wanted */
static int s_inView;                /* the race's view draw is drawing the menu's view (the hooks below) */
static int s_lit;
static TEXTURE *s_sky;
static char s_skyLoaded[64];
static int s_skyOwn;
/* the camera: where it is, the move it makes */
static float s_eye[3], s_look[3], s_fov = 60.0f;
static float s_fromEye[3], s_fromLook[3], s_fromFov, s_via[3];
static const M3CAM *s_to;
static M3CAM s_scriptCam;           /* rc.menu3dCamera's own camera (until the screen changes) */
static int s_useScript;
static float s_moveT, s_moveDur;
static float s_clipT;               /* the time into the camera's clip */
static MENU3DCLIPFN s_clipFn;       /* the camera clips' sampler (none yet: pos / target / fov) */
static int s_moveVia, s_camSet;
static char s_screen[24];
/* the car */
static R3DINST *s_apvCar;           /* the last car a screen's preview was given */
static char s_apvScreen[24];        /* on that screen */
static float s_carAngle;
/* the page menu */
static int s_page;                  /* the current page (index into s_cfg.pages) */
static char s_pageName[24];         /* its name (kept over a reload of the scripts) */
static char s_pageStack[8][24];     /* the pages that opened it, by name */
static int s_nPageStack;
static unsigned s_menuEpoch = 1;
static int s_exitAsked;
static GMPPROC s_clickProc;         /* a click waiting for a screen of this handler */
static int s_clickId;
static float s_clickWait;

static void raceDrop(int destroy);
static void lobbyDrop(int destroy);
static void viewSet(void);
static int raceView(void);
static int raceFar(const float *p);
static int raceRank(int rank);
/* the dip to black of a far camera change (the background race; rebuild only) */
#define M3_DIP 0.25f                /* seconds of each half */
static float s_dipT = -1.0f;        /* the time into the dip, < 0 none */
static int s_dipKind;               /* 1 the director's next shot, 2 a page into the race, 3 the race out to a page */
static int s_dipDone;               /* its cut is made */
static float s_dipAlpha;            /* the black drawn over the scene */
static void directorStep(float dt, int enter, float glide);
#define M3_RACERS 6

typedef struct M3RACER {
    struct RACERSREPLAY *rp;
    R3DINST *inst;
    char name[16];
    float m[16];
    float dist, speed;
    SNDCHAN *engine;                /* carAI_motor (race.engines) */
    float hist[64][4];              /* where it was (x, y, z, the distance driven), a ring: the chase camera's way */
    int nHist, hHead;
} M3RACER;

static M3RACER s_racers[M3_RACERS];
static int s_nRacers;
static MODOBJ *s_engineSnch;
/* the director */
static int s_dirOn;                 /* it has the camera */
static int s_dirShot, s_dirCount, s_dirCar, s_dirClip;
static float s_dirT, s_dirLen;
static float s_dirFix[3];           /* a TV shot's place */
static float s_dirEye[3], s_dirLook[3], s_dirFov;   /* the shot's own pose (smoothed) */
static float s_bEye[3], s_bLook[3], s_bFov, s_bT, s_bDur;   /* the glide into it */
static int s_dirFresh;              /* the shot's first frame */
static int s_dirCut;                /* the next shot comes at once, without a glide */

/* ---- helpers ---- */

static int menusUp(void)
{
    int i;
    if (s_suspended || (g_gameFlags & 0x20) || gmRaceScreen())
        return 0;
    for (i = 0; i < g_gmp.nScreens; i++) {   /* (a menu dialog among the screens: a message box over it keeps it) */
        GMPGROUP *g = g_gmp.screens[i];
        if (g && g->addr && g->addr->proc == gmrDialogProc)
            return 1;
    }
    return 0;
}

static int wanted(void)
{
    return g_modern.menu3d && s_cfg.active && menusUp();
}

int menu3dShowing(void)
{
    return wanted() && s_scene && s_built && !s_levelFailed && s_camSet;
}

static float ease(float t)
{
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    switch (s_cfg.ease) {
    case 1:
        return t;
    case 2:
        return t * t;
    case 3:
        return 1.0f - (1.0f - t) * (1.0f - t);
    }
    return t * t * (3.0f - 2.0f * t);
}

static void instReady(R3DINST *inst)
{
    objAllocVertNormals(inst->root, NULL);
    instUpdate(inst, 5);
    objCalcVertNormals(inst->root, NULL);
    objSetDirty(inst->root, 0xffffffffu);
}

/* the textures an object tree's faces use, put on the hardware (a level's textures are not loaded in the menus;
 * texLoad 0x46dcd0 as the model viewer does, devview.c); the objects counted */
static int texWalk(R3DOBJ *o, void *param)
{
    int f, l;
    if (!o)
        return 1;
    (*(int *)param)++;
    for (f = 0; f < o->nFaces && o->faces; f++)
        for (l = 0; l < o->faces[f].nLayers && o->faces[f].tex; l++) {
            TEXTURE *t = o->faces[f].tex[l];
            if (t && !(t->state & TEXS_UPLOADED))
                texLoad(t, NULL);
        }
    objForAll(o, texWalk, param);
    return 1;
}

static int treeTextures(R3DOBJ *root)
{
    int n = 0;
    R3DOBJ *o = root;
    if (!o)
        return 0;
    do {                                /* (the root and its siblings' ring) */
        texWalk(o, &n);
        o = o->next;
    } while (o && o != root && n < 100000);
    return n;
}

/* a mod's scene database by its path (read once, kept with the scene): its tree */
static MODOBJ *fileRoot(const char *path)
{
    TIOHANDLE *h;
    MODOBJ *root;
    int i;
    for (i = 0; i < s_nFiles; i++)
        if (!_stricmp(s_files[i].path, path))
            return s_files[i].root;
    if (s_nFiles >= M3_FILES) {
        logErr("Menu3d: more than %i model files", M3_FILES);
        return NULL;
    }
    if (!(h = tioInitFile(path, 5))) {      /* (the mods' files through tio, as GLOA's ANALYZE reads a level file) */
        logErr("Menu3d: %s can't be opened", path);
        return NULL;
    }
    root = modbLoadFile(NULL, 0, NULL, 0, 0);
    tiohTermHandle(tioGetHandle());
    if (!root)
        logErr("Menu3d: %s can't be read (damaged?)", path);
    lstrcpynA(s_files[s_nFiles].path, path, sizeof(s_files[0].path));
    s_files[s_nFiles++].root = root;
    return root;
}

/* ---- the level ---- */

static int propInst(MODOBJ *o, int msg, void *param)
{
    (void)msg;
    if (o->cls == MOD_INST && s_nProps < M3_PROPS) {
        MODINST *in = (MODINST *)o;
        INSTSTART d;
        R3DPROTO *p;
        const char *cls;
        if (modInstToStart(o, &d) && (p = gmLoadProto((MODOBJ *)param, s_scene, in->model)) != NULL) {
            cls = in->s174[0] ? in->s174 : p->name2;
            if (p->nSeq <= 0 && _stricmp(cls, "Car") && _strnicmp(in->model, "Car", 3)) {
                R3DINST *inst = instCreate(s_scene, p, &d);
                if (inst) {
                    instReady(inst);
                    treeTextures(inst->root);
                    s_props[s_nProps++] = inst;
                }
            }
        }
    }
    return modForAllChild(o, propInst, param);
}

/* the menu's view goes (the race makes its own views) */
static void viewDrop(void)
{
    if (s_cam && viewGet(0) == s_cam)
        viewDestroy(s_cam);
    s_cam = NULL;
}

static void unloadAll(void)
{
    int i;
    raceDrop(0);                        /* (its instances go with the scene) */
    lobbyDrop(0);
    for (i = 0; i < s_cfg.nModels; i++)
        s_cfg.models[i].inst = NULL;
    if (s_scene)
        sceneDestroy(s_scene);
    s_scene = NULL;
    viewDrop();
    gmUnloadWorld();                    /* (the level's world in g_scene, as GUNL lets a map go) */
    for (i = 0; i < s_nFiles; i++)
        if (s_files[i].root)
            modDestroy(s_files[i].root);
    s_nFiles = 0;
    s_loadedLevel[0] = 0;
    s_haveLevel = 0;
    s_nProps = 0;
    s_built = 0;
    if (s_sky && s_skyOwn)
        texDestroy(s_sky);
    s_sky = NULL;
    s_skyOwn = 0;
    s_skyLoaded[0] = 0;
}

/* the level: its world by the race's load (gmload.c gmLoadWorld: GLOA's steps into g_scene, the world systems'
 * GMP_INIT_MAP; the user, 2026-12-15: "load the track exactly as during the race, so nothing is missing"); the
 * static props into the menu's own scene */
static int loadLevel(void)
{
    const char *name = s_cfg.level;
    GMMAP *map;
    double t0 = (double)platCounter() / (double)platCounterFreq();
    if (!(s_scene = sceneCreate())) {
        logErr("Menu3d: no memory for the scene");
        return 0;
    }
    lstrcpynA(s_loadedLevel, name, sizeof(s_loadedLevel));
    s_loadedProps = s_cfg.props;
    s_haveLevel = 1;
    if (!name[0])
        return 1;
    if (!gmLoadWorld(name)) {
        logErr("Menu3d: level %s can't be loaded", name);
        return 0;
    }
    map = gmGetMap();
    if (s_cfg.props && map->model)
        modForAllChild(map->model, propInst, map->root);
    logMsg("Menu3d: level %s loaded as the race loads it: %i environment object(s), %i props, %.2f s", name,
           g_scene && g_scene->env ? treeTextures(g_scene->env) : 0, s_nProps,
           (double)platCounter() / (double)platCounterFreq() - t0);
    return 1;
}

/* ---- the models ---- */

static void modelPose(M3MODEL *m, float dt)
{
    float mt[16];
    int k;
    if (!m->inst)
        return;
    if (m->nPath >= 2) {                /* along the closed path: Catmull-Rom through the points */
        float len[M3_PATH], total = 0.0f, s, t, p[3], q[3], dir[3];
        int i, n = m->nPath, a, b, c, d;
        for (i = 0; i < n; i++) {
            const float *u = m->path[i], *v = m->path[(i + 1) % n];
            len[i] = sqrtf((v[0] - u[0]) * (v[0] - u[0]) + (v[1] - u[1]) * (v[1] - u[1]) + (v[2] - u[2]) * (v[2] - u[2]));
            total += len[i];
        }
        if (total < 0.01f)
            total = 0.01f;
        m->pathS = fmodf(m->pathS + m->pathSpeed * dt, total);
        if (m->pathS < 0.0f)
            m->pathS += total;
        for (s = m->pathS, i = 0; i < n - 1 && s > len[i]; i++)
            s -= len[i];
        t = len[i] > 1e-4f ? s / len[i] : 0.0f;
        a = (i + n - 1) % n, b = i, c = (i + 1) % n, d = (i + 2) % n;
        for (k = 0; k < 2; k++) {
            float tt = k ? t + 0.02f : t, t2 = tt * tt, t3 = t2 * tt, *o = k ? q : p;
            int j;
            for (j = 0; j < 3; j++)
                o[j] = 0.5f * (2.0f * m->path[b][j] + (-m->path[a][j] + m->path[c][j]) * tt +
                               (2.0f * m->path[a][j] - 5.0f * m->path[b][j] + 4.0f * m->path[c][j] - m->path[d][j]) * t2 +
                               (-m->path[a][j] + 3.0f * m->path[b][j] - 3.0f * m->path[c][j] + m->path[d][j]) * t3);
        }
        for (k = 0; k < 3; k++)
            dir[k] = q[k] - p[k];
        if (dir[0] * dir[0] + dir[2] * dir[2] < 1e-10f)
            dir[0] = 0.0f, dir[2] = 1.0f;
        mtxFromPosDirXZ(p, dir, mt);
        mtxScale(mt, m->scale, m->scale, m->scale, MTX_PRE);
    } else {
        static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        memcpy(mt, ident, sizeof(mt));
        mtxScale(mt, m->scale, m->scale, m->scale, MTX_POST);
        mtxRotZ(mt, m->rot[2], MTX_POST);
        mtxRotX(mt, m->rot[0], MTX_POST);
        mtxRotY(mt, m->rot[1], MTX_POST);
        mtxTranslate(mt, m->pos[0], m->pos[1], m->pos[2], MTX_POST);
    }
    instSetMatrix(m->inst, mt, MTX_SET);
    if (m->seq >= 0 && dt > 0.0f)
        instAdvance(m->inst, dt * m->animSpeed, 0, NULL);
    instMark(m->inst, 8);
    instUpdate(m->inst, m->inst->update | 5);
    instBounds(m->inst);
}

static void modelAnim(M3MODEL *m)
{
    int seq = -1;
    if (!m->inst)
        return;
    if (m->anim[0])
        seq = instFindSeq(m->inst, m->anim);
    else if (m->animIndex > 0)
        seq = m->animIndex - 1;
    if (seq >= m->inst->nSeq)
        seq = -1;
    if ((m->anim[0] || m->animIndex) && seq < 0)
        logWarn("Menu3d: model %s has no sequence %s", m->model, m->anim[0] ? m->anim : "of that number");
    if (seq < 0 && m->inst->nSeq > 0)
        seq = 0;                        /* (a skinned model needs a pose: its first sequence, as devview.c) */
    m->seq = seq;
    if (seq >= 0) {
        instSetSeq(m->inst, seq, 0.0f);
        instEvalSeq(m->inst);
    }
}

static int buildModels(void)
{
    int i, made = 0;
    for (i = 0; i < s_cfg.nModels; i++) {
        M3MODEL *m = &s_cfg.models[i];
        MODOBJ *root = m->file[0] ? fileRoot(m->file) : NULL;
        R3DPROTO *p;
        m->inst = NULL;
        if (m->file[0] && !root)
            continue;
        if (!(p = gmLoadProto(root, s_scene, m->model))) {
            logErr("Menu3d: model %s not found%s%s", m->model, m->file[0] ? " in " : "", m->file);
            continue;
        }
        if (!(m->inst = instCreate(s_scene, p, NULL))) {
            logErr("Menu3d: model %s can't be placed (the scene is full)", m->model);
            continue;
        }
        instReady(m->inst);
        if (m->car >= 0)
            carSetup(1, -1, m->inst, m->inst, m->car, 0, 0, 0, (unsigned)m->paint);
        treeTextures(m->inst->root);
        modelAnim(m);
        modelPose(m, 0.0f);
        made++;
    }
    if (s_cfg.nModels)
        logMsg("Menu3d: %i of %i model(s) placed", made, s_cfg.nModels);
    return 1;
}

static void dropModels(void)
{
    int i;
    for (i = 0; i < s_cfg.nModels; i++) {
        if (s_cfg.models[i].inst && s_scene)
            instDestroy(s_scene, s_cfg.models[i].inst);
        s_cfg.models[i].inst = NULL;
    }
    raceDrop(1);
    lobbyDrop(1);
    s_built = 0;
}

static void loadSky(void)
{
    if (!_stricmp(s_skyLoaded, s_cfg.skyTex) && (s_sky || !s_cfg.skyTex[0]))
        return;
    if (s_sky && s_skyOwn)
        texDestroy(s_sky);
    s_sky = NULL;
    s_skyOwn = 0;
    lstrcpynA(s_skyLoaded, s_cfg.skyTex, sizeof(s_skyLoaded));
    if (!s_cfg.skyTex[0])
        return;
    if ((s_sky = texFind(s_cfg.skyTex)) == NULL && texFindFile(s_cfg.skyTex, NULL) &&
        (s_sky = texCreate(s_cfg.skyTex, 3, 0)) != NULL)
        s_skyOwn = 1;
    if (s_sky && !(s_sky->state & TEXS_UPLOADED) && !texLoad(s_sky, NULL)) {
        if (s_skyOwn)
            texDestroy(s_sky);
        s_sky = NULL;
        s_skyOwn = 0;
    }
    if (!s_sky)
        logWarn("Menu3d: sky texture %s not found (a picture of the mod's Textures\\ folder or the game's)", s_cfg.skyTex);
}

/* ---- the cameras ---- */

/* the screen the camera and the models follow: the main menu's page (a page menu), "exit" while the Exit question
 * is up, else the onMenu name */
static const char *viewName(void)
{
    const char *scr = luaMenuScreen();
    if (!menu3dMenuOn())
        return scr;
    if (!strcmp(scr, "main")) {
        s_exitAsked = 0;
        return s_page < s_cfg.nPages ? s_cfg.pages[s_page].name : scr;
    }
    if (s_exitAsked && !strcmp(scr, "other"))
        return "exit";
    return scr;
}

static const M3CAM *camFor(const char *screen)
{
    int i;
    for (i = 0; i < s_cfg.nCams; i++)
        if (!_stricmp(s_cfg.cams[i].screen, screen))
            return &s_cfg.cams[i];
    for (i = 0; i < s_cfg.nCams; i++)
        if (!_stricmp(s_cfg.cams[i].screen, "default"))
            return &s_cfg.cams[i];
    for (i = 0; i < s_cfg.nCams; i++)
        if (!_stricmp(s_cfg.cams[i].screen, "main"))
            return &s_cfg.cams[i];
    return s_cfg.nCams ? &s_cfg.cams[0] : NULL;
}

static void moveTo(const M3CAM *c, float time)
{
    if (!c)
        return;
    s_clipT = 0.0f;
    if (!s_camSet || time <= 0.0f) {
        memcpy(s_eye, c->pos, sizeof(s_eye));
        memcpy(s_look, c->target, sizeof(s_look));
        s_fov = c->fov;
        s_to = c;
        s_moveDur = 0.0f;
        s_camSet = 1;
        return;
    }
    memcpy(s_fromEye, s_eye, sizeof(s_eye));
    memcpy(s_fromLook, s_look, sizeof(s_look));
    s_fromFov = s_fov;
    s_moveVia = c->hasVia;
    memcpy(s_via, c->via, sizeof(s_via));
    s_to = c;
    s_moveT = 0.0f;
    s_moveDur = time;
}

/* a table clip's pose t seconds in: the keys at fps * speed, linear between them; once holds the last key,
 * loop wraps, pingpong goes back and forth */
static void sampleKeys(const M3CAM *c, float t, float *pos, float *target, float *fov)
{
    const float (*k)[7] = (const float(*)[7])s_cfg.keys[c->key0];
    float f = t * c->fps * c->speed, u;
    int n = c->nKeys, i, j;
    if (n == 1 || f <= 0.0f)
        f = 0.0f;
    else if (c->mode == 1)
        f = f > (float)(n - 1) ? (float)(n - 1) : f;
    else if (c->mode == 2) {
        f = fmodf(f, 2.0f * (float)(n - 1));
        if (f > (float)(n - 1))
            f = 2.0f * (float)(n - 1) - f;
    } else
        f = fmodf(f, (float)n);
    i = (int)f;
    u = f - (float)i;
    i = i < 0 ? 0 : i >= n ? n - 1 : i;
    j = c->mode == 0 ? (i + 1) % n : (i + 1 < n ? i + 1 : i);
    for (n = 0; n < 3; n++) {
        pos[n] = k[i][n] + (k[j][n] - k[i][n]) * u;
        target[n] = k[i][3 + n] + (k[j][3 + n] - k[i][3 + n]) * u;
    }
    *fov = k[i][6] + (k[j][6] - k[i][6]) * u;
}

static void camStep(float dt)
{
    const char *scr = viewName();
    float t, e;
    int k, enter = 0, race, holdPage, holdRace;
    if (strcmp(scr, "other") && strcmp(scr, "none") && strcmp(scr, "newplayer") && _stricmp(scr, s_screen)) {
        int first = !s_screen[0] && !s_camSet;
        lstrcpynA(s_screen, scr, sizeof(s_screen));
        s_useScript = 0;
        moveTo(camFor(s_screen), first ? 0.0f : s_cfg.moveTime);
        enter = first ? 2 : 1;
        logLevel(5, "Menu3d: screen %s: camera %s\n", s_screen, raceView() ? "the race's director" :
                 s_to ? s_to->screen : "-");
    }
    if (!s_camSet)
        moveTo(camFor(s_screen[0] ? s_screen : "main"), 0.0f);
    race = raceView();
    if (enter == 1 && race != s_dirOn && s_dipT < 0.0f &&     /* (into the race / out of it, far: a dip to black) */
        (race ? raceFar(s_racers[raceRank(0)].m + 12) : s_to && raceFar(s_to->pos))) {
        s_dipT = 0.0f;
        s_dipKind = race ? 2 : 3;
        s_dipDone = 0;
    }
    if (s_dipT >= 0.0f) {
        s_dipT += dt;
        if (!s_dipDone && s_dipT >= M3_DIP) {   /* (black: the cut) */
            s_dipDone = 1;
            if (s_dipKind == 1)
                s_dirCut = 1;
            else if (s_dipKind == 2)
                s_dirOn = 0;            /* (the director starts without a glide) */
            else if (s_to) {
                s_dirOn = 0;
                moveTo(s_to, 0.0f);
            }
        }
        if (s_dipT >= 2.0f * M3_DIP)
            s_dipT = -1.0f;
    }
    s_dipAlpha = s_dipT < 0.0f ? 0.0f : s_dipT < M3_DIP ? s_dipT / M3_DIP : 1.0f - (s_dipT - M3_DIP) / M3_DIP;
    holdPage = s_dipT >= 0.0f && !s_dipDone && s_dipKind == 2;
    holdRace = s_dipT >= 0.0f && !s_dipDone && s_dipKind == 3;
    if ((race && !holdPage) || holdRace) {  /* (the background race's screens: the director has the camera) */
        directorStep(dt, enter && !holdRace && race, enter == 2 || (s_dipT >= 0.0f && s_dipKind == 2) ? 0.0f :
                     s_cfg.moveTime);
        return;
    }
    if (!holdPage)
        s_dirOn = 0;
    if (!s_to)
        return;
    {   /* the goal: the camera's own pose, or its clip's pose at the clip's time */
        float pos[3], target[3], fov = s_to->fov;
        memcpy(pos, s_to->pos, sizeof(pos));
        memcpy(target, s_to->target, sizeof(target));
        s_clipT += dt;
        if (s_to->nKeys > 0)
            sampleKeys(s_to, s_clipT, pos, target, &fov);
        else if (s_to->clip[0] && s_clipFn && !s_clipFn(s_to->clip, s_clipT, pos, target, &fov)) {
            memcpy(pos, s_to->pos, sizeof(pos));    /* (no such clip: the camera's pos / target / fov) */
            memcpy(target, s_to->target, sizeof(target));
            fov = s_to->fov;
        }
        if (s_moveDur <= 0.0f) {
            if (s_to->nKeys > 0 || (s_to->clip[0] && s_clipFn)) {
                memcpy(s_eye, pos, sizeof(s_eye));
                memcpy(s_look, target, sizeof(s_look));
                s_fov = fov;
            }
            return;
        }
        s_moveT += dt;
        t = s_moveT / s_moveDur;
        e = ease(t);
        for (k = 0; k < 3; k++) {
            if (s_moveVia) {            /* (a quadratic Bezier curve through the via point's pull) */
                float u = 1.0f - e;
                s_eye[k] = u * u * s_fromEye[k] + 2.0f * u * e * s_via[k] + e * e * pos[k];
            } else
                s_eye[k] = s_fromEye[k] + (pos[k] - s_fromEye[k]) * e;
            s_look[k] = s_fromLook[k] + (target[k] - s_fromLook[k]) * e;
        }
        s_fov = s_fromFov + (fov - s_fromFov) * e;
        if (t >= 1.0f)
            s_moveDur = 0.0f;
    }
}

void menu3dSetClipSampler(MENU3DCLIPFN fn)
{
    s_clipFn = fn;
}

/* ---- the car ---- */

static int onScreen(char (*list)[24], int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (!_stricmp(list[i], s_screen))
            return 1;
    return n == 0;
}


static R3DINST *liveInst(R3DINST *i)
{
    return i && i->magic && i->root ? i : NULL;
}

static R3DINST *carNow(void)
{
    const char *scr = luaMenuScreen();
    int look, c;
    if (!s_cfg.car.on)
        return NULL;
    if (!onScreen(s_cfg.car.screens, s_cfg.car.nScreens))
        return NULL;
    if (s_apvCar && !_stricmp(s_apvScreen, scr) && liveInst(s_apvCar))
        return s_apvCar;                /* (the screen's own choice: the garage, Quick race) */
    look = modLookSelected();
    if (look > 2 && liveInst(modCarPreview(look)))
        return modCarPreview(look);
    c = gsGetCar();
    return c >= 0 && c < 3 ? liveInst(g_menuCar[c]) : NULL;
}

void menu3dApvSet(GMPADDR *a, R3DINST *inst)
{
    if (!s_cfg.active || !a || a->nmb == 0x64d)     /* (the main menu's cycling preview is not a choice) */
        return;
    s_apvCar = inst;
    lstrcpynA(s_apvScreen, luaMenuScreen(), sizeof(s_apvScreen));
}

void menu3dCarsGone(void)
{
    s_apvCar = NULL;
}

int menu3dHidesPreview(void)
{
    return s_cfg.car.on && s_cfg.car.hidePreview && menu3dShowing();
}

float menu3dUi(int what)
{
    return what == 0 ? s_cfg.uiBack : what == 1 ? s_cfg.uiFrame : (float)s_cfg.uiBeams;
}

/* ---- the background race (race = {...}; native renderer, 2026-12-14, the user: "the main menu's background follows an AI
 * race") ----
 * The cars are the original demo race's (mode 6: the five cars of AIRace<track + 1> Demo1 .. 5, replaying the
 * recorded race of CarProfiles\Demo<n>(...) by time, the way 0x5035b0 drives a demo car) or a track's AI racers
 * (AI1 .. 5 and their recorded laps); racers.c racersReplay* loads and plays them. They are scene instances only:
 * no '$CAR' objects, no physics, collisions, race logic, HUD, timers, results, records, ghosts or saves. A demo
 * race's recording ends for all cars at once (228 s on Beach_1): all start again and the director cuts. AI laps go
 * on at their loop frame. Rebuild only, not in the original: the camera director (chase / TV / helicopter / side /
 * front shots and clips, cutting between the leading cars every few seconds with a glide) and the order of the
 * cars (by the distance each has driven, no checkpoints). Interim: the wheels do not turn or steer (their nodes
 * need the car's physics state, carpose.c); no dust, tyre traces, shadows or exhaust. */


static void raceDrop(int destroy)
{
    int i;
    for (i = 0; i < s_nRacers; i++) {
        M3RACER *r = &s_racers[i];
        if (r->engine)
            sndChannelDestroy(r->engine);
        if (r->inst && destroy && s_scene)
            instDestroy(s_scene, r->inst);
        racersReplayFree(r->rp);
    }
    if (s_nRacers)
        logLevel(5, "Menu3d: race: %i car(s) dropped\n", s_nRacers);
    memset(s_racers, 0, sizeof(s_racers));
    s_nRacers = 0;
    s_dirOn = 0;
    s_dipT = -1.0f;
    s_dipAlpha = 0.0f;
}

static void raceBuild(void)
{
    int n, car, paint;
    char proto[8];
    if (!s_cfg.race.on)
        return;
    for (n = 1; n <= 5 && s_nRacers < s_cfg.race.cars; n++) {
        M3RACER *r = &s_racers[s_nRacers];
        R3DPROTO *p;
        struct RACERSREPLAY *rp = racersReplayLoad(s_cfg.race.track, s_cfg.race.source, n);
        if (!rp)
            continue;
        racersReplayInfo(rp, &car, &paint, r->name, sizeof(r->name));
        _snprintf(proto, sizeof(proto), "Car%d", car + 1);
        if (!(p = gmLoadProto(NULL, s_scene, proto)) || !(r->inst = instCreate(s_scene, p, NULL))) {
            logErr("Menu3d: race: %s can't be placed", proto);
            racersReplayFree(rp);
            continue;
        }
        r->rp = rp;
        instReady(r->inst);
        carSetup(1, -1, r->inst, r->inst, car, 0, 0, 0, (unsigned)paint);
        treeTextures(r->inst->root);
        if (s_cfg.race.engines) {
            if (!s_engineSnch)
                s_engineSnch = modFindName(modGetDBRoot(), "carAI_motor", MOD_SNCH, 0);
            if (s_engineSnch && (r->engine = sndChannelCreate(s_engineSnch)) != NULL)
                sndChannelSetVolume(r->engine, s_cfg.race.volume);
        }
        s_nRacers++;
    }
    s_dirCut = 1;
    logMsg("Menu3d: race: %i car(s) of track %i's %s, engines %s", s_nRacers, s_cfg.race.track,
           s_cfg.race.source ? "AI racers" : "demo race", s_cfg.race.engines ? "on" : "off");
}

static int raceView(void)
{
    return s_cfg.race.on && s_nRacers > 0 && !s_useScript && onScreen(s_cfg.race.screens, s_cfg.race.nScreens);
}

/* the engines as the AI's (0x50a720: sound 0 while faster than 2 km/h), placed at the cars; silent off the race's
 * screens */
static void raceSound(int on)
{
    int i;
    for (i = 0; i < s_nRacers; i++) {
        M3RACER *r = &s_racers[i];
        float pos[3], front[3], vel[3];
        if (!r->engine)
            continue;
        if (!on || r->speed * 3.6f < 2.0f) {
            sndChannelPlay(r->engine, -1);
            continue;
        }
        memcpy(pos, r->m + 12, sizeof(pos));
        memcpy(front, r->m + 8, sizeof(front));
        vel[0] = front[0] * r->speed, vel[1] = front[1] * r->speed, vel[2] = front[2] * r->speed;
        sndChannelSetPos(r->engine, pos, vel, front);
        sndChannelPlay(r->engine, 0);
    }
    {   /* (a log line every 10 s while they play: how many are heard) */
        static unsigned last;
        unsigned now = platTicksMs();
        if (on && s_cfg.race.engines && now - last > 10000u) {
            int heard = 0;
            last = now;
            for (i = 0; i < s_nRacers; i++)
                heard += s_racers[i].engine && sndChannelHeard(s_racers[i].engine);
            logLevel(5, "Menu3d: race: %i of %i engine(s) heard\n", heard, s_nRacers);
        }
    }
}

static void raceStep(float dt)
{
    int i, ended = 0;
    for (i = 0; i < s_nRacers; i++) {
        M3RACER *r = &s_racers[i];
        ended |= racersReplayStep(r->rp, dt, r->m, &r->dist, &r->speed);
        if (!r->nHist || r->dist - r->hist[r->hHead][3] > 0.1f) {
            r->hHead = (r->hHead + 1) & 63;
            memcpy(r->hist[r->hHead], r->m + 12, 3 * sizeof(float));
            r->hist[r->hHead][3] = r->dist;
            r->nHist += r->nHist < 64;
        }
    }
    if (ended && s_cfg.race.source == 0) {     /* (the demo's recording is over: it starts again) */
        for (i = 0; i < s_nRacers; i++)
            racersReplayRestart(s_racers[i].rp);
        for (i = 0; i < s_nRacers; i++) {
            racersReplayStep(s_racers[i].rp, 0.0f, s_racers[i].m, &s_racers[i].dist, &s_racers[i].speed);
            s_racers[i].nHist = 0;
        }
        s_dirCut = 1;
        logLevel(5, "Menu3d: race: the demo race starts again\n");
    }
    for (i = 0; i < s_nRacers; i++) {
        M3RACER *r = &s_racers[i];
        instSetMatrix(r->inst, r->m, MTX_SET);
        instMark(r->inst, 8);
        instUpdate(r->inst, r->inst->update | 5);
        instBounds(r->inst);
    }
    raceSound(wanted() && raceView());
}

/* the car at place `rank` (0 the leader) by the distance driven */
static int raceRank(int rank)
{
    int idx[M3_RACERS], i, j, k;
    for (i = 0; i < s_nRacers; i++)
        idx[i] = i;
    for (i = 1; i < s_nRacers; i++)
        for (j = i; j > 0 && s_racers[idx[j]].dist > s_racers[idx[j - 1]].dist; j--)
            k = idx[j], idx[j] = idx[j - 1], idx[j - 1] = k;
    rank = rank < 0 ? 0 : rank >= s_nRacers ? s_nRacers - 1 : rank;
    return idx[rank];
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* the car's place, its heading on the ground (x, z) and its right */
static void raceCarFrame(const M3RACER *r, float *p, float *fwd, float *right)
{
    float l;
    memcpy(p, r->m + 12, 3 * sizeof(float));
    fwd[0] = r->m[8], fwd[1] = 0.0f, fwd[2] = r->m[10];
    l = sqrtf(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if (l < 1e-4f)
        fwd[0] = 0.0f, fwd[2] = 1.0f;
    else
        fwd[0] /= l, fwd[2] /= l;
    right[0] = fwd[2], right[1] = 0.0f, right[2] = -fwd[0];
}

/* where the car was `back` metres ago on its way (the way is free of rocks and walls: the camera follows it);
 * 0 while it has not driven that far */
static int raceBehind(const M3RACER *r, float back, float *out)
{
    int i, k;
    for (i = 0; i < r->nHist; i++) {
        k = (r->hHead - i) & 63;
        if (r->dist - r->hist[k][3] >= back) {
            memcpy(out, r->hist[k], 3 * sizeof(float));
            return 1;
        }
    }
    return 0;
}

static const char *shotName(int k)
{
    return s_cfg.race.nShots ? s_cfg.race.shots[k % s_cfg.race.nShots] : "chase";
}

static const int s_ranks[10] = {0, 1, 0, 2, 0, 1, 0, 2, 1, 0};     /* the shots' cars by place (the leaders: mostly
                                                                     * the first, then the second and the third) */

/* the car the next shot will follow */
static int nextCar(void)
{
    return raceRank(s_ranks[s_dirCount % 10]);
}

/* the place is farther than a glide should go from the camera (a glide through the level's rocks and walls shows
 * their insides: such a change is a cut in a dip to black instead) */
static int raceFar(const float *p)
{
    float x = p[0] - s_eye[0], y = p[1] - s_eye[1], z = p[2] - s_eye[2];
    return x * x + y * y + z * z > 8.0f * 8.0f;
}

static void nextShot(void)
{
    const int *ranks = s_ranks;
    const char *kind;
    float p[3], f[3], rt[3];
    M3RACER *r;
    int k;
    s_dirShot = s_dirCount++;
    kind = shotName(s_dirShot);
    s_dirCar = raceRank(ranks[s_dirShot % 10]);
    s_dirT = 0.0f;
    s_dirLen = s_cfg.race.shot;
    s_dirFresh = 1;
    r = &s_racers[s_dirCar];
    raceCarFrame(r, p, f, rt);
    if (!_stricmp(kind, "tv")) {        /* (on the car's own way up to 2 s ahead - free ground -, a little aside and
                                         * up: the car comes towards it and goes by; the farthest of 2, 1.5, 1 s
                                         * whose way there is nearly straight, so no wall stands between) */
        float side = (s_dirShot & 2) ? 0.35f : -0.35f, q[3], w[3], ahead;
        for (ahead = 2.0f; ahead >= 1.0f; ahead -= 0.5f) {
            float t, worst = 0.0f;
            racersReplayPeek(r->rp, ahead, q);
            for (t = 0.25f; t < ahead; t += 0.25f) {
                float d[3], u[3], l2, h, e;
                racersReplayPeek(r->rp, t, w);
                for (k = 0; k < 3; k++)
                    d[k] = q[k] - p[k], u[k] = w[k] - p[k];
                l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                h = l2 > 1e-6f ? clampf((u[0] * d[0] + u[1] * d[1] + u[2] * d[2]) / l2, 0.0f, 1.0f) : 0.0f;
                for (k = 0, e = 0.0f; k < 3; k++)
                    e += (u[k] - d[k] * h) * (u[k] - d[k] * h);
                worst = e > worst ? e : worst;
            }
            if (worst < 1.0f)           /* (within 1 m of the straight line) */
                break;
        }
        for (k = 0; k < 3; k++)
            s_dirFix[k] = q[k] + rt[k] * side;
        s_dirFix[1] = q[1] + 0.9f;
    } else if (!_stricmp(kind, "clip") && s_cfg.race.nClips) {
        const M3CAM *c = &s_cfg.race.clips[s_dirClip = s_dirShot % s_cfg.race.nClips];
        s_dirLen = clampf((float)c->nKeys / (c->fps * c->speed), 2.0f, 20.0f);
    }
    logLevel(5, "Menu3d: race: shot %i %s on %s (place %i)\n", s_dirShot, kind, r->name, ranks[s_dirShot % 10] + 1);
}

/* the shot's own pose this frame (smoothed towards where it wants to be) */
static void shotPose(float dt)
{
    const char *kind = shotName(s_dirShot);
    const M3RACER *r = &s_racers[s_dirCar];
    float p[3], f[3], rt[3], eye[3], look[3], fov = 55.0f, rateEye = 6.0f, rateLook = 10.0f, a, b;
    int k;
    raceCarFrame(r, p, f, rt);
    if (!_stricmp(kind, "clip") && s_cfg.race.nClips) {
        const M3CAM *c = &s_cfg.race.clips[s_dirClip];
        float cp[3], ct[3];
        sampleKeys(c, s_dirT, cp, ct, &fov);
        if (c->carRel)
            for (k = 0; k < 3; k++) {   /* (the keys in the car's frame: x right, y up, z ahead) */
                eye[k] = r->m[12 + k] + cp[0] * r->m[k] + cp[1] * r->m[4 + k] + cp[2] * r->m[8 + k];
                look[k] = r->m[12 + k] + ct[0] * r->m[k] + ct[1] * r->m[4 + k] + ct[2] * r->m[8 + k];
            }
        else
            memcpy(eye, cp, sizeof(eye)), memcpy(look, ct, sizeof(look));
        rateEye = rateLook = 0.0f;      /* (a clip is played as made) */
    } else if (!_stricmp(kind, "tv")) {
        float d;
        memcpy(eye, s_dirFix, sizeof(eye));
        for (k = 0; k < 3; k++)
            look[k] = p[k];
        look[1] += 0.1f;
        d = sqrtf((eye[0] - p[0]) * (eye[0] - p[0]) + (eye[1] - p[1]) * (eye[1] - p[1]) + (eye[2] - p[2]) * (eye[2] - p[2]));
        fov = clampf(2.0f * atanf(1.6f / (d > 0.1f ? d : 0.1f)) * 57.29578f, 14.0f, 60.0f);
        rateEye = 0.0f;
        rateLook = 8.0f;
        if (s_dirT > 1.5f && d > 18.0f)     /* (the car is gone by: the next shot) */
            s_dirLen = s_dirT;
    } else if (!_stricmp(kind, "heli")) {
        for (k = 0; k < 3; k++)
            eye[k] = p[k] - f[k] * 3.5f, look[k] = p[k] + f[k] * 1.0f;
        eye[1] = p[1] + 4.5f;
        fov = 50.0f, rateEye = 2.5f, rateLook = 6.0f;
    } else if (!_stricmp(kind, "side")) {
        float s = (s_dirShot & 1) ? 1.6f : -1.6f;
        for (k = 0; k < 3; k++)
            eye[k] = p[k] + rt[k] * s + f[k] * 0.4f, look[k] = p[k] + f[k] * 0.4f;
        eye[1] = p[1] + 0.35f, look[1] = p[1] + 0.1f;
        fov = 50.0f, rateEye = 7.0f, rateLook = 12.0f;
    } else if (!_stricmp(kind, "front")) {  /* (where the car will be in 1 s, looking back at it) */
        racersReplayPeek(r->rp, 1.0f, eye);
        for (k = 0; k < 3; k++)
            look[k] = p[k];
        eye[1] += 0.5f, look[1] = p[1] + 0.1f;
        fov = 50.0f, rateEye = 3.0f, rateLook = 10.0f;
    } else {                            /* chase: on the car's way 2 m behind it, above it */
        float q[3];
        if (raceBehind(r, 2.0f, q))
            memcpy(eye, q, sizeof(eye));
        else
            for (k = 0; k < 3; k++)
                eye[k] = p[k] - f[k] * 2.0f;
        for (k = 0; k < 3; k++)
            look[k] = p[k] + f[k] * 1.4f;
        eye[1] = (eye[1] > p[1] ? eye[1] : p[1]) + 0.75f, look[1] = p[1] + 0.15f;
        fov = 58.0f, rateEye = 4.0f;
    }
    a = rateEye > 0.0f && !s_dirFresh ? 1.0f - expf(-rateEye * dt) : 1.0f;
    b = rateLook > 0.0f && !s_dirFresh ? 1.0f - expf(-rateLook * dt) : 1.0f;
    for (k = 0; k < 3; k++) {
        s_dirEye[k] += (eye[k] - s_dirEye[k]) * a;
        s_dirLook[k] += (look[k] - s_dirLook[k]) * b;
    }
    if (_stricmp(kind, "clip")) {
        float d[3], l;
        if (s_dirEye[1] < p[1] + 0.2f)  /* (not under the car's ground) */
            s_dirEye[1] = p[1] + 0.2f;
        for (k = 0; k < 3; k++)
            d[k] = s_dirEye[k] - p[k];
        l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l < 1.5f && l > 1e-4f && _stricmp(kind, "tv"))  /* (not run into by the car it follows) */
            for (k = 0; k < 3; k++)
                s_dirEye[k] = p[k] + d[k] * 1.5f / l;
    }
    s_dirFov += (fov - s_dirFov) * (s_dirFresh ? 1.0f : 1.0f - expf(-4.0f * dt));
    s_dirFresh = 0;
}

/* the director's frame: enter = the race's screen just came (glide seconds from the page's camera) */
static void directorStep(float dt, int enter, float glide)
{
    int k;
    float e;
    if (enter || !s_dirOn) {
        memcpy(s_bEye, s_eye, sizeof(s_bEye));
        memcpy(s_bLook, s_look, sizeof(s_bLook));
        s_bFov = s_fov;
        s_bT = 0.0f;
        s_bDur = glide;
        s_dirOn = 1;
        nextShot();
    } else if (!s_dirCut && s_dirT >= s_dirLen && s_dipT < 0.0f && raceFar(s_racers[nextCar()].m + 12)) {
        s_dipT = 0.0f;                  /* (the next shot is far: a dip to black, the cut in it) */
        s_dipKind = 1;
        s_dipDone = 0;
        s_dirLen = s_dirT + 2.0f * M3_DIP + 1.0f;
    } else if (s_dirCut || s_dirT >= s_dirLen) {
        memcpy(s_bEye, s_eye, sizeof(s_bEye));
        memcpy(s_bLook, s_look, sizeof(s_bLook));
        s_bFov = s_fov;
        s_bT = 0.0f;
        s_bDur = s_dirCut ? 0.0f : s_cfg.race.blend;
        nextShot();
    }
    s_dirCut = 0;
    s_dirT += dt;
    shotPose(dt);
    s_bT += dt;
    e = s_bDur > 0.0f ? ease(s_bT / s_bDur) : 1.0f;
    for (k = 0; k < 3; k++) {
        s_eye[k] = s_bEye[k] + (s_dirEye[k] - s_bEye[k]) * e;
        s_look[k] = s_bLook[k] + (s_dirLook[k] - s_bLook[k]) * e;
    }
    s_fov = s_bFov + (s_dirFov - s_bFov) * e;
    s_camSet = 1;
}

/* sound.c's listener while the race's engines are heard in the menus (the menus have no view of their own) */
const float *menu3dListener(void)
{
    return s_cam && s_nRacers && s_cfg.race.engines && menu3dShowing() ? s_cam->world : NULL;
}

/* ---- the lobby's cars (lobby = {...}; native renderer, 2026-12-15, the user: "in the multiplayer lobby everybody's own car
 * shows, like the team mates' characters in Fortnite") ----
 * Rebuild only, not in the original. Every player of the network session stands in a row on the lobby's screens:
 * this machine's player in the middle, the others beside it, right and left in turn, in the order of the session's
 * records (gmnet.c g_netRec). A car is the one the player's record carries, which the lobby already syncs between
 * the players (the original's '_CAR' and 'SKIN', the rebuild's 'LOOK' and 'MSKN'; no protocol change): the look and
 * the paint are resolved as the race resolves a network racer's (racers.c createCar / modLook: modCarForNet, a
 * registered skin by modSkinNetFind; an added car this machine does not have is the game's car it drives as, with
 * paint 0 .. 3). A record's car or paint changing makes its car again; a player joining or leaving fills or empties
 * a place. Above each car: the name (with "[HOST] " for the host, gmRaceNetShownName) in the player's chat colour,
 * and the ready state (the table's texts 0xa7a3 / 0xa7a4 in capitals, READY green, NOT READY red). Empty places
 * show nothing. */

typedef struct M3LOBBYCAR {
    R3DINST *inst;
    char sig[160];                  /* what the car was made of: car, look, paint, skin id */
    int rec;                        /* the record shown, -1 none */
    float pos[3];
} M3LOBBYCAR;

static M3LOBBYCAR s_lobby[M3_LOBBY];

static void lobbyDrop(int destroy)
{
    int i;
    for (i = 0; i < M3_LOBBY; i++) {
        if (s_lobby[i].inst && destroy && s_scene)
            instDestroy(s_scene, s_lobby[i].inst);
        memset(&s_lobby[i], 0, sizeof(s_lobby[i]));
        s_lobby[i].rec = -1;
    }
}

static int lobbyView(void)
{
    return s_cfg.lobby.on && onScreen(s_cfg.lobby.screens, s_cfg.lobby.nScreens) && netSessionGetActive() &&
           gmRaceNetCount() > 0;
}

/* a record's car in the scene, as racers.c createCar / modLook make a network racer's */
static R3DINST *lobbyCarMake(int rec)
{
    char name[0x40];
    int car = gmRaceNetGetCar(rec), paint = gmRaceNetGetPart(rec, 3), look, skin = -1;
    R3DPROTO *p;
    R3DINST *inst;
    if (car < 0 || car > 2)
        car = 0;
    look = modCarForNet(gmRaceNetGetLook(rec), car);
    if (gmRaceNetGetSkinId(rec)[0]) {
        int l = look >= 0 ? look : car;
        if ((skin = modSkinNetFind(l, gmRaceNetGetSkinId(rec))) >= 0)
            look = l;
    }
    modCarProtoName(look, car, 0, name, sizeof(name));
    if (!(p = gmLoadProto(NULL, s_scene, name)) && look >= 0) {
        logErr("Menu3d: lobby: the added car's model %s is missing: the game's car", name);
        look = -1, skin = -1;
        modCarProtoName(-1, car, 0, name, sizeof(name));
        p = gmLoadProto(NULL, s_scene, name);
    }
    if (!p || !(inst = instCreate(s_scene, p, NULL))) {
        logErr("Menu3d: lobby: %s can't be placed", name);
        return NULL;
    }
    instReady(inst);
    carSetup(1, -1, inst, inst, car, (unsigned)gmRaceNetGetPart(rec, 1) & 3, (unsigned)gmRaceNetGetPart(rec, 0) & 3,
             (unsigned)gmRaceNetGetPart(rec, 2) & 3, (unsigned)(look < 0 && (paint < 0 || paint > 3) ? 0 : paint));
    if (look >= 0) {
        if (skin >= 0)
            modCarPaintSkin(look, inst, skin);
        else
            modCarPaintOwn(look, inst, paint);
    }
    treeTextures(inst->root);
    logLevel(5, "Menu3d: lobby: %s: %s, paint %i%s%s\n", gmRaceNetName(rec), name, paint,
             gmRaceNetGetLook(rec)[0] && look < 0 ? " (its added car is not here: the game's car)" : "",
             skin >= 0 ? ", its registered skin" : "");
    return inst;
}

/* the places: this machine's player in the middle, the others to the right and the left in turn */
static void lobbyStep(void)
{
    static const int off[M3_LOBBY] = {0, 1, -1, 2, -2, 3};
    int order[M3_LOBBY], n = 0, i, k, count;
    if (!s_cfg.lobby.on)
        return;
    count = netSessionGetActive() ? gmRaceNetCount() : 0;
    for (i = 0; i < count && n < M3_LOBBY; i++)     /* (this machine's record first) */
        if (gmRaceNetRec(i)->type == 1)
            order[n++] = i;
    for (i = 0; i < count && n < M3_LOBBY; i++)
        if (gmRaceNetRec(i)->type != 1)
            order[n++] = i;
    for (k = 0; k < M3_LOBBY; k++) {
        M3LOBBYCAR *c = &s_lobby[k];
        char sig[sizeof(c->sig)];
        float m[16], a = s_cfg.lobby.yaw * 0.017453292f, d = (float)off[k] * s_cfg.lobby.spacing;
        static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        sig[0] = 0;
        if (k < n)
            _snprintf(sig, sizeof(sig), "%i|%s|%i|%.40s|%.40s", gmRaceNetGetCar(order[k]), gmRaceNetGetLook(order[k]),
                      gmRaceNetGetPart(order[k], 3), gmRaceNetGetSkinId(order[k]), gmRaceNetGetSkinId(order[k]) + 40);
        sig[sizeof(sig) - 1] = 0;
        c->rec = k < n ? order[k] : -1;
        if (strcmp(sig, c->sig)) {      /* (joined, left, or another car / paint) */
            if (c->inst)
                instDestroy(s_scene, c->inst);
            c->inst = sig[0] ? lobbyCarMake(order[k]) : NULL;
            memcpy(c->sig, sig, sizeof(sig));
            if (!sig[0])
                logLevel(5, "Menu3d: lobby: place %i empty\n", k);
        }
        c->pos[0] = s_cfg.lobby.pos[0] + sinf(a) * d;
        c->pos[1] = s_cfg.lobby.pos[1];
        c->pos[2] = s_cfg.lobby.pos[2] + cosf(a) * d;
        if (!c->inst)
            continue;
        memcpy(m, ident, sizeof(m));
        mtxScale(m, s_cfg.lobby.scale, s_cfg.lobby.scale, s_cfg.lobby.scale, MTX_POST);
        mtxRotY(m, s_cfg.lobby.carYaw, MTX_POST);
        mtxTranslate(m, c->pos[0], c->pos[1], c->pos[2], MTX_POST);
        instSetMatrix(c->inst, m, MTX_SET);
        instMark(c->inst, 8);
        instUpdate(c->inst, c->inst->update | 5);
        instBounds(c->inst);
    }
}

/* a point of the world on the screen (the scene camera's eye, target and vertical field of view); 0 behind it */
static int lobbyProject(const float *p, float *sx, float *sy)
{
    float f[3], r[3], u[3], d[3], l, x, y, z, t, asp = (float)g_screenW / (float)(g_screenH > 0 ? g_screenH : 1);
    int k;
    for (k = 0; k < 3; k++)
        f[k] = s_look[k] - s_eye[k], d[k] = p[k] - s_eye[k];
    l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-6f)
        return 0;
    for (k = 0; k < 3; k++)
        f[k] /= l;
    r[0] = -f[2], r[1] = 0.0f, r[2] = f[0];     /* (the camera's right on the screen: forward x up, y up) */
    l = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (l < 1e-6f)
        return 0;
    r[0] /= l, r[2] /= l;
    u[0] = r[1] * f[2] - r[2] * f[1], u[1] = r[2] * f[0] - r[0] * f[2], u[2] = r[0] * f[1] - r[1] * f[0];
    z = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
    if (z < 0.05f)
        return 0;
    x = d[0] * r[0] + d[1] * r[1] + d[2] * r[2];
    y = d[0] * u[0] + d[1] * u[1] + d[2] * u[2];
    t = tanf(s_fov * 0.5f * 0.017453292f);
    *sx = (1.0f + x / (z * t * asp)) * 0.5f * (float)g_screenW;
    *sy = (1.0f - y / (z * t)) * 0.5f * (float)g_screenH;
    return 1;
}

/* a label line centred on x, with a dark shadow (the sand behind it is bright) */
static void lobbyText(FONT *font, const char *text, float x, float y, unsigned color)
{
    float rc[4];
    rc[0] = x - 199.0f, rc[1] = y + 1.0f, rc[2] = x + 201.0f, rc[3] = y + 64.0f;
    fontDrawTextF(font, text, rc, FONT_PROP | FONT_HCENTER, 0xc0000000u);
    rc[0] -= 1.0f, rc[1] -= 1.0f, rc[2] -= 1.0f, rc[3] -= 1.0f;
    fontDrawTextF(font, text, rc, FONT_PROP | FONT_HCENTER, color);
}

/* the names and the ready states above the cars (after the scene, before the menus' widgets; the user, 2026-12-15:
 * "above the cars, whether they are ready or not, and their names"): READY green, NOT READY red */
static void lobbyLabels(void)
{
    FONT *font = g_fontSmash20 && fontReady(g_fontSmash20) ? g_fontSmash20 : g_sysFont;
    int k, lh;
    if (!font || !s_cfg.lobby.labels)
        return;
    lh = fontLineHeight(font);
    for (k = 0; k < M3_LOBBY; k++) {
        const M3LOBBYCAR *c = &s_lobby[k];
        float p[3], sx, sy;
        char state[64];
        int ready;
        if (!c->inst || c->rec < 0 || c->rec >= gmRaceNetCount())
            continue;
        memcpy(p, c->pos, sizeof(p));
        p[1] += s_cfg.lobby.labelHeight;
        if (!lobbyProject(p, &sx, &sy))
            continue;
        ready = gmRaceNetIsReady(c->rec);     /* (the record's '_RDY' bit 1, synced by the lobby: live) */
        lstrcpynA(state, (const char *)crsConvertPtr(ready ? 0xa7a3 : 0xa7a4), sizeof(state));
        CharUpperA(state);
        /* (above the car, ending at the label point: the name, then its state right under it) */
        lobbyText(font, gmRaceNetShownName(c->rec), sx, sy - (float)lh * 1.7f,
                  0xff000000u | (chatColourOf(gmRaceNetGetColour(c->rec)) & 0xffffffu));
        lobbyText(font, state, sx, sy - (float)lh * 0.9f, ready ? 0xff40ff40u : 0xffff4840u);
    }
}

/* ---- the frame and the draw ---- */

/* the click menumain.c asked for, once the opened screen is on top and done sliding in (as menutest.c click: the
 * focus, then the click; the widget refuses it when it is not selectable) */
static void pendingClick(float dt)
{
    GMPGROUP *g = gmpGetTopScreen();
    GMPADDR *a;
    int pos[2] = {0, 0};
    if (!s_clickProc)
        return;
    if ((s_clickWait -= dt) < 0.0f) {
        logWarn("Menu3d: the screen for the click on 0x%x did not come up", s_clickId);
        s_clickProc = NULL;
        return;
    }
    if (!g || gmrDialogHandler(g) != s_clickProc || gmpGroupIsBusy(g))
        return;
    if ((a = gmpGroupFind(g, GMR_BTN, s_clickId)) != NULL) {
        logLevel(5, "Menu3d: menu: click 0x%x on the opened screen\n", s_clickId);
        gmpSendMsg(a, 0x71, pos, NULL);
        gmpSendMsg(a, 0x73, pos, NULL);
    } else
        logWarn("Menu3d: the opened screen has no button 0x%x", s_clickId);
    s_clickProc = NULL;
}

void menu3dFrame(float dt)
{
    int i;
    pendingClick(dt);
    if (!wanted()) {
        if (s_nRacers)
            raceSound(0);
        viewDrop();
        if ((s_haveLevel || s_scene) && (s_unwanted += dt) > 0.5f)
            unloadAll();                /* (the level's world goes with it - its sea's sound -, not for a frame
                                         * between two screens) */
        return;
    }
    s_unwanted = 0.0f;
    if (!s_haveLevel || _stricmp(s_loadedLevel, s_cfg.level) || s_loadedProps != s_cfg.props) {
        if (s_levelFailed && !_stricmp(s_loadedLevel, s_cfg.level) && s_loadedProps == s_cfg.props)
            return;                     /* (failed: not tried again every frame; a new rc.menu3d tries again) */
        unloadAll();
        s_levelFailed = !loadLevel();
        lstrcpynA(s_loadedLevel, s_cfg.level, sizeof(s_loadedLevel));
        s_loadedProps = s_cfg.props;
        if (s_levelFailed)
            return;
    }
    if (s_levelFailed || !s_scene)
        return;
    if (!s_built) {
        buildModels();
        raceBuild();
        s_built = 1;
    }
    loadSky();
    if (s_nRacers)
        raceStep(dt);
    if (lobbyView())
        lobbyStep();
    camStep(dt);
    for (i = 0; i < s_cfg.nModels; i++)
        modelPose(&s_cfg.models[i], dt);
    s_carAngle = fmodf(s_carAngle + s_cfg.car.spin * dt, 360.0f);
    viewSet();                          /* (before the frame's 0x67: the views' tests see this frame's camera) */
    gmWorldTick();                      /* (the level's water and splashes: the race's frame, gmload.c) */
    luaEvMenu3dFrame(dt);
}

static void drawCar(R3DINST *car)
{
    float keep[16], m[16];
    static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    memcpy(keep, car->matrix, sizeof(keep));
    memcpy(m, ident, sizeof(m));
    mtxScale(m, s_cfg.car.scale, s_cfg.car.scale, s_cfg.car.scale, MTX_POST);
    mtxRotY(m, s_cfg.car.yaw + s_carAngle, MTX_POST);
    mtxTranslate(m, s_cfg.car.pos[0], s_cfg.car.pos[1], s_cfg.car.pos[2], MTX_POST);
    instSetMatrix(car, m, MTX_SET);     /* (the preview's instance, lent: its own place back after the draw) */
    instUpdate(car, car->update | 5);
    instBounds(car);
    treeTextures(car->root);
    rendInstDraw(car, NULL);
    rendFlushBlended();                 /* (its glass while it stands here) */
    instSetMatrix(car, keep, MTX_SET);
    instUpdate(car, car->update | 5);
    instBounds(car);
}

/* gmscene.c drawView's hooks for the menu's view: the scene's lights before the environment */
void menu3dViewLights(void)
{
    if (!s_inView)
        return;
    s_lit = 0;
    if (s_cfg.nLights) {
        float pos[M3_LIGHTS][4], col[M3_LIGHTS][4], dir[M3_LIGHTS][4];
        int i;
        for (i = 0; i < s_cfg.nLights; i++) {
            memcpy(pos[i], s_cfg.light[i][0], sizeof(pos[i]));
            memcpy(col[i], s_cfg.light[i][1], sizeof(col[i]));
            memcpy(dir[i], s_cfg.light[i][2], sizeof(dir[i]));
        }
        s_lit = ptLightViewCustom((const float(*)[4])pos, (const float(*)[4])col, (const float(*)[4])dir,
                                  s_cfg.nLights);
    }
    if (s_cfg.fog)                      /* (a scene's own fog over the level's, FOG$) */
        rhwSetFog(0xff000000u | s_cfg.fogColor, s_cfg.fogNear, s_cfg.fogFar, 0.0f);
}

/* ... the props, models and cars after the game objects (before the blended pass) */
void menu3dViewObjects(void)
{
    R3DINST *car;
    int i;
    if (!s_inView)
        return;
    for (i = 0; i < s_nProps; i++)
        rendInstDraw(s_props[i], NULL);
    for (i = 0; i < s_cfg.nModels; i++)
        if (s_cfg.models[i].inst && s_cfg.models[i].visible && onScreen(s_cfg.models[i].screens,
                                                                         s_cfg.models[i].nScreens))
            rendInstDraw(s_cfg.models[i].inst, NULL);
    if (raceView())
        for (i = 0; i < s_nRacers; i++)
            rendInstDraw(s_racers[i].inst, NULL);
    if (lobbyView())
        for (i = 0; i < M3_LOBBY; i++)
            if (s_lobby[i].inst)
                rendInstDraw(s_lobby[i].inst, NULL);
    if ((car = carNow()) != NULL)
        drawCar(car);
}

void menu3dViewLightsEnd(void)
{
    if (s_inView && s_lit)
        ptLightViewCustomEnd();
    s_lit = 0;
}

/* the menu's view: made while a scene shows (view 0: the frame's 0x67 reaches the world systems with it, the sound
 * hears from it), its camera the scene's */
static void viewSet(void)
{
    static const float rect0[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    float rect[4];
    if (!menu3dShowing()) {
        viewDrop();
        return;
    }
    if (!s_cam) {
        if (viewCount() > 0)            /* (a race's views: not the menu's) */
            return;
        memcpy(rect, rect0, sizeof(rect));
        rect[2] = (float)g_screenW, rect[3] = (float)g_screenH;
        if (!(s_cam = viewCreate(rect, 0)))
            return;
    }
    camSetFovY(s_cam, s_fov, (float)g_screenH / (float)(g_screenW > 0 ? g_screenW : 1));
    camSetViewport(s_cam, 0.0f, 0.0f, (float)g_screenW, (float)g_screenH);
    camSetZn(s_cam, 0.1f);
    camSetZf(s_cam, s_cfg.zFar);
    camSetPos(s_cam, s_eye[0], s_eye[1], s_eye[2]);
    camLookAt(s_cam, s_look);
    camUpdate(s_cam);
}

/* the scene behind the menus: the sky, then the menu's view drawn by the race's view draw (gmscene.c drawView: the
 * level's environment with its fog, the detail pass, the game objects' and world systems' 0x68 - the water, the
 * mist, the sun flare -, the menu's models by the hooks above, the blended pass, the post effects) */
void menu3dDraw(void)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f}, uv[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    if (!menu3dShowing())
        return;
    viewSet();
    if (!s_cam)
        return;
    rhwClearRect(1, 1, 0xff000000u | s_cfg.skyColor, 0, 0, g_screenW, g_screenH);
    if (s_sky) {
        r2dSprite(full, s_sky, 0xffffffffu, 0, uv);
        rhwClearRect(1, 0, 0, 0, 0, g_screenW, g_screenH);  /* (the picture's depth gone: the scene in front of it) */
    }
    s_inView = 1;
    gmSceneDrawMenuView(s_cam);
    s_inView = 0;
    if (lobbyView())
        lobbyLabels();
    if (s_dipAlpha > 0.0f)              /* (the dip to black of a far camera change; the menus are drawn after it) */
        r2dRect(full, (unsigned)(s_dipAlpha * 255.0f + 0.5f) << 24, 4);
}

void menu3dUnload(void)
{
    if (s_scene || s_nFiles)
        logMsg("Menu3d: the scene let go (a race loads or the game ends)");
    unloadAll();
    s_levelFailed = 0;
    s_suspended = 1;
    s_apvCar = NULL;
    s_screen[0] = 0;
    s_camSet = 0;
}

void menu3dResume(void)
{
    s_suspended = 0;
}

void menu3dOwnerGone(const char *mod)
{
    if (!s_cfg.active || _stricmp(s_cfg.owner, mod))
        return;
    dropModels();
    s_cfg.active = 0;
    s_cfg.nModels = 0;
    s_cfg.nPages = 0;
    s_menuEpoch++;
    logLevel(5, "Menu3d: %s's scene switched off (its scripts closed)\n", mod);
}

void menu3dFilesChanged(void)
{
    if (!s_scene && !s_haveLevel)
        return;
    logMsg("Menu3d: a scene file changed: the menu's scene is loaded again");
    unloadAll();
    s_levelFailed = 0;
}

/* ---- the page menu (menumain.c) ---- */

int menu3dMenuOn(void)
{
    return g_modern.menu3d && s_cfg.active && s_cfg.nPages > 0;
}

unsigned menu3dMenuEpoch(void)
{
    return s_menuEpoch + (unsigned)menu3dMenuOn() * 0x10000u;
}

int menu3dMenuShots(void)
{
    return s_cfg.shots;
}

static const M3PAGE *curPage(void)
{
    if (!menu3dMenuOn())
        return NULL;
    if (s_page < 0 || s_page >= s_cfg.nPages)
        s_page = 0;
    return &s_cfg.pages[s_page];
}

int menu3dMenuCount(void)
{
    const M3PAGE *p = curPage();
    return p ? p->n : 0;
}

static void langText(const char (*t)[64], char *out, int size)
{
    const char *u = t[luaLangIndex()];
    luaTextToGame(u[0] ? u : t[0], out, size);
}

void menu3dMenuLabel(int i, char *out, int size)
{
    const M3PAGE *p = curPage();
    out[0] = 0;
    if (p && i >= 0 && i < p->n)
        langText(p->items[i].text, out, size);
}

const char *menu3dMenuAction(int i)
{
    const M3PAGE *p = curPage();
    return p && i >= 0 && i < p->n ? p->items[i].action : "";
}

int menu3dMenuTitle(char *out, int size)
{
    const M3PAGE *p = curPage();
    out[0] = 0;
    if (!p || !p->title[0][0])
        return 0;
    langText(p->title, out, size);
    return 1;
}

static int pageIndex(const char *name)
{
    int i;
    for (i = 0; i < s_cfg.nPages; i++)
        if (!_stricmp(s_cfg.pages[i].name, name))
            return i;
    return -1;
}

int menu3dMenuSelect(int i, char *action, int size)
{
    const M3PAGE *p = curPage();
    const M3ITEM *it;
    int k;
    action[0] = 0;
    if (!p || i < 0 || i >= p->n)
        return 0;
    it = &p->items[i];
    if (it->page[0]) {
        if ((k = pageIndex(it->page)) < 0) {
            logWarn("Menu3d: menu: no page %s", it->page);
            return 0;
        }
        if (s_nPageStack < 8)
            lstrcpynA(s_pageStack[s_nPageStack++], s_cfg.pages[s_page].name, sizeof(s_pageStack[0]));
        s_page = k;
        lstrcpynA(s_pageName, s_cfg.pages[k].name, sizeof(s_pageName));
        logLevel(5, "Menu3d: menu: page %s\n", s_cfg.pages[k].name);
        return 1;
    }
    if (it->ref != LUA_NOREF) {
        logLevel(5, "Menu3d: menu: %s's function of entry %i\n", s_cfg.owner, i + 1);
        luaModCallRef(s_cfg.owner, it->ref, "menu entry");
        return 0;
    }
    if (!_stricmp(it->action, "back"))         /* (as the small Exit / Main menu button and Esc on an inner page) */
        return menu3dMenuBack();
    lstrcpynA(action, it->action, size);
    return action[0] ? 2 : 0;
}

int menu3dMenuBack(void)
{
    int k;
    if (!curPage() || !s_nPageStack)
        return 0;
    k = pageIndex(s_pageStack[--s_nPageStack]);
    s_page = k < 0 ? 0 : k;
    lstrcpynA(s_pageName, s_cfg.pages[s_page].name, sizeof(s_pageName));
    logLevel(5, "Menu3d: menu: back to page %s\n", s_cfg.pages[s_page].name);
    return 1;
}

const char *menu3dMenuOwner(void)
{
    return s_cfg.active ? s_cfg.owner : "";
}

int menu3dMenuDepth(void)
{
    return curPage() ? s_nPageStack : 0;
}

void menu3dMenuExitAsked(int on)
{
    s_exitAsked = on;
}

void menu3dMenuClickLater(GMPPROC proc, int id)
{
    s_clickProc = proc;
    s_clickId = id;
    s_clickWait = 5.0f;
}

/* ---- Lua (API 1.27) ---- */

static const char *modName(lua_State *L)
{
    return lua_tostring(L, lua_upvalueindex(1));
}

static int getVec(lua_State *L, int t, const char *f, float *out)
{
    int ok = 0, k;
    if (lua_getfield(L, t, f) == LUA_TTABLE) {
        for (k = 0; k < 3; k++) {
            lua_rawgeti(L, -1, k + 1);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_getfield(L, -1, k == 0 ? "x" : k == 1 ? "y" : "z");
            }
            out[k] = (float)lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        ok = 1;
    }
    lua_pop(L, 1);
    return ok;
}

static int getNum(lua_State *L, int t, const char *f, float *out)
{
    int ok = 0;
    if (lua_getfield(L, t, f) == LUA_TNUMBER) {
        *out = (float)lua_tonumber(L, -1);
        ok = 1;
    }
    lua_pop(L, 1);
    return ok;
}

static int getStr(lua_State *L, int t, const char *f, char *out, int size)
{
    int ok = 0;
    if (lua_getfield(L, t, f) == LUA_TSTRING) {
        lstrcpynA(out, lua_tostring(L, -1), size);
        ok = 1;
    }
    lua_pop(L, 1);
    return ok;
}

static int getBool(lua_State *L, int t, const char *f, int def)
{
    int v = def;
    if (lua_getfield(L, t, f) != LUA_TNIL)
        v = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return v;
}

/* a string (every language) or {en =, hu =, ru =, pl =} at field f of table t into four texts */
static int getText(lua_State *L, int t, const char *f, char (*out)[64])
{
    static const char *const code[4] = {"en", "hu", "ru", "pl"};
    int k, ok = 0;
    if (lua_getfield(L, t, f) == LUA_TSTRING) {
        for (k = 0; k < 4; k++)
            lstrcpynA(out[k], lua_tostring(L, -1), 64);
        ok = 1;
    } else if (lua_istable(L, -1)) {
        for (k = 0; k < 4; k++) {
            if (lua_getfield(L, -1, code[k]) == LUA_TSTRING) {
                lstrcpynA(out[k], lua_tostring(L, -1), 64);
                ok = 1;
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return ok;
}

/* a list of screen / page names at field f */
static int getNames(lua_State *L, int t, const char *f, char (*out)[24], int max)
{
    int i, n = 0, len;
    if (lua_getfield(L, t, f) == LUA_TTABLE) {
        len = (int)lua_rawlen(L, -1);
        for (i = 0; i < len && n < max; i++) {
            if (lua_rawgeti(L, -1, i + 1) == LUA_TSTRING)
                lstrcpynA(out[n++], lua_tostring(L, -1), 24);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return n;
}

/* menu = {shots =, pages = {<name> = {title =, items = {{text =, page = | action = | fn =}, ...}}, ...}} */
static void parseMenu(lua_State *L, int t, M3CFG *c)
{
    int pt, it, i, n;
    c->shots = getBool(L, t, "shots", 0);
    if (lua_getfield(L, t, "pages") != LUA_TTABLE) {
        lua_pop(L, 1);
        luaL_error(L, "rc.menu3d: menu = {pages = {main = {items = {...}}, ...}}");
    }
    pt = lua_gettop(L);
    lua_pushnil(L);
    while (lua_next(L, pt)) {
        if (lua_type(L, -2) == LUA_TSTRING && lua_istable(L, -1) && c->nPages < M3_PAGES) {
            M3PAGE *p = &c->pages[c->nPages++];
            int pg = lua_gettop(L);
            lstrcpynA(p->name, lua_tostring(L, -2), sizeof(p->name));
            getText(L, pg, "title", p->title);
            if (lua_getfield(L, pg, "items") == LUA_TTABLE) {
                it = lua_gettop(L);
                n = (int)lua_rawlen(L, it);
                if (n > MENU3D_ITEMS)
                    logWarn("Menu3d: menu page %s: %i entries, the first %i are used", p->name, n, MENU3D_ITEMS);
                for (i = 0; i < n && p->n < MENU3D_ITEMS; i++) {
                    if (lua_rawgeti(L, it, i + 1) == LUA_TTABLE) {
                        M3ITEM *e = &p->items[p->n++];
                        int et = lua_gettop(L);
                        e->ref = LUA_NOREF;
                        if (!getText(L, et, "text", e->text))
                            luaL_error(L, "rc.menu3d: menu page %s, entry %d needs text", p->name, i + 1);
                        getStr(L, et, "page", e->page, sizeof(e->page));
                        getStr(L, et, "action", e->action, sizeof(e->action));
                        if (lua_getfield(L, et, "fn") == LUA_TFUNCTION)
                            e->ref = luaL_ref(L, LUA_REGISTRYINDEX);
                        else
                            lua_pop(L, 1);
                        if (!e->page[0] && !e->action[0] && e->ref == LUA_NOREF)
                            luaL_error(L, "rc.menu3d: menu page %s, entry %d needs page =, action = or fn =", p->name,
                                       i + 1);
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (c->nPages) {                        /* (the root page first: "main", else the first one) */
        for (i = 0; i < c->nPages && _stricmp(c->pages[i].name, "main"); i++)
            ;
        if (i < c->nPages && i > 0) {
            M3PAGE tmp = c->pages[0];
            c->pages[0] = c->pages[i];
            c->pages[i] = tmp;
        }
    }
}

static void parseModel(lua_State *L, int t, M3MODEL *m, int index)
{
    float v;
    memset(m, 0, sizeof(*m));
    m->scale = 1.0f;
    m->animSpeed = 1.0f;
    m->visible = 1;
    m->car = -1;
    m->seq = -1;
    m->pathSpeed = 8.0f;
    if (!getStr(L, t, "model", m->model, sizeof(m->model)))
        luaL_error(L, "rc.menu3d: models[%d] needs model = \"<prototype name>\"", index);
    getStr(L, t, "id", m->id, sizeof(m->id));
    if (getStr(L, t, "file", m->file, sizeof(m->file)) &&
        (strstr(m->file, "..") || strchr(m->file, ':') || m->file[0] == '\\' || m->file[0] == '/'))
        luaL_error(L, "rc.menu3d: models[%d].file must be a relative path of the mod", index);
    getVec(L, t, "pos", m->pos);
    getVec(L, t, "rot", m->rot);
    if (getNum(L, t, "yaw", &v))
        m->rot[1] = v;
    getNum(L, t, "scale", &m->scale);
    if (!_strnicmp(m->model, "Car", 3) && m->model[3] >= '1' && m->model[3] <= '3' && !m->model[4])
        m->car = m->model[3] - '1';
    if (getNum(L, t, "paint", &v))
        m->paint = (int)v;
    if (lua_getfield(L, t, "anim") == LUA_TSTRING)
        lstrcpynA(m->anim, lua_tostring(L, -1), sizeof(m->anim));
    else if (lua_isnumber(L, -1))
        m->animIndex = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    getNum(L, t, "animSpeed", &m->animSpeed);
    m->visible = getBool(L, t, "visible", 1);
    m->nScreens = getNames(L, t, "screens", m->screens, 6);
    if (lua_getfield(L, t, "path") == LUA_TTABLE) {
        int i, n = (int)lua_rawlen(L, -1);
        for (i = 0; i < n && i < M3_PATH; i++) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_istable(L, -1)) {
                int k;
                for (k = 0; k < 3; k++) {
                    lua_rawgeti(L, -1, k + 1);
                    m->path[m->nPath][k] = (float)lua_tonumber(L, -1);
                    lua_pop(L, 1);
                }
                m->nPath++;
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    getNum(L, t, "speed", &m->pathSpeed);
}

static void parseLight(lua_State *L, int t, float (*l)[4])
{
    float range = 6.0f, k = 1.0f, cone = 0.0f, d[3];
    unsigned c = 0xffffff;
    int i;
    memset(l, 0, sizeof(float) * 12);
    getVec(L, t, "pos", l[0]);
    getNum(L, t, "range", &range);
    getNum(L, t, "intensity", &k);
    if (lua_getfield(L, t, "color") == LUA_TNUMBER)
        c = (unsigned)lua_tointeger(L, -1);
    lua_pop(L, 1);
    l[0][3] = range < 0.1f ? 0.1f : range > 200.0f ? 200.0f : range;
    for (i = 0; i < 3; i++)
        l[1][i] = (float)((c >> (16 - 8 * i)) & 0xff) / 255.0f * k;
    if (getVec(L, t, "dir", d)) {
        float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        getNum(L, t, "cone", &cone);
        if (n > 1e-6f && cone >= 1.0f && cone <= 179.0f) {
            for (i = 0; i < 3; i++)
                l[2][i] = d[i] / n;
            l[2][3] = cosf(cone * 0.5f * 3.14159265f / 180.0f);
        }
    }
}

/* clip = {fps =, keys = {{x, y, z, tx, ty, tz, fov, roll}, ...}, car =} (the RcCarsRe-Blender add-on's
 * RCB.anim.cams[name]) and the camera's mode = "loop" | "once" | "pingpong", speed =: the keys into cfg's pool */
/* a clip table of the RcCarsRe-Blender add-on's format at ct ({fps, car, keys}) into the camera's keys */
static int parseClipKeys(lua_State *L, int ct, M3CAM *c, M3CFG *cfg)
{
    int kt, n, i, k;
    c->fps = 30.0f;
    getNum(L, ct, "fps", &c->fps);
    if (c->fps <= 0.0f)
        c->fps = 30.0f;
    c->carRel = getBool(L, ct, "car", 0);
    c->key0 = cfg->nKeys;
    if (lua_getfield(L, ct, "keys") == LUA_TTABLE) {
        kt = lua_gettop(L);
        n = (int)lua_rawlen(L, kt);
        for (i = 0; i < n && cfg->nKeys < M3_KEYS; i++) {
            if (lua_rawgeti(L, kt, i + 1) == LUA_TTABLE) {
                float *key = cfg->keys[cfg->nKeys++];
                for (k = 0; k < 7; k++) {
                    lua_rawgeti(L, -1, k + 1);
                    key[k] = (float)lua_tonumber(L, -1);
                    lua_pop(L, 1);
                }
                key[6] = key[6] < 5.0f ? 60.0f : key[6] > 150.0f ? 150.0f : key[6];
            }
            lua_pop(L, 1);
        }
        if (i < n)
            logWarn("Menu3d: camera %s: the clips have more than %i keys together; the rest is left out", c->screen,
                    M3_KEYS);
    }
    lua_pop(L, 1);
    c->nKeys = cfg->nKeys - c->key0;
    if (c->nKeys) {                         /* (its first key is also the camera's pose while it glides there) */
        memcpy(c->pos, cfg->keys[c->key0], sizeof(c->pos));
        memcpy(c->target, cfg->keys[c->key0] + 3, sizeof(c->target));
        c->fov = cfg->keys[c->key0][6];
    }
    return c->nKeys > 0;
}

static int parseClipTable(lua_State *L, int t, M3CAM *c, M3CFG *cfg)
{
    char mode[16] = "";
    int ok;
    if (lua_getfield(L, t, "clip") != LUA_TTABLE) {
        lua_pop(L, 1);
        return 0;
    }
    c->speed = 1.0f;
    getNum(L, t, "speed", &c->speed);
    getStr(L, t, "mode", mode, sizeof(mode));
    c->mode = !_stricmp(mode, "once") ? 1 : !_stricmp(mode, "pingpong") ? 2 : 0;
    ok = parseClipKeys(L, lua_gettop(L), c, cfg);
    lua_pop(L, 1);
    if (c->carRel)
        logWarn("Menu3d: camera %s: a car-relative clip is played in world coordinates on a page (race.clips follow "
                "the race's cars)", c->screen);
    return ok;
}

/* race = {track =, source = "demo" | "ai", cars =, screens = {...}, shot =, blend =, shots = {...}, clips = {...},
 * engines =, volume =} */
static void parseRace(lua_State *L, int t, M3CFG *c)
{
    char src[16] = "";
    float v;
    int i, n;
    c->race.on = 1;
    c->race.cars = 5;
    c->race.shot = 6.0f;
    c->race.blend = 1.0f;
    c->race.volume = -12.0f;
    if (getNum(L, t, "track", &v))
        c->race.track = (int)v;
    getStr(L, t, "source", src, sizeof(src));
    if (src[0] && _stricmp(src, "demo") && _stricmp(src, "ai"))
        luaL_error(L, "rc.menu3d: race.source must be \"demo\" or \"ai\"");
    c->race.source = !_stricmp(src, "ai");
    if (getNum(L, t, "cars", &v))
        c->race.cars = (int)v < 1 ? 1 : (int)v > M3_RACERS ? M3_RACERS : (int)v;
    if (!(c->race.nScreens = getNames(L, t, "screens", c->race.screens, 8))) {
        lstrcpynA(c->race.screens[0], "main", sizeof(c->race.screens[0]));
        c->race.nScreens = 1;
    }
    getNum(L, t, "shot", &c->race.shot);
    c->race.shot = c->race.shot < 1.5f ? 1.5f : c->race.shot > 60.0f ? 60.0f : c->race.shot;
    getNum(L, t, "blend", &c->race.blend);
    c->race.blend = c->race.blend < 0.0f ? 0.0f : c->race.blend > 5.0f ? 5.0f : c->race.blend;
    if (lua_getfield(L, t, "shots") == LUA_TTABLE) {
        n = (int)lua_rawlen(L, -1);
        for (i = 0, c->race.nShots = 0; i < n && c->race.nShots < 8; i++) {
            if (lua_rawgeti(L, -1, i + 1) == LUA_TSTRING) {
                const char *k = lua_tostring(L, -1);
                if (_stricmp(k, "chase") && _stricmp(k, "tv") && _stricmp(k, "heli") && _stricmp(k, "side") &&
                    _stricmp(k, "front") && _stricmp(k, "clip"))
                    luaL_error(L, "rc.menu3d: race.shots: %s is not chase, tv, heli, side, front or clip", k);
                lstrcpynA(c->race.shots[c->race.nShots++], k, sizeof(c->race.shots[0]));
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (!c->race.nShots) {
        static const char *const def[5] = {"chase", "tv", "heli", "front", "tv"};
        for (i = 0; i < 5; i++)
            lstrcpynA(c->race.shots[i], def[i], sizeof(c->race.shots[0]));
        c->race.nShots = 5;
    }
    if (lua_getfield(L, t, "clips") == LUA_TTABLE) {
        n = (int)lua_rawlen(L, -1);
        for (i = 0; i < n && c->race.nClips < 4; i++) {
            if (lua_rawgeti(L, -1, i + 1) == LUA_TTABLE) {
                M3CAM *k = &c->race.clips[c->race.nClips];
                _snprintf(k->screen, sizeof(k->screen), "race clip %d", i + 1);
                k->speed = 1.0f;
                k->mode = 1;
                if (parseClipKeys(L, lua_gettop(L), k, c))
                    c->race.nClips++;
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    c->race.engines = getBool(L, t, "engines", 0);
    getNum(L, t, "volume", &c->race.volume);
    c->race.volume = c->race.volume < -60.0f ? -60.0f : c->race.volume > 0.0f ? 0.0f : c->race.volume;
}

static void parseCam(lua_State *L, int t, M3CAM *c, M3CFG *cfg)
{
    int clip;
    c->fov = 60.0f;
    if (cfg && parseClipTable(L, t, c, cfg)) {
        c->hasVia = getVec(L, t, "via", c->via);
        return;
    }
    clip = getStr(L, t, "clip", c->clip, sizeof(c->clip));
    if ((!getVec(L, t, "pos", c->pos) || !getVec(L, t, "target", c->target)) && !clip)
        luaL_error(L, "rc.menu3d: a camera needs pos = {x, y, z} and target = {x, y, z} (or clip = \"<name>\")");
    if (clip && !s_clipFn)
        logWarn("Menu3d: camera %s: clip %s: camera clips are not available yet; its pos / target / fov are used",
                c->screen, c->clip);
    getNum(L, t, "fov", &c->fov);
    c->fov = c->fov < 5.0f ? 5.0f : c->fov > 150.0f ? 150.0f : c->fov;
    c->hasVia = getVec(L, t, "via", c->via);
}

/* rc.menu3d{level =, props =, models = {...}, sky =, fog =, lights = {...}, cameras = {...}, move =, car =, ui =,
 * far =}; rc.menu3d(false): the mod's scene off. True when set. */
static int fnMenu3d(lua_State *L)
{
    static M3CFG c;
    const char *mod = modName(L);
    float v;
    int i, n;
    if (lua_isnoneornil(L, 1) || (lua_isboolean(L, 1) && !lua_toboolean(L, 1))) {
        menu3dOwnerGone(mod);
        lua_pushboolean(L, 1);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    memset(&c, 0, sizeof(c));
    lstrcpynA(c.owner, mod, sizeof(c.owner));
    c.active = 1;
    c.moveTime = 1.2f;
    c.zFar = 1500.0f;
    c.skyColor = 0x6a8cb4;
    c.uiFrame = 1.0f;
    c.props = 1;
    getStr(L, 1, "level", c.level, sizeof(c.level));
    if (strstr(c.level, "..") || strchr(c.level, ':'))
        return luaL_error(L, "rc.menu3d: level must be a level's name or a relative .sb path of the mod");
    c.props = getBool(L, 1, "props", 1);
    getNum(L, 1, "far", &c.zFar);
    c.zFar = c.zFar < 10.0f ? 10.0f : c.zFar > 100000.0f ? 100000.0f : c.zFar;
    if (lua_getfield(L, 1, "models") == LUA_TTABLE) {
        n = (int)lua_rawlen(L, -1);
        for (i = 0; i < n && c.nModels < M3_MODELS; i++) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_istable(L, -1))
                parseModel(L, lua_gettop(L), &c.models[c.nModels++], i + 1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "sky") == LUA_TTABLE) {
        int t = lua_gettop(L);
        if (lua_getfield(L, t, "color") == LUA_TNUMBER)
            c.skyColor = (unsigned)lua_tointeger(L, -1) & 0xffffff;
        lua_pop(L, 1);
        getStr(L, t, "texture", c.skyTex, sizeof(c.skyTex));
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "fog") == LUA_TTABLE) {
        int t = lua_gettop(L);
        c.fog = 1;
        c.fogColor = 0xa0b0c0;
        c.fogNear = 30.0f, c.fogFar = 300.0f;
        if (lua_getfield(L, t, "color") == LUA_TNUMBER)
            c.fogColor = (unsigned)lua_tointeger(L, -1) & 0xffffff;
        lua_pop(L, 1);
        getNum(L, t, "near", &c.fogNear);
        getNum(L, t, "far", &c.fogFar);
        if (!(c.fogFar > c.fogNear))
            return luaL_error(L, "rc.menu3d: fog.far must be beyond fog.near");
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "lights") == LUA_TTABLE) {
        n = (int)lua_rawlen(L, -1);
        for (i = 0; i < n && c.nLights < M3_LIGHTS; i++) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_istable(L, -1))
                parseLight(L, lua_gettop(L), c.light[c.nLights++]);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "cameras") == LUA_TTABLE) {
        int t = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, t) && c.nCams < M3_CAMS) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_istable(L, -1)) {
                M3CAM *k = &c.cams[c.nCams++];
                lstrcpynA(k->screen, lua_tostring(L, -2), sizeof(k->screen));
                parseCam(L, lua_gettop(L), k, &c);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (!c.nCams)
        return luaL_error(L, "rc.menu3d: cameras = {main = {pos =, target =, fov =}, ...} is needed");
    if (lua_getfield(L, 1, "move") == LUA_TTABLE) {
        char e[16] = "";
        int t = lua_gettop(L);
        getNum(L, t, "time", &c.moveTime);
        getStr(L, t, "ease", e, sizeof(e));
        c.ease = !_stricmp(e, "linear") ? 1 : !_stricmp(e, "in") ? 2 : !_stricmp(e, "out") ? 3 : 0;
    }
    lua_pop(L, 1);
    c.moveTime = c.moveTime < 0.0f ? 0.0f : c.moveTime > 10.0f ? 10.0f : c.moveTime;
    if (lua_getfield(L, 1, "car") == LUA_TTABLE) {
        int t = lua_gettop(L);
        c.car.on = 1;
        c.car.scale = 1.0f;
        c.car.spin = 30.0f;
        getVec(L, t, "pos", c.car.pos);
        getNum(L, t, "yaw", &c.car.yaw);
        getNum(L, t, "spin", &c.car.spin);
        getNum(L, t, "scale", &c.car.scale);
        c.car.hidePreview = getBool(L, t, "hidePreview", 0);
        c.car.nScreens = getNames(L, t, "screens", c.car.screens, 16);
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "ui") == LUA_TTABLE) {
        int t = lua_gettop(L);
        if (getNum(L, t, "background", &v))
            c.uiBack = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        if (getNum(L, t, "frame", &v))
            c.uiFrame = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        c.uiBeams = getBool(L, t, "beams", 0);
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "menu") == LUA_TTABLE)
        parseMenu(L, lua_gettop(L), &c);
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "race") == LUA_TTABLE)
        parseRace(L, lua_gettop(L), &c);
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "lobby") == LUA_TTABLE) {    /* lobby = {pos, yaw, carYaw, spacing, scale, screens,
                                                         * labels, labelHeight} */
        int t = lua_gettop(L);
        c.lobby.on = 1;
        c.lobby.spacing = 1.0f;
        c.lobby.scale = 1.0f;
        c.lobby.labelHeight = 0.35f;
        getVec(L, t, "pos", c.lobby.pos);
        getNum(L, t, "yaw", &c.lobby.yaw);
        getNum(L, t, "carYaw", &c.lobby.carYaw);
        getNum(L, t, "spacing", &c.lobby.spacing);
        getNum(L, t, "scale", &c.lobby.scale);
        getNum(L, t, "labelHeight", &c.lobby.labelHeight);
        c.lobby.labels = getBool(L, t, "labels", 1);
        if (!(c.lobby.nScreens = getNames(L, t, "screens", c.lobby.screens, 4))) {
            lstrcpynA(c.lobby.screens[0], "lobby", sizeof(c.lobby.screens[0]));
            c.lobby.nScreens = 1;
        }
    }
    lua_pop(L, 1);
    if (s_cfg.active && _stricmp(s_cfg.owner, mod))
        logWarn("Menu3d: %s's scene replaces %s's (the last rc.menu3d wins)", mod, s_cfg.owner);
    else if (s_cfg.active) {                /* (the same mod's state: its old entries' functions let go) */
        int p, e;
        for (p = 0; p < s_cfg.nPages; p++)
            for (e = 0; e < s_cfg.pages[p].n; e++)
                if (s_cfg.pages[p].items[e].ref != LUA_NOREF)
                    luaL_unref(L, LUA_REGISTRYINDEX, s_cfg.pages[p].items[e].ref);
    }
    {   /* (the page shown stays when the new menu has it: a reload keeps the place) */
        int k;
        for (k = 0; k < c.nPages && _stricmp(c.pages[k].name, s_pageName); k++)
            ;
        if (k == c.nPages)
            k = 0, s_nPageStack = 0;
        s_page = k;
        if (c.nPages)
            lstrcpynA(s_pageName, c.pages[k].name, sizeof(s_pageName));
    }
    s_menuEpoch++;
    dropModels();
    s_cfg = c;
    s_screen[0] = 0;                    /* (a reload: the camera glides to the new place of its screen) */
    s_useScript = 0;
    logMsg("Menu3d: %s: scene set (level %s, %i model(s), %i light(s), %i camera(s), car %s, %i menu page(s), race %s, lobby %s)",
           mod, c.level[0] ? c.level : "none", c.nModels, c.nLights, c.nCams, c.car.on ? "on" : "off", c.nPages,
           c.race.on ? "on" : "off", c.lobby.on ? "on" : "off");
    lua_pushboolean(L, 1);
    return 1;
}

static int ownerOk(lua_State *L, const char *fn)
{
    if (!s_cfg.active || _stricmp(s_cfg.owner, modName(L))) {
        logWarn("Lua [%s]: %s: the mod has no menu scene (rc.menu3d)", modName(L), fn);
        return 0;
    }
    return 1;
}

/* rc.menu3dCamera(screen name | {pos =, target =, fov =, via =}, time): the camera moves there now (time: the
 * scene's move time when nil); it stays until the screen changes */
static int fnMenu3dCamera(lua_State *L)
{
    float time;
    if (!ownerOk(L, "rc.menu3dCamera")) {
        lua_pushboolean(L, 0);
        return 1;
    }
    time = (float)luaL_optnumber(L, 2, s_cfg.moveTime);
    if (lua_type(L, 1) == LUA_TSTRING) {
        const M3CAM *c = camFor(lua_tostring(L, 1));
        if (!c)
            return luaL_error(L, "rc.menu3dCamera: no camera %s", lua_tostring(L, 1));
        s_scriptCam = *c;
    } else {
        luaL_checktype(L, 1, LUA_TTABLE);
        memset(&s_scriptCam, 0, sizeof(s_scriptCam));
        lstrcpynA(s_scriptCam.screen, "script", sizeof(s_scriptCam.screen));
        parseCam(L, 1, &s_scriptCam, NULL);    /* (a clip table only in rc.menu3d's cameras) */
    }
    s_useScript = 1;
    moveTo(&s_scriptCam, time);
    lua_pushboolean(L, 1);
    return 1;
}

static M3MODEL *modelArg(lua_State *L, int idx)
{
    int i;
    if (lua_type(L, idx) == LUA_TNUMBER) {
        i = (int)lua_tointeger(L, idx) - 1;
        return i >= 0 && i < s_cfg.nModels ? &s_cfg.models[i] : NULL;
    }
    for (i = 0; i < s_cfg.nModels; i++)
        if (s_cfg.models[i].id[0] && !strcmp(s_cfg.models[i].id, luaL_checkstring(L, idx)))
            return &s_cfg.models[i];
    return NULL;
}

/* rc.menu3dModel(id | index, {pos =, rot =, yaw =, scale =, visible =, anim =, animSpeed =, speed =}): a placed
 * model changed; true when there is such a model */
static int fnMenu3dModel(lua_State *L)
{
    M3MODEL *m;
    float v;
    int anim = 0;
    if (!ownerOk(L, "rc.menu3dModel") || !(m = modelArg(L, 1))) {
        lua_pushboolean(L, 0);
        return 1;
    }
    luaL_checktype(L, 2, LUA_TTABLE);
    getVec(L, 2, "pos", m->pos);
    getVec(L, 2, "rot", m->rot);
    if (getNum(L, 2, "yaw", &v))
        m->rot[1] = v;
    getNum(L, 2, "scale", &m->scale);
    m->visible = getBool(L, 2, "visible", m->visible);
    if (lua_getfield(L, 2, "anim") == LUA_TSTRING) {
        lstrcpynA(m->anim, lua_tostring(L, -1), sizeof(m->anim));
        m->animIndex = 0;
        anim = 1;
    } else if (lua_isnumber(L, -1)) {
        m->anim[0] = 0;
        m->animIndex = (int)lua_tointeger(L, -1);
        anim = 1;
    }
    lua_pop(L, 1);
    getNum(L, 2, "animSpeed", &m->animSpeed);
    getNum(L, 2, "speed", &m->pathSpeed);
    if (anim)
        modelAnim(m);
    lua_pushboolean(L, 1);
    return 1;
}

/* rc.menu3dLight(index, {pos =, color =, intensity =, range =, dir =, cone =} | nil): a light set (index up to one
 * past the last adds one) or (nil) taken out */
static int fnMenu3dLight(lua_State *L)
{
    int i = (int)luaL_checkinteger(L, 1) - 1;
    if (!ownerOk(L, "rc.menu3dLight") || i < 0 || i > s_cfg.nLights || i >= M3_LIGHTS) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (lua_isnoneornil(L, 2)) {
        if (i < s_cfg.nLights) {
            memmove(s_cfg.light[i], s_cfg.light[i + 1], sizeof(s_cfg.light[0]) * (size_t)(s_cfg.nLights - i - 1));
            s_cfg.nLights--;
        }
    } else {
        luaL_checktype(L, 2, LUA_TTABLE);
        parseLight(L, 2, s_cfg.light[i]);
        if (i == s_cfg.nLights)
            s_cfg.nLights++;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static void pushVec(lua_State *L, const float *v)
{
    int k;
    lua_createtable(L, 3, 0);
    for (k = 0; k < 3; k++) {
        lua_pushnumber(L, v[k]);
        lua_rawseti(L, -2, k + 1);
    }
}

/* rc.menu3dInfo(): {active, showing, owner, screen, page, camera = {pos, target, fov, moving}, models, lights, race} */
static int fnMenu3dInfo(lua_State *L)
{
    lua_createtable(L, 0, 8);
    lua_pushboolean(L, s_cfg.active);
    lua_setfield(L, -2, "active");
    lua_pushboolean(L, menu3dShowing());
    lua_setfield(L, -2, "showing");
    lua_pushstring(L, s_cfg.active ? s_cfg.owner : "");
    lua_setfield(L, -2, "owner");
    lua_pushstring(L, s_screen);
    lua_setfield(L, -2, "screen");
    lua_pushstring(L, curPage() ? curPage()->name : "");
    lua_setfield(L, -2, "page");
    lua_createtable(L, 0, 4);
    pushVec(L, s_eye);
    lua_setfield(L, -2, "pos");
    pushVec(L, s_look);
    lua_setfield(L, -2, "target");
    lua_pushnumber(L, s_fov);
    lua_setfield(L, -2, "fov");
    lua_pushboolean(L, s_moveDur > 0.0f);
    lua_setfield(L, -2, "moving");
    lua_setfield(L, -2, "camera");
    lua_pushinteger(L, s_cfg.nModels);
    lua_setfield(L, -2, "models");
    lua_pushinteger(L, s_cfg.nLights);
    lua_setfield(L, -2, "lights");
    if (s_nRacers) {                    /* race = {cars, following, shot, shown} */
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, s_nRacers);
        lua_setfield(L, -2, "cars");
        lua_pushstring(L, s_dirOn ? s_racers[s_dirCar].name : "");
        lua_setfield(L, -2, "following");
        lua_pushstring(L, s_dirOn ? shotName(s_dirShot) : "");
        lua_setfield(L, -2, "shot");
        lua_pushboolean(L, raceView());
        lua_setfield(L, -2, "shown");
        lua_setfield(L, -2, "race");
    }
    if (s_cfg.lobby.on) {               /* lobby = {cars, shown}: the players' cars standing, the row showing */
        int i, n = 0;
        for (i = 0; i < M3_LOBBY; i++)
            n += s_lobby[i].inst != NULL;
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, n);
        lua_setfield(L, -2, "cars");
        lua_pushboolean(L, lobbyView());
        lua_setfield(L, -2, "shown");
        lua_setfield(L, -2, "lobby");
    }
    return 1;
}

void menu3dLuaRegister(lua_State *L, const char *mod)
{
    static const struct {
        const char *name;
        lua_CFunction f;
    } fn[] = {{"menu3d", fnMenu3d}, {"menu3dCamera", fnMenu3dCamera}, {"menu3dModel", fnMenu3dModel},
              {"menu3dLight", fnMenu3dLight}, {"menu3dInfo", fnMenu3dInfo}};
    int i;
    for (i = 0; i < (int)(sizeof(fn) / sizeof(fn[0])); i++) {
        lua_pushstring(L, mod);
        lua_pushcclosure(L, fn[i].f, 1);
        lua_setfield(L, -2, fn[i].name);
    }
}

#endif /* RC_NATIVE_RENDER */
