/* Map loading (0x48c500 - 0x48d850): gmLoadMap creates the 'GLOA' address, which loads the level one step per
 * frame (53 steps, gmp idle meanwhile) and calls the game's hooks (gmMapEvent 0x4dfc10) at the user steps and to
 * draw the loading screen. A level is a MODL of the database (its external file, e.g. RCCarsDB\beach_1.sb) or a
 * level file (.sb) of its own. When the address goes, the loaded database is let go and the game continues (the
 * race screen) or, after an error, the map is unloaded.
 * Steps rebuilt: the hooks, closing the previous map, ANALYZE, SETUP_MODEL, SCAN_TEX, PROTOTYPES, COLLECT_INST,
 * SCRIPTS (0x48e380, src\core\gmscript.c), the map broadcasts, LOAD_TEXTURES, CONVERT_ENV / PREPARE_ENV,
 * CONVERT_LOCALCDT (0x48d990, src\phys\collide.c), LOAD_INST (the level's game objects, 0x48d670).
 * Logged and passed until their parts are rebuilt: the sounds (SOUNDOFF, SEND_INIT's sound loading),
 * LEVEL_AUTOEXEC (the SCRI kind and the console).
 * Interim in LOAD_INST (loadInst): an INST of the class Car is passed by (the original's RACE handler detaches
 * those from the level at GMP_INIT_MAP, 0x4a5340, before this step; racers.c still reads the "Player" INST from
 * the level tree and creates the cars itself), and so is an INST whose class is not registered yet (the original
 * fails the load; every class is registered there). */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "tio.h"
#include "modfs.h"
#include "mod.h"
#include "r3dscene.h"
#include "gmload.h"
#include "gmscript.h"
#include "collide.h"
#include "placeholder.h"
#include "weather.h"
#include "luamode.h"
#ifdef RC_NATIVE_RENDER
#include "menu3d.h"
#include "gmview.h"
#include "gmr.h"
#include "nperf.h"
#include "nload.h"
#endif

int gmUnload(int mode);                         /* 0x48c5e0 (gmunload.c) */
int gmDbTexture(MODOBJ *o, int msg, void *param);   /* 0x48e430 (gmdb.c) */

#define GLOA_LAST 0x35

static GMMAP s_map;                 /* 0x148fc80 */
static int s_step;                  /* 0x148fdcc */
static int s_userRes;               /* 0x148fdd4 */

/* (rebuild only) how many objects LOAD_INST made per class, for the log */
static struct { unsigned id; char name[0x20]; int n; } s_instCount[16];
static int s_instSkipCar, s_instSkipClass, s_instSkipMode;   /* (modern: a mode's own objects) */

static void countInst(const GMPCLASS *cls)
{
    int i;
    for (i = 0; i < 16; i++) {
        if (!s_instCount[i].id) {
            s_instCount[i].id = cls->id;
            lstrcpynA(s_instCount[i].name, cls->name, sizeof(s_instCount[i].name));
        }
        if (s_instCount[i].id == cls->id) {
            s_instCount[i].n++;
            return;
        }
    }
}

/* @ 0x48d670  LOAD_INST: every INST of the level (through its folders) becomes a game object of its class
 * (INST + 0x174, else the prototype's) at its start values. Interim: see the file header. */
static int loadInst(MODOBJ *o, int msg, void *param)
{
    INSTSTART data;
    MODINST *in = (MODINST *)o;
    (void)msg;
    if (o->cls != MOD_FOLD) {
        const char *clsName = in->s174;
        R3DPROTO *p;
        GMPCLASS *cls;
        if (o->cls != MOD_INST)
            return 1;
        if (!modInstToStart(o, &data)) {
            logTrace("Can't convert instance %s to savedata", o->name);
            return 1;
        }
        if ((p = sceneFindProto(g_scene, in->model)) != NULL && phIsProto(p) &&
            !((cls = gmpFindClassName(*clsName ? clsName : p->name2, 2)) != NULL
                  ? cls->id == GMP_FOURCC('$', 'C', 'A', 'R') : !_stricmp(*clsName ? clsName : p->name2, "Car")) &&
            !(!_strnicmp(in->model, "Car", 3) && in->model[3] >= '1' && in->model[3] <= '3' && !in->model[4])) {
            /* rebuild only (src\modern\placeholder.c): the model exists nowhere; its placeholder stands at the
             * instance's place as a game object of its own class (the instance's class would need the model). A
             * car's INST is still left to the race: its class Car is the external model's (MODL +0x88 of the
             * missing file), so it is known by the race's car model names Car1 .. Car3 (racers.c createCar). */
            if (!gmCreateInstance(g_scene, PH_MODEL_CLASS_NAME, in->model, &data, 0)) {
                logErr("gmCreateInstance(): FALSE. Can't prepare instance %s", o->name);
                return 0;
            }
            logMsg("LOAD_INST: %s (%s): the model's placeholder stands in", o->name, in->model);
            return modForAllChild(o, loadInst, param);
        }
        /* interim (not in 0x48d670): the class looked up first, like 0x4a5340 and 0x486ef0 do */
        if (!*clsName && (p = gmLoadProto(NULL, g_scene, in->model)) != NULL)
            clsName = p->name2;
        cls = gmpFindClassName(clsName, 2);
        if (modeHidesInstance(o->name)) {   /* (modern game modes, API 1.23: another mode's own objects) */
            s_instSkipMode++;
            logLevel(5, "LOAD_INST: %s (%s): another game mode's object, left out\n", o->name, in->model);
            return 1;
        }
        if (weatherHidesClass(clsName, in->model)) {   /* (modern Weather, weather.c: no people or animals in rain / storm) */
            logLevel(5, "LOAD_INST: %s (%s): class %s stays home in this weather\n", o->name, in->model, clsName);
            return 1;
        }
        if (cls ? cls->id == GMP_FOURCC('$', 'C', 'A', 'R') : !_stricmp(clsName, "Car")) {
            s_instSkipCar++;
            logLevel(5, "LOAD_INST: %s (%s): class Car, left to the race (0x4a5340)\n", o->name, in->model);
            return 1;
        }
        if (*clsName && !cls) {
            s_instSkipClass++;
            logLevel(5, "LOAD_INST: %s (%s): class %s is not rebuilt yet, passed by\n", o->name, in->model, clsName);
            return 1;
        }
        if (!gmCreateInstance(g_scene, in->s174, in->model, &data, 0)) {
            logErr("gmCreateInstance(): FALSE. Can't prepare instance %s", o->name);
            return 0;
        }
        if (cls)
            countInst(cls);
    }
    return modForAllChild(o, loadInst, param);
}

/* the LOAD_INST step (0x48d16e - 0x48d1a2) and the rebuild's log of what it made */
static int loadInstances(void)
{
    char line[512];
    int i, n = 0, ok;
    memset(s_instCount, 0, sizeof(s_instCount));
    s_instSkipCar = s_instSkipClass = s_instSkipMode = 0;
    ok = modForAllChild(s_map.model, loadInst, NULL);
    line[0] = 0;
    for (i = 0; i < 16 && s_instCount[i].id; i++) {
        _snprintf(line + strlen(line), sizeof(line) - strlen(line) - 1, " %s %i,", s_instCount[i].name,
                  s_instCount[i].n);
        n += s_instCount[i].n;
    }
    line[sizeof(line) - 1] = 0;
    logMsg("LOAD_INST: %i game object(s):%s passed by: %i Car, %i of classes not rebuilt, %i of another game mode", n,
           line, s_instSkipCar, s_instSkipClass, s_instSkipMode);
    return ok;
}

static const char *const s_stepNames[GLOA_LAST + 1] = {
    [0] = "FIRST", [1] = "WAIT_STARTUP", [2] = "SOUNDOFF", [5] = "USER_BEFORE", [7] = "SHOW_SPLASH",
    [10] = "DEBUGOFF", [12] = "START_CLOSE", [13] = "WAIT_CLOSE", [15] = "ANALYZE", [17] = "SETUP_MODEL",
    [19] = "LEVEL_AUTOEXEC", [23] = "USER_AFTER_LOAD", [24] = "SCAN_TEX", [26] = "PROTOTYPES",
    [28] = "COLLECT_INST", [30] = "SCRIPTS", [33] = "CONVERT_ENV", [34] = "PREPARE_ENV",
    [35] = "CONVERT_LOCALCDT", [38] = "USER_PREPARE_ENV", [40] = "SEND_INIT_MAP", [41] = "USER_INIT_MAP",
    [43] = "LOAD_INST", [44] = "LOAD_TEXTURES", [47] = "SEND_INIT", [48] = "WARM_UP", [50] = "HIDESPLASH", [53] = "LAST"};

/* @ 0x48c610 */
int gmLoadProgress(void)
{
#ifdef RC_NATIVE_RENDER
    return nloadProgress(s_step, GLOA_LAST);        /* (native renderer: the shares by the time the steps take, in
                                                     * thousandths: racescr.c's range) */
#endif
    return s_step * 100 / GLOA_LAST;
}

/* @ 0x48c640 */
GMMAP *gmGetMap(void)
{
    return &s_map;
}

/* @ 0x48d410  the level's database: a level file (.sb, found in ScenePath when not where it was named) with its
 * first startup model, or the MODL of that name in the game database */
static int analyze(void)
{
    const char *ext = strrchr(s_map.name, '.');
    char path[MAX_PATH], *slash;
    TIOHANDLE *h;
    if (ext && !_stricmp(ext + 1, "sb")) {
        if (platFileAttr(s_map.name) == PLAT_ATTR_NONE && !modsExists(s_map.name)) {   /* modern: mods */
            slash = strrchr(s_map.name, '\\');
            if (!pathMake("Scene", slash ? slash + 1 : s_map.name, path)) {
                logErr("Error finding file %s", s_map.name);
                return 0;
            }
            lstrcpynA(s_map.name, path, sizeof(s_map.name));
        }
        if (!(h = tioInitFile(s_map.name, 5))) {
            logErr("Error opening file %s", s_map.name);
            return 0;
        }
        s_map.root = modbLoadFile(NULL, 0, NULL, 0, 0);
        tiohTermHandle(tioGetHandle());
        if (!s_map.root) {
            logErr("Error loading file %s (file is damaged?)", s_map.name);
            return 0;
        }
        if (!(s_map.model = gmLoadModel(s_map.root, NULL))) {
            modDestroy(s_map.root);
            s_map.root = NULL;
            logErr("Static model is not found in file %s", s_map.name);
            return 0;
        }
        return 1;
    }
    if (!(s_map.model = gmLoadModel(NULL, s_map.name))) {
        logErr("Map %s not found in database. Loading failed", s_map.name);
        return 0;
    }
    return 1;
}

/* @ 0x48d5d0  the loaded database goes: a level file's whole tree; a model of the game database stays (the
 * original folds it again and drops the external files' images, modDropExtFiles: comes with the image flush) */
static void freeMap(void)
{
    if (s_map.root)
        modDestroy(s_map.root);
    s_map.root = NULL;
    s_map.model = NULL;
}

/* @ 0x48d7f0 (the message part; CRSFailLoad's dialog comes with the DLL's dialogs) */
static void loadFailed(int step)
{
    logMsg("Error loading map, error code %i", step);
}

/* one step; 0: the address goes (an error, or the end) */
static int loadStep(GMPADDR *self)
{
    int ok = 1;
    MODOBJ *o;
    /* (rebuild only: the step as the breadcrumb of the Linux crash / stall reports, plat.h) */
    PLAT_STAGE(s_step >= 0 && s_step <= GLOA_LAST && s_stepNames[s_step] ? s_stepNames[s_step] : "map load: a step");
    switch (s_step) {
    case 1:                                     /* WAIT_STARTUP */
        if (gmpFindAddress(GMP_FOURCC('&', 'S', 'T', 'A'), 0))
            return -1;
        logMsg("Loading map %s...", s_map.name);
        break;
    case 2:                                     /* SOUNDOFF: 0x4837f0(1) is not rebuilt */
        break;
    case 5:                                     /* USER_BEFORE */
    case 7:                                     /* SHOW_SPLASH */
    case 23:                                    /* USER_AFTER_LOAD */
    case 38:                                    /* USER_PREPARE_ENV */
    case 50:                                    /* HIDESPLASH */
        s_userRes = gmMapEvent(s_step == 5 ? 0 : s_step == 7 ? 1 : s_step == 23 ? 3 : s_step == 38 ? 4 : 6);
        if (s_userRes == -1)
            return -1;
        ok = s_userRes != 0;
        break;
    case 10:                                    /* DEBUGOFF: the debug view (0x147d594) off */
        break;
    case 12:                                    /* START_CLOSE */
        ok = gmUnload(0);
        break;
    case 13:                                    /* WAIT_CLOSE */
        if (gmpFindAddress(GMP_FOURCC('G', 'U', 'N', 'L'), 0))
            return -1;
        break;
    case 15:                                    /* ANALYZE */
        ok = analyze();
        break;
    case 17:                                    /* SETUP_MODEL */
        modpMeshSetTexPtr(s_map.model, 3);
        /* modpMeshSetWeightRef: the bone references are set for the prototypes only (scene.c) */
        modpTRSCalcLTM(s_map.model);
        modSetStateYes(s_map.root ? s_map.root : s_map.model, 0x2000, MOD_ANY);
        break;
    case 19:                                    /* LEVEL_AUTOEXEC 0x48d730: the lines of the level's Autoexec.gm
                                                 * to the console ('&CMD'); not rebuilt */
        logLevel(5, "GLOA: %s: the level's Autoexec.gm is not run yet\n", s_map.name);
        break;
    case 24: {                                  /* SCAN_TEX: the level's textures, not loaded yet (state 0x80) */
        unsigned base[2] = {0, 0x80};
        ok = modForAllChild(s_map.model, gmDbTexture, base);
        break;
    }
    case 26:                                    /* PROTOTYPES: a level file's models, one per frame */
        if (s_map.root && (o = modFindState(s_map.root, 0x2000, MOD_MODL)) != NULL) {
            o->flags &= ~0x2000u;
            if (o->flags10 & 1)
                return -1;
            if (gmLoadProtoPh(s_map.root, g_scene, o->name, NULL))     /* (rebuild only: placeholder.c) */
                return -1;
            logErr("Error loading model %s", o->name);
            return 0;
        }
        break;
    case 28:                                    /* COLLECT_INST: the prototypes the instances name, one per frame */
        if ((o = modFindState(s_map.model, 0x2000, MOD_INST)) != NULL) {
            o->flags &= ~0x2000u;
            /* (rebuild only: a model that exists nowhere gets its placeholder, src\modern\placeholder.c) */
            if (gmLoadProtoPh(NULL, g_scene, ((MODINST *)o)->model, NULL))
                return -1;
            logErr("Error loading instance %s", ((MODINST *)o)->model);
            return 0;
        }
        break;
    case 33:                                    /* CONVERT_ENV 0x437160: the static environment of the scene */
        logMsg("Converting environment...");
        ok = mod2ConvertEnv(s_map.model, g_scene);
        break;
    case 34:                                    /* PREPARE_ENV: its matrices (0x44f850; the face planes 0x4504b0
                                                 * are the collision's) */
        logMsg("Preparing environment...");
        scenePrepareEnv(g_scene);
        break;
    case 30:                                    /* SCRIPTS: 0x43c2c0(model, 0x48e380, 0), the level's own scripts into
                                                 * the scripts' table (src\core\gmscript.c) */
        ok = gmLevelScripts(s_map.model);
        break;
    case 35:                                    /* CONVERT_LOCALCDT: the per-face collision info, unless the level's
                                                 * database brought it (src\phys\collide.c collLoadCdtf, 0x48d990) */
        if (g_scene && g_scene->coll && ((COLLGRID *)g_scene->coll)->entryBits) {
            logMsg("CDTF information is found in SB file");
        } else {
            logMsg("Loading external CDTF information...");
            ok = collLoadCdtf(g_scene, s_map.name);
        }
        break;
    case 43:                                    /* LOAD_INST 0x48d670: the level's game objects */
        ok = loadInstances();
        break;
    case 40:                                    /* SEND_INIT_MAP */
        ok = gmpBroadcast(GMP_INIT_MAP, &s_map, GMPB_CLASSES, self, NULL, NULL);
        break;
    case 41:                                    /* USER_INIT_MAP */
        if (gmMapEvent(5) != 1)
            return 0;
        break;
    case 42:                                    /* an error of the crs setup (0x147d59c) */
        break;
    case 44:                                    /* LOAD_TEXTURES */
#ifdef RC_NATIVE_RENDER
        if (self) {                             /* (native renderer: some a frame, the bar moves; the 3D menu's: at once) */
            int r = nloadTextures();
            if (r < 1)
                return r;
            break;
        }
#endif
        if (texLoadAll(gmTexCheck, 0) > 0)
            return 0;
        break;
#ifdef RC_NATIVE_RENDER
    case 48:                                    /* (native renderer: WARM_UP, src\native\nload.c) */
        if (self && nloadWarm() < 0)
            return -1;
        break;
#endif
    case 47:                                    /* SEND_INIT (0x496000: not rebuilt, a channel loads its sounds) */
        ok = gmpBroadcast(GMP_INIT, NULL, 0x20, self, NULL, NULL);
        break;
    case GLOA_LAST:
        gmpDestroyAddressPtr(self);
        return 1;
    default:
        if (s_step > GLOA_LAST)
            return 0;
        break;
    }
    if (!ok)
        return 0;
    s_step++;
    return 1;
}

static int s_abort, s_aborted;

/* (rebuild only, 2026-12-29) the window is closed while a level loads: the load ends here and the close's own unload follows.
 * The original lets both run side by side; the loading screen's pictures were then destroyed after the texture table
 * was gone, a crash at the very end. */
void gmLoadAbort(void)
{
    GMPADDR *a = gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0);
    if (!a)
        return;
    logMsg("Loading map %s: stopped at step %i, the window is closed", s_map.name, s_step);
    s_abort = s_aborted = 1;
    gmpDestroyAddressPtr(a);
    s_abort = 0;
}

/* 1: gmLoadAbort ended a load, the game goes */
int gmLoadAborted(void)
{
    return s_aborted;
}

/* @ 0x48c900  'GLOA' */
static int gloaProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        while (gmpIsGMPIdle())
            gmpClearGMPIdle();
        gmpSetGMPIdle();
        s_step = 0;
        return 1;
    case GMP_DESTROY:
        /* 0x47e6c0: the console's state comes with the console */
        freeMap();
        gmpClearGMPIdle();
        if (s_step != GLOA_LAST) {
#ifdef RC_NATIVE_RENDER
            nloadLevelGone(1);
#endif
            if (g_quit)             /* (rebuild only: gmpTerm's; the textures are gone) */
                return 1;
            gmMapEvent(8);
            if (s_abort)            /* (gmLoadAbort's caller unloads) */
                return 1;
            loadFailed(s_step);
            gmUnload(1);
            return 1;
        }
        gmMapEvent(7);
#ifdef RC_NATIVE_RENDER
        nloadRace();
#endif
        logMsg("Loading complete");
        return 1;
    case GMP_TIMER:
        if (s_step > 0 && s_step < GLOA_LAST) {
            r = gmMapEvent(2);
            if (r == -1)
                return 1;
            if (r == 0) {
                gmpDestroyAddressPtr(self);
                return 1;
            }
        }
        if (s_step <= GLOA_LAST && s_stepNames[s_step])
            logLevel(8, "GLOA: %s\n", s_stepNames[s_step]);
#ifdef RC_NATIVE_RENDER
        if (s_step <= GLOA_LAST && s_stepNames[s_step])
            nperfMark(s_stepNames[s_step]);         /* (RCCARSRE_FRAMELOG) */
#endif
#ifdef RC_NATIVE_RENDER
        {   /* (native renderer: the steps that only compute, several a frame, up to 12 ms) */
            int64_t t0 = platCounter();
            for (;;) {
                int at = s_step;
                r = loadStep(self);
                if (r == 0 || at >= GLOA_LAST || nloadStepAlone(at) || nloadStepAlone(s_step) ||
                    (r < 0 && at != 26 && at != 28) || (double)(platCounter() - t0) > 0.012 * (double)platCounterFreq())
                    break;
            }
            if (r == 0)
                gmpDestroyAddressPtr(self);
            return 1;
        }
#endif
        r = loadStep(self);
        if (r == 0)
            gmpDestroyAddressPtr(self);
        return 1;
    case GMP_RENDER:
#ifdef RC_NATIVE_RENDER
        nloadDraw();                /* (native renderer: WARM_UP's hidden view, under the loading screen) */
#endif
        gmMapEvent(9);
        return 1;
    }
    return 1;
}

/* @ 0x48c500  start loading a level (entry: its entry script, "LevelEntry" when none) */
int gmLoadMap(const char *name, const char *entry)
{
    if (!name)
        return 0;
    if (gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0)) {
        logErr("Can't load map %s, previous loading is in progress", name);
        return 0;
    }
#ifdef RC_NATIVE_RENDER
    nperfLoadStart(name);           /* (RCCARSRE_FRAMELOG) */
    nloadBegin();
    menu3dUnload();                 /* (native renderer: the 3D menu's level world goes before s_map is the race's) */
#endif
    memset(&s_map, 0, sizeof(s_map));
    lstrcpynA(s_map.name, name, sizeof(s_map.name));
    lstrcpynA(s_map.entry, entry && *entry ? entry : "LevelEntry", sizeof(s_map.entry));
    return gmpCreateAddressParam(GMP_FOURCC('G', 'L', 'O', 'A'), 0, GMPA_CLASS_TICK | GMPA_VISIBLE, gloaProc,
                                 NULL, NULL, 0xf) != NULL;
}

#ifdef RC_NATIVE_RENDER
/* ---- the native renderer (2026-12-15, the user: the 3D menu's level "exactly as the race loads it, so nothing is missing") ----
 * Rebuild only, not in the original. The 3D menu's level (src\modern\menu3d.c) is loaded by GLOA's own steps
 * (loadStep above, run at once instead of one per frame) into the game's scene g_scene and the map record s_map,
 * as a race loads it: ANALYZE, SETUP_MODEL, SCAN_TEX, CONVERT_ENV (with its collision grid), PREPARE_ENV,
 * CONVERT_LOCALCDT, LOAD_TEXTURES, with the race's textures loaded first as gmrUnloadInterface loads them (the
 * sea's foam and coast mask are such). The level's world systems get the messages the race's load and unload
 * broadcast (SEND_INIT_MAP, SEND_INIT; GUNL's GMP_TERM, GMP_TERM_MAP): the water 'WTRL' (the sea's waves and LODs,
 * the foam, the coast strips, the streams, the waterfalls' mist, the sea's sound), the fog 'FOG$', the sun flare
 * 'SUN$' (both views' addresses), the ambient splashes 'WSPL'. Every frame they run on the frame's own broadcasts
 * (GMP_TIMER_CLASS, GMP_TIMER, 0x67 of the views, 0x8a; gmwin.c) and draw on the view's 0x68 (gmscene.c drawView),
 * as in the race.
 * Not done (Interim): the steps that make the race: USER_* (gmMapEvent: the interface textures off, the loading
 * screen, the race's setup 0x260 and screen), PROTOTYPES / COLLECT_INST / LOAD_INST (the level's game objects:
 * people, animals, stones, road cars; the menu places the static ones itself), SCRIPTS, and the broadcast to every
 * address and class (the race 'RACE', the music, the sound, the mods' Lua, the weather, the checkpoints would
 * start a race's state in the menus). */

static int s_world;                 /* the 3D menu's world is in g_scene / s_map */

static void worldSend(int msg, void *param)
{
    static const unsigned ids[] = {GMP_FOURCC('W', 'T', 'R', 'L'), GMP_FOURCC('F', 'O', 'G', '$'),
                                   GMP_FOURCC('S', 'U', 'N', '$'), GMP_FOURCC('W', 'S', 'P', 'L')};
    int i, n;
    for (i = 0; i < (int)(sizeof(ids) / sizeof(ids[0])); i++)
        for (n = 0; n < 2; n++) {       /* ('SUN$' 0 and 1: one per view) */
            GMPADDR *a = gmpFindAddress(ids[i], n);
            if (a)
                gmpSendMsg(a, msg, param, NULL);
        }
}

/* the level's world into g_scene by GLOA's steps; 0 when one failed (the world then goes again) */
int gmLoadWorld(const char *name)
{
    static const int steps[] = {15, 17, 24, 33, 34, 35, 40, 44, 47};    /* ANALYZE .. SEND_INIT (40, 47: the world's) */
    int i, r, keep = s_step;
    if (!name || !name[0] || !g_scene || gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0))
        return 0;
    gmUnloadWorld();
    memset(&s_map, 0, sizeof(s_map));
    lstrcpynA(s_map.name, name, sizeof(s_map.name));
    lstrcpynA(s_map.entry, "LevelEntry", sizeof(s_map.entry));
    s_world = 1;
    for (i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])); i++) {
        s_step = steps[i];
        if (s_step == 44)               /* (the race's textures, as gmrUnloadInterface loads them: USER_BEFORE) */
            gmrRaceTextures(1);
        if (s_step == 40 || s_step == 47) {     /* (SEND_INIT_MAP, SEND_INIT: to the world systems only) */
            worldSend(s_step == 40 ? GMP_INIT_MAP : GMP_INIT, s_step == 40 ? &s_map : NULL);
            continue;
        }
        while ((r = loadStep(NULL)) == -1)
            ;
        if (r == 0) {
            logErr("Menu3d: level %s: the load's step %s failed", name, s_stepNames[steps[i]]);
            s_step = keep;
            gmUnloadWorld();
            return 0;
        }
    }
    s_step = keep;
    return 1;
}

/* the world's frame in the menus. The menus run with the gmp idle (g_gmp.idle, as the race's pause: the world's
 * clock stands), so the water's and the splashes' frame messages of gmwin.c's broadcasts do nothing there; this
 * sends them the race's frame (GMP_TIMER_CLASS, GMP_TIMER, 0x67 with each view, 0x8a; that order) with the idle
 * count let go for the time of the calls. Called once a frame by menu3d.c (gmwin.c, after the frame's timers,
 * before the views' 0x67). */
void gmWorldTick(void)
{
    GMPADDR *w = gmpFindAddress(GMP_FOURCC('W', 'T', 'R', 'L'), 0);
    GMPADDR *sp = gmpFindAddress(GMP_FOURCC('W', 'S', 'P', 'L'), 0);
    int idle = g_gmp.idle, v;
    if (!s_world)
        return;
    g_gmp.idle = 0;
    if (w) {
        gmpSendMsg(w, GMP_TIMER_CLASS, NULL, NULL);
        gmpSendMsg(w, GMP_TIMER, NULL, NULL);
    }
    if (sp)
        gmpSendMsg(sp, GMP_TIMER, NULL, NULL);
    for (v = 0; w && v < viewCount(); v++)
        if (viewGet(v))
            gmpSendMsg(w, 0x67, viewGet(v), NULL);
    if (w)
        gmpSendMsg(w, 0x8a, NULL, NULL);
    g_gmp.idle = idle;
}

/* the world out again, as GUNL lets a map go: GMP_TERM, GMP_TERM_MAP, the scene's environment (its instances stay:
 * the menus' own), the level file's database */
void gmUnloadWorld(void)
{
    if (!s_world)
        return;
    s_world = 0;
    worldSend(GMP_TERM, NULL);
    worldSend(GMP_TERM_MAP, NULL);
    gmrRaceTextures(0);
    sceneClearEnv(g_scene);
    freeMap();
    memset(&s_map, 0, sizeof(s_map));
}
#endif
