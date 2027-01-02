/* The racers of a race (0x4a5430 with 0x4a5a80 / 0x4a93a0 / 0x4a9df0) and their cars, the '$CAR' game objects
 * (class "Car", 0x4fc4e0; created by gmCreateInstance 0x486ef0 and $CAR create 0x4fce50).
 *
 * Racer table (0x149a764, 0x150 bytes each, at most 6): +0x00 kind (0 the player, 1 AI, 2 / 3 ghost, 4 network),
 * +0x08 name, +0x18 index, +0x1c tires, +0x20 booster, +0x24 resonator, +0x28 paint, +0x2c car (0 Overkill,
 * 1 Buggy, 2 Hummer), +0x30 AI number, +0x34 / +0x38 coefficients, +0x3c the game object, +0x48 the AI's path file
 * (CarProfilesPath\<AIRace<track> AI<n>Path>.dat).
 * Quick race (mode 1; 4 / 5 the same): the player, then AI 1 .. 5 of section AIRace<track + 1> of ailayouts.ini
 * whose AI<n>Races has the mode's bit (0x4a9880 with the mode, 0x4a55ce: Quick race by the difficulty - easy 1,
 * normal 2, hard 4 -, Training 1, Championship 4; racersAiInRace); the AI's car and paint come from
 * AIPlayer<AI<n>Ref> (Car, Skin), its upgrades from AI<n>Boost / Reson / Tires.
 * Start: the player at the level's INST "Player" (0x4a5340 keeps its position and direction), and in every mode but 0
 * then at the first state of its PlayerPath profile lifted by 0.3 (0x4a9170, 0x4f13d0, 0x4f2910); an AI where its path
 * begins: the profile's first frame (chunk 0x264, 0x88 bytes: time, position, rotation quaternion w x y z, ...)
 * put on the rigid body (0x4f5400) whose matrix is the quaternion's with the position less the centre of mass
 * height (CDT<car> CenterMassOY, 1 .. 100 -> 0 .. 0.2) along its up axis (0x475030 / 0x4f12c0).
 *
 * The wheels: found at the creation (0x503e60 -> carPoseCreate), their rest state saved at the reset (0x504030),
 * turned once a frame (0x4ef3f0, carPhysWheelSpin) and posed for every view just before the draw (0x68: 0x507640 ->
 * 0x504070, carPoseApply). An AI's car has the wheel data of its path state (0x4f5400, carPhysLoadState).
 *
 * The LOD models (research\reimpl\wheels_antenna.md section 9): the instances Car<n>LOD1 .. 3 (car data + 0xe718,
 * made with the car, 0x4fce50) get the upgrades / tyres / paint as the main model (0x503e60 -> 0x50bcd0 with the
 * LOD: LOD2 / LOD3 hide every upgrade), their own wheel tables (carpose.c), the environment strengths (0x5072a0)
 * and their hidden ANTENNA meshes (0x4ff440). Every frame '$CAR' 0x67 (0x501d20 / 0x501d80, the LOD.ini distances
 * of 0x4f9a50) picks the model of each view by its camera's distance: the main model nearer than 2.0 (the Overkill:
 * 7.96), LOD1 / LOD2 / LOD3 beyond; an AI car (mode 1) never gets the main model. 0x68 poses and draws that model.
 * The car object is the scene instance of Car<n> with its upgrades (carSetup 0x50bcd0); an AI's and a ghost's car
 * take 0x4f2910's path branch (a 0.001 s path step, momenta 0; createCar). The environment map's per-car part (0x5072a0, 0x507d10, 0x507640's texture matrix,
 * the sliders of 0x4f9c10 and the LOD distances of 0x4f9a50) is src\game\carenv.c, called from here.
 *
 * The controller's state (car data + 0x5d3c -> + 4, here RACECAR.state; research\reimpl\race_logic_R6.md): 0 waiting
 * for the start (no car is stepped and no key is read, 0x4f7010 / 0x4fc4e0), 1 racing from the broadcast 0x259, 2
 * finished (set by the race logic 0x4eac40): the player's car brakes with cleared controls, an AI car rolls out for
 * 2 s and stands (0x4f6c90 / 0x4f7460). A car put back by 0x508cc0 goes to its last checkpoint (carphys.c
 * carPlaceAtCheckpoint; afterReset here does the rest). 0x5082d0's resets: the level's bounds, 2 s in water
 * (0x508b80), the timed reset (0x508c50; never armed, its setter is not traced) and the `car_reset` volumes
 * (0x509800, the table is racelogic.c's resetZones*); the water records (0x531b90, message 0x27b from the water).
 * The controller record is not a struct of its own here: its type, face index and state are RACECAR's fields
 * (the same values, read by the same code); the race reset 0x27e is 0x4fcbd0 (racerRaceReset).
 *
 * The antenna (src\game\antenna.c): made after the physics reset (0x4fd150 -> 0x4ff440), its pre-step once a frame
 * before the car's sub-steps (0x4f7010 -> 0x4fe760), its step after each sub-step in every mode (0x4f7460 ->
 * 0x4feb40) and its draw first in the car's 0x68 (0x507640 -> 0x4ff160), all while the car's LOD (the frame's
 * finest, car data + 0x80, for the steps; the view's for the draw) is below 0x572c08 (RenderQual). The
 * antenna-only step of 0x4f7010 when 0x4f3b50 is not 0 is left out: that is the original's -dev F9 fly mode (see
 * racersFrame), not a part of the game.
 *
 * The race camera (src\game\carcam.c, research\reimpl\camera_R2.md): the car's follow block (car data + 0x6e0 ..),
 * moved by the car when it owns a view: '$CAR' 0x66 from gmFrameTick (0x500910 + 0x5008d0), snapped by GMP_SET_FOCUS
 * for the view slots 12 / 13 (0x500810 + 0x500910 with dt 2e6), by the physics reset (0x4f2910 -> 0x500810) and by
 * the car reset (0x508cc0). The view's owner comes from the level script's `SetFocus $Active` / `CameraFollow
 * $Active` (glex.c) on the player's active object (focus slot 8, 8 + player in the split screen, 0x4a59a2).
 * The "picked up by a character" inputs are the car's grab record (car data + 0xe828 .. + 0xe830, people.c's
 * grab); '$CAR' messages 9 / 10 clear the controls when the input focus (slot 4) comes or goes (0x4fc69c / 0x4fc6f2).
 *
 * The player's actions of a frame, in the original's order (0x4f7010): 0x4f6c90 with the Reset action (0x4f6c60), the
 * jump 0x4f3cf0 and the steering 0x4f2eb0, then the booster 0x4f3970 (Boost and Forw held), then the sub-steps.
 * An AI car's booster fires by its path's recorded flag (0x5039f0 -> 0x502b30 / 0x4f3970, followPath). (0x4f3450 after the booster is
 * a debug recorder of the step lengths, not flames: see carphys.c carPhysBoost.)
 *
 * Car against car (compatibility_notes.md "CC"): the cars are objects of the class-pair sphere collisions (src\game\collreg.c;
 * the original registers class '$CAR' with the sphere getter 0x4efb50 and the car-car pair with the pre-filter
 * 0x533ab0 and the response 0x533b00 in 0x534e70). Once a frame after every car's sub-steps (the original: car
 * number 0's message 0x80 -> 0x5335a0) the first overlapping pair of spheres of two cars calls the response
 * carCarHit: one contact between the two centres of mass, solved by impulses on both bodies (src\phys\carcoll.c);
 * there is no push apart. Both cars are marked "off the path" (0x4fdb40): an AI car (mode 1) then runs the rigid
 * body step 0x4f5fc0 (0x4f7460) and is driven back by 0x4fe360 (from 0x4f6c90): the nearest path frame (0x4fda20),
 * a target 2.7 further along the path (0x4fdc00), throttle and steering towards it (0x4fdf40), reversing when it
 * is stuck (0x4fe600), set upright after 2 s on its side (0x4fe480 -> 0x508770), and back on the path when it is
 * within 0.1 of it after 2 s, or unseen for 5 s (0x4fdcc0 -> 0x4fd980 / 0x4fdb80).
 * Off its path inside a `car_reset` volume an AI car is put back at once (0x4fe560, offResetZone). Back on the
 * path it is blended over 1 s from where it came back (0x4fdb80 blendStart, 0x503300 pathBlend: car data + 0x443c /
 * + 0x445c).
 * The network part of the response (modes 7 / 8: 0x4f5180, 0x4f5100) is netcar.c's. On its path a car takes the
 * velocities from the step's two matrices (0x503960 -> 0x474700, stepVelocities).
 *
 * The hit messages: a new car-car hit with player 0's car starts the other car's crash measure (0x533620,
 * collCrashMeasure); the step 0x4f5fc0 sums and judges it (carphys.c) and player 0's car gets "Hit!" / "Great hit!"
 * (car data + 0x56e8 / + 0x56ec), the booster's bonus 5 (0x4f3900) and a counted hit (+ 0x5748): racerHitAward.
 * The other setters: car-stone 0x534050 ("Hit!", here), car-walker 0x5344b0 ("Great hit!", people.c), car-guard
 * 0x534660 (guard.c) and car-dog 0x534b40 (dog.c). Both flags are cleared for every car at the start of the cars'
 * frame (0x4f7010) and read by the cockpit's draw (0x4afed0). */
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "net.h"
#include "plat.h"
#include "gm.h"
#include "gmscript.h"
#include "gmp.h"
#include "mem.h"
#include "tio.h"
#include "mod.h"
#include "rend.h"
#include "settings.h"
#include "players.h"
#include "race.h"
#include "gmload.h"
#include "carsetup.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "racers.h"
#include "collide.h"
#include "carset.h"
#include "carphys.h"
#include "carpose.h"
#include "antenna.h"
#include "carcam.h"
#include "carsnd.h"
#include "geom.h"
#include "gmview.h"
#include "gminput.h"
#include "gamepad.h"
#include "modern.h"
#include "collreg.h"
#include "carcoll.h"
#include "stone.h"
#include "follow.h"
#include "racelogic.h"
#include "lvlobj.h"
#include "water.h"
#include "shd.h"
#include "lmtint.h"
#include "spline.h"
#include "splfile.h"
#include "carsfx.h"
#ifdef RC_NATIVE_RENDER
#include "ndirt.h"
#endif
#include "chat.h"
#include "faces.h"
#include "netface.h"
#include "carenv.h"
#include "aiemu.h"
#include "crtsort.h"
#include "ghost.h"
#include "saves.h"
#include "d3d8emu.h"
#include "gameinfo.h"
#include "carboost.h"
#include "placeholder.h"
#include "devmode.h"
#include "gmnet.h"
#include "netcar.h"
#include "luamod.h"
#include "luamode.h"
#include "modcars.h"
#include "modtracks.h"
#include "plants.h"
#include "vanim.h"
#include "periscope.h"
/* (modern: a mod's added track has its own AI layout script, section AIRace1; modtracks.c) */
#define AI_INI modTrackAiIni(gsGetTrack(), g_aiLayoutsIni)

void quatToMatrix(const float *q, float *m);    /* 0x407d40 (src\math\quat.c) */
void quatSlerp(const float *a, const float *b, float t, float *out);   /* 0x407aa0 */
double vecYawAngle(const float *a, const float *b);                     /* 0x410150 (src\math\angle.c) */
void mtxMul(const float *a, const float *b, float *out);               /* 0x40c7f0 (src\math\mtx.c) */
void mtxTranslate(float *m, float x, float y, float z, int mode);      /* 0x40c880 */

#define CAR_CLASS GMP_FOURCC('$', 'C', 'A', 'R')

typedef struct CARPATH {            /* the car's path (car + 0x3fb8, 0xf4 bytes): +0 frame, +4 time, +0x14 count,
                                     * +0x18 frames (0x88 bytes: time, then the 32-float state of 0x4f5400) */
    int frame;
    float time;
    int count;
    float *frames;                  /* count x 34 floats */
    unsigned char *file;
    int loop;                       /* car data + 0x43b8: the frame the path goes on with after its last one (the
                                     * profile's chunk 0x2061 inside 0x260, 0x502840; 0 when out of range); one
                                     * value per car: the last profile loaded sets it (see aiRacer) */
    int hasLoop;                    /* (rebuild only) the file had the chunk 0x2061 */
    int nTable;                     /* +0x1c the records of the chunk 0x265 (12 bytes each) */
    const float *table;             /* +0x20 {surface, hit, speed}: a frame with flag 0x20 puts the first into car
                                     * data + 0x4554 (0x502f50) */
} CARPATH;

typedef struct CAROFF {             /* car data + 0x4390: a car off its path (the fields used) */
    int free;                       /* +0x08 (car + 0x4398) the car runs the rigid body step, not its path */
    float time;                     /* +0x0c (car + 0x439c) seconds since the last hit */
    int frame;                      /* +0x10 (car + 0x43a0) the path frame nearest to the car */
    int reversing;                  /* +0x94 (car + 0x4424) */
    float revTime;                  /* +0x98 (car + 0x4428) seconds since reversing began / ended */
    float slowTime;                 /* +0x9c (car + 0x442c) seconds slow or just after a level hit */
    float blendTime;                /* +0xac (car + 0x443c) the blend back onto the path: 1 at 0x4fdb80, less dt
                                     * every 0x5039f0, blending while above 1e-6 (0x503300) */
    float blendM[16];               /* +0xcc (car + 0x445c) the car's matrix at 0x4fdb80, then 0x503300's last one */
    float roofTime;                 /* car + 0x43bc: seconds on its side or roof with the body touching */
} CAROFF;

typedef struct RACER {              /* the fields of the 0x150-byte entry used so far */
    int kind;                       /* +0x00 */
    char name[0x20];                /* +0x08 (0x10 in the original: "[HOST] " and a 15 letter name fit) */
    int index;                      /* +0x18 */
    int tires, booster, reson, paint, car;      /* +0x1c .. +0x2c */
    int modCar;                     /* rebuild only (modern added cars, modcars.c): the added car it looks like, -1 */
    int netSkin;                    /* (modern, 2026-12-10) a network racer's registered skin ('MSKN') in its look's
                                     * list, -1 none (the paint) */
    int ai;                         /* +0x30 */
    GMPADDR *obj;                   /* +0x3c the game object */
    const csiPICTURE *face;         /* +0x40 an AI's face picture (0x4a9df0: AIPlayer<ref> Face) */
    char pathFile[0x104];           /* +0x48 */
    float start[16];                /* the start matrix (the init values of 0x436b10 / the profile) */
    R3DINST *inst;
    float coeff;                    /* +0x34 CoeffCommonOpponents (x +0x38, 1): the car's +0x4434 x +0x4438 */
    CARPATH path;                   /* the path followed (car data + 0x4388 -> one of `paths`; the player's: its own) */
    CARPATH paths[3];               /* car data + 0x3fb8 + i * 0xf4: <AI path>.dat, _2.dat, _3.dat (0x4f13d0) */
    int pathIdx;                    /* car data + 0x6dc the one followed (0x502de0) */
    float speed;                    /* the path speed (rebuild's: pathAdvance's distance a second) */
    float cm;                       /* the centre of mass height (0x4f12c0) */
    CARPHYS phys;                   /* the player's car: its physics; an AI's: the wheels and the path's state */
    CARPOSE pose;                   /* the wheels' and the suspension's nodes (car data + 0x5d44 ..) */
    ANTENNA *ant;                   /* car data + 0x5d28 */
    CARCAM cam;                     /* car data + 0x6e0 the race camera's state and follow block */
    int resetsSeen;                 /* rebuild only: phys.resets when the camera last looked (0x508cc0's snap) */
    CAROFF off;                     /* car data + 0x4390 */
    COLLOBJ coll;                   /* the car as an object of the class-pair collisions (collreg.h) */
    RACECAR rc;                     /* the car as the race logic reads it: the controller's state (car data
                                     * + 0x5d3c -> + 4), the type (+ 0x50), + 0x128, + 0x5d2c, + 0x5d38 */
    int lmState;                    /* car data + 0xe820: the light map value is valid (0x532160) */
    float lmValue;                  /* car data + 0xe824: the light map's brightness under the car, 0 .. 1 */
    CARENV env;                     /* car data + 0x5ca8: the environment map's roll / yaw (src\game\carenv.c) */
    R3DINST *lod[3];                /* car data + 0xe718: the instances of Car<n>LOD1 .. 3 (0x4fce50) */
    int lodView[10];                /* car data + 0x58 + view * 4: the model drawn in each view (0x501d20; -1 the
                                     * main model, 0 .. 2 LOD1 .. 3; 0 until the first 0x67, as the zeroed data) */
    int ready;                      /* car data + 0x10: set up (0x4fd150), the LOD choice runs */
    CARREC ghost;                   /* a ghost's path (kind 2: car data + 0x3fb8 = + 0x4388); `path` mirrors it for
                                     * the playback (path.file stays NULL) */
    CARREC rec;                     /* car data + 0x4294 (= + 0x438c): the player's recording (0x5020f0) */
    int recOn;                      /* car data + 0xe838: the recording runs (0x4fc9ec, from the start 0x259) */
    int ghostRun;                   /* car data + 0x44: a ghost follows its path (0x4f7460) */
    int ghostOf;                    /* car data + 0x18: the player's ghost (the racer index, -1 none; 0x4f1f40) */
    char saveFile[0x104];           /* car data + 0x4d4: the path file (+ 0x48, 0x4f1810); a Multicar ghost's record
                                     * is written there at the end (0x4f1940) */
    NETCAR net;                     /* car data + 0x7e0: the network game's block (src\game\netcar.c) */
    struct NETPLAYER *netPlayer;    /* +0x14c (the racer's + 0x14c, the controller's + 0x14c): the player who sends
                                     * this car's states (a network car), or the own player */
    int modeOwned;                  /* rebuild only (modern game modes): a mode's order drove the car last frame */
} RACER;

#define FRAME_FLOATS 34             /* 0x88 bytes */

static RACER s_racers[6];           /* 0x149a764 */
/* API 1.32: an independent CARREC for every participant, kept after the race until the next racersSetup so
 * onRaceEnd / results-screen scripts can save it. The game has at most six racers. */
typedef struct SCRIPTREC {
    CARREC rec;
    int racerIndex, car, tires, booster, reson, paint;
    int frameCap, tableCap, full, done;
    char name[32];             /* driver's display name in the game's code page */
    char vehicle[64];          /* the selected car / body name in the game's code page */
} SCRIPTREC;
static SCRIPTREC s_scriptRec[6];
static int s_scriptRecCount, s_scriptRecOn, s_scriptRecIncomplete;
static float s_scriptRecElapsed;
static int s_count;                 /* 0x149a760 */
static int s_classDone;
static int s_running;
static void racerRaceReset(RACER *r);
static void ghostLap(RACER *p);
static int modeDrive(RACER *r, float dt);   /* (modern game modes) */
static int s_casting;               /* rebuild only: the 0x68 being sent is the shadow map's casters' pass */
static int s_ghostPass;             /* modern GhostAlpha: the 0x68 being sent is racersDrawGhosts' */

/* modern GhostAlpha below 1: a ghost is drawn see-through after the view's blended objects (racersDrawGhosts), casts
 * no shadow, is in no reflection, leaves no traces / dust / dirt, has no sounds and no collisions. Not in the
 * original: its ghosts are drawn as solid cars (no test of car data + 0x50 == 2 in the draw 0x507640, 0x4fd150,
 * 0x5072a0; only 0x4f1940 .. 0x4fcbd0, 0x5039f0 and the collision / watcher filters test it). */
static int ghostSeeThrough(const RACER *r)
{
    return r->kind == 2 && g_modern.ghostAlpha < 1.0f;
}

/* the racer of player 0 / 1's active car: the racer whose object 0x4a5430 gave focus slot 8 + player (player 0:
 * racer 0 - also the demo race's first car, kind 3, mode 6; player 1: racer 1 in the split screen modes 9 / 10) */
static RACER *playerRacerOf(int player)
{
    int mode = gsGetMode();
    if (player == 0) {
        int i;
        if (mode == 7 || mode == 8) {   /* (the network modes: this machine's car is the one of kind 0) */
            for (i = 0; i < s_count; i++)
                if (s_racers[i].kind == 0 && s_racers[i].obj)
                    return &s_racers[i];
            return NULL;
        }
        return s_count > 0 && (s_racers[0].kind == 0 || s_racers[0].kind == 3) && s_racers[0].obj ? &s_racers[0] :
               NULL;
    }
    if (player == 1 && (mode == 9 || mode == 10))
        return s_count > 1 && s_racers[1].kind == 0 && s_racers[1].obj ? &s_racers[1] : NULL;
    return NULL;
}

/* the player (0 / 1) whose active car the racer is, -1 none */
static int racerPlayer(const RACER *r)
{
    return r == playerRacerOf(0) ? 0 : r && r == playerRacerOf(1) ? 1 : -1;
}
static int s_lodLog;                /* rebuild only (diagnostic): RCCARSRE_LODLOG set, the LOD changes are logged */
static const char *const s_lodNames[4] = {"main", "LOD1", "LOD2", "LOD3"};
/* the player's car physics (src\phys\carphys.c): off until friction (0x4f06d0), driving and the body sweep are in;
 * without friction the impulses on the sloped sand turn the settled car (tested 2026-11-13) */
static int s_physOn = 1;

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

/* car data + 0x80: the finest model of the frame (0x501d20), the antenna's test */
static int racerLod(const RACER *r)
{
    return r->phys.lodMin;
}

/* @ 0x501d20  '$CAR' 0x67 for a view (once the car is set up, car data + 0x10): view 0 starts the frame's minimum
 * at 2 (car data + 0x80); the model of the view by the distance of its camera (0x487300 -> 0x501d80) into car data
 * + 0x58 + view * 4 and the minimum. (Rebuild: the camera is the message's parameter, its view index + 0x23c.) */
static void racerPickLod(RACER *r, const GMVIEW *view)
{
    float camPos[3], carPos[3];
    int lod, v = view->index;
    if (!r->ready || !r->inst)
        return;
    if (v == 0)
        r->phys.lodMin = 2;
    mtxGetPos(view->cam.world, camPos);
    mtxGetPos(r->inst->matrix, carPos);
    lod = carLodPick(camPos, carPos, r->car, r->phys.mode, g_carLodDist);
    {   /* rebuild only, a test aid (default off): RCCARSRE_CARLOD=<0 .. 3> draws every car with that model (0 the main
         * one) at any distance */
        static int force = -2;
        if (force == -2) {
            const char *e = getenv("RCCARSRE_CARLOD");
            force = e && *e >= '0' && *e <= '3' && !e[1] ? *e - '0' : -1;
        }
        if (force >= 0)
            lod = force - 1;
    }
    if (v >= 0 && v < 10) {
        if (s_lodLog && lod != r->lodView[v])  /* rebuild only (RCCARSRE_LODLOG): the changes of view 0 / 1 */
            logLevel(5, "LOD: racer %i (%s, car %i, %s) view %i: %s -> %s at %.2f m\n", r->index, r->name, r->car,
                     r->kind == 0 ? "player" : "AI", v, s_lodNames[r->lodView[v] + 1], s_lodNames[lod + 1],
                     sqrtf((camPos[0] - carPos[0]) * (camPos[0] - carPos[0]) +
                           (camPos[1] - carPos[1]) * (camPos[1] - carPos[1]) +
                           (camPos[2] - carPos[2]) * (camPos[2] - carPos[2])));
        r->lodView[v] = lod;
    }
    if (lod < r->phys.lodMin)
        r->phys.lodMin = lod;
}

/* the instance a view draws of the car: the main one, or LOD1 .. 3 (car data + 0xe718 + lod * 4) */
static R3DINST *racerDrawn(const RACER *r, int lod)
{
    if (lod >= 0 && lod < 3 && r->lod[lod])
        return r->lod[lod];
    return r->inst;
}

/* ---- the car game object ---- */

/* what the camera reads of the car (carcam.h): Boost is the action's flags (car data + 0x5754); car data + 0x10 = 1
 * (after 0x4fd150); + 0xe828 / + 0xe82c / + 0xe830 the walker's grab (people.c, 0x4f37b0 / 0x4f3870 / 0x4f3800).
 * 0 when the car has no rigid body. */
static int camInput(const RACER *r, CARCAMIN *in)
{
    if (!r || !r->inst || !r->phys.inst)
        return 0;
    in->matrix = r->inst->matrix;
    in->com = r->phys.rb.pos;
    in->vel = r->phys.rb.vel;
    in->omega = r->phys.rb.omega;
    in->boost = (int)r->phys.ctrl[CTRL_BOOST].flags;
    in->forw = (int)r->phys.ctrl[CTRL_FORW].flags;
    in->init = 1;
    in->held = r->phys.grabbed;         /* car data + 0xe828 / + 0xe82c / + 0xe830 (people.c's grab) */
    in->carried = r->phys.carried;
    in->grabTime = r->phys.grabTime;
    if (g_modern.grabCameraFollows) {
        /* (modern [Gameplay] GrabCameraFollows, default 1, added 2026-12-10 at the user's wish after Aeralise's report:
         * the original's camera for a car a walker holds (distance 2, height 1) and in the 3 s after the throw (zero
         * smoother records: the camera stays in the target frame) points at the sky and then hangs high above the
         * car once it lands; here the camera follows the car as always - as it does when a crocodile catches it) */
        in->held = 0;
        in->carried = 0;
        in->grabTime = 2000000.0f;
    }
    in->padPlayer = &r->rc == racersPlayerCar(0) ? 0 : &r->rc == racersPlayerCar(1) ? 1 : -1;   /* (modern
                                                                                                * PadCamera) */
    return 1;
}

/* @ 0x4fc4e0 '$CAR' (interim: create, destroy, the view focus, the camera 0x66, the LOD 0x67, the draw 0x68) */
static int carProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    RACER *r = (RACER *)user;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
        return 1;
    case GMP_SET_FOCUS: {           /* 0x4fc69c: slot 4 (the player's input): the controls (car data + 0x574c, ten
                                     * CARCTRL) copied to + 0x579c - which nothing reads - and cleared. 0x4fc6c9: the
                                     * car becomes the owner of view 0 / 1 (slots 0xc / 0xd): the camera set up again
                                     * and snapped. The handler returns 1 (the focus accepted) for every slot. */
        const GMPFOCUS *f = (const GMPFOCUS *)param;
        CARCAMIN in;
        if (r && f && f->slot == 4)
            memset(r->phys.ctrl, 0, sizeof(r->phys.ctrl));
        if (f && (f->slot == 0xc || f->slot == 0xd) && camInput(r, &in)) {
            carCamReset(&r->cam, &in);
            carCamFollow(&r->cam, &in, 2e6f);
            if (viewGet(f->slot - 0xc))  /* (rebuild only: the view shows the snapped camera before its next 0x66) */
                carCamApply(viewGet(f->slot - 0xc), &r->cam, &in);
        }
        return 1;
    }
    case GMP_KILL_FOCUS:            /* 0x4fc6f2: slot 4 lost: the controls cleared */
        if (r && param && ((const GMPFOCUS *)param)->slot == 4)
            memset(r->phys.ctrl, 0, sizeof(r->phys.ctrl));
        return 1;
    case GMP_TIMER:                 /* 0x4fc684 -> 0x4fd550: once the car is set up (car data + 0x10) its shadow
                                     * source of this frame (0x507460; only a local player's car casts one). The
                                     * lattice's step (0x501d10 -> 0x472580, only with the instance's UseLattice:
                                     * obj + 0xc bit 2 from 0x4fd150) and the heading's store (car data + 0x5cb0)
                                     * are not rebuilt. */
        if (r && r->inst && r->phys.inst)
            carShadowTimer(r->inst, r->car, &r->rc == racersPlayerCar(0) || &r->rc == racersPlayerCar(1), NULL);
        return 1;
    case 0x259:                    /* 0x4fc9b3: the race starts, the controller's state 1 (racing); in a ghost race
                                     * (0x149a710 & 0xc0) player 0's active car records (car data + 0xe838) */
        if (r) {
            r->rc.state = 1;
            if ((g_gameFlags & 0xc0) && &r->rc == racersPlayerCar(0))
                r->recOn = 1;
        }
        return 1;
    case 0x25a:                    /* 0x4fca33: a car crossed the line (param: the car); for itself (0x4f4b20, the
                                     * network's: race.c sends it) and in a ghost race for player 0's active car 0x4fc020 */
        if (r && param == (void *)&r->rc && (g_gameFlags & 0xc0) && &r->rc == racersPlayerCar(0))
            ghostLap(r);
        return 1;
    case 0x27e:                    /* 0x4fc4e0 -> 0x4fcbd0: the race reset ("Race again" of the results) */
        if (r && r->phys.inst)
            racerRaceReset(r);
        return 1;
    case 0x3ed:                    /* 0x4fc4e0: a player left (param: the record): its car (number = its start slot)
                                     * stands */
        if (r && param && ((const NETREC *)param)->slot == self->nmb) {
            r->net.left = 1;
            logLevel(5, "NETCAR: racer %i (%s): its player left, the car stands\n", r->index, r->name);
        }
        return 1;
    case 0x3f1:                    /* net id 0: a state for a network car (mode 4) from its own player */
        if (r && r->phys.mode == 4 && param && ((const GMNETMSG *)param)->sender == r->netPlayer)
            netCarGot(&r->net, ((const GMNETMSG *)param)->data, ((const GMNETMSG *)param)->size);
        return 1;
    case 0x3f2:                    /* net id 1: a contact for the own car (mode 0) */
        if (r && r->phys.mode == 0 && r->phys.inst && param)
            netCarContactIn(&r->net, &r->phys, self->nmb, ((const GMNETMSG *)param)->data,
                            ((const GMNETMSG *)param)->size);
        return 1;
    case 0x3f9:                    /* net id 2: a car's best lap (0x4f4ad0) */
        if (r && param)
            netCarBestLap(&r->rc, self->nmb, r->phys.mode, ((const GMNETMSG *)param)->data,
                          ((const GMNETMSG *)param)->size);
        return 1;
    case 0x27b:                     /* 0x4fca19: sent by the water's tick; the water records (0x531b90) */
        if (r && !gmpIsGMPIdle() && r->phys.inst && !ghostSeeThrough(r)) {    /* (no splashes for a see-through
                                                                                 * ghost either) */
            int player = &r->rc == racersPlayerCar(0) || &r->rc == racersPlayerCar(1);
            carPhysWaterUpdate(&r->phys, player);
            if (r->phys.water.made && r->inst)      /* 0x531bb6: the light map value under the car (the car
                                                     * light 0x507950 takes it in 0x68) */
                carLmUpdate(r->inst, &r->phys, player, &r->lmState, &r->lmValue, g_gmp.dt);
            if (!ghostSeeThrough(r))
                carSfxFrame(&r->phys, player, g_gmp.dt);    /* 0x531bbb: the tyre traces (0x52f310) .. */
        }
        return 1;
    case 0x66: {                    /* 0x4fc70f: the view's camera (param), unless the gmp is idle */
        CARCAMIN in;
        if (!gmpIsGMPIdle() && param && camInput(r, &in)) {
            carCamFollow(&r->cam, &in, g_gmp.dt);
            mtxGetPos(r->inst->matrix, r->cam.f.carPos);    /* car data + 0x794 */
            carCamApply((R3D_CAMERA *)param, &r->cam, &in);
        }
        return 1;
    }
    case 0x67:                      /* 0x4fc7ff -> 0x501d20: the model of the view (param: its camera) */
        if (r && param)
            racerPickLod(r, (const GMVIEW *)param);
        return 1;
    case 0x68:                      /* 0x507640: the car in the view's camera pass, the model of the view (car data
                                     * + 0x58 + view * 4): posed just before the draw (0x504070(obj, lod)), a LOD
                                     * instance then takes the car's matrix (0x44c8e0) */
        if (r && ghostSeeThrough(r) && (s_casting || !s_ghostPass))
            return 1;                       /* (modern GhostAlpha: drawn by racersDrawGhosts only) */
        if (r && r->inst && !(r->kind == 2 && (r->inst->flags & 2))) {  /* (rebuild: a hidden ghost's antenna and
                                                                         * effects are not drawn either) */
            /* (rebuild: the modern passes that draw the cars again, shadow casters and reflections, have no view
             * index: they draw view 0's model) */
            int lod = s_casting || !param ? r->lodView[0] : ((GMVIEW *)param)->index >= 0 &&
                      ((GMVIEW *)param)->index < 10 ? r->lodView[((GMVIEW *)param)->index] : r->lodView[0];
            R3DINST *drawn;
            if (modeCarDraw(r->index, r->inst, s_casting || !param))
                return 1;                   /* (modern game modes: rc.setCarModel's model drawn instead) */
            if (lod >= 0 && (lod > 2 || !r->lod[lod]))
                lod = -1;                   /* (rebuild only: a LOD instance that could not be made) */
            drawn = racerDrawn(r, lod);
            /* 0x507640: the antenna first, for the three car models, below the antennas' LOD, not in mode 4 */
            if (r->ant && r->car >= 0 && r->car <= 2 && lod < g_antLod && r->phys.mode != 4)
                antDraw(r->ant);
            /* 0x507640 -> 0x531c20: the effects' part of the view (the tyre traces: all four wheels' for the
             * view's own car, 0x4870c0(view + 0x23c)). (Not in the modern shadow map's casters' pass.) */
            if (!s_casting && param && r->phys.inst && !s_ghostPass)
                carSfxDraw(&r->phys, (R3D_CAMERA *)param, &r->rc == racersPlayerCar(((GMVIEW *)param)->index),
                           &r->rc == racersPlayerCar(0) || &r->rc == racersPlayerCar(1));
            /* 0x5076a8 .. 0x507844 (VIDEO_EnvMap): the environment stage's texture matrix turned with the car
             * (src\game\carenv.c; not in the modern passes that draw the cars again: shadow casters, reflections) */
            if (!s_casting && param)
                carEnvDrawBegin(&r->env, r->inst);
            if (r->phys.inst)
                carPoseApply(&r->pose, &r->phys, lod);         /* 0x507859 */
            if (lod >= 0)
                instSetMatrix(drawn, r->inst->matrix, 0);   /* 0x5078a5 */
            /* 0x5078b1 -> 0x507d10: the environment's strengths of this view on the drawn model (the light value,
             * LOD 0's fade) */
            if (!s_casting && param)
                carEnvView((R3D_CAMERA *)param, r->inst, drawn->root, r->lmValue, lod, g_carLodDist[0],
                           g_carLodDist[1]);
            if (!s_casting && param)        /* 0x5078bb 0x507950(view, car, lod, 1): the car light on */
                carLightDraw((const R3D_CAMERA *)param, r->inst, lod, 1, r->lmValue);
            rendInstDraw(drawn, NULL);      /* 0x5078c3 */
            if (!s_casting && param)        /* 0x5078cd 0x507950(view, car, lod, 0): off again */
                carLightDraw((const R3D_CAMERA *)param, r->inst, lod, 0, r->lmValue);
            if (!s_casting && param)
                carEnvDrawEnd();            /* 0x5078d2: the identity again */
            /* 0x507640's end -> 0x508060: the dirt layer over the body (not in the casters' pass) */
            if (!s_casting && param && r->phys.inst && !s_ghostPass)
#ifdef RC_NATIVE_RENDER             /* (native renderer DepthDirt, not in the original: the dirt as a layer, ndirt.c) */
                if (!ndirtDraw(&r->phys, drawn, r->lmValue))
#endif
                carDirtDraw((R3D_CAMERA *)param, &r->phys, lod);
        }
        return 1;
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM ? 1 : 0;
}

/* @ 0x4f12c0 / 0x4f8570  the centre of mass height of a car (CDT<car + 1> CenterMassOY 1 .. 100 -> 0 .. 0.2) */
static float centreOfMass(int car)
{
    char sect[16];
    int v = 17;
    _snprintf(sect, sizeof(sect), "CDT%d", car + 1);
    sect[sizeof(sect) - 1] = 0;
    setGetInt(sect, "CenterMassOY", &v);
    if (v < 1)
        return 0.0f;
    if (v > 100)
        return 0.2f;
    return (float)(v - 1) * 0.2f / 99.0f;
}

/* @ 0x502550 / 0x5025f0  a profile's frames (chunks 0x2250 { word, 0x260, 0x263 header, 0x264 frames 0x88 each,
 * 0x265 }; a chunk is a word tag and the file offset of the next one). The file stays loaded, frames point into it. */
static int profileLoad(const char *path, const char *relativePath, CARPATH *cp)
{
    unsigned size = 0, off;
    unsigned char *buf = NULL;
    int scoped = luaModeCarProfileRead(relativePath, &buf, &size);
    if (scoped == 0)
        buf = (unsigned char *)tioLoadFile(path, &size);
    memset(cp, 0, sizeof(*cp));
    if (!buf)
        return 0;
    if (size >= 8 && *(unsigned short *)buf == 0x2250) {
        off = 8;                    /* the outer chunk's header and its word */
        while (off + 6 <= size) {
            unsigned short tag = *(unsigned short *)(buf + off);
            unsigned next = *(unsigned *)(buf + off + 2);
            if (next <= off || next > size)
                next = size;
            if (tag == 0x260) {     /* 0x502840: its chunk 0x2061 is a word, car data + 0x43b8 */
                unsigned o = off + 6;
                while (o + 6 <= next) {
                    unsigned n2 = *(unsigned *)(buf + o + 2);
                    if (*(unsigned short *)(buf + o) == 0x2061 && o + 8 <= next) {
                        cp->loop = *(unsigned short *)(buf + o + 6);
                        cp->hasLoop = 1;
                    }
                    if (n2 <= o || n2 > next)
                        break;
                    o = n2;
                }
            }
            if (tag == 0x264) {
                cp->count = (int)((next - off - 6) / 0x88);
                cp->frames = (float *)(buf + off + 6);
            }
            if (tag == 0x265) {     /* 0x5025f0: the 12-byte records after the frames */
                cp->nTable = (int)((next - off - 6) / 12);
                cp->table = (const float *)(buf + off + 6);
                break;
            }
            off = next;
        }
    }
    if (cp->count < 1) {
        memFree(buf);
        memset(cp, 0, sizeof(*cp));
        return 0;
    }
    cp->file = buf;
    cp->time = cp->frames[0];
    if (cp->loop < 0 || cp->loop > cp->count - 1)       /* 0x5025f0 */
        cp->loop = 0;
    return 1;
}

/* the matrix of a state: the quaternion's rotation, the position less the centre of mass along its up axis
 * (0x4f5400 -> 0x475030) */
static void stateMatrix(const float *state, float cm, float *m)
{
    float q[4], l;
    int i;
    memcpy(q, state + 3, sizeof(q));
    l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);     /* 0x4078d0 */
    if (l > 1e-6f)
        for (i = 0; i < 4; i++)
            q[i] /= l;
    quatToMatrix(q, m);
    m[12] = state[0] - cm * m[4];
    m[13] = state[1] - cm * m[5];
    m[14] = state[2] - cm * m[6];
}

/* @ 0x503010  the state at the path's time: between frame - 1 and frame each float by the time, the rotation by
 * slerp (0x407aa0), floats 7 .. 12 frame - 1's; a jump - the two frames' ground speed (x, z: 0x501e60) above 1.5 x
 * MAX_IMPULSE maxImpLinear (0x572084, carset.c) - keeps frame - 1 whole */
static void pathState(const CARPATH *cp, float *state)
{
    const float *a, *b;
    float t0, t1, f, dt, dx, dz, v;
    int i;
    if (cp->frame <= 0) {
        memcpy(state, cp->frames + 1, 32 * sizeof(float));
        return;
    }
    a = cp->frames + (cp->frame - 1) * FRAME_FLOATS;
    b = cp->frames + cp->frame * FRAME_FLOATS;
    t0 = a[0], t1 = b[0];
    memcpy(state, a + 1, 32 * sizeof(float));
    dt = t1 - t0;
    dx = a[1] - b[1], dz = a[3] - b[3];
    v = dt <= 1e-6f ? 2e6f : sqrtf(dx * dx + dz * dz) / dt;
    if (v > g_maxImpLinear * 1.5f)
        return;
    f = cp->time < t0 ? 0.0f : cp->time > t1 ? 1.0f : fabsf(t1 - t0) >= 1e-6f ? (cp->time - t0) / (t1 - t0) : 0.0f;
    for (i = 0; i < 32; i++)
        state[i] = cp->time < t0 ? a[1 + i] : cp->time > t1 ? b[1 + i]
                 : fabsf(t1 - t0) >= 1e-6f ? (b[1 + i] - a[1 + i]) * (cp->time - t0) / (t1 - t0) + a[1 + i] : 0.0f;
    quatSlerp(a + 4, b + 4, f, state + 3);
    for (i = 7; i < 13; i++)
        state[i] = a[1 + i];
}

static float dist3(const float *a, const float *b)
{
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* @ 0x49d8d0  a value towards a target by at most rate x dt (x87: the step and the test in extended precision) */
static float approach(float cur, float target, float rate, float dt)
{
    double step = (double)rate * (double)dt;
    if (fabs((double)cur - (double)target) < step)
        return target;
    return (float)(cur < target ? step + cur : (double)cur - step);
}

/* @ 0x5035b0 (distance mode: the speed >= 0; the caller gives max(speed, 0.1) x dt)  the path's place moved on by
 * dist along the way the frames' positions (0x501e60: frame + 4 .. + 0xc) measure; the time goes with it, so the
 * state between two frames is the time's (0x503010). 1 at the path's end (the time the last frame's). Step by step as
 * the original: the rest of the current segment (by the time's share of it), then whole segments, then the share of
 * the last one */
static int pathAdvance(CARPATH *cp, float dist)
{
    const float *fr = cp->frames;
    float left, seg, t0, t1, f;
    int i;
    if (cp->frame == 0) {
        cp->frame = 1;
        cp->time = fr[0];
    }
    i = cp->frame;
    if (i >= cp->count)                         /* (rebuild's guard: 0x501e40 refuses the index) */
        return 1;
    t0 = fr[(i - 1) * FRAME_FLOATS];
    t1 = fr[i * FRAME_FLOATS];
    if (cp->time < t0)
        f = 1.0f;
    else if (cp->time < t1)
        f = fabsf(t1 - t0) >= 1e-6f ? 1.0f - (cp->time - t0) / (t1 - t0) : 0.0f;
    else
        f = 0.0f;
    left = f * dist3(fr + (i - 1) * FRAME_FLOATS + 1, fr + i * FRAME_FLOATS + 1);
    if (left < dist) {
        dist -= left;
        cp->time = t1;
        if (cp->count - 1 <= i)
            return 1;
        for (;;) {
            cp->frame = i + 1;
            seg = dist3(fr + i * FRAME_FLOATS + 1, fr + cp->frame * FRAME_FLOATS + 1);
            i = cp->frame;
            if (dist < seg)
                break;
            if (cp->count - 1 <= i) {
                cp->time = fr[i * FRAME_FLOATS];
                return 1;
            }
            dist -= seg;
            cp->time = fr[i * FRAME_FLOATS];
        }
        if (dist >= 0.0f && fabsf(seg) >= 1e-6f)
            cp->time = (fr[i * FRAME_FLOATS] - fr[(i - 1) * FRAME_FLOATS]) * dist / seg + cp->time;
        return 0;
    }
    if (dist >= 0.0f && fabsf(left) >= 1e-6f)
        cp->time = (t1 - cp->time) * dist / left + cp->time;
    return 0;
}

/* @ 0x5035b0 (time mode: the speed < 0; mode 3, the demo race's cars)  the path's time goes on by 0x4fd630 (1 for a
 * car not of mode 1) times dt and the frame follows it; 1 at the last frame (the time the last frame's) */
static int pathAdvanceTime(CARPATH *cp, float coeff, float dt)
{
    const float *fr = cp->frames;
    float t = (float)((double)coeff * (double)dt + (double)cp->time);
    cp->time = t;
    if (fr[cp->frame * FRAME_FLOATS] < t)
        do {
            if (cp->count - 1 <= cp->frame) {
                cp->time = fr[cp->frame * FRAME_FLOATS];
                return 1;
            }
            cp->frame++;
        } while (fr[cp->frame * FRAME_FLOATS] < t);
    return 0;
}

/* ---- the AI's catch-up (0x4fd630, 0x4fd750, 0x4fd820, 0x471a70; splines of 0x4f7660) ---- */

static SPLENTRY *s_waitAccel[5];    /* 0x14c4f18 FuncWaitAccel1 .. 5 (championship, mode 5) */
static SPLENTRY *s_waitAccelA[5];   /* 0x14c4fe8 FuncWaitAccel1_A .. 5_A (the other modes) */
static float s_rearShifts[10];      /* 0x14c5288 aiShiftsFuncWaitAccel.ini eqSHIFTS / rearShifts (no reader) */
static float s_frontShifts[10];     /* 0x14c52b0 (the catch-up parameters + 0x58) eqSHIFTS / frontShifts */

/* @ 0x4f7660  the catch-up splines by name (0x488070) and the shifts of Scripts\aiShiftsFuncWaitAccel.ini */
static void catchUpLoad(void)
{
    char name[0x20];
    INIFILE *ini;
    int i;
    for (i = 0; i < 5; i++) {
        _snprintf(name, sizeof(name), "FuncWaitAccel%d", i + 1);
        s_waitAccel[i] = splFind(name);
        _snprintf(name, sizeof(name), "FuncWaitAccel%d_A", i + 1);
        s_waitAccelA[i] = splFind(name);
    }
    if ((ini = gmcFindScript("aiShiftsFuncWaitAccel.ini")) != NULL) {     /* (the scripts' table, gmscript.c) */
        iniGetFloats(ini, "eqSHIFTS", "rearShifts", 10, s_rearShifts);
        iniGetFloats(ini, "eqSHIFTS", "frontShifts", 10, s_frontShifts);
    }
    logLevel(5, "RACE: catch-up splines FuncWaitAccel1 %s, FuncWaitAccel1_A %s, frontShifts %.2f %.2f %.2f "
             "(0x4f7660)\n", s_waitAccel[0] ? "ok" : "missing", s_waitAccelA[0] ? "ok" : "missing", s_frontShifts[0],
             s_frontShifts[1], s_frontShifts[2]);
}

/* @ 0x4fd820  the parameters: lo = hi = 1, range 10, the spline by the AI rank (car data + 0x4390, 0 .. 4; else
 * the first championship one): FuncWaitAccel<rank + 1> in mode 5, else FuncWaitAccel<rank + 1>_A */
static const SPLENTRY *catchUpSpline(const RACER *r)
{
    int rank = r->phys.aiRank;
    if (rank < 0 || rank > 4)
        return s_waitAccel[0];
    return gsGetMode() == 5 ? s_waitAccel[rank] : s_waitAccelA[rank];
}

/* @ 0x4fd750  the input: x = 20; the AI's total distance less player 0's (0x4ea290); in mode 5 an AI car ahead
 * by more than one place (k = player's place - AI's place) and ahead in distance has frontShifts[k - 2] (at most
 * the tenth) taken off. 0: no player's car or no racer record */
static int catchUpInput(const RACER *r, float *dist)
{
    RACECAR *pl = racersPlayerCar(0);
    int placeA, placeP, k;
    float distA, distP;
    if (!pl || !raceGetRacer(&r->rc, &placeA, &distA, NULL, NULL, NULL) ||
        !raceGetRacer(pl, &placeP, &distP, NULL, NULL, NULL))
        return 0;
    *dist = distA - distP;
    k = placeP - placeA;
    if (gsGetMode() == 5 && k > 1) {
        k = k > 9 ? 9 : k - 2;
        if (*dist > 0.0f)
            *dist = *dist - s_frontShifts[k];
    }
    return 1;
}

/* @ 0x4fd630  an AI car's speed coefficient: 1 for a car of another mode and while player 0's car does not race;
 * the coefficient (+ 0x4438 x + 0x4434, kept 0.5 .. 2) times 0x471a70: with x = 20 beyond the range 10 the
 * factor is hi (1) times the rank's spline at the distance to the player (no spline: 1) */
static float aiSpeedCoeff(const RACER *r)
{
    RACECAR *pl = racersPlayerCar(0);
    const SPLENTRY *sp;
    float c = r->coeff, dist, v;
    if (r->phys.mode != 1)
        return 1.0f;
    if (pl && pl->state != 1)
        return 1.0f;
    if (c < 0.5f || c > 2.0f) {
        logErr("CAR: coeff for AI is unacceptable = %f", (double)c);
        c = 1.0f;
    }
    {   /* modern (game modes, API 1.23: registerMode's aiPace / aiCatchUp; the PS2 Hot Pot's AI: x 0.8 and no
         * catch-up, _carGetMoveScale 0x167c60 of SLES_518.00) */
        int keep;
        float pace = modeAiPace(&keep);
        if (pace > 0.0f)
            c = pace;
        if (!keep)
            return c;
    }
    if (!catchUpInput(r, &dist))
        return c;
    v = 1.0f;                                       /* 0x471a70: x 20 > range 10 -> hi */
    sp = catchUpSpline(r);
    if (sp && sp->spline)
        v = (float)(splEvalD(sp->spline, dist, NULL) * v);
    return v * c;
}

/* @ 0x502de0  the path to go on with after the last one ended: the third (<path>_3) when it exists and the AI
 * car is a lap behind player 0's (0x4ea290's lap), or on the same lap more than 5 s behind with one of player 0's
 * car data + 0x20 .. + 0x40 set; else 0 and 1 (<path>_2, when it exists) by turns */
static void choosePath(RACER *r)
{
    RACECAR *pl = racersPlayerCar(0);
    int lapA, lapP;
    float timeA, timeP;
    if (pl && r->paths[2].frames && raceGetRacer(&r->rc, NULL, NULL, &timeA, NULL, &lapA) &&
        raceGetRacer(pl, NULL, NULL, &timeP, NULL, &lapP)) {
        if (lapP > lapA) {
            r->pathIdx = 2;
            return;
        }
        /* (lapP == lapA && timeP - timeA > 5: the original then also asks player 0's car data + 0x20 .. + 0x40,
         * nine dwords. The car data is calloc'ed (0x4fce50 -> 0x402ab0) and no writer of them was found (2026-12-05:
         * a scan of every store at + 0x20 .. + 0x40 after a load of an object's + 0xe8, and of every callee given
         * the car data; the stores found are the stones', road cars' and animals' own records). So they stay 0 and
         * this case keeps 0 / 1, as here.) */
    }
    if (r->pathIdx < 0 || r->pathIdx > 1)
        r->pathIdx = 1;
    if (r->pathIdx != 1 && r->paths[r->pathIdx + 1].frames)
        r->pathIdx++;
    else
        r->pathIdx = 0;
}

/* @ 0x502b30  the recorded controls of a frame (its flag byte + 0x84): 0x40 Left, 0x80 Right, 1 Forw, 2 Back, 4
 * Jump (held, value 1), 8 the brake (+ 0x57ec), 0x10 the booster (+ 0x573c); returns the booster's flag */
static int frameControls(CARPHYS *c, unsigned flags)
{
    static const struct { unsigned bit; int ctrl; } map[5] = {
        {0x40, CTRL_LEFT}, {0x80, CTRL_RIGHT}, {1, CTRL_FORW}, {2, CTRL_BACK}, {4, CTRL_JUMP}};
    int i;
    for (i = 0; i < 5; i++)
        if (flags & map[i].bit) {
            c->ctrl[map[i].ctrl].flags |= 1;
            c->ctrl[map[i].ctrl].value = 1.0f;
        } else
            c->ctrl[map[i].ctrl].flags = 0;
    c->brake = (flags & 8) != 0;
    return (flags & 0x10) != 0;
}

/* @ 0x502fd0 / 0x502f50 / 0x4f3970  the frame before the place (at least 0): its controls, its contact record
 * (flag 0x20: the path's first 12-byte record into car data + 0x4554 when it has one; else the surface 0), the
 * booster's step with the recorded flag */
static void frameFlags(RACER *r, float dt)
{
    CARPATH *cp = &r->path;
    CARPHYS *c = &r->phys;
    int f = cp->frame - 1 < 0 ? 0 : cp->frame - 1, boost;
    unsigned flags;
    if (f > cp->count - 1)
        return;
    flags = *(const unsigned char *)(cp->frames + f * FRAME_FLOATS + 33);
    boost = frameControls(c, flags);
    if (flags & 0x20) {
        if (cp->nTable > 0)
            memcpy(&c->hitLog.surface, cp->table, 12);   /* surface, hit, speed */
    } else
        c->hitLog.surface = 0;
    boostStep(&c->boost, g_carEngine, carPhysProfile(c), c->booster, boost, dt);
}

static void blendStart(RACER *r);
static int pathBlend(RACER *r, const float *prev, const float *next, float *out);

/* the speed of a path state: |its momentum| x the body's 1 / mass (the velocity 0x4f5400 / 0x4757a0 give it) */
static float stateSpeed(const CARPHYS *c, const float *state)
{
    float v[3];
    v[0] = state[7] * c->rb.invMass;
    v[1] = state[8] * c->rb.invMass;
    v[2] = state[9] * c->rb.invMass;
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* @ 0x503960 and the tail of 0x5039f0  after the step's end state is loaded (its velocity: the recorded end
 * speed): the body's velocities from the step's two matrices a -> b (0x474700), P = m v, L = I_world w (0x474d30 /
 * 0x474910); then, when that speed times coeff (0x4fd630) is over 0.65 x (recorded end speed + recorded start
 * speed), v is the recorded end speed along v's direction and P = m v again (L stays) */
static void stepVelocities(CARPHYS *c, const float *a, const float *b, float dt, float vStart, float coeff)
{
    RBODY *rb = &c->rb;
    float iw[16], vEnd, l;
    vEnd = sqrtf(rb->vel[0] * rb->vel[0] + rb->vel[1] * rb->vel[1] + rb->vel[2] * rb->vel[2]);
    rbVelFromMatrices(a, b, dt, rb->vel, rb->omega);
    rb->P[0] = rb->mass * rb->vel[0];
    rb->P[1] = rb->mass * rb->vel[1];
    rb->P[2] = rb->mass * rb->vel[2];
    rbInertiaWorld(rb, iw);
    mat3MulVec(iw, rb->omega, rb->L);
    l = sqrtf(rb->vel[0] * rb->vel[0] + rb->vel[1] * rb->vel[1] + rb->vel[2] * rb->vel[2]);
    if ((vEnd + vStart) * 0.65f < l * coeff) {
        if (l >= 1e-6f && fabsf(l - 1.0f) >= 1e-6f) {
            l = 1.0f / l;
            rb->vel[0] = l * rb->vel[0], rb->vel[1] = l * rb->vel[1], rb->vel[2] = l * rb->vel[2];
        }
        rb->vel[0] = vEnd * rb->vel[0], rb->vel[1] = vEnd * rb->vel[1], rb->vel[2] = vEnd * rb->vel[2];
        rb->P[0] = rb->mass * rb->vel[0], rb->P[1] = rb->mass * rb->vel[1], rb->P[2] = rb->mass * rb->vel[2];
    }
}

/* @ 0x5039f0 (mode 1, an AI racer)  the speed goes towards the recorded one times the AI's coefficient with the
 * catch-up (0x4fd630) by 5 per second (0x49d8d0) and the place moves by it (0x5035b0); at the path's end the
 * next path is chosen (0x502de0) and the car goes on at the loop frame (car data + 0x43b8; 0 when out of the new
 * path's range); otherwise the frame's recorded controls, contact record and booster (0x502fd0, 0x502f50,
 * 0x4f3970); then the state (0x503010 / 0x4f5400).
 * The blend timer + 0xac goes down by dt first; at the path's end 0x4fdb80 starts the blend and the frame ends
 * there; the step's matrix goes through 0x503300 (pathBlend: from where the car left / came back, over 1 s).
 * The place moves by distance (pathAdvance = 0x5035b0's distance mode, at least 0.1 a second). Unless the blend
 * gave up (more than 2 from the path), the velocities and momenta come from the step's two matrices (0x503960,
 * stepVelocities). The speed: the car's velocity before the step (car data + 0x58e0, |v|) towards the start
 * state's (0x503010 -> 0x4f5400 loads it: |P| / m) times coeff, by 5 a second (0x49d8d0). */
static void followPath(RACER *r, float dt)
{
    float target, state[32], m[16], prev[16], out[16], coeff, vStart, cur;
    int gaveUp;
    CARPATH *cp = &r->path;
    r->off.blendTime -= dt;             /* (0x5039f0's first statement) */
    if (!cp->count || !r->inst)
        return;
    cur = r->phys.inst ? sqrtf(r->phys.rb.vel[0] * r->phys.rb.vel[0] + r->phys.rb.vel[1] * r->phys.rb.vel[1] +
                               r->phys.rb.vel[2] * r->phys.rb.vel[2]) : r->speed;   /* (before the 0x503010) */
    pathState(cp, state);               /* the step's start, before the advance */
    stateMatrix(state, r->cm, prev);
    vStart = stateSpeed(&r->phys, state);
    coeff = aiSpeedCoeff(r);            /* 0x4fd630 */
    target = vStart * coeff;
    r->speed = approach(cur, target, 5.0f, dt);     /* 0x49d8d0(|v before|, |v of the start state| x coeff, 5, dt) */
    if (r->rc.type != 1 ? pathAdvanceTime(cp, coeff, dt) :     /* (0x5039f0: the speed -1 for a car not of mode 1,
                                                                 * the demo race's: 0x5035b0 by time) */
        pathAdvance(cp, (r->speed < 0.1f ? 0.1f : r->speed) * dt)) {
        int prev = r->pathIdx, lp;
        if (r->paths[0].frames) {           /* (the player's racer has no `paths`) */
            choosePath(r);
            r->path = r->paths[r->pathIdx];
            cp = &r->path;
            if (prev != r->pathIdx)
                logLevel(5, "RACE: racer %i (%s) goes on with path %i (0x502de0)\n", r->index, r->name, r->pathIdx);
        }
        lp = cp->loop;
        if (lp < 0 || lp > cp->count - 1)
            lp = 0;
        cp->frame = lp;
        cp->time = cp->frames[lp * FRAME_FLOATS];
        blendStart(r);                  /* 0x4fdb80, then 0x5039f0 returns */
        return;
    }
    if (r->phys.inst)
        frameFlags(r, dt);
    pathState(cp, state);
    stateMatrix(state, r->cm, m);
    gaveUp = pathBlend(r, prev, m, out);    /* 0x503ca5 */
    memcpy(r->inst->matrix, out, sizeof(out));
    instMark(r->inst, 0x144);
    if (r->phys.inst) {
        carPhysLoadState(&r->phys, state);  /* 0x4f5400: also the wheels' s / s2, the steering and the momenta */
        if (memcmp(out, m, sizeof(m))) {    /* 0x503300's 0x474f70: the body at the blended matrix */
            float off[3];
            off[0] = 0.0f, off[1] = r->cm, off[2] = 0.0f;
            rbSetFromMatrix(&r->phys.rb, out, off);
            rbIntegrateMomentum(&r->phys.rb, 0.0f);
        }
        if (!gaveUp)
            stepVelocities(&r->phys, prev, m, dt, vStart, coeff);
    }
}

/* ---- the ghost race (modes 2 / 3, game flags 0x40 / 0x80; src\game\ghost.c) ---- */

/* the ghost's record seen through `path` (the playback helpers pathState / frameFlags read the CARPATH) */
static void ghostMirror(RACER *r)
{
    r->path.frame = r->ghost.frame;
    r->path.time = r->ghost.time;
    r->path.count = r->ghost.count;
    r->path.frames = r->ghost.frames;
    r->path.nTable = r->ghost.nTable;
    r->path.table = r->ghost.table;
    r->path.file = NULL;
}

/* rebuild only (modern added cars, src\modern\modcars.c): the added car's paint on the main model and the LODs */
/* (2026-12-04) a racer of a network race (modes 7 / 8: this machine's or a network car): its look comes from its
 * record (gmnet.c 'LOOK') and its paint is one of the look's own (the lobby's Skin), not the Quick race's */
static int netLook(const RACER *r)
{
    int mode = gsGetMode();
    return (mode == 7 || mode == 8) && (r->kind == 0 || r->kind == 4) && r->ai >= 0 && r->ai < gmRaceNetCount();
}

static void modLook(RACER *r)
{
    int k, own;
    if (r->modCar < 0)
        return;
    own = netLook(r);
    if (own && r->netSkin >= 0) {   /* (2026-12-10: the player's registered skin, this machine has it too) */
        modCarPaintSkin(r->modCar, r->inst, r->netSkin);
        for (k = 0; k < 3; k++)
            if (r->lod[k])
                modCarPaintSkin(r->modCar, r->lod[k], r->netSkin);
        return;
    }    (own ? modCarPaintOwn : modCarPaint)(r->modCar, r->inst, r->paint);
    for (k = 0; k < 3; k++)
        if (r->lod[k])
            (own ? modCarPaintOwn : modCarPaint)(r->modCar, r->lod[k], r->paint);
}

/* obj + 4 bit 2 on the car and its three LOD instances: hidden (rendInstDraw skips flags & 3) */
static void ghostHide(RACER *r, int hide)
{
    int k;
    if (r->inst)
        r->inst->flags = hide ? r->inst->flags | 2 : r->inst->flags & ~2u;
    for (k = 0; k < 3; k++)
        if (r->lod[k])
            r->lod[k]->flags = hide ? r->lod[k]->flags | 2 : r->lod[k]->flags & ~2u;
}

/* @ 0x50bcd0 x 4 (0x4f1f40 / 0x4fc020)  the car's upgrades and paint on LOD1 .. 3 and the main model again */
static void ghostSetupLook(RACER *r)
{
    int k;
    for (k = 0; k < 3; k++)
        if (r->lod[k])
            carSetup(0, k, r->inst, r->lod[k], r->car, (unsigned)r->reson & 3, (unsigned)r->booster & 3,
                     (unsigned)r->tires & 3, (unsigned)r->paint);
    carSetup(0, -1, r->inst, r->inst, r->car, (unsigned)r->reson & 3, (unsigned)r->booster & 3,
             (unsigned)r->tires & 3, (unsigned)r->paint);
    modLook(r);                     /* (modern added cars) */
}

/* @ 0x5039f0 (a ghost: 0x5035b0 by time, the speed -1)  the path's time goes on by dt (0x4fd630 is 1 for a car not of
 * mode 1, x87: 1.0 * dt + time) and the frame follows it; at the last frame the time stays there and the ghost
 * stands (1 from 0x5035b0); otherwise the recorded controls / contact of the frame before (0x502fd0 / 0x502f50)
 * and the booster (0x4f3970); then the state of the time (0x503010), and (0x503300 blends only an AI's car) the
 * velocities from the step's two matrices (0x503960, stepVelocities with the coefficient 1).
 * At the path's end (car data + 0x50 == 2) the last frame's state is loaded and the car parks (0x4f26f0, carPark);
 * 0x4fdb80's blend record is set there too but only an AI's 0x503300 reads it, so the ghost leaves it out. */
static void carPark(RACER *r, const CARPATH *cp);

static void ghostFollow(RACER *r, float dt)
{
    CARREC *g = &r->ghost;
    float state[32], m[16], prev[16], vStart;
    int end = 0;
    if (!g->frames || g->count == 0 || !r->inst)
        return;
    ghostMirror(r);
    pathState(&r->path, state);         /* the step's start */
    stateMatrix(state, r->cm, prev);
    vStart = stateSpeed(&r->phys, state);
    g->time = (float)(1.0 * (double)dt + (double)g->time);
    if (g->frames[g->frame * GHOST_FRAME_FLOATS] < g->time)
        for (;;) {
            if (g->count - 1 <= g->frame) {
                g->time = g->frames[g->frame * GHOST_FRAME_FLOATS];
                end = 1;
                break;
            }
            g->frame++;
            if (!(g->frames[g->frame * GHOST_FRAME_FLOATS] < g->time))
                break;
        }
    ghostMirror(r);
    if (!end && r->phys.inst)
        frameFlags(r, dt);
    pathState(&r->path, state);
    stateMatrix(state, r->cm, m);
    memcpy(r->inst->matrix, m, sizeof(m));
    instMark(r->inst, 0x144);
    if (r->phys.inst) {
        carPhysLoadState(&r->phys, state);
        if (!end)
            stepVelocities(&r->phys, prev, m, dt, vStart, 1.0f);
        else {
            carPark(r, &r->path);                   /* 0x4f26f0 */
            carPhysSaveState(&r->phys, state);
            stateMatrix(state, r->cm, m);
            memcpy(r->inst->matrix, m, sizeof(m));
        }
    }
}

void mtxFromPosDirXZ(const float *pos, const float *dir, float *out);     /* 0x408690 (mtx.c) */

/* @ 0x4f24d0  the way a parked car faces: its z axis flattened (y 0, normalised; (0, 0, 1) when shorter than 1e-6);
 * with a path (car data + 0x4388) from its first frame's place to the first frame more than 9 from it on x / z (or
 * the last frame), flattened the same way */
static void parkDir(const RACER *r, const CARPATH *cp, float *d)
{
    float l, p0[3], p[3];
    int i;
    mtxGetAxisZ(r->inst->matrix, d);
    d[1] = 0.0f;
    l = sqrtf(d[0] * d[0] + d[2] * d[2]);
    if (l < 1e-6f)
        d[0] = 0.0f, d[1] = 0.0f, d[2] = 1.0f;
    else if (fabsf(l - 1.0f) >= 1e-6f)
        d[0] = 1.0f / l * d[0], d[2] = 1.0f / l * d[2];
    if (!cp || !cp->frames || cp->count <= 0)
        return;
    memcpy(p0, cp->frames + 1, sizeof(p0));                             /* 0x4f57a0: frame + 4 */
    memcpy(p, p0, sizeof(p));
    for (i = 1; i < cp->count; i++) {
        memcpy(p, cp->frames + i * FRAME_FLOATS + 1, sizeof(p));
        if (sqrtf((p0[0] - p[0]) * (p0[0] - p[0]) + (p0[2] - p[2]) * (p0[2] - p[2])) > 9.0f)
            break;
    }
    d[0] = p[0] - p0[0], d[1] = 0.0f, d[2] = p[2] - p0[2];
    l = sqrtf(d[0] * d[0] + d[2] * d[2]);
    if (l < 1e-6f)
        d[0] = 0.0f, d[1] = 0.0f, d[2] = 1.0f;
    else if (fabsf(l - 1.0f) >= 1e-6f)
        d[0] = d[0] * (1.0f / l), d[2] = d[2] * (1.0f / l);
}

/* @ 0x4f26f0  a car parked where it stands: the wheels' s at length - 0.95 x kPos (+ 0x5960 / + 0x596c), loaded
 * (0x4f58a0, 0x4f5400); the wheels from the third on (0x4ef7c0) give their mean centre; a ray straight down from
 * 0.3 above it (0x455890, 2e6 long, flags 4) puts that centre one radius (the last wheel's) + 0.003 above the hit;
 * the rotation faces parkDir (0x4f24d0 -> 0x408690 -> 0x408040), the momenta and the steering 0 (0x4f5800 / 0x4f5840 /
 * 0x4f5880); loaded again */
static void carPark(RACER *r, const CARPATH *cp)
{
    static const float zero[3] = {0.0f, 0.0f, 0.0f}, down[3] = {0.0f, -1.0f, 0.0f};    /* 0x70c998, 0x55e9d0 */
    CARPHYS *c = &r->phys;
    float st[32], sum[3], ctr[3], rad = 0.0f, d[3], m[16], k;
    COLLHIT hit;
    int i, n;
    carPhysSaveState(c, st);                                            /* 0x4f52f0 */
    for (i = 0; i < 6; i++)
        st[13 + i] = c->w[i].length - c->w[i].kPos * 0.95f;
    carPhysLoadState(c, st);
    memcpy(sum, zero, sizeof(sum));
    for (i = 2; i < c->nWheels; i++) {
        carPhysWheelCentre(c, i, 0, ctr);
        rad = c->w[i].radius;
        sum[0] = ctr[0] + sum[0], sum[1] = ctr[1] + sum[1], sum[2] = ctr[2] + sum[2];
    }
    n = c->nWheels - 2;
    if (n > 0) {
        k = 1.0f / (float)n;
        sum[0] = sum[0] * k, sum[1] = k * sum[1], sum[2] = sum[2] * k;
    }
    sum[1] = sum[1] + 0.3f;
    if (collRay(g_scene, sum, down, 2e6f, COLLQ_NO_INST, &hit))
        st[1] = (st[1] - ((sum[1] - 0.3f) - hit.point[1])) + rad + 0.003f;
    parkDir(r, cp, d);
    mtxFromPosDirXZ(zero, d, m);
    quatFromMatrix(m, st + 3);                                          /* 0x408040 (a unit matrix) */
    memset(st + 7, 0, 6 * sizeof(float));
    st[25] = 0.0f;
    carPhysLoadState(c, st);
}

/* @ 0x4f1f40  (the player's physics reset in a ghost race) the ghost of the player's car type becomes its ghost
 * (car data + 0x18); a ghost without frames takes the player's parts (car data + 0xe454 + type * 0xb0, all four:
 * no new paint here) and its look; the player's recording made (0x5020f0); the ghost's path made with room for
 * 100000 frames - an empty one (count 0, and the ghost hidden) or the loaded one copied into it (0x402ae0).
 * Interim: called once every car is made (the original: from the player's 0x4f2910; the racers' order there is
 * not traced). 0: no ghost of that type ("GHOST_RACE is not initialized": the original's reset then fails). */
static int ghostLink(RACER *p)
{
    RACER *g = NULL;
    int i;
    p->ghostOf = -1;
    for (i = 0; i < s_count; i++)
        if (s_racers[i].kind == 2 && s_racers[i].car == p->car) {
            g = &s_racers[i];
            p->ghostOf = i;
            break;
        }
    if (!g) {
        logErr("GHOST_RACE is not initialized");
        return 0;
    }
    if (!g->ghost.frames) {
        g->reson = p->reson, g->booster = p->booster, g->tires = p->tires, g->paint = p->paint;
        ghostSetupLook(g);
    }
    if (!p->rec.frames && !ghostRecAlloc(&p->rec)) {
        logErr("Not enough memory to allocate data for path");
        return 0;
    }
    if (!g->ghost.frames) {
        if (!ghostRecAlloc(&g->ghost)) {
            logErr("Not enough memory to allocate data for ghost path");
            return 0;
        }
        g->ghost.count = 0;
        ghostHide(g, 1);
    } else {                                    /* realloc to the recording's capacity, the frames kept */
        CARREC big;
        if (!ghostRecAlloc(&big)) {
            logErr("Car: can't alocate memory to read path");
            return 0;
        }
        big.frame = g->ghost.frame, big.time = g->ghost.time;
        big.booster = g->ghost.booster, big.reson = g->ghost.reson, big.tires = g->ghost.tires;
        big.count = g->ghost.count < GHOST_CAPACITY ? g->ghost.count : GHOST_CAPACITY;
        big.nTable = g->ghost.nTable < GHOST_CAPACITY ? g->ghost.nTable : GHOST_CAPACITY;
        memcpy(big.frames, g->ghost.frames, (size_t)big.count * 0x88);
        memcpy(big.table, g->ghost.table, (size_t)big.nTable * 0xc);
        ghostRecFree(&g->ghost);
        g->ghost = big;
    }
    ghostMirror(g);
    logLevel(5, "GHOST: racer %i (%s) is the ghost of the player's car (%i frames)\n", (int)(g - s_racers), g->name,
             g->ghost.count);
    return 1;
}

/* @ 0x4fc020  ('$CAR' 0x25a: player 0's active car crossed the line in a ghost race) the booster's charge full
 * (+ 0x5740 = 0x50b960); a finished car only starts its ghost; at the first crossing (lap 1) the ghosts with a path
 * start from their beginning and the recording starts again; at every later one the ghost is shown and, when it has
 * no path or the lap was faster than the ghost's (its last frame's time), it takes the lap: the recording's frames
 * and contact records (0x502070), its lap (0x4e9ff0), the player's parts with the next paint ((paint + 1) & 3) and
 * the look (0x50bcd0 x 4), the cockpit's message 10 (0x4afcc0) and the chat line 0x4e84 with the time
 * (0x49eca0 format 3); then the other ghosts and the recording restart and the ghost runs. */
static void ghostLap(RACER *p)
{
    RACER *g;
    float lapTime = 0.0f, best = 0.0f;
    int lap = 0, i;
    if (p->ghostOf < 0 || p->ghostOf >= s_count)
        return;
    g = &s_racers[p->ghostOf];
    if (!g->ghost.frames || !p->rec.frames)
        return;
    p->phys.boost.level = (float)boostMax(g_carEngine, carPhysProfile(&p->phys), p->phys.booster);
    if (p->rc.state == 2) {
        g->ghostRun = 1;
        return;
    }
    raceGetRacer(&p->rc, NULL, NULL, &lapTime, &best, &lap);
    if (lap != 1) {
        ghostHide(g, 0);
        if (g->ghost.count < 1 || lapTime < g->ghost.frames[(g->ghost.count - 1) * GHOST_FRAME_FLOATS]) {
            int cap = p->rec.count, lap2;
            char buf[0x40];
            p->rec.count = p->rec.frame;
            g->ghost.count = p->rec.count;
            ghostRecCopy(&g->ghost, &p->rec);
            g->ghost.count = p->rec.frame;
            g->ghost.nTable = p->rec.nTable;
            p->rec.count = cap;
            if (raceGetRacer(&p->rc, NULL, NULL, NULL, NULL, &lap2))
                raceSetLap(&g->rc, lap2);
            g->reson = p->reson, g->booster = p->booster, g->tires = p->tires;
            g->paint = (p->paint + 1) & 3;
            ghostSetupLook(g);
            cockpitMessage(0, 10, 2.0f, 0.0f, 1);
            chatLine(1, 0x4e84, p->name, timeFormat(lapTime, buf, 3));
            logLevel(5, "GHOST: lap %i in %.3f s: the ghost takes it (%i frames, %i contacts)\n", lap - 1, lapTime,
                     g->ghost.count, g->ghost.nTable);
        }
    }
    for (i = 0; i < s_count; i++) {
        RACER *o = &s_racers[i];
        if (o->kind == 2 && o != p && o->ghost.count > 0) {
            o->ghostRun = 1;
            o->ghost.frame = 0;
            o->ghost.time = 0.0f;
            ghostMirror(o);
        }
    }
    p->rec.frame = 0;
    p->rec.time = 0.0f;
    if (lap != 1)
        g->ghostRun = 1;
}

/* @ 0x4f6b50  (Reset in a ghost race: the Reset key 0x4f6c90, the pause menu 0x4c7790, the race reset 0x4fcbd0 of a
 * ghost) the car back to its start state (+ 0xa8), its recording restarted, the racers' records again (0x4e9e50),
 * the car put back (0x4f6c60); every other ghost with a path stops (+ 0x44 = 0) at its beginning (0x5039f0 with dt
 * 0: the time 0 is not past the first frame, so no parking 0x4f26f0) */
static void ghostReset(RACER *r)
{
    int i;
    if (!(g_gameFlags & 0xc0))
        return;
    carPhysBackToStart(&r->phys);
    r->rec.frame = 0;
    r->rec.time = 0.0f;
    raceRacersInit();
    carPhysResetByHand(&r->phys);
    for (i = 0; i < s_count; i++) {
        RACER *o = &s_racers[i];
        if (o->kind == 2 && o != r && o->ghost.count > 0) {
            o->ghostRun = 0;
            o->ghost.frame = 0;
            o->ghost.time = 0.0f;
            ghostFollow(o, 0.0f);
        }
    }
    logLevel(5, "GHOST: racer %i (%s) back to the start (0x4f6b50)\n", r->index, r->name);
}

/* @ 0x4f1940  (the car's destroy 0x4fd110) a Multicar ghost (flag 0x80, car data + 0x50 == 2) with a file name and
 * frames writes its path into the file (tioInitFile(name, 6), 0x502180 with the cycle start 0); then the paths'
 * memory goes. Rebuild: only inside Saves (savesMayWrite); with [Fixes] GhostFix the track's folder is made. */
static void ghostSave(RACER *r)
{
    TIOHANDLE *h, *prev;
    GHOSTPARTS parts;
    if (!(g_gameFlags & 0x80) || r->kind != 2 || !r->saveFile[0] || r->ghost.count <= 0 || !r->ghost.frames)
        return;
    if (!savesMayWrite(r->saveFile)) {
        logErr("GHOST: %s is outside the save folder: not written", r->saveFile);
        return;
    }
    if (g_modern.ghostFix || strstr(r->saveFile, "\\Mods\\")) {
        /* (an added track's folder is two deep, Mods\<id>: every missing folder of the path inside the saves) */
        char dir[MAX_PATH], *s;
        size_t root = strlen(savesGhostDir());
        lstrcpynA(dir, r->saveFile, sizeof(dir));
        for (s = dir + root + 1; strlen(dir) > root && (s = strchr(s, '\\')) != NULL; s++) {
            *s = 0;
            if (platFileAttr(dir) == PLAT_ATTR_NONE && platMkdir(dir))
                logLevel(2, "saves: folder %s created\n", dir);
            *s = '\\';
        }
    }
    h = tioInitFile(r->saveFile, 6);
    if (!h) {
        logErr("tioInitFile failed. Impossible to update the best profile for multi-ghost race");
        return;
    }
    parts.reson = r->reson, parts.booster = r->booster, parts.tires = r->tires, parts.paint = r->paint;
    prev = tioGetHandle();
    tioSetHandle(h);
    ghostWrite(&r->ghost, 0, r->car, &parts);
    tioSetHandle(prev);
    tiohTermHandle(h);
    logLevel(2, "GHOST: the ghost record %s written (%i frames)\n", r->saveFile, r->ghost.count);
}

/* ---- a car off its path (car data + 0x4390) and the car-car response ---- */

static float len3(const float *v)
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* @ 0x4fdb40  the car leaves its path: the timer since the hit restarts; a car that was on its path remembers the
 * path's frame. Car data + 0x128 = 0 (0x4fdb53): a finished AI car that is hit rolls out again (0x4f6c90), so it can be
 * pushed. (Not rebuilt until 2026-12-29: the next frame took the car off the physics again, and the impulses of the
 * contacts stayed in its standing body.) */
static void offStart(RACER *r)
{
    r->off.time = 0.0f;
    r->rc.finishTime = 0.0f;
    if (!r->off.free) {
        r->off.slowTime = 0.0f;
        r->off.free = 1;
        r->off.frame = r->path.frame;
    }
}

/* @ 0x4fdb80 (its blend part)  + 0xac = 1 and + 0xcc = the car's matrix: 0x503300 blends from it to the path over
 * the next second. (The position / rotation copies + 0xb0 .. + 0xc8 are not read by the rebuilt code.) */
static void blendStart(RACER *r)
{
    r->off.blendTime = 1.0f;
    if (r->inst)
        memcpy(r->off.blendM, r->inst->matrix, sizeof(r->off.blendM));
}

/* @ 0x503300  the matrix of a path step from prev to next (two states of pathState): while the blend
 * runs (+ 0xac above 1e-6, an AI on its path: car data + 0x50 == 1) the last blended matrix moved by the step
 * (prev^-1 * next, and next's minus prev's position), then towards next by 1 - + 0xac (0 .. 1); when that is more
 * than 2 from next, next itself and 1 (the caller then skips 0x503960). The result is kept in + 0xcc. */
static int pathBlend(RACER *r, const float *prev, const float *next, float *out)
{
    int tooFar = 0;
    if (r->off.blendTime <= 1e-6f || r->rc.type != 1) {
        memcpy(out, next, 16 * sizeof(float));
    } else {
        float a[3], b[3], d[3], p[3], inv[16], rel[16], m[16], t;
        mtxGetPos(prev, a);
        mtxGetPos(next, b);
        d[0] = b[0] - a[0];
        d[1] = b[1] - a[1];
        d[2] = b[2] - a[2];
        mtxInverse(prev, inv);                      /* 0x40b1f0 */
        mtxMul(inv, next, rel);                     /* 0x40c7f0 */
        mtxGetPos(r->off.blendM, p);
        mtxMul(r->off.blendM, rel, m);
        mtxTranslate(m, d[0] + p[0], d[1] + p[1], d[2] + p[2], MTX_SET);    /* 0x40c880 */
        mtxGetPos(m, a);
        if (sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])) <=
            2.0f) {
            t = r->off.blendTime;
            t = 0.0f <= t ? (t <= 1.0f ? 1.0f - t : 0.0f) : 1.0f;
            mtxBlend(m, next, t, out);              /* 0x408240 */
        } else {
            tooFar = 1;
            memcpy(out, next, 16 * sizeof(float));
            logLevel(6, "RACE: racer %i (%s): the blend back onto the path ends, more than 2 away (0x503300)\n",
                     r->index, r->name);        /* (rebuild only) */
        }
    }
    memcpy(r->off.blendM, out, sizeof(r->off.blendM));
    return tooFar;
}

/* @ 0x4fd980 (absolute frame) + 0x4fdb80  the path's place set to a frame and the car back on its path, the 1 s
 * blend from where it is (blendStart). The path speed continues from the body's speed (the original's 0x5039f0
 * eases |v| itself). */
static void offReturn(RACER *r, int frame)
{
    CARPATH *cp = &r->path;
    if (cp->frames && frame >= 0 && frame < cp->count) {
        cp->frame = frame;
        cp->time = cp->frames[frame * FRAME_FLOATS];
    }
    r->off.free = 0;
    r->speed = len3(r->phys.rb.vel);
    blendStart(r);
    logLevel(6, "RACE: racer %i (%s) back on its path at frame %i, blending over 1 s (0x4fdb80)\n", r->index,
             r->name, cp->frame);       /* (rebuild only) */
}

/* @ 0x4fda20 (with the measure 0x4fd9e0 and 0x4fd8b0)  the frame of lo .. hi (an index outside the path counts as
 * 0) whose position is nearest to the car's centre of mass; its position and velocity (the frame's momentum
 * times the body's 1 / mass) */
static int offNearest(const RACER *r, int lo, int hi, float *pos, float *vel)
{
    const CARPATH *cp = &r->path;
    const float *com = r->phys.rb.pos, *f;
    float best = 2e6f;
    int i, at;
    if (lo < 0 || lo > cp->count - 1)
        lo = 0;
    at = lo;
    if (hi < 0 || hi > cp->count - 1)
        hi = 0;
    for (i = lo; i <= hi; i++) {
        float d;
        f = cp->frames + i * FRAME_FLOATS + 1;
        d = dist3(com, f);
        if (d < best)
            best = d, at = i;
    }
    f = cp->frames + at * FRAME_FLOATS + 1;
    if (pos)
        memcpy(pos, f, 12);
    if (vel) {
        float k = r->phys.rb.invMass;
        vel[0] = k * f[7], vel[1] = k * f[8], vel[2] = k * f[9];
    }
    return at;
}

/* @ 0x4fdc00  from frame `from` along the path (after the last frame it goes on at `loop`) to the first frame
 * farther than dist from `from`'s position (at most count steps); its position */
static int offAhead(const CARPATH *cp, int loop, float dist, int from, float *out)
{
    float p0[3] = {0}, p[3] = {0};
    int n, next = from;
    if (from >= 0 && from <= cp->count - 1)             /* 0x501e60 */
        memcpy(p0, cp->frames + from * FRAME_FLOATS + 1, 12);
    for (n = 0; n < cp->count; n++) {
        next = from != cp->count - 1 ? from + 1 : loop;
        if (next >= 0 && next <= cp->count - 1)
            memcpy(p, cp->frames + next * FRAME_FLOATS + 1, 12);
        if (dist < dist3(p, p0))
            break;
        from = next;
    }
    if (out)
        memcpy(out, p, 12);
    return next;
}

/* @ 0x406ab0 over the views (0x4fd5b0's loop)  1 when a view sees the point: no farther than `far` from the
 * camera and no more than `angle` degrees off its direction (0x406a00) */
static int offSeen(const float *p, float far_, float angle)
{
    int i, n = viewCount();
    for (i = 0; i < n; i++) {
        R3D_CAMERA *v = viewGet(i);
        float c[3], dir[3], d[3];
        if (!v)
            continue;
        mtxGetPos(v->world, c);
        camGetDir(v, dir);
        d[0] = p[0] - c[0], d[1] = p[1] - c[1], d[2] = p[2] - c[2];
        if (len3(d) <= far_ && (float)vecAngle(d, dir) <= angle)
            return 1;
    }
    return 0;
}

/* @ 0x4fdf40  the controls of a car driving itself to a point: the wanted speed is 4 .. 10 by the distance (1 ..
 * 10) times 1 .. 0.5 by the heading error (0 .. 20 degrees); Forw is held while the car is slower, its value 1
 * under half the wanted speed and falling to 0 at it; the wheels turn at 90 degrees a second towards 0 for an
 * error under 0.5 degrees, else up to +-35 at 30 degrees (at least +-30 in the first second after the hit) */
static void offSteer(RACER *r, const float *target, float dt)
{
    CARPHYS *c = &r->phys;
    const float *com = c->rb.pos;
    float z[3], d[3], l, ang, dist, speed, want, k, steer;
    mtxGetAxisZ(r->inst->matrix, z);
    d[0] = target[0] - com[0], d[1] = target[1] - com[1], d[2] = target[2] - com[2];
    l = len3(d);
    if (l < 1e-6f)
        d[0] = 0.0f, d[1] = 0.0f, d[2] = 1.0f;                      /* 0x55e9b0 */
    else if (fabsf(l - 1.0f) >= 1e-6f) {
        float q = 1.0f / l;
        d[0] *= q, d[1] *= q, d[2] *= q;
    }
    ang = (float)vecYawAngle(z, d);
    dist = dist3(com, target);
    speed = len3(c->rb.vel);
    want = dist < 1.0f ? 4.0f : dist < 10.0f ? (dist - 1.0f) * 0.6666667f + 4.0f : 10.0f;
    k = fabsf(ang);
    k = k < 0.0f ? 1.0f : k <= 20.0f ? 1.0f - k * 0.025f : 0.5f;
    want = k * want;
    memset(c->ctrl, 0, sizeof(c->ctrl));
    if (speed < want) {
        float half = want * 0.5f, v;
        if (speed < half)
            v = 1.0f;
        else if (fabsf(want - half) >= 1e-6f)
            v = 1.0f - (speed - half) / (want - half);
        else
            v = 0.0f;
        c->ctrl[CTRL_FORW].flags |= 1;
        c->ctrl[CTRL_FORW].value = v;
    }
    if (ang <= 0.0f)
        steer = ang < -30.0f ? -35.0f : ang > -0.5f ? 0.0f : (float)mapRange(-35.0f, 0.0f, -30.0f, -0.5f, ang);
    else
        steer = ang < 0.5f ? 0.0f : ang > 30.0f ? 35.0f : (ang - 0.5f) * 1.1864407f;
    if (r->off.time < 1.0f && fabsf(steer) < 30.0f)
        steer = steer >= 0.0f ? 30.0f : -30.0f;
    c->steer = (float)moveTowards(c->steer, steer, 90.0f, dt);
}

/* @ 0x4fe600  stuck: while not reversing the car counts the time it is slower than 2 km/h or within 1.5 frames
 * of a level hit (car data + 0x4430); after 2 s of it, or 0.5 s when the last hit was under 0.5 s ago, it reverses
 * for 1.5 s */
static void offStuck(RACER *r, float dt)
{
    CAROFF *o = &r->off;
    const CARPHYS *c = &r->phys;
    o->revTime = dt + o->revTime;
    if (!o->reversing) {
        if (len3(c->rb.vel) < 0.5555556f || c->airTime < dt * 1.5f)
            o->slowTime = dt + o->slowTime;
        else
            o->slowTime = 0.0f;
        if (o->slowTime > 2.0f || (o->slowTime > 0.5f && c->airTime < 0.5f)) {
            o->reversing = 1;
            o->revTime = 0.0f;
        }
    } else if (o->revTime > 1.5f) {
        o->reversing = 0;
        o->slowTime = 0.0f;
    }
}

/* @ 0x4fdcc0  the way back: the nearest frame of the path (the whole path when it has up to 100 frames, else from
 * the last nearest one to the frame 6 ahead of it); after 5 s, with neither the car nor that frame's place seen by
 * a view (within 50, 100 degrees), the car goes back onto the path there; after 2 s it goes back when it is within
 * 0.1 (x / z) of that frame and heads within 10 degrees of the frame's velocity, or within 0.1 of the target, the
 * frame 2.7 further; otherwise it drives to the target (0x4fdf40) */
static void offDrive(RACER *r, float dt)
{
    CARPATH *cp = &r->path;
    CARPHYS *c = &r->phys;
    float np[3], nv[3], tp[3], pos[3], dx, dz;
    int lo, hi, near_, tgt;
    if (cp->count < 0x65) {
        lo = 0;
        hi = cp->count - 1;
    } else {
        lo = r->off.frame;
        hi = offAhead(cp, cp->loop, 6.0f, lo, NULL);
        if (hi < lo) {
            lo = cp->loop;
            hi = offAhead(cp, lo, 6.0f, lo, NULL);
        }
    }
    near_ = offNearest(r, lo, hi, np, nv);
    r->off.frame = near_;
    mtxGetPos(r->inst->matrix, pos);
    if (r->off.time > 5.0f && !offSeen(pos, 50.0f, 100.0f) && !offSeen(np, 50.0f, 100.0f)) {
        offReturn(r, near_);
        return;
    }
    tgt = offAhead(cp, cp->loop, 2.7f, near_, tp);
    if (r->off.time > 2.0f) {
        dx = np[0] - c->rb.pos[0], dz = np[2] - c->rb.pos[2];
        if (sqrtf(dx * dx + dz * dz) < 0.1f && fabs(vecYawAngle(nv, c->rb.vel)) < 10.0)
            offReturn(r, near_);
        dx = tp[0] - c->rb.pos[0], dz = tp[2] - c->rb.pos[2];
        if (sqrtf(dx * dx + dz * dz) < 0.1f)
            offReturn(r, tgt);
    }
    if (r->off.free)
        offSteer(r, tp, dt);
}

/* @ 0x4fe480  a car whose up axis is more than 45 degrees off the world's counts the time its body spheres touch
 * the level (0x4eff30, 0.006); after 2 s it is set upright (0x508770) */
static void offRoof(RACER *r, float dt)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f};      /* 0x55e9a0 */
    float y[3];
    mtxGetAxisY(r->inst->matrix, y);
    if (vecAngle(y, up) <= 45.0)
        r->off.roofTime = 0.0f;
    else if (carPhysBodyTouch(&r->phys, 0.006f))
        r->off.roofTime = dt + r->off.roofTime;
    if (r->off.roofTime > 2.0f) {
        carPhysPutBack(&r->phys);
        r->off.roofTime = 0.0f;
    }
}

/* @ 0x4fe560  an AI's car off its path inside one of its `car_reset` volumes (the level's EVOLs named car_reset that
 * 0x4f2910 lists for a car of mode 1 at car data + 0x43c8, at most 20: racelogic.c's table of the same volumes) is
 * put back at once (0x508ca0(car, -1); no FilterTime, unlike a player's car, 0x509800), and the chat line 0x4e8b
 * "%s is over the edge" when 0x4a4dc0(car, 1, 0) lets it (an AI's car) */
static void offResetZone(RACER *r)
{
    float p[3];
    mtxGetPos(r->inst->matrix, p);              /* (0x40cbb0 on the object's matrix) */
    if (resetZoneAt(p) == -1)
        return;
    logLevel(5, "CAR: racer %i (%s) off its path in a car_reset volume -> reset (0x4fe560)\n", r->index, r->name);
    carPhysResetReason("zone");                 /* (modern game modes: the cause) */
    carPhysResetToCheckpoint(&r->phys);
    if (chatGate(r->phys.mode, 1, 0))
        chatLine(1, 0x4e8b, r->name);
}

/* @ 0x4fe360 (from 0x4f6c90 for a car of mode 1 while the race runs)  a car off its path, once a frame before its
 * sub-steps: the timers, then the way back (0x4fdcc0) or, reversing, Back held and after 0.5 s the wheels turned
 * to 5 degrees at 30 a second; then 0x4fe460: the `car_reset` volumes (0x4fe560) and the roof check 0x4fe480. */
static void offFrame(RACER *r, float dt)
{
    CARPHYS *c = &r->phys;
    if (!r->path.frames || !r->off.free || !r->inst || !c->inst)
        return;
    r->off.time = dt + r->off.time;
    offStuck(r, dt);
    if (!r->off.reversing)
        offDrive(r, dt);
    else {
        memset(c->ctrl, 0, sizeof(c->ctrl));
        c->ctrl[CTRL_BACK].flags |= 1;
        c->ctrl[CTRL_BACK].value = 1.0f;
        if (r->off.revTime > 0.5f)
            c->steer = (float)moveTowards(c->steer, 5.0f, 30.0f, dt);
    }
    offResetZone(r);                            /* 0x4fe460: 0x4fe560, then 0x4fe480 */
    offRoof(r, dt);
}

/* the sphere getter of class '$CAR' (0x4efb50) */
static void carSpheres(COLLOBJ *obj, int *n, float (*spheres)[4])
{
    RACER *r = (RACER *)obj->data;
    *n = r->phys.inst ? carPhysSpheres(&r->phys, spheres) : 0;
}

/* @ 0x533ab0  the car-car pre-filter: neither car is of mode 2 */
static int carCarPre(COLLOBJ *a, COLLOBJ *b)
{
    return ((RACER *)a->data)->phys.mode != 2 && ((RACER *)b->data)->phys.mode != 2;
}

/* @ 0x4870c0  the active car of a player (the 'SPMG' record's car), as racersPlayerCar */
COLLOBJ *collActiveCar(int player)
{
    RACER *r = playerRacerOf(player);
    return r ? &r->coll : NULL;
}

/* @ 0x533620  after a response of a pair whose first object is a car: when both objects' + 0x56f4 are not above
 * 1e-6 (a car-car hit that just counted as new, 0x533b00 cleared them) and player 0's active car is one of the
 * two, the other car's crash measure starts: car data + 0x5c88 = + 0x5c84 = 0.5 s, the sums + 0x5c8c / + 0x5c98
 * cleared. (The original tests only the first object's class and reads the second's data at the car's offsets
 * whatever it is; the rebuild asks for two cars.) */
void collCrashMeasure(COLLOBJ *a, COLLOBJ *b)
{
    COLLOBJ *act, *other;
    CARPHYS *c;
    if (a->cls != CAR_CLASS || b->cls != CAR_CLASS)
        return;
    if (((RACER *)a->data)->phys.hitTime > 1e-06f || ((RACER *)b->data)->phys.hitTime > 1e-06f)
        return;
    act = collActiveCar(0);
    if (!act)
        return;
    if (act == a)
        other = b;
    else if (act == b)
        other = a;
    else
        return;
    c = &((RACER *)other->data)->phys;
    c->crashTotal = 0.5f;
    c->crashLeft = c->crashTotal;
    memset(c->crashW, 0, sizeof(c->crashW));
    memset(c->crashV, 0, sizeof(c->crashV));
    logLevel(5, "CAR: crash measure started on racer %i (0x533620)\n", ((RACER *)other->data)->index);
}

/* the common tail of the hit setters (0x4f6738 .. 0x4f676e in the step, 0x534201, 0x53457f, 0x5346d0, 0x534bdb in
 * the responses): 0x4f3900(car, 5.0), car data + 0x5748 counted, + 0x56ec ("Great hit!") or + 0x56e8 ("Hit!") = 1 */
void racerHitAward(COLLOBJ *car, int great)
{
    RACER *r = (RACER *)car->data;
    racersBoostAdd(&r->rc, 5.0f);
    r->phys.hitCount++;
    if (great)
        r->phys.msgGreatHit = 1;
    else
        r->phys.msgHit = 1;
    logLevel(5, "CAR: racer %i: %s (hit %i, booster %.1f)\n", r->index, great ? "Great hit!" : "Hit!",
             r->phys.hitCount, r->phys.boost.level);
    luaEvHit(r->index, great ? 2 : 1);  /* (modern Lua: the scripts' onHit; nothing without scripts) */
}

/* the responses' test "the car is 0x4870c0(0) or 0x4870c0(1)" */
int racerIsActive(COLLOBJ *car)
{
    return car && (car == collActiveCar(0) || car == collActiveCar(1));
}

/* @ 0x533b00  the car-car response (a is player 1's active car when it is one of the two). The sphere pair that
 * touched only triggers it: the contact is made between the two centres of mass (0x534d50: normal from b to a,
 * point their middle). A hit is new when both cars' + 0x56f4 are over 2 s (both cleared); a new hit with the
 * active car raises one centre by 0.1 first: the other car's when a is more than 1.1 times faster (x / z speed),
 * a's when b is, else the centre of the car that is not the active one. Both cars leave their paths (0x4fdb40) and
 * car data + 0x4430 is cleared; a Hummer against another model has its mass and inertia taken again from its
 * tree's box before and after (0x4f23e0 with mass 1); the impulses: 0x4f08a0(1, contact, 1), i.e. by the centres'
 * velocities (0x4f0650). The network modes 7 / 8: the momentum change a remote car gets goes to its owner
 * (0x4f5180 with the pair test 0x4f5100: netcar.c netCarContactOut). */
static int carCarHit(COLLOBJ *oa, COLLOBJ *ob, int ia, int ib, const float *sa, const float *sb, const float *point,
                     const float *normal)
{
    RACER *a = (RACER *)oa->data, *b = (RACER *)ob->data;
    CARPHYS *ca = &a->phys, *cb = &b->phys, *hummer = NULL;
    COLLOBJ *act;
    CARCONTACT ct;
    float pa[3], pb[3];
    int fresh = 0;
    (void)ia, (void)ib, (void)sa, (void)sb;
    if (ca->hitTime > 2.0f && cb->hitTime > 2.0f) {     /* [0x5543c8] */
        ca->hitTime = 0.0f;
        cb->hitTime = 0.0f;
        fresh = 1;
    }
    ca->hitCar = 1;
    cb->hitCar = 1;
    if (ca->noHit || cb->noHit)
        return 1;
    if (g_modern.gamepad) {             /* (modern) the pad's rumble by the cars' closing speed */
        float rel = dist3(ca->rb.vel, cb->rb.vel) * 3.6f;
        padContact(ca, PADHIT_CAR, rel);
        padContact(cb, PADHIT_CAR, rel);
    }
    luaEvCollision(a->index, b->index, dist3(ca->rb.vel, cb->rb.vel) * 3.6f);  /* (modern Lua: onCollision) */
    ca->airTime = 0.0f;
    cb->airTime = 0.0f;
    offStart(a);
    offStart(b);
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &ca->rb;
    ct.bodyB = &cb->rb;
    memcpy(ct.normal, normal, 12);
    ct.valid = 1;
    memcpy(ct.point, point, 12);
    memcpy(ct.hit, point, 12);
    act = collActiveCar(0);
    memcpy(pa, ca->rb.pos, 12);
    memcpy(pb, cb->rb.pos, 12);
    if (fresh && act && (oa == act || ob == act)) {
        const float *va = ca->rb.vel, *vb = cb->rb.vel;
        double sA = sqrt((double)va[2] * va[2] + (double)va[0] * va[0]);
        double sB = sqrt((double)vb[2] * vb[2] + (double)vb[0] * vb[0]);
        if (sA > sB * 1.1f)
            pb[1] = pb[1] + 0.1f;
        else if (sB > sA * 1.1f)
            pa[1] = pa[1] + 0.1f;
        else if (act == oa)
            pb[1] = pb[1] + 0.1f;
        else if (act == ob)
            pa[1] = pa[1] + 0.1f;
    }
    contactFromCentres(pa, pb, &ct);
    if (ca->model == 2 && cb->model != 2)
        hummer = ca;
    else if (cb->model == 2 && ca->model != 2)
        hummer = cb;
    if (hummer)
        carPhysRemass(hummer, 1.0f);
    {   /* modes 7 / 8 (0x4a7ff0 / 0x4f5180): the change of momentum a network car gets goes to its owner */
        float P0[3], L0[3];
        RACER *remote = a->phys.mode == 4 && b->phys.mode == 0 ? a : b->phys.mode == 4 && a->phys.mode == 0 ? b : NULL;
        RACER *own = remote == a ? b : a;
        if (remote) {
            memcpy(P0, remote->phys.rb.P, 12);
            memcpy(L0, remote->phys.rb.L, 12);
        }
        contactSolve(1, &ct, 1, NULL);
        if (remote && remote->obj && own->obj) {
            float dP[3], dL[3];
            int k;
            for (k = 0; k < 3; k++) {
                dP[k] = remote->phys.rb.P[k] - P0[k];
                dL[k] = remote->phys.rb.L[k] - L0[k];
            }
            netCarContactOut(&own->net, own->obj->nmb, remote->obj->nmb, dP, dL);
        }
    }
    if (hummer)
        carPhysRemass(hummer, 1.0f);
    ca->carHits++;
    cb->carHits++;
    if (fresh)                      /* (rebuild only: the log) */
        logLevel(5, "CAR: racer %i hit racer %i at %.2f %.2f %.2f (0x533b00)\n", a->index, b->index, ct.point[0],
                 ct.point[1], ct.point[2]);
    return 1;
}

/* @ 0x50ce70  the car-stone pre-filter: always */
static int carStonePre(COLLOBJ *a, COLLOBJ *b)
{
    (void)a, (void)b;
    return 1;
}

/* @ 0x534050  the car-stone response (a the car, b the stone): car data + 0x4430 cleared; a car of mode 0 leaves
 * its path (0x4fdb40); the stone's hit sound flag set and its + 0x2c / + 0x30 cleared; one contact between the two
 * centres of mass (0x534d50), the stone's moved by 0.01 in a random direction (0x4105f0) when the car is a player's
 * active one; a Hummer has its mass and inertia taken again from its tree's box before and after (0x4f23e0 with
 * mass 1); the impulses on both bodies: 0x4f08a0(1, contact, 1). The original sets no sound flag on the car here.
 * For the active car with + 0x56f0 above 0.3 s and its body faster than 1.94444 m/s (7 km/h; 0x5341b0 ..):
 * "Hit!": 0x4f3900(car, 5.0), + 0x5748 counted, + 0x56e8 = 1, + 0x56f0 = 0. ("Active": player 1's or player 2's,
 * 0x4870c0(0) / (1), checked in the disassembly 0x534131 ..) The network modes 7 / 8: 0x4ed470 / 0x4ed4e0
 * (stone.c stoneNetCarHit). */
static int carStoneHit(COLLOBJ *oa, COLLOBJ *ob, int ia, int ib, const float *sa, const float *sb, const float *point,
                       const float *normal)
{
    RACER *a = (RACER *)oa->data;
    CARPHYS *ca = &a->phys;
    RBODY *sb2 = stoneBody(ob);
    CARCONTACT ct;
    float pa[3], pb[3], P0[3], L0[3];
    (void)ia, (void)ib, (void)sa, (void)sb, (void)point, (void)normal;
    if (g_modern.gamepad) {             /* (modern) the pad's rumble by the speed against the stone; PadSpeaker */
        float rel = dist3(ca->rb.vel, sb2->vel) * 3.6f;
        padContactProp(ca, stoneHitSoundName(ob), rel);
        padHitSound(ca, stoneHitChannel(ob), 0, PADHIT_STONE, rel, 250);
    }
    ca->airTime = 0.0f;
    if (ca->mode == 0)
        offStart(a);
    if (stoneHitMark(ob))               /* (modern Lua: the scripts' onObjectHit; nothing without scripts) */
        luaEvObjectHit(a->index, stoneName(ob));
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &ca->rb;
    ct.bodyB = sb2;
    ct.valid = 1;
    memcpy(pa, ca->rb.pos, 12);
    memcpy(pb, sb2->pos, 12);
    if (racerIsActive(oa)) {            /* 0x4870c0(0) or 0x4870c0(1) */
        float d[3], l;
        d[0] = (float)rand() * 3.051851e-05f - 0.5f;
        d[1] = (float)rand() * 3.051851e-05f - 0.5f;
        d[2] = (float)rand() * 3.051851e-05f - 0.5f;
        l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l >= 1e-06f && fabsf(l - 1.0f) >= 1e-06f) {
            l = 1.0f / l;
            d[0] = l * d[0], d[1] = l * d[1], d[2] = d[2] * l;
        }
        pb[0] = pb[0] + d[0] * 0.01f;
        pb[1] = pb[1] + d[1] * 0.01f;
        pb[2] = pb[2] + d[2] * 0.01f;
        if (ca->stoneTime > 0.3f) {     /* 0x5341b0: "Hit!" */
            const float *v = ca->rb.vel;
            if (sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]) > 1.9444444f) {
                racerHitAward(oa, 0);
                ca->stoneTime = 0.0f;
            }
        }
    }
    contactFromCentres(pa, pb, &ct);
    memcpy(P0, sb2->P, 12);         /* (the stone's momenta before, for the network part) */
    memcpy(L0, sb2->L, 12);
    if (ca->model == 2)
        carPhysRemass(ca, 1.0f);
    contactSolve(1, &ct, 1, NULL);
    if (ca->model == 2)
        carPhysRemass(ca, 1.0f);
    stoneNetCarHit(ob, a->obj ? a->obj->nmb : -1, P0, L0);   /* modes 7 / 8: 0x4ed470 / 0x4ed4e0 (stone.c) */
    return 1;
}

/* rebuild only (modern game modes, 2026-12-11): a network race has no AI cars, so a mode without checkpoints had
 * no road graph (modeai.c) and its respawn put a car back at its start (on CROCO a slot by the water, where it rolled
 * in and was reset again and again). The track's AI paths (AIRace<track> AI1Path .. AI5Path, with _2 / _3) are
 * loaded here for such a race only to give the graph its roads. */
#define SPARE_MAX 15
static CARPATH s_spare[SPARE_MAX];
static int s_nSpare;

static int profileLoad(const char *path, const char *relativePath, CARPATH *cp);

static void sparePathsFree(void)
{
    int i;
    for (i = 0; i < s_nSpare; i++)
        memFree(s_spare[i].file);
    memset(s_spare, 0, sizeof(s_spare));
    s_nSpare = 0;
}

static void sparePathsLoad(int track)
{
    char sect[0x20], key[0x20], file[0x110], full[MAX_PATH], name[MAX_PATH], relName[MAX_PATH];
    int n, i, len;
    sparePathsFree();
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    for (n = 1; n <= 5; n++) {
        _snprintf(key, sizeof(key), "AI%iPath", n);
        if (iniGetString(AI_INI, sect, key, sizeof(file) - 8, file) < 0)
            continue;
        strcat(file, ".dat");
        if (!pathMake("CarProfiles", file, full))
            continue;
        for (i = 0; i < 3 && s_nSpare < SPARE_MAX; i++) {
            lstrcpynA(name, full, sizeof(name));
            lstrcpynA(relName, file, sizeof(relName));
            len = (int)strlen(name);
            if (i > 0) {
                int relLen = (int)strlen(relName);
                if (len < 4 || relLen < 4)
                    break;
                name[len - 4] = 0;
                relName[relLen - 4] = 0;
                strcat(name, i == 1 ? "_2.dat" : "_3.dat");
                strcat(relName, i == 1 ? "_2.dat" : "_3.dat");
            }
            if (profileLoad(name, relName, &s_spare[s_nSpare]) && s_spare[s_nSpare].frames && s_spare[s_nSpare].count > 1)
                s_nSpare++;
            else
                memFree(s_spare[s_nSpare].file), memset(&s_spare[s_nSpare], 0, sizeof(s_spare[0]));
        }
    }
    logLevel(5, "RACE: %i of the track's AI paths loaded for the game modes' road graph (no AI cars)\n", s_nSpare);
}

int racersSparePathFrames(int k, const float **frames, int *stride)
{
    if (k < 0 || k >= s_nSpare)
        return 0;
    *frames = s_spare[k].frames;
    *stride = FRAME_FLOATS;
    return s_spare[k].count;
}

/* @ 0x4f13d0 (an AI's paths)  <path>.dat into car data + 0x3fb8, then, when they exist, <path>_2.dat into + 0x40ac
 * ("Secondary path for oppponent %s not found" without it) and <path>_3.dat into + 0x41a0; the loop frame (car
 * data + 0x43b8) is one value: each file's chunk 0x2061 sets it and each load sets it to 0 when it is beyond that
 * file's last frame (0x5025f0). The car follows path 0 first (+ 0x6dc = 0). */
static void aiPathsLoad(RACER *r, const char *full, const char *relativePath)
{
    char name[MAX_PATH], relName[MAX_PATH];
    int i, loop = 0, n;
    for (i = 0; i < 3; i++) {
        lstrcpynA(name, full, sizeof(name));
        lstrcpynA(relName, relativePath, sizeof(relName));
        n = (int)strlen(name);
        if (i > 0) {
            int relLen = (int)strlen(relName);
            if (n < 4 || relLen < 4)
                break;
            name[n - 4] = 0;
            relName[relLen - 4] = 0;
            strcat(name, i == 1 ? "_2.dat" : "_3.dat");
            strcat(relName, i == 1 ? "_2.dat" : "_3.dat");
        }
        if (!profileLoad(name, relName, &r->paths[i])) {
            if (i == 0)
                logLevel(2, "File %s with profile not found\n", name);
            else if (i == 1)
                logErr("Secondary path for oppponent %s not found", r->name);
            continue;
        }
        if (r->paths[i].hasLoop)
            loop = r->paths[i].loop;
        if (loop < 0 || loop > r->paths[i].count - 1)
            loop = 0;
        logLevel(5, "RACE: AI %s path %i: %s, %i frames, %i records\n", r->name, i, name, r->paths[i].count,
                 r->paths[i].nTable);
    }
    for (i = 0; i < 3; i++)
        r->paths[i].loop = loop;
    r->pathIdx = 0;
    r->path = r->paths[0];
}

/* @ 0x4a9880  AI racer n (1 .. 5) of the track takes part in this mode's races: AIRace<track + 1> AI<n>Races has
 * the mode's bit - mode 1 (Quick race) by the difficulty 0x4a4d90 (0 -> 1, 1 -> 2, 2 / 3 -> 4), mode 4 (Training)
 * 1, mode 5 (Championship) 4; any other mode or difficulty: no. Called with the mode by 0x4a5430 (0x4a55ce) and with
 * 5 by the championship's pre-race screen (0x4c0e65). */
int racersAiInRace(int track, int n, int mode)
{
    char sect[0x20], key[0x20];
    int races = 0, bit;
    switch (mode) {
    case 1:
        switch (gsGetValue()) {
        case 0:
            bit = 1;
            break;
        case 1:
            bit = 2;
            break;
        case 2:
        case 3:
            bit = 4;
            break;
        default:
            return 0;
        }
        break;
    case 4:
        bit = 1;
        break;
    case 5:
        bit = 4;
        break;
    default:
        return 0;
    }
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    _snprintf(key, sizeof(key), "AI%iRaces", n);
    sect[sizeof(sect) - 1] = key[sizeof(key) - 1] = 0;
    if (iniGetInt(AI_INI, sect, key, &races) != 1)
        return 0;
    return (races & bit) != 0;
}

/* @ 0x4a93a0 (without the path's load) and 0x4a9df0  what the pre-race screen shows of AI racer n (1 .. 5) of the
 * track (0x4c0e88; the racer record's fields): AIRace<track + 1> CoeffCommonOpponents, AI<n>Ref (the name 0x9e34 ..
 * 0x9e3a by the ref, AIPlayer<ref> Skin, Car and Face), AI<n>Car (read, not used), AI<n>Boost, AI<n>Reson,
 * AI<n>Tires and AI<n>Path must be there, else 0. Interim (as aiRacer): a face not found leaves the face NULL
 * instead of failing (0x4a9df0 fails when neither the named face nor the default one exists). */
int racersAiInfo(int track, int n, RACERAI *out)
{
    char sect[0x20], key[0x20], ref[0x20], face[0x80], file[0x104];
    int refNo = 0, tmp;
    float coeff = 1.0f;
    memset(out, 0, sizeof(*out));
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    sect[sizeof(sect) - 1] = 0;
    if (iniGetFloats(AI_INI, sect, "CoeffCommonOpponents", 1, &coeff) != 1)
        return 0;
    _snprintf(key, sizeof(key), "AI%iRef", n);
    if (iniGetInt(AI_INI, sect, key, &refNo) != 1 || refNo < 1 || refNo > 7)
        return 0;
    crsGetString(NULL, 0x9e33 + (unsigned)refNo, out->name, sizeof(out->name));
    _snprintf(ref, sizeof(ref), "AIPlayer%i", refNo);
    ref[sizeof(ref) - 1] = 0;
    if (iniGetInt(AI_INI, ref, "Skin", &out->paint) != 1 || iniGetInt(AI_INI, ref, "Car", &out->car) != 1 ||
        iniGetString(AI_INI, ref, "Face", sizeof(face), face) < 0)
        return 0;
    facesLoadSys();
    if (!(out->face = faceFind(face)))
        out->face = faceDefault();
    _snprintf(key, sizeof(key), "AI%iCar", n);
    if (iniGetInt(AI_INI, sect, key, &tmp) != 1)
        return 0;
    _snprintf(key, sizeof(key), "AI%iBoost", n);
    if (iniGetInt(AI_INI, sect, key, &out->booster) != 1)
        return 0;
    _snprintf(key, sizeof(key), "AI%iReson", n);
    if (iniGetInt(AI_INI, sect, key, &out->reson) != 1)
        return 0;
    _snprintf(key, sizeof(key), "AI%iTires", n);
    if (iniGetInt(AI_INI, sect, key, &out->tires) != 1)
        return 0;
    _snprintf(key, sizeof(key), "AI%iPath", n);
    if (iniGetString(AI_INI, sect, key, sizeof(file), file) < 0)
        return 0;
    return 1;
}

/* the AI racer n (1 .. 5) of the track's section (0x4a9880 / 0x4a93a0 / 0x4a9df0); 0: not in this race */
static int aiRacer(RACER *r, int track, int n, int mode)
{
    char sect[0x20], key[0x20], ref[0x20], file[0x110], full[MAX_PATH];
    int refNo = 0, tmp;
    float pos[3], q[4], cm;
    if (!racersAiInRace(track, n, mode))
        return 0;
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    memset(r, 0, sizeof(*r));
    r->kind = 1;
    r->ai = n;
    _snprintf(key, sizeof(key), "AI%iRef", n);
    if (iniGetInt(AI_INI, sect, key, &refNo) != 1)
        return 0;
    if (refNo >= 1 && refNo <= 7)   /* 0x4a9df0: the name is the string 0x9e34 .. 0x9e3a ("MC Jocker" ..) by the ref */
        crsGetString(NULL, 0x9e33 + (unsigned)refNo, r->name, sizeof(r->name));
    _snprintf(ref, sizeof(ref), "AIPlayer%i", refNo);
    if (iniGetInt(AI_INI, ref, "Skin", &r->paint) != 1 || iniGetInt(AI_INI, ref, "Car", &r->car) != 1)
        return 0;
    {   /* 0x4a9f0b: the face, the system face of the name AIPlayer<ref> Face (0x4e5b80), else the default one
         * (0x4e5ae0); without either the original drops the racer. Interim: the racer stays without a face (the
         * rebuild's TGA reader is new; a missing face must not take the opponents away) */
        char face[0x80];
        facesLoadSys();
        r->face = NULL;
        if (iniGetString(AI_INI, ref, "Face", sizeof(face), face) >= 0 && !(r->face = faceFind(face)))
            r->face = faceDefault();
        if (!r->face)
            logLevel(2, "RACE: AI %i (%s) has no face picture\n", n, r->name);
    }
    _snprintf(key, sizeof(key), "AI%iBoost", n);
    iniGetInt(AI_INI, sect, key, &r->booster);
    _snprintf(key, sizeof(key), "AI%iReson", n);
    iniGetInt(AI_INI, sect, key, &r->reson);
    _snprintf(key, sizeof(key), "AI%iTires", n);
    iniGetInt(AI_INI, sect, key, &r->tires);
    _snprintf(key, sizeof(key), "AI%iCar", n);
    iniGetInt(AI_INI, sect, key, &tmp);         /* read and not used, as in 0x4a93a0 */
    _snprintf(key, sizeof(key), "AI%iPath", n);
    if (iniGetString(AI_INI, sect, key, sizeof(file) - 8, file) < 0)
        return 0;
    strcat(file, ".dat");
    if (!pathMake("CarProfiles", file, full)) {
        logLevel(2, "Impossible to find file %s in folder CarProfilesPath\n", file);
        return 0;
    }
    lstrcpynA(r->pathFile, full, sizeof(r->pathFile));
    memcpy(r->start, s_ident, sizeof(s_ident));
    r->coeff = 1.0f;                /* 0x4a93a0: +0x34 CoeffCommonOpponents, +0x38 1; 0x4f13d0 keeps 0.5 .. 2 */
    iniGetFloats(AI_INI, sect, "CoeffCommonOpponents", 1, &r->coeff);
    if (r->coeff < 0.5f || r->coeff > 2.0f)
        r->coeff = 1.0f;
    r->cm = centreOfMass(r->car);
    aiPathsLoad(r, full, file);
    if (r->path.count > 0)
        stateMatrix(r->path.frames + 1, r->cm, r->start);
    logLevel(5, "RACE: AI %s starts at %.3f %.3f %.3f, z axis %.3f %.3f\n", r->name, r->start[12], r->start[13],
             r->start[14], r->start[8], r->start[10]);
    (void)pos, (void)q, (void)cm;
    return 1;
}

/* @ 0x4a9740 (with 0x4a9df0)  the demo race's car n (1 .. 5, mode 6; racer kind 3): AIRace<track + 1> Demo<n>Ref
 * (the AIPlayer<ref> of the name, face, car and paint) and Demo<n>Path + ".dat" in CarProfilesPath (e.g.
 * "demo1(surf)/over1"). No upgrades (the zeroed record of 0x4a51c0) and the coefficients 1 (0x4a5a80 + 0x34 / + 0x38).
 * A path file not found leaves the name empty and the racer in the race, as the original (no path: it stands). */
static int demoRacer(RACER *r, int track, int n)
{
    char sect[0x20], key[0x20], ref[0x20], file[0x110], full[MAX_PATH];
    int refNo = 0;
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    memset(r, 0, sizeof(*r));
    r->kind = 3;
    r->ai = n;
    _snprintf(key, sizeof(key), "Demo%iRef", n);
    if (iniGetInt(AI_INI, sect, key, &refNo) != 1)
        return 0;
    if (refNo >= 1 && refNo <= 7)   /* 0x4a9df0 as for an AI racer */
        crsGetString(NULL, 0x9e33 + (unsigned)refNo, r->name, sizeof(r->name));
    _snprintf(ref, sizeof(ref), "AIPlayer%i", refNo);
    if (iniGetInt(AI_INI, ref, "Skin", &r->paint) != 1 || iniGetInt(AI_INI, ref, "Car", &r->car) != 1)
        return 0;
    {
        char face[0x80];
        facesLoadSys();
        r->face = NULL;
        if (iniGetString(AI_INI, ref, "Face", sizeof(face), face) >= 0 && !(r->face = faceFind(face)))
            r->face = faceDefault();
    }
    _snprintf(key, sizeof(key), "Demo%iPath", n);
    if (iniGetString(AI_INI, sect, key, sizeof(file) - 8, file) < 0)
        return 0;
    strcat(file, ".dat");
    memcpy(r->start, s_ident, sizeof(s_ident));
    r->coeff = 1.0f;
    r->cm = centreOfMass(r->car);
    if (!pathMake("CarProfiles", file, full)) {
        logLevel(2, "Impossible to find file %s in folder CarProfilesPath\n", file);
        return 1;
    }
    lstrcpynA(r->pathFile, full, sizeof(r->pathFile));
    aiPathsLoad(r, full, file);
    if (r->path.count > 0)
        stateMatrix(r->path.frames + 1, r->cm, r->start);
    return 1;
}

/* @ 0x4a9170  the player's path (any mode but 0): AIRace<track + 1> PlayerPath (e.g. "surf\start") + ".dat" in
 * CarProfilesPath into +0x48, then loaded like an AI's (0x4f13d0 -> 0x502550 into car data + 0x3fb8); 0x4f2910 starts
 * the car at its first state; the split screen's second player (which 1) takes PlayerPath + "2" (e.g.
 * "surf\start2"). Interim: the original's racer setup fails without the key (0x4a9170 returns 0); here the car then
 * starts at the "Player" INST. */
static void playerPath(RACER *r, int track, int which)
{
    char sect[0x20], file[0x110], full[MAX_PATH];
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    sect[sizeof(sect) - 1] = 0;
    if (iniGetString(AI_INI, sect, "PlayerPath", sizeof(file) - 8, file) < 0) {
        logLevel(2, "RACE: no PlayerPath in %s\n", sect);
        return;
    }
    if (which == 1)
        strcat(file, "2");
    strcat(file, ".dat");
    if (!pathMake("CarProfiles", file, full)) {
        logLevel(2, "Impossible to find file %s in folder CarProfilesPath\n", file);
        return;
    }
    lstrcpynA(r->pathFile, full, sizeof(r->pathFile));
    if (!profileLoad(full, file, &r->path))
        logLevel(2, "File with profile not found\n");
}

/* the player's racer (0x4a5a80 case 0) at the level's "Player" start */
static int playerRacer(RACER *r)
{
    PLAYER *p = plrGetCurrent();
    GMMAP *map = gmGetMap();
    MODOBJ *root = map ? (map->root ? map->root : map->model) : NULL, *o;
    int car = gsGetCar();
    if (!p || car < 0 || car > 2)
        return 0;
    memset(r, 0, sizeof(*r));
    r->kind = 0;
    r->car = car;
    lstrcpynA(r->name, playerDisplayName(0, p->name), sizeof(r->name));  /* (modern [General] PlayerName) */
    if (p->cars[car].owned) {
        r->booster = p->cars[car].value[0];
        r->reson = p->cars[car].value[1];
        r->tires = p->cars[car].value[2];
        r->paint = p->cars[car].value[3];
    }
    memcpy(r->start, s_ident, sizeof(s_ident));
    o = root ? modFindName(root, "Player", MOD_INST, 0) : NULL;
    if (o)
        memcpy(r->start, ((MODINST *)o)->trs.world, sizeof(r->start));
    else
        logErr("_gmSetupMap: ERROR: can't find player start");
    if (gsGetMode() != 0)
        playerPath(r, gsGetTrack(), 0);
    return 1;
}

/* @ 0x4a9620  the start profile of a network racer by its start slot (the racer + 0x18): slot 0 PlayerPath, slot n
 * AIRace<track + 1> AI<n>Path (".dat" in CarProfilesPath), loaded as the player's path */
static void netStartPath(RACER *r, int track, int slot)
{
    char sect[0x20], key[0x20], file[0x110], full[MAX_PATH];
    if (slot == 0) {
        playerPath(r, track, 0);
        return;
    }
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    _snprintf(key, sizeof(key), "AI%iPath", slot);
    sect[sizeof(sect) - 1] = key[sizeof(key) - 1] = 0;
    memFree(r->path.file);
    memset(&r->path, 0, sizeof(r->path));
    if (iniGetString(AI_INI, sect, key, sizeof(file) - 8, file) < 0)
        return;
    strcat(file, ".dat");
    if (!pathMake("CarProfiles", file, full)) {
        logLevel(2, "Impossible to find file %s in folder CarProfilesPath\n", file);
        return;
    }
    lstrcpynA(r->pathFile, full, sizeof(r->pathFile));
    if (!profileLoad(full, file, &r->path))
        logLevel(2, "File with profile not found\n");
}

/* @ 0x4a5430 (modes 7 / 8) + 0x4a5a80 (kinds 0 / 4)  the racer of start slot `slot`: the player whose record has
 * that slot (record 0 = this machine: kind 0, its car the game system's; another: kind 4, a network car) with the
 * record's name, car and parts (0x4a7ea0: 3 skin, 0 booster, 2 tyres, 1 engine), its player (+ 0x14c), the start
 * profile of the slot (0x4a9620). The level's "Player" INST stays the fallback start as in playerRacer. */
static int netRacer(RACER *r, int slot)
{
    GMMAP *map = gmGetMap();
    MODOBJ *root = map ? (map->root ? map->root : map->model) : NULL, *o;
    int j, n = gmRaceNetCount();
    for (j = 0; j < n && gmRaceNetGetSlot(j) != slot; j++)
        ;
    if (j == n)
        return 0;
    memset(r, 0, sizeof(*r));
    r->kind = j != 0 ? 4 : 0;
    r->ai = j;                      /* (+ 0x30: the record's index) */
    r->index = slot;
    lstrcpynA(r->name, gmRaceNetShownName(j), sizeof(r->name));     /* (modern: "[HOST] " for the host, shortened) */
    r->car = j == 0 ? gsGetCar() : gmRaceNetGetCar(j);
    if (r->car < 0 || r->car > 2)
        r->car = 0;
    r->paint = gmRaceNetGetPart(j, 3);
    r->booster = gmRaceNetGetPart(j, 0);
    r->tires = gmRaceNetGetPart(j, 2);
    r->reson = gmRaceNetGetPart(j, 1);
    r->netPlayer = gmRaceNetPlayer(j);
    netFaceRacer(slot, netPlayerId(r->netPlayer));  /* (modern: its picture on the results page) */
    memcpy(r->start, s_ident, sizeof(s_ident));
    o = root ? modFindName(root, "Player", MOD_INST, 0) : NULL;
    if (o)
        memcpy(r->start, ((MODINST *)o)->trs.world, sizeof(r->start));
    netStartPath(r, gsGetTrack(), slot);
    r->cm = centreOfMass(r->car);
    if (r->path.count > 0)
        stateMatrix(r->path.frames + 1, r->cm, r->start);
    logLevel(5, "RACE: network racer slot %i: record %i (%s), %s, car %i\n", slot, j, r->name,
             j ? "a network car (mode 4)" : "this machine's car", r->car);
    return 1;
}

/* @ 0x4a5a80 (modes 9 / 10)  a split screen player's racer (kind 0, racer `which` = player 0 / 1): the name
 * "Player1" / "Player2" (0x9e3c / 0x9e3d), the car and parts of the Two players set-up (TwoPlayers car<n>, boost,
 * reson, tires, skin: 0x4a5070 / 0x4a50d0), the start profile PlayerPath (player 2: PlayerPath + "2", 0x4a9170), no
 * face. The level's "Player" INST stays the fallback start as in playerRacer (interim, see playerPath). */
static int splitRacer(RACER *r, int which)
{
    GMMAP *map = gmGetMap();
    MODOBJ *root = map ? (map->root ? map->root : map->model) : NULL, *o;
    if (!plrGetCurrent())
        return 0;
    memset(r, 0, sizeof(*r));
    r->kind = 0;
    r->index = which;
    lstrcpynA(r->name, playerDisplayName(which, (const char *)crsConvertPtr(which == 0 ? 0x9e3c : 0x9e3d)),
              sizeof(r->name));        /* (modern [General] PlayerName / PlayerName2 over the original's names) */
    r->car = gs2GetCar(which);
    r->paint = gs2GetPart(which, 3);
    r->booster = gs2GetPart(which, 0);
    r->tires = gs2GetPart(which, 2);
    r->reson = gs2GetPart(which, 1);
    memcpy(r->start, s_ident, sizeof(s_ident));
    o = root ? modFindName(root, "Player", MOD_INST, 0) : NULL;
    if (o)
        memcpy(r->start, ((MODINST *)o)->trs.world, sizeof(r->start));
    playerPath(r, gsGetTrack(), which);
    return 1;
}

/* the first-start copy of the game's ghost records (as savesMigratePlayers; the game's folder only read): every
 * <GhostPath>\<track folder>\*.scg not yet in Saves\GhostRecords (rebuild only) */
static void ghostMigrate(const char *sub)
{
    char src[MAX_PATH], dst[MAX_PATH], mask[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    const char *orig = pathGet("GhostPath", 0, 0);
    PLATFINDDATA fd;
    HANDLE f;
    if (!orig)
        return;
    _snprintf(src, sizeof(src) - 1, "%s\\%s", orig, sub);
    src[sizeof(src) - 1] = 0;
    _snprintf(dst, sizeof(dst) - 1, "%s\\%s", savesGhostDir(), sub);
    dst[sizeof(dst) - 1] = 0;
    _snprintf(mask, sizeof(mask) - 1, "%s\\*.scg", src);
    mask[sizeof(mask) - 1] = 0;
    if ((f = platFindFirst(mask, &fd)) == PLAT_FIND_NONE)
        return;
    if (platFileAttr(dst) == PLAT_ATTR_NONE)
        platMkdir(dst);
    do {
        if (fd.dwFileAttributes & PLAT_ATTR_DIR)
            continue;
        _snprintf(from, sizeof(from) - 1, "%s\\%s", src, fd.cFileName);
        from[sizeof(from) - 1] = 0;
        _snprintf(to, sizeof(to) - 1, "%s\\%s", dst, fd.cFileName);
        to[sizeof(to) - 1] = 0;
        if (platFileAttr(to) == PLAT_ATTR_NONE && platCopyFile(from, to, 1))
            logLevel(2, "saves: ghost record %s copied to %s\n", from, to);
    } while (platFindNext(f, &fd));
    platFindClose(f);
}

/* @ 0x4a5a80 (case 2, a ghost) with 0x4a9280 / 0x4a9170  a ghost racer: kind 2. ai 0 (the Usual ghost): the player's
 * car with its upgrades and the next paint ((paint + 1) & 3), the name "RR-ghost" / "TB-ghost" / "WH-ghost" by the
 * car (0x9d1c + car), the player's face, and in any mode but 0 the PlayerPath start profile (0x4a9170(track, r, 0));
 * ai 1 .. 3 (Multicar): the car ai - 1 with no upgrades, its name (0x49fc70), no face, the path file
 * <GhostPath>\<AIRace<track + 1> GhostPath>\Track<track + 1>_Car<car + 1>.scg (0x4a9280). The path is loaded as
 * 0x4f13d0 does (0x502550: a missing file only logs, the ghost then has no frames).
 * Rebuild: GhostPath is Saves\GhostRecords (savesGhostDir; the game's own records copied there at the first use,
 * read only). [Fixes] GhostFix: the Usual ghost starts without the start profile (with it, as in the original,
 * a lap only replaces it when faster than the profile's 0.2 s, see compatibility_notes.md). */
static int ghostRacer(RACER *r, int track, int ai)
{
    PLAYER *p = plrGetCurrent();
    char sect[0x20], sub[0x104], name[0x40];
    int car = ai == 0 ? gsGetCar() : ai - 1, loop = 0, paint = -1;
    if (!p || car < 0 || car > 2)
        return 0;
    memset(r, 0, sizeof(*r));
    r->kind = 2;
    r->ai = ai;
    r->car = car;
    r->ghostOf = -1;
    crsGetString(NULL, 0x9d1c + (unsigned)car, name, 0x20);
    lstrcpynA(r->name, name, sizeof(r->name));
    memcpy(r->start, s_ident, sizeof(s_ident));
    r->cm = centreOfMass(car);
    if (ai == 0) {
        if (p->cars[car].owned) {
            r->booster = p->cars[car].value[0];
            r->reson = p->cars[car].value[1];
            r->tires = p->cars[car].value[2];
            r->paint = (p->cars[car].value[3] + 1) & 3;
        } else
            r->paint = 1;
        r->face = p->face;
        if (gsGetMode() != 0 && !g_modern.ghostFix) {
            playerPath(r, track, 0);                    /* (into r->path: moved into the ghost's record below) */
            memFree(r->path.file);
            memset(&r->path, 0, sizeof(r->path));
        }
    } else if (modTrackValid(track)) {
        /* (modern, 2026-12-10: a mod's added track in a Multicar ghost race) its records in
         * Saves\GhostRecords\Mods\<the track's id>\Car<car + 1>.scg: by the id, as the track's number changes with
         * the mods loaded; none at first (the ghosts without frames wait until the player's laps) */
        _snprintf(r->pathFile, sizeof(r->pathFile) - 1, "%s\\Mods\\%s\\Car%i.scg", savesGhostDir(), modTrackId(track),
                  car + 1);
    } else {
        _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
        sect[sizeof(sect) - 1] = 0;
        if (iniGetString(AI_INI, sect, "GhostPath", sizeof(sub), sub) < 0)
            return 0;
        ghostMigrate(sub);
        _snprintf(r->pathFile, sizeof(r->pathFile) - 1, "%s\\%s\\Track%i_Car%i.scg", savesGhostDir(), sub, track + 1,
                  car + 1);
    }
    lstrcpynA(r->saveFile, r->pathFile, sizeof(r->saveFile));      /* 0x4f1810: + 0x48 into car data + 0x4d4 */
    if (r->pathFile[0]) {
        if (ghostLoad(r->pathFile, &r->ghost, &loop, &paint)) {
            r->path.loop = loop;
            if (paint >= 0)
                r->paint = paint;                      /* 0x502840: 0x2073 for a car not the player's */
            ghostMirror(r);
            logLevel(5, "GHOST: %s: %i frames, %.2f s\n", r->pathFile, r->ghost.count, r->ghost.count > 0 ?
                     r->ghost.frames[(r->ghost.count - 1) * GHOST_FRAME_FLOATS] : 0.0f);
        } else
            logLevel(2, "File %s with profile not found\n", r->pathFile);
    }
    return 1;
}

typedef struct LODFIND {
    const char *name;
    R3DOBJ *found;
} LODFIND;

static int lodFindName(R3DOBJ *o, void *param)  /* 0x451460 */
{
    LODFIND *f = (LODFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, lodFindName, param);
}

static R3DOBJ *lodFind(R3DOBJ *root, const char *name)     /* 0x4513e0 */
{
    LODFIND f;
    f.name = name;
    f.found = NULL;
    if (root)
        lodFindName(root, &f);
    return f.found;
}

/* rebuild only (the RCCARSRE_LODLOG diagnostic): the environment mapped objects of a tree that are not hidden */
static int lodCountEnv(R3DOBJ *o, void *param)
{
    int n;
    R3DOBJ *c;
    (void)param;
    if (o->flags & 4)               /* a hidden object's tree is not drawn */
        return 0;
    n = (o->flags & R3DF_ENV) && o->nFaces > 0 ? 1 : 0;
    if ((c = o->child) != NULL)     /* (the children are a ring: 0x44f780) */
        do {
            n += lodCountEnv(c, NULL);
            c = c->next;
        } while (c && c != o->child);
    return n;
}

/* @ 0x4fce50 (the LOD part)  car data + 0xe714 = 3 and the instances of Car<model + 1>LOD1 .. 3 (0x48e710 in the
 * level's scene, 0x452300 without start values; their matrix is set at every draw). LOD1 alone gets the vertex
 * normals (0x4507e0, 0x448d50(1) / (5), 0x450b80), its body ENVIR_CAR_BODY_body (else ENVIR_CAR_BODY) the
 * strength EnvMapBody << 24 | 0xffffff in + 0x304, the lit flag 0x40000 on its tree (0x4516b0) and its buffers made
 * again (0x457960); LOD2 / LOD3 are drawn as they are. 0: a prototype or an instance is missing (the original then
 * fails the car's creation; the rebuild goes on with the main model in place of every LOD, see createCar). */
/* rebuild only (src\modern\placeholder.c): a car's placeholder turned half about y under its "Dummy-scale" node, so
 * the chase camera behind the car reads its front */
static void placeholderTurn(R3DINST *i)
{
    R3DOBJ *node = i && phIsProto(i->proto) && i->root ? i->root->child : NULL;
    if (!node)
        return;
    node->local[0] = -node->local[0], node->local[1] = -node->local[1], node->local[2] = -node->local[2];
    node->local[8] = -node->local[8], node->local[9] = -node->local[9], node->local[10] = -node->local[10];
    instMark(i, 0x144);
}

static int createLods(RACER *r)
{
    char name[0x34];
    int i;
    for (i = 1; i <= 3; i++) {
        R3DPROTO *p;
        R3DINST *li;
        modCarProtoName(r->modCar, r->car, i, name, sizeof(name));  /* ("Car%dLOD%d"; modern: an added car's) */
        /* (rebuild only: a LOD that exists nowhere gets the placeholder as wide as the car, placeholder.c) */
        if (!(p = gmLoadProtoPh(NULL, g_scene, name, r->inst ? r->inst->proto : NULL))) {
            logErr("Car: can't find proto for LOD");
            return 0;
        }
        if (!(li = instCreate(g_scene, p, NULL))) {
            logErr("Car: can't create instance of LOD");
            return 0;
        }
        r->lod[i - 1] = li;
        placeholderTurn(li);
        if (i == 1) {
            R3DOBJ *body;
            objAllocVertNormals(li->root, NULL);
            instUpdate(li, 1);
            instUpdate(li, 5);
            objCalcVertNormals(li->root, NULL);
            body = lodFind(li->root, "ENVIR_CAR_BODY_body");
            if (!body)
                body = lodFind(li->root, "ENVIR_CAR_BODY");
            if (body) {
                logLevel(5, "object with environment map to body for car %s (%s)\n", r->name, name);
                body->unk304 = (int)((unsigned)g_carEnvBody << 24 | 0xffffffu);
            } else
                logLevel(5, "CAR: %s (%s): can't find car object with environment map\n", r->name, name);
            objOrFlags(li->root, 0x40000);
            objSetDirty(li->root, 0xffffffffu);
        }
    }
    return 1;
}

/* the game object of a racer: an instance of Car<car + 1> with the racer's upgrades at its start */
static int createCar(RACER *r)
{
    char name[0x40];
    R3DPROTO *p;
    R3DOBJ *lodRoots[3];
    if (netLook(r)) {               /* (modern, 2026-12-04: a network racer's added car from its record's 'LOOK',
                                     * with the lobby's parts and paint; this machine without it: the game's car) */
        r->modCar = modCarForNet(gmRaceNetGetLook(r->ai), r->car);        r->netSkin = -1;
        if (gmRaceNetGetSkinId(r->ai)[0]) {     /* (2026-12-10: a registered skin by its id; a game car with it
                                                 * becomes its own look 0 .. 2, the paths a Quick race takes) */
            int look = r->modCar >= 0 ? r->modCar : r->car;
            r->netSkin = modSkinNetFind(look, gmRaceNetGetSkinId(r->ai));
            if (r->netSkin >= 0)
                r->modCar = look;
            logMsg("RACE: network racer %s: registered skin %s / %s -> %s", r->name, gmRaceNetGetSkinId(r->ai),
                   gmRaceNetGetSkinId(r->ai) + 40, r->netSkin >= 0 ? "here too" : "not here, its paint");
        }
        if (gmRaceNetGetLook(r->ai)[0])
            logMsg("RACE: network racer %s: added car %s -> %s", r->name, gmRaceNetGetLook(r->ai),
                   r->modCar >= 0 ? "its own model" : "not here, the game's car");
    } else {
        r->netSkin = -1;
        r->modCar = modCarForRacer(r->kind, r->car);    /* (modern added cars: the Quick race's choice, else -1) */
        if (r->modCar > 2 && r->kind == 0)  /* (Lua API 1.15: a look sold in the garage has its own parts and paint) */
            modGarageRacerParts(r->modCar, &r->booster, &r->reson, &r->tires, &r->paint);
    }
    modCarProtoName(r->modCar, r->car, 0, name, sizeof(name));  /* ("Car%i") */
    p = r->modCar >= 0 ? gmLoadProto(NULL, g_scene, name) : sceneFindProto(g_scene, name);
    if (!p && r->modCar >= 0) {
        logErr("CAR: the added car's model %s is missing: the game's own car", name);
        r->modCar = -1;
        modCarProtoName(-1, r->car, 0, name, sizeof(name));
        p = sceneFindProto(g_scene, name);
    }
    if (!p && phOn())               /* (rebuild only: a car model that exists nowhere gets the placeholder, as wide
                                     * as its LOD1 or another car; src\modern\placeholder.c) */
        p = gmLoadProtoPh(NULL, g_scene, name, phCarRef(r->car));
    r->inst = p ? instCreate(g_scene, p, NULL) : NULL;
    if (!r->inst) {
        logErr("gmCreateInstance(): gmfFindProtoName(%s) failed", name);
        return 0;
    }
    placeholderTurn(r->inst);
    objAllocVertNormals(r->inst->root, NULL);
    instUpdate(r->inst, 5);
    objCalcVertNormals(r->inst->root, NULL);
    {   /* 0x4fd30b: the main model lit (vertex normals in its buffers, flag 0x40000 on its tree, 0x4516b0) with
         * Video/VIDEO_Light, else the flag cleared (0x451700); its buffers made again (0x457960) */
        int v = 0;
        if (cfgGetInt("Video", "VIDEO_Light", &v) && v)
            objOrFlags(r->inst->root, 0x40000);
        else
            objClearFlags(r->inst->root, 0x40000);
        objSetDirty(r->inst->root, 0xffffffffu);
    }
    if (!createLods(r)) {           /* 0x4fce50: Car<n>LOD1 .. 3 */
        int k;
        for (k = 0; k < 3; k++)
            if (r->lod[k])
                instDestroy(g_scene, r->lod[k]);
        memset(r->lod, 0, sizeof(r->lod));
    }
    {   /* 0x503e60: the upgrades of LOD1 .. 3 (lod 0 .. 2: LOD2 / LOD3 show none), then of the main model */
        int k;
        for (k = 0; k < 3; k++)
            if (r->lod[k] && !carSetup(0, k, r->inst, r->lod[k], r->car, (unsigned)r->reson & 3,
                                       (unsigned)r->booster & 3, (unsigned)r->tires & 3, (unsigned)r->paint))
                logErr("CAR: carSetupUpgrades return FALSE");
        for (k = 0; k < 3; k++)
            lodRoots[k] = r->lod[k] ? r->lod[k]->root : NULL;
    }
    carSetup(0, -1, r->inst, r->inst, r->car, (unsigned)r->reson & 3, (unsigned)r->booster & 3,
             (unsigned)r->tires & 3, (unsigned)r->paint);
    modLook(r);                     /* (modern added cars: its own paint) */
    memcpy(r->inst->matrix, r->start, sizeof(r->start));
    instMark(r->inst, 0x144);
    instUpdate(r->inst, 5);
    objSetDirty(r->inst->root, 0xffffffffu);
    if (s_physOn) {                 /* 0x503e60: the wheels' nodes; 0x4f2910 starts with their rest state */
        carPoseCreate(&r->pose, r->inst, r->lod, r->car);
#ifdef RC_NATIVE_RENDER                 /* (native renderer DepthDirt, not in the original: ndirt.c) */
        ndirtRest(r->inst);
        ndirtRest(r->lod[0]), ndirtRest(r->lod[1]), ndirtRest(r->lod[2]);
#endif
        carPoseInit(&r->pose);
    }
    if ((r->kind == 0 || r->kind == 4) && s_physOn) {  /* the player's car (and a network car, mode 4): the
                                                         * physics settles it (0x4f2910) */
        r->phys.logged = r->kind == 0;  /* (the RCCARSRE_PHYSLOG diagnostic) */
        r->phys.mode = r->kind == 4 ? 4 : 0;
        carPhysUseProfile(modCarProfile(r->modCar));    /* (modern added cars: its own physics settings) */
        carPhysInit(&r->phys, r->inst, r->car, r->tires & 3, r->reson & 3, r->booster & 3,
                    r->path.count > 0 ? r->path.frames + 1 : NULL);
        memFree(r->path.file);          /* 0x4f2910 frees the path's frames after the start */
        memset(&r->path, 0, sizeof(r->path));
        {                               /* 0x4f2e5d: the camera snapped behind the settled car (the original: when
                                         * the car is the active one of player 1 / 2, 0x4870c0) */
            CARCAMIN in;
            if (camInput(r, &in))
                carCamReset(&r->cam, &in);
            r->resetsSeen = r->phys.resets;
        }
    } else if ((r->kind == 1 || r->kind == 3) && s_physOn) {  /* 0x4f2910 for an AI (mode 1; the demo race's mode 3
                                             * the same, with + 0x4c = 1) with a path: no settling, its state
                                             * after a 0.001 s path step (0x5039f0) with the velocities and momenta
                                             * 0 (+ 0x58e0 .. + 0x590c), saved as the start state (0x4f52f0). The
                                             * rebuild takes the path's first state for the 0.0001 m step (the
                                             * step's recorded controls come with the first frame of the race) */
        r->phys.mode = r->kind == 3 ? 3 : 1;    /* car data + 0x50 */
        int ok = carPhysSetup(&r->phys, r->inst, r->car, r->tires & 3, r->reson & 3, r->booster & 3);
        if (ok && r->kind == 3)
            r->phys.noHit = 1;          /* 0x4f2910: mode 3 -> + 0x4c = 1, so the car-car response (0x5349f0)
                                         * never takes a demo car off its path */
        if (ok && r->path.count > 0) {
            carPhysLoadState(&r->phys, r->path.frames + 1);
            memset(r->phys.rb.vel, 0, sizeof(r->phys.rb.vel));
            memset(r->phys.rb.omega, 0, sizeof(r->phys.rb.omega));
            memset(r->phys.rb.P, 0, sizeof(r->phys.rb.P));
            memset(r->phys.rb.L, 0, sizeof(r->phys.rb.L));
            carPhysSaveStart(&r->phys);     /* 0x4f52f0(car, car data + 0xa8) */
        }
    } else if (r->kind == 2 && s_physOn) {  /* 0x4f2910 for a ghost (mode 2): +0x4c = 1; without frames hidden; with
                                             * a path at its state after 0.001 s (0x5039f0) with the velocities and
                                             * momenta 0 (+ 0x58e0 .. + 0x590c) */
        r->phys.mode = 2;
        if (carPhysSetup(&r->phys, r->inst, r->car, r->tires & 3, r->reson & 3, r->booster & 3)) {
            if (r->ghost.frames && r->ghost.count > 0) {
                ghostFollow(r, 0.001f);
                memset(r->phys.rb.vel, 0, sizeof(r->phys.rb.vel));
                memset(r->phys.rb.omega, 0, sizeof(r->phys.rb.omega));
                memset(r->phys.rb.P, 0, sizeof(r->phys.rb.P));
                memset(r->phys.rb.L, 0, sizeof(r->phys.rb.L));
            }
            carPhysSaveStart(&r->phys);
        }
        if (!r->ghost.frames || r->ghost.count == 0)
            ghostHide(r, 1);
    }
    if (r->phys.inst)
    {
        /* the resonator end of the car's engine upgrade in the car's frame (0x50c250 keeps all four in car data
         * + 0xe454 + model * 0xb0; read by the exhaust's 0x50be30) */
        r->phys.exhOk = carSetupExhaust(r->inst, (unsigned)r->reson & 3, r->phys.exhPos, r->phys.exhDir);
        carPhysWaterCreate(&r->phys);   /* 0x4fd150 -> 0x5317c0: the water records */
        carSfxCreate(&r->phys, r->kind == 0);   /* 0x5317c0: the rest of the effects' record (interim: "a
                                                 * player's active car" is the player's racer) */
        carDirtSetup(&r->phys, r->paint, lodRoots);     /* the dirt pass's body objects and skins (0x5072a0,
                                                         * 0x50c100) */
    }
    r->coll.cls = CAR_CLASS;            /* the car as the collisions see it: obj + 0xec / + 0xe8 / + 0xf8 */
    r->coll.data = r;
    r->coll.matrix = r->inst->matrix;
    r->ant = antInit(r->inst, r->lod, r->car, r->phys.mode, r->kind == 0);     /* 0x4fd150 -> 0x4ff440 */
    carEnvSetup(&r->env, r->inst->root, lodRoots);  /* 0x5072a0: the bodies marked, the CarEnvMap strengths */
    if (s_lodLog) {                     /* rebuild only (RCCARSRE_LODLOG): the environment mapped objects per model */
        int k;
        for (k = 0; k < 3; k++)
            logLevel(5, "LOD: racer %i Car%iLOD%i: %s, %i environment mapped object(s)\n", r->index, r->car + 1,
                     k + 1, r->lod[k] ? "made" : "missing", lodRoots[k] ? lodCountEnv(lodRoots[k], NULL) : 0);
    }
    carShadowFindTextures();            /* the end of 0x5072a0: the shadow textures */
    r->obj = gmpCreateAddressParam(CAR_CLASS, gmpGetFreeNmb(CAR_CLASS), 8, NULL, r, NULL, -1);
    if (!r->obj) {
        logErr("gmCreateInstance(): gmpCreateAddress() failed");
        return 0;
    }
    r->phys.owner = r->obj;             /* (0x508770 asks 0x4873c0 for the view this car owns) */
    r->lmState = 0;                     /* car data + 0xe820 / + 0xe824 as 0x532160 leaves them without a view */
    r->lmValue = 1.0f;
    memset(r->lodView, 0, sizeof(r->lodView));  /* (the zeroed car data until the first 0x67) */
    r->ready = 1;                       /* car data + 0x10 = 1 (0x4fd150), the LOD choice of 0x501d20 runs */
    memset(&r->rc, 0, sizeof(r->rc));   /* the controller waits for the start (state 0, as after 0x4fcbd0) */
    r->rc.obj = r->obj;
    r->rc.matrix = r->inst->matrix;
    r->rc.flags = &r->inst->flags;      /* (obj + 4: the hidden flag 2 read by 0x4ea920 / 0x4eb4d0) */
    if (!r->name[0])                   /* (rebuild only: a racer left without a name, e.g. a missing string) */
        _snprintf(r->name, sizeof(r->name) - 1, "AI%i", r->ai);
    r->rc.name = r->name;
    r->rc.type = r->kind == 0 ? 0 : r->kind == 2 ? 2 : r->kind == 4 ? 4 : r->kind == 3 ? 3 : 1;   /* car data + 0x50 */
    netCarReset(&r->net);
    r->rc.index = r->index;
    r->rc.face = r->kind == 0 ? 0 : r->ai;      /* 0x4a5bbd / 0x4a55fc: the record's + 0x30 */
    mtxGetPos(r->inst->matrix, r->rc.lastPos);
    r->phys.race = &r->rc;
    if (!ghostSeeThrough(r))            /* (modern GhostAlpha: a see-through ghost is silent) */
        carSndCreate(r->index, r->kind == 0, &r->phys, r->modCar);     /* 0x4fd150 -> 0x509cc0: the car's sound channels */
    logLevel(5, "RACE: racer %i (%s) car %i paint %i at %.2f %.2f %.2f\n", r->index, r->kind ? "AI" : "player",
             r->car, r->paint, r->start[12], r->start[13], r->start[14]);
    return 1;
}

/* the lap time of an AI car's path (0x4f2340's key): the last frame's time less the time of the frame the path goes on
 * with (car data + 0x43b8); 0 without frames */
static float pathLapTime(const RACER *r)
{
    const CARPATH *cp = &r->path;
    if (!cp->frames || cp->count < 1)
        return 0.0f;
    return cp->frames[(cp->count - 1) * FRAME_FLOATS] - cp->frames[cp->loop * FRAME_FLOATS];
}

/* @ 0x4f2340 */
static int aiRankCmp(const void *a, const void *b)
{
    return pathLapTime(*(RACER *const *)a) > pathLapTime(*(RACER *const *)b) ? 1 : -1;
}

/* @ 0x4f2290  the AI cars (mode 1, at most 5) sorted by their path's lap time; car data + 0x4390 = the place, 0
 * the fastest (the AI emulation's ProbCheck / ProbAccum and the catch-up's spline by it) */
static void aiRanks(void)
{
    RACER *list[6];
    int n = 0, i;
    for (i = 0; i < s_count; i++)
        if (s_racers[i].phys.mode == 1)
            list[n++] = &s_racers[i];
    if (n < 1 || n >= 6)
        return;
    crtQsort(list, (size_t)n, sizeof(list[0]), aiRankCmp);      /* 0x54645f */
    for (i = 0; i < n; i++) {
        list[i]->phys.aiRank = i;
        logLevel(5, "RACE: AI rank %i: racer %i (%s), path lap %.2f s (0x4f2290)\n", i, list[i]->index,
                 list[i]->name, pathLapTime(list[i]));
    }
}

/* @ 0x4a5430 (the racers' part) */
int racersSetup(void)
{
    int mode = gsGetMode(), track = gsGetTrack(), n, i;
    if (!s_classDone) {             /* 0x4a37a0: gmpRegisterClass('$CAR', "Car", 0x4fc4e0, 0x32) */
        if (!gmpRegisterClass(CAR_CLASS, "Car", carProc, 0x32))
            return 0;
        s_classDone = 1;
        carSettingsLoad();              /* interim place of 0x4f7640 -> 0x4f78d0 */
        catchUpLoad();                  /* 0x4f7640 -> 0x4f7660 (interim place) */
        carLodLoadSettings();           /* 0x4f78d0 -> 0x4f9a50 (the LOD distances) */
        carShadowLoadSettings();        /* 0x4f78d0 -> 0x4f9c10 (the shadow sliders) */
        carLightLoadSettings();         /* 0x4f78d0 -> 0x4f9c10 (the CarLight sliders) */
        carEnvLoadSettings();           /* 0x4f78d0 -> 0x4f9c10 (the CarEnvMap sliders) */
        carDirtInitAll();               /* interim place of 0x531500 (the class's 0x69 -> 0x4fccb0): the dirt
                                         * textures (the original skips 0x532510 when a model has none) */
        carLmLoadSettings();            /* interim place of 0x531500 -> 0x532510 (car_lmshd) */
        collRegReset();                 /* interim place of 0x534e70 (GSYS 0x6d): the car's part of it */
        if (!collRegClass(CAR_CLASS, carSpheres) || !collRegPair(CAR_CLASS, CAR_CLASS, carCarPre, carCarHit))
            return 0;
        if (!stoneCollRegister() ||     /* the Stone class and stone-stone (0x5343b0), then car-stone */
            !collRegPair(CAR_CLASS, GMP_FOURCC('S', 'T', 'O', 'N'), carStonePre, carStoneHit))
            return 0;
        if (!peopleCollRegister())      /* the People class and car-people (0x533ae0 / 0x5344b0), src\game\people.c */
            return 0;
        carCamLoadSettings();           /* 0x4f78d0 -> 0x4f9f10 */
    }
    /* A previous take remains available through its results screen; a new race owns a new take. */
    {
        int k;
        for (k = 0; k < s_scriptRecCount; k++) {
            memFree(s_scriptRec[k].rec.frames);
            memFree(s_scriptRec[k].rec.table);
        }
        memset(s_scriptRec, 0, sizeof(s_scriptRec));
        s_scriptRecCount = s_scriptRecOn = s_scriptRecIncomplete = 0;
        s_scriptRecElapsed = 0.0f;
    }
    racersFree();
    carPhysLogOpen();                   /* (rebuild only: RCCARSRE_PHYSLOG) */
    s_lodLog = getenv("RCCARSRE_LODLOG") != NULL;  /* (rebuild only: the LOD diagnostic) */
    if (mode == 9 || mode == 10) {      /* 0x4a5430: two players (kind 0), no AI; 0x4a5a80's split screen part */
        if (!splitRacer(&s_racers[0], 0) || !splitRacer(&s_racers[1], 1))
            return 0;
        s_count = 2;
    } else if (mode == 7 || mode == 8) {    /* 0x4a5430: one racer per player, racer i = the start slot i */
        for (n = 0; n < gmRaceNetCount() && n < 6; n++)
            if (!netRacer(&s_racers[n], n)) {
                logErr("RACE: no player has the start slot %i", n);
                return 0;
            }
        s_count = n;
        if (s_count < 1)
            return 0;
        sparePathsLoad(track);          /* (rebuild only: the game modes' road graph) */
    } else if (mode == 6) {             /* 0x4a5430: the demo race, five cars of kind 3 (ai 1 .. 5), no player */
        s_count = 0;
        for (n = 1; n <= 5; n++)
            if (demoRacer(&s_racers[s_count], track, n))
                s_count++;
        if (s_count < 1)
            return 0;
    } else if (!playerRacer(&s_racers[0]))
        return 0;
    else
        s_count = 1;
    if (mode == 1 || mode == 4 || mode == 5)
        for (n = 1; n < 6 && s_count < 6 && s_count < modeMaxCars(); n++)   /* (modern game modes: maxCars) */
            if (aiRacer(&s_racers[s_count], track, n, mode))     /* 0x4a55ce: 0x4a9880(track, n, mode) */
                s_count++;
    if (mode == 2 || mode == 3)         /* 0x4a5430: mode 2 one ghost (ai 0), mode 3 three (ai 1 .. 3, the cars) */
        for (n = mode == 2 ? 0 : 1; n <= (mode == 2 ? 0 : 3); n++)
            if (ghostRacer(&s_racers[s_count], track, n))
                s_count++;
    for (i = 0; i < s_count; i++) {
        s_racers[i].index = i;
        if (!createCar(&s_racers[i]))
            return 0;
        if (mode == 7 || mode == 8) {   /* 0x4fd150: every car takes the network's car messages */
            gmNetRegister(0, 0x3f1, s_racers[i].obj);
            gmNetRegister(1, 0x3f2, s_racers[i].obj);
            gmNetRegister(2, 0x3f9, s_racers[i].obj);
        }
    }
    s_racers[0].ghostOf = -1;
    if ((g_gameFlags & 0xc0) && s_racers[0].kind == 0 && s_physOn)
        ghostLink(&s_racers[0]);        /* 0x4f2910 -> 0x4f1f40 (interim place: after every car) */
    aiRanks();                          /* 0x4f2290 (the original: from every car's physics reset 0x4f2910) */
    facesLoadSys();                     /* (interim place of 0x4e57d0) */
    {   /* the player's face into *DefaultPlayer (0x4e85b0 -> 0x4e5c00; interim place) */
        PLAYER *p = plrGetCurrent();
        faceSetPlayer(p && p->face ? p->face : faceDefault());
    }
    for (i = 0; i < s_count; i++)       /* 0x4a5764: an AI's face into *AIPlayer<n> (0x4e5c70(+ 0x30, + 0x40)) */
        if (s_racers[i].kind == 1 || s_racers[i].kind == 3)
            faceSetAI(s_racers[i].ai, s_racers[i].face);
        else if (s_racers[i].kind == 4 && s_racers[i].ai >= 1 && s_racers[i].ai <= 5)
            faceSetAI(s_racers[i].ai, faceDefault());   /* (a network racer: the results / cockpit read the face
                                                         * slot of its record index (+ 0x30, 0x4e5cf0); the original
                                                         * sends no face, so the default system face fills the slot,
                                                         * never a stale or empty one) */
    collRegClearObjects();              /* interim place of 0x533360 -> 0x533220 (the map's start) */
    for (i = 0; i < s_count; i++)
        if (!ghostSeeThrough(&s_racers[i]))     /* (modern GhostAlpha: no collisions at all for the ghost) */
            collRegAddObject(&s_racers[i].coll);
    logLevel(5, "RACE: %i racer(s), mode %i, track %i, difficulty %i\n", s_count, mode, track, gsGetValue());
    for (i = 0; i < s_count; i++) {     /* the collision's check: the ground nearest to each start */
        COLLHIT h;
        float c[3] = {s_racers[i].start[12], s_racers[i].start[13], s_racers[i].start[14]};
        if (collSphere(g_scene, c, 1.0f, COLLQ_NO_INST, 0.0f, 0.0f, 1, &h))
            logLevel(5, "RACE: racer %i: nearest face %s #%i at %.3f %.3f %.3f, %.3f away\n", i, h.obj->name, h.face,
                     h.point[0], h.point[1], h.point[2], h.dist);
        else
            logLevel(5, "RACE: racer %i: no face within 1 of the start\n", i);
    }
    /* 0x4a59a2 .. 0x4a59f6: a player's car is the player's active object (focus slot 8; in the split screen modes
     * 9 / 10 slot 8 + its index), an AI-driven racer 0 (kind 3) too; the level script's `SetFocus $Active` /
     * `CameraFollow $Active` (src\game\glex.c) take it from there (the view's owner, GMP_SET_FOCUS snaps the
     * camera) */
    for (i = 0; i < s_count; i++)
        if (s_racers[i].obj && (s_racers[i].kind == 0 || (s_racers[i].kind == 3 && i == 0)))
            gmpSetFocus(s_racers[i].obj, s_racers[i].kind == 0 && (mode == 9 || mode == 10) ? 8 + i : 8, NULL);
    return 1;
}

/* the instance of a racer's car address (the original's car addresses carry the instance as their user data,
 * +0xf8 its matrix; the rebuild's carry the RACER) */
R3DINST *racersInstOf(const GMPADDR *a)
{
    int i;
    for (i = 0; a && i < s_count; i++)
        if (s_racers[i].obj == a)
            return s_racers[i].inst;
    return NULL;
}

/* @ 0x4e99a0 / 0x4a51c0  the racers' game objects and instances */
void racersFree(void)
{
    int i;
    carSndFreeAll();                    /* 0x4fd4e0 -> 0x509e60: the cars' sound channels */
    collRegClearObjects();
    for (i = 0; i < s_count; i++) {
        if (s_racers[i].obj && (gsGetMode() == 7 || gsGetMode() == 8))
            gmNetUnregister(s_racers[i].obj);   /* (0x4fd4e0) */
        if (s_racers[i].obj)
            gmpDestroyAddressPtr(s_racers[i].obj);
        if (s_racers[i].ant) {          /* 0x4fff20; (rebuild: its instance goes here, not with the scene) */
            R3DINST *ai = s_racers[i].ant->inst;
            antFree(s_racers[i].ant);
            if (ai)
                instDestroy(g_scene, ai);
        }
        carSfxDestroy(&s_racers[i].phys);       /* 0x4fd4e0 -> 0x531ad0 */
        ghostSave(&s_racers[i]);                /* 0x4fd110 -> 0x4f1940: a Multicar ghost's record into its file */
        ghostRecFree(&s_racers[i].ghost);
        ghostRecFree(&s_racers[i].rec);
        if (s_racers[i].kind == 2)              /* (`path` only mirrored the ghost's record) */
            memset(&s_racers[i].path, 0, sizeof(s_racers[i].path));
        if (s_racers[i].inst)
            instDestroy(g_scene, s_racers[i].inst);
        {
            int k;
            for (k = 0; k < 3; k++)     /* car data + 0xe718: the LOD instances */
                if (s_racers[i].lod[k])
                    instDestroy(g_scene, s_racers[i].lod[k]);
        }
        if (s_racers[i].paths[0].file || s_racers[i].paths[1].file || s_racers[i].paths[2].file) {
            int k;                      /* an AI's: `path` is one of them */
            for (k = 0; k < 3; k++)
                memFree(s_racers[i].paths[k].file);
        } else
            memFree(s_racers[i].path.file);
        memset(&s_racers[i], 0, sizeof(s_racers[i]));
    }
    s_count = 0;
    s_running = 0;
    sparePathsFree();
    carPhysLogClose();
}

/* not in the original (the modern shadow map, src\modern\rtshadow.c): every car's 0x68 draw, for the casters'
 * pass of a view */
void racersCast(void *cam)
{
    racersCastExcept(cam, NULL);
}

/* not in the original (modern GhostAlpha): the see-through ghosts of the view, after its blended objects (called by
 * src\core\gmscene.c): each one's 0x68 draw twice, its depth only, then its colour blended with GhostAlpha where its
 * depth is the nearest (its own back parts do not show through), each pass with the blended parts it queued */
void racersDrawGhosts(void *cam)
{
    int i;
    if (!(g_modern.ghostAlpha < 1.0f))
        return;
    for (i = 0; i < s_count; i++) {
        RACER *r = &s_racers[i];
        if (r->kind != 2 || !r->obj || !r->inst || (r->inst->flags & 2))
            continue;
        s_ghostPass = 1;
        d8GhostMode(1, g_modern.ghostAlpha);
        gmpSendMsg(r->obj, 0x68, cam, NULL);
        rendFlushBlendedQueue();
        d8GhostMode(2, g_modern.ghostAlpha);
        gmpSendMsg(r->obj, 0x68, cam, NULL);
        rendFlushBlendedQueue();
        d8GhostMode(0, 1.0f);
        s_ghostPass = 0;
    }
}

/* the same without one car (the modern reflections, src\modern\reflect.c: the player's car is not in its own
 * cube) */
void racersCastExcept(void *cam, const RACECAR *skip)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_racers[i].obj && &s_racers[i].rc != skip)
        {
            s_casting = 1;
            gmpSendMsg(s_racers[i].obj, 0x68, cam, NULL);
            s_casting = 0;
        }
}

/* @ 0x4fcbd0  the car's race reset (message 0x27e): the timed reset off (+ 0x5724), the burst smoke stopped
 * (0x52d260, carSfxRaceReset -> burst.c), the seconds in water (+ 0x44cc) and the reset volume (+ 0xe814) cleared,
 * the dirt level 0, the controller waiting (state 0), the odometer (+ 0x5d38) and the hits (+ 0x5748) 0, the car put
 * back (0x508ca0(car, -1): after the race's own reset the racer is on lap 0, so 0x508d50 reloads the start state),
 * the Jump latch (+ 0x123a0) cleared, the booster's charge full (0x50b960), the twelve dwords at + 0x449c (the AI
 * emulation's timers, the rebuild's fields of them) and the 0x20 at + 0x235c (the network corrections) cleared. A
 * ghost (car data + 0x50 == 2) then runs 0x4f6b50. */
static void racerRaceReset(RACER *r)
{
    CARPHYS *c = &r->phys;
    c->timedResetOn = 0;
    c->waterTime = 0.0f;
    r->rc.inZone = 0;
    r->rc.lowSignal = 0;
    carSfxRaceReset(c);
    r->rc.state = 0;
    r->rc.odometer = 0.0f;
    r->rc.finishTime = 0.0f;            /* (rebuild only: the AI's roll-out timer, car data + 0x128) */
    c->hitCount = 0;
    carPhysResetReason("race");    /* (modern game modes: the cause) */
    carPhysResetToCheckpoint(c);
    c->jumpLatch = 0;
    c->boost.level = (float)boostMax(g_carEngine, carPhysProfile(c), c->booster);
    c->aiEmuPeople = c->aiEmuDog = c->aiEmuRoadcar = c->aiEmuGuard = 0.0f;  /* part of the 12 dwords at + 0x449c */
    memset(r->net.corr, 0, sizeof(r->net.corr));      /* the 0x20 dwords at + 0x235c */
    logLevel(5, "CAR: racer %i (%s) race reset (0x4fcbd0)\n", r->index, r->name);
    if (r->kind == 2)
        ghostReset(r);
}

/* the pause menu's "Reset to track" in a ghost race (0x4c7790 -> 0x4f6b50 on the player's active car); 0 when there
 * is none */
int racersGhostReset(int player)
{
    RACER *r = playerRacerOf(player);
    if (!r || !r->phys.inst)
        return 0;
    ghostReset(r);
    return 1;
}

/* the race screen is on: the cars' frames run from now; every controller waits for the start (state 0, as the
 * race reset 0x27e -> 0x4fcbd0 leaves it) until the broadcast 0x259 */
void racersStart(void)
{
    int i;
    s_running = 1;
    for (i = 0; i < s_count; i++) {
        s_racers[i].rc.state = 0;
        s_racers[i].rc.finishTime = 0.0f;
        s_racers[i].rc.odometer = 0.0f;
        s_racers[i].rc.inZone = 0;              /* 0x4fcbd0: + 0xe814, + 0x5724, + 0x44cc cleared */
        s_racers[i].rc.lowSignal = 0;
        s_racers[i].phys.timedResetOn = 0;
        s_racers[i].phys.waterTime = 0.0f;
        s_racers[i].phys.hitCount = 0;          /* + 0x5748 */
        carSfxRaceReset(&s_racers[i].phys);     /* the dirt level 0 */
    }
}

/* ---- what the race logic asks of the cars (racelogic.h) ---- */

int racersCarCount(void)
{
    return s_count;
}

RACECAR *racersCar(int i)
{
    return i >= 0 && i < s_count && s_racers[i].obj ? &s_racers[i].rc : NULL;
}

/* @ 0x4870c0  the active car of a player (the user data of focus slot 8 + player). Interim: taken from the racer
 * table as 0x4a5430 hands the slots out (player 0: racer 0; player 1: racer 1 in the split screen modes 9 / 10);
 * the level scripts' SetActive / SetActive2, which could move the slots, are not followed. */
RACECAR *racersPlayerCar(int player)
{
    RACER *r = playerRacerOf(player);
    return r ? &r->rc : NULL;
}

/* rebuild only (the developer mode, src\modern\devmode.c): the physics of a player's active car (0x4870c0), NULL
 * when there is none */
CARPHYS *racersPlayerPhys(int player)
{
    RACER *r = playerRacerOf(player);
    return r && r->phys.inst ? &r->phys : NULL;
}

/* the pause menu's "Reset to track" (0x4c7790): 0x4f6c60 on the active car of the player (0x4870c0(0)); 0 when
 * there is none */
int racersPlayerResetByHand(int player)
{
    RACER *r = playerRacerOf(player);
    if (!r || !r->phys.inst)
        return 0;
    carPhysResetByHand(&r->phys);
    return 1;
}

/* @ 0x4f3900  the booster's charge (car data + 0x5740) raised, at most to the full charge 0x50b960; the bonus
 * sum car data + 0x5744 raised */
void racersBoostAdd(RACECAR *car, float v)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (&s_racers[i].rc == car && s_racers[i].phys.inst) {
            CARPHYS *c = &s_racers[i].phys;
            float max = (float)boostMax(g_carEngine, carPhysProfile(c), c->booster);
            c->boost.level = v + c->boost.level;
            if (max < c->boost.level)
                c->boost.level = max;
            c->boostBonus = v + c->boostBonus;
        }
}

/* the car's hit messages of this frame: car data + 0x56e8 ("Hit!") and + 0x56ec ("Great hit!"), as the cockpit's
 * draw reads them (0x4b032f / 0x4b0342) */
void racersHitFlags(const RACECAR *car, int *hit, int *great)
{
    int i;
    *hit = *great = 0;
    for (i = 0; i < s_count; i++)
        if (&s_racers[i].rc == car) {
            *hit = s_racers[i].phys.msgHit;
            *great = s_racers[i].phys.msgGreatHit;
        }
}

/* @ 0x4f38d0  the car's counted hits (car data + 0x5748; the results table 0x4c48e0 asks for it) */
int racersHitCount(const RACECAR *car)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (&s_racers[i].rc == car)
            return s_racers[i].phys.hitCount;
    return 0;
}

/* the gauges' values of a car, as 0x4eb370 collects them: the speed 0x50b570 (km/h, from the body's velocity car
 * data + 0x58e0), the speed's mark 0x50b8b0 (ENGINE top speed x the resonator's factor), the booster's charge
 * (car data + 0x5740) and its maximum 0x50b960 */
void racersGauges(const RACECAR *car, float *speed, float *mark, float *charge, float *chargeMax)
{
    int i;
    *speed = *mark = *charge = *chargeMax = 0.0f;
    for (i = 0; i < s_count; i++)
        if (&s_racers[i].rc == car && s_racers[i].phys.inst) {
            const CARPHYS *c = &s_racers[i].phys;
            const CARENGINE *e = carEngine(carPhysProfile(c));
            *chargeMax = (float)boostMax(g_carEngine, carPhysProfile(c), c->booster);
            *charge = c->boost.level;
            *mark = (float)gaugeSpeedMark(e->speedBoostMax, e->reson[c->reson & 3]);
            *speed = (float)gaugeSpeedKmh(c->rb.vel);
        }
}

/* the player's keys (the original's '$CAR' message 0x6f, read only while the controller's state is 1 and the car's
 * type 0): the player's race map (0x14ab5c8: the layout of Input/Player1Layout or the RCCars.crs Player1 bindings,
 * 0x4e3280 / 0x4e4a10 / 0x4e5070) refreshed from the devices and copied into the controls, Boost, Left, Right, Forw,
 * Back, Jump, Brake, Reset = the actions 1 .. 8 (car data + 0x574c + 8 * action: the flags and the value, analogue
 * for a joystick's axis; src\core\gminput.c inpPlayerControls, 0x4fc823): the second player's map 0x14ab5cc when the
 * car holds focus slot 5 (2PLEntry's SetFocus2) and not slot 4, else the first player's 0x14ab5c8. */
static void playerKeys(RACER *r)
{
    CARPHYS *c = &r->phys;
    int map = r->obj && r->obj != gmpGetFocus(4) && r->obj == gmpGetFocus(5) ? 1 : 0;
    inpPlayerControls(map, c->ctrl);
    if ((gsGetMode() == 7 || gsGetMode() == 8) && getenv("RCCARSRE_NETDRIVE")) {
        /* rebuild only, a test aid (default off): RCCARSRE_NETDRIVE=1 holds Forw in a network race (no key input) */
        c->ctrl[CTRL_FORW].flags |= 1;
        c->ctrl[CTRL_FORW].value = 1.0f;
    }
    if (netChatTyping() && inpMapHasKeyboard(map))     /* (modern: the in-race chat line takes the keyboard) */
        memset(c->ctrl, 0, sizeof(c->ctrl));
    c->joySens = inpJoySens(racerPlayer(r) == 1);   /* 0x4f3220: Input/Joy1Sens for the car of 0x4870c0(0), Joy2Sens
                                                     * for 0x4870c0(1) */
}

/* the rest of 0x508cc0 after a car was put back (0x508d50, seen as phys.resets changing): a car that owns a view
 * snaps its camera (0x4873c0 -> 0x500910 with dt 2e6) and plays `cp_reset` (A_CP 0x25f); an AI car leaves its path
 * (0x4fdb40) and takes the nearest frame of the whole path (0x4fdb00), so it drives itself back; the racer's
 * progress snaps (0x4e9fd0); car data + 0x5d2c = the position */
static void afterReset(RACER *r)
{
    r->resetsSeen = r->phys.resets;
    logLevel(5, "CAR: racer %i put back (0x508cc0): %s\n", r->index,       /* rebuild only */
             viewFindByOwner(r->obj) ? "owns a view: camera snap and cp_reset (A_CP 0x25f)" : "owns no view: no sound");
    if (viewFindByOwner(r->obj)) {
        CARCAMIN in;
        if (camInput(r, &in))
            carCamFollow(&r->cam, &in, 2e6f);
        raceCpSound(0x25f);
    }
    if (r->kind == 1 && r->path.frames) {
        offStart(r);
        r->off.frame = offNearest(r, 0, r->path.count - 1, NULL, NULL);
        r->speed = 0.0f;
    }
    raceSnapProgress(&r->rc);
    mtxGetPos(r->inst->matrix, r->rc.lastPos);
    luaEvRespawn(r->index);             /* (modern Lua: the scripts' onRespawn) */
}

/* @ 0x508b80  the water: the time the car's origin, raised by 0.2, is under water (0x535240) counts, four times
 * as fast when it is more than 0.5 under; out of the water it restarts; after 2 s the car is put back (0x508cc0).
 * Then the chat line 0x4e89 "%s is trying to swim" (chat.c). (Interim: the water test is water.c's stand-in.) */
static void carWaterReset(RACER *r, float dt)
{
    CARPHYS *c = &r->phys;
    float p[3], h, t0 = c->waterTime;
    mtxGetPos(r->inst->matrix, p);
    p[1] = p[1] + 0.2f;
    if (!waterUnder(p, &h))
        c->waterTime = 0.0f;
    else {
        c->waterTime = dt + t0;
        if (h < -0.5f)
            c->waterTime = dt * 3.0f + dt + t0;
        if (t0 == 0.0f) {               /* (rebuild only: the log) */
            logLevel(5, "CAR: racer %i (%s) is in water at %.2f %.2f %.2f, %.2f under the surface (0x508b80)\n",
                     r->index, r->name, p[0], p[1], p[2], -h);
            luaEvWater(r->index);       /* (modern Lua: the scripts' onWater) */
        }
    }
    if (c->waterTime > 2.0f) {
        logLevel(5, "CAR: racer %i (%s) is trying to swim: water time %.2f, %.2f under -> reset (0x508cc0)\n",
                 r->index, r->name, c->waterTime, -h);
        c->waterTime = 0.0f;
        carPhysResetReason("water");    /* (modern game modes: the cause) */
        carPhysResetToCheckpoint(c);
        if (chatGate(c->mode, 1, 1))    /* 0x508c20: 0x4a4dc0(car, 1, 1) -> the chat line 0x4e89 */
            chatLine(1, 0x4e89, r->name);
    }
}

/* @ 0x508c50  the timed reset: while it is armed (car data + 0x5724) its time counts; after 2 s the car is put
 * back. (The setter of + 0x5724 is not traced, map section 10 point 6: here it is never armed.) */
static void carTimedReset(RACER *r, float dt)
{
    CARPHYS *c = &r->phys;
    if (c->timedResetOn > 0) {
        c->timedReset = dt + c->timedReset;
        if (c->timedReset > 2.0f) {
            c->timedResetOn = 0;
            c->timedReset = 0.0f;
            carPhysResetReason("timed");    /* (modern game modes: the cause) */
            carPhysResetToCheckpoint(c);
        }
    }
}

/* @ 0x509800  the `car_reset` volumes: a car inside one (0x481cd0) for longer than the volume's FilterTime is put
 * back (0x508ca0); while it is inside (car data + 0xe814) 0x4f6c90 brakes it and the cockpit shows "low signal".
 * Then the chat line 0x4e8b "%s is over the edge" (chat.c). */
static void carResetZone(RACER *r, float dt)
{
    RACECAR *rc = &r->rc;
    float p[3];
    int i;
    mtxGetPos(r->inst->matrix, p);
    rc->lowSignal = lowSignalAt(p);     /* (modern: the PS2 levels' LowSignalVol, the message only) */
    i = resetZoneAt(p);
    if (i == -1) {
        rc->inZone = 0;
        return;
    }
    if (!rc->inZone || i != rc->zoneIndex) {
        rc->inZone = 1;
        rc->zoneIndex = i;
        rc->zoneTime = 0.0f;
        logLevel(5, "CAR: racer %i (%s) entered reset volume %i (filter time %.2f) (0x509800)\n", r->index, r->name,
                 i, resetZoneFilterTime(i));
    } else {
        rc->zoneTime = dt + rc->zoneTime;
        if (resetZoneFilterTime(rc->zoneIndex) < rc->zoneTime) {
            rc->inZone = 0;
            logLevel(5, "CAR: racer %i (%s) is over the edge: %.2f s in reset volume %i -> reset (0x508ca0)\n",
                     r->index, r->name, rc->zoneTime, i);
            carPhysResetReason("zone");    /* (modern game modes: the cause) */
            carPhysResetToCheckpoint(&r->phys);
            if (chatGate(r->phys.mode, 1, 1))   /* 0x509882: the chat line 0x4e8b */
                chatLine(1, 0x4e8b, r->name);
        }
    }
}

/* @ 0x5082d0  a car (not of type 2 / 4) outside the level's collision box in x / z, or more than 0.1 under it, is
 * put back (0x508cc0) and nothing else is checked; otherwise the water (0x508b80), the timed reset (0x508c50) and
 * the `car_reset` volumes (0x509800). */
static void carZoneChecks(RACER *r, float dt)
{
    const COLLGRID *g = g_scene ? (const COLLGRID *)g_scene->coll : NULL;
    float p[3];
    if (!r->phys.inst)
        return;
    if (devNoclipOn() && r == playerRacerOf(0))
        return;                         /* (modern developer mode: the noclip flight is never put back) */
    if (g && r->phys.mode != 2 && r->phys.mode != 4) {     /* (0x5082e2: not for a ghost / network car) */
        mtxGetPos(r->inst->matrix, p);
        if (p[0] < g->min[0] || g->max[0] < p[0] || p[2] < g->min[2] || g->max[2] < p[2] ||
            p[1] < g->min[1] - 0.1f) {
            logErr("Car '%s' is out of collision bbox %f %f %f", r->name, (double)p[0], (double)p[1], (double)p[2]);
            carPhysResetReason("bounds");    /* (modern game modes: the cause) */
            carPhysResetToCheckpoint(&r->phys);
            return;
        }
    }
    carWaterReset(r, dt);
    carTimedReset(r, dt);
    carResetZone(r, dt);
}

/* @ 0x4f6c90  a car's frame before the steps: the way driven (not while finished), the level's bounds (0x5082d0),
 * the player's Reset action (0x4f6c60); a finished car (state 2) has its controls cleared and the brake held; a
 * finished AI car rolls out as a rigid body for 2 s (the brake after 0.5 s, the wheels straightened at 120 degrees
 * a second), then stands; not as the original, whose car stops being stepped after the 2 s whatever it does (it
 * could hang in the air or keep its speed in the standing body: dust, and a throw for who touches it): here the
 * roll-out also lasts until the car is at rest by the step's own rule (0x4f6780), and its momenta are cleared; a racing AI car off its path drives back (0x4fe360); the player's jump (0x4f3cf0) and
 * steering (0x4f2eb0); inside a `car_reset` volume (car data + 0xe814) or with the timed reset armed (+ 0x5724)
 * the controls are cleared and the brake held. 0x4f1aa0 / 0x4f1eb0 (the Hummer's wheels) run in the physics. */
static void carInputFrame(RACER *r, float dt)
{
    CARPHYS *c = &r->phys;
    float p[3];
    mtxGetPos(r->inst->matrix, p);
    if (r->rc.state != 2)
        r->rc.odometer = dist3(p, r->rc.lastPos) + r->rc.odometer;
    memcpy(r->rc.lastPos, p, 12);
    carZoneChecks(r, dt);
    if (r->kind == 0 && carPhysResetKey(c, dt))     /* + 0x44d0 += dt; Reset held 1 s after the last -> 0x4f6c60, */
        ghostReset(r);                              /* in a ghost race 0x4f6b50 */
    if (r->rc.state == 2) {
        memset(c->ctrl, 0, sizeof(c->ctrl));        /* the 20 dwords at + 0x574c */
        c->ctrl[CTRL_BRAKE].flags |= 1;
        c->ctrl[CTRL_BRAKE].value = 1.0f;
    }
    if (r->rc.inZone) {                 /* inside a `car_reset` volume: no controls, the brake */
        memset(c->ctrl, 0, sizeof(c->ctrl));
        c->ctrl[CTRL_BRAKE].flags |= 1;
        c->ctrl[CTRL_BRAKE].value = 1.0f;
    }
    if (c->timedResetOn) {              /* the timed reset is armed: the same */
        memset(c->ctrl, 0, sizeof(c->ctrl));
        c->ctrl[CTRL_BRAKE].flags |= 1;
        c->ctrl[CTRL_BRAKE].value = 1.0f;
    }
    if (r->kind == 1) {
        if (r->rc.state == 2) {
            r->rc.finishTime = dt + r->rc.finishTime;
            if (r->rc.finishTime >= 2.0f && (!r->off.free || carPhysAtRest(c))) {
                if (r->off.free) {      /* (not in the original: nothing stays in the body that is not stepped) */
                    memset(c->rb.P, 0, 12), memset(c->rb.vel, 0, 12);
                    memset(c->rb.L, 0, 12), memset(c->rb.omega, 0, 12);
                }
                r->off.free = 0;
                return;
            }
            memset(c->ctrl, 0, sizeof(c->ctrl));
            if (r->rc.finishTime > 0.5f) {
                c->ctrl[CTRL_BRAKE].flags |= 1;
                c->ctrl[CTRL_BRAKE].value = 1.0f;
            }
            c->steer = (float)moveTowards(c->steer, 0.0f, 120.0f, dt);
            r->off.free = 1;
            return;
        }
        if (!modeDrive(r, dt))          /* (modern game modes: the script's order, src\modern\modeai.c) */
            offFrame(r, dt);            /* 0x4fe360 */
    }
    if (r->kind == 0 && modeNoRespawn() && r->rc.state == 1)
        offRoof(r, dt);                 /* (modern game modes without respawns: the player's car on its side or roof
                                         * is set upright in place after 2 s, as an AI car is, 0x4fe480) */
    if (r->kind == 0 && modeFrozen(r->index)) {    /* (modern game modes: rc.mode.freeze holds the player's car) */
        memset(c->ctrl, 0, sizeof(c->ctrl));
        c->ctrl[CTRL_BRAKE].flags |= 1;
        c->ctrl[CTRL_BRAKE].value = 1.0f;
    }
    if (r->kind == 0) {
        carPhysJump(c, dt);             /* 0x4f3cf0 */
        carPhysSteer(c, dt);            /* 0x4f2eb0 */
    }
}

/* rebuild only (modern game modes, not in the original; src\modern\modeai.c): while a mode's order (chase / flee /
 * stop, or frozen) holds an AI car it runs as a rigid body off its path (as after a hit, 0x4fdb40) with the order's
 * controls (the stuck car's detour is modeai.c's) and the original's roof check (0x4fe480: upright in place); a car
 * stuck again and again is put back when the mode allows respawns. When the order ends the car drives back to the
 * nearest frame of its whole path (as after a reset, 0x4fdb00)
 * by the original's 0x4fe360. 0: no order. */
static int modeDriveOrder(RACER *r, float dt, int *reset)
{
    return modeAiDrive(r->index, &r->phys, r->inst->matrix, dt, reset);
}

static int modeDrive(RACER *r, float dt)
{
    CARPHYS *c = &r->phys;
    int reset = 0;
    if (!r->inst || !c->inst || !modeDriveOrder(r, dt, &reset)) {
        if (r->modeOwned && r->path.frames && r->inst && c->inst) {
            r->modeOwned = 0;
            offStart(r);
            r->off.frame = offNearest(r, 0, r->path.count - 1, NULL, NULL);
        }
        return 0;
    }
    if (!r->modeOwned || !r->off.free)
        offStart(r);
    r->modeOwned = 1;
    r->off.time = dt + r->off.time;
    if (reset == 2) {                   /* (hung up: set free in place, 0x508770) */
        carPhysPutBack(c);
        return 1;
    }
    if (reset) {
        carPhysResetReason("stuck");    /* (modern game modes: the cause) */
        carPhysResetToCheckpoint(c);
        return 1;
    }
    offRoof(r, dt);                     /* (set upright in place, 0x4fe480; the stuck car's detour is modeai.c's) */
    return 1;
}

/* @ 0x4f7460  a sub-step: the player's car and an AI car off its path take the physics step (0x4f5fc0); an AI car
 * on its path follows it only while it races (0x5039f0; a finished one stands once its roll-out is over);
 * then the antenna's step (0x4feb40) */
static void carSubStep(RACER *r, float dt)
{
    if (r->kind == 2) {                 /* 0x4f7460: a ghost follows its path while it runs (car data + 0x44) */
        if (r->ghostRun)
            ghostFollow(r, dt);
    } else if (r->kind == 0 || (r->off.free && r->phys.inst))
        carPhysStep(&r->phys, dt);
    else if (r->rc.state == 1)
        followPath(r, dt);
    if (r->ant)
        antStep(r->ant, r->inst, racerLod(r), r->kind == 0, dt);
}

/* @ 0x502c70  the own car's event byte for its network state (the same bits as a ghost frame's) */
static unsigned netEvents(const RACER *r)
{
    const CARPHYS *c = &r->phys;
    return ghostFrameFlags((int)c->ctrl[CTRL_FORW].flags, (int)c->ctrl[CTRL_BACK].flags, (int)c->ctrl[CTRL_JUMP].flags,
                           c->brake, c->boost.firing, (int)c->ctrl[CTRL_LEFT].flags, (int)c->ctrl[CTRL_RIGHT].flags);
}

/* rebuild only, a test aid (default off): RCCARSRE_PARKTEST="<finish s> <first ram s> <km/h>": the AI cars finish
 * that many seconds after GO; from the second time on the player's car is put 2 m behind (every second round: in
 * front of) the next finished AI car every 6 s and pushed into it at that speed. Every 0.25 s the log has the cars' places, speeds and dust counts. */
static void parkTest(float dt)
{
    static float t, logT, ramT, at, ram, kmh, top;
    static int state, next;
    RACER *p = playerRacerOf(0);
    int i, k;
    if (state < 0 || !p || !p->phys.inst)
        return;
    if (!state) {
        const char *e = getenv("RCCARSRE_PARKTEST");
        state = e && sscanf(e, "%f %f %f", &at, &ram, &kmh) == 3 ? 1 : -1;
        if (state < 0)
            return;
    }
    t += dt;
    if (state == 1 && t >= at) {
        logMsg("PARKTEST: %.2f s: %i AI cars finished", t, raceDevFinishAi());
        state = 2;
    }
    if (state == 2 && t >= ram && (ramT -= dt) <= 0.0f) {
        for (k = 0; k < s_count; k++) {
            RACER *r = &s_racers[next % s_count];
            float side = next++ / s_count & 1 ? -1.0f : 1.0f;
            if (r->kind == 1 && r->inst && r->phys.inst) {
                float yaw, pitch, pos[3], z[3];
                carPhysDevHeading(&r->phys, &yaw, &pitch);
                mtxGetPos(r->inst->matrix, pos);
                mtxGetAxisZ(r->inst->matrix, z);
                for (i = 0; i < 3; i++)
                    pos[i] -= side * 2.0f * z[i];
                pos[1] += 0.05f;
                carPhysDevPlace(&p->phys, pos, side < 0.0f ? yaw + 180.0f : yaw, side * pitch);
                carPhysDevPush(&p->phys, kmh);
                logMsg("PARKTEST: %.2f s: the player into racer %i at %.1f km/h (top speed since the last %.1f)", t,
                       r->index, kmh, top);
                top = 0.0f;
                break;
            }
        }
        ramT = 6.0f;
    }
    if (len3(p->phys.rb.vel) * 3.6f > top)
        top = len3(p->phys.rb.vel) * 3.6f;
    if (state == 2 && (logT += dt) >= 0.25f) {
        logT = 0.0f;
        for (i = 0; i < s_count; i++) {
            const RACER *r = &s_racers[i];
            const RBODY *b = &r->phys.rb;
            COLLHIT hit;
            int surf = r->phys.inst && carPhysWheelGround(&r->phys, 2, &hit) ? carPhysSurfaceAt(hit.obj, hit.face) : -1;
            logMsg("PARKTEST: %.2f racer %i kind %i state %i off %i ft %.2f at %.3f %.3f %.3f v %.2f km/h w %.2f dust %i surface %i",
                   t, r->index, r->kind, r->rc.state, r->off.free, r->rc.finishTime, b->pos[0], b->pos[1], b->pos[2],
                   len3(b->vel) * 3.6f, len3(b->omega), r->phys.sfx ? r->phys.sfx->dustMade : 0, surf);
        }
    }
}

/* @ 0x4f6fa0 / 0x4f7010 (the cars' frame, $CAR message 100)  nothing runs while the first car's controller waits
 * for the start (state 0; the original then only calls the network's 0x4f4b90). Otherwise for every car: the
 * timers and 0x4f6c90, the player's booster (0x4f3970, only in state 1); then for every car: the antenna's
 * pre-step (0x4fe760), a step of dt, or with dt >= 0.02 steps of 0.02 while more than 0.038 is left, then two
 * halves of the rest (0x4f7460); the wheels' spin once with the frame's dt while it races (0x4ef3f0).
 * After a car's steps its recording, when it records (car data + 0xe838: the ghost race, src\game\ghost.c).
 * (An AI's booster is followPath's, 0x5039f0 -> 0x4f3970.) Not rebuilt: 0x4f3b50, which is not an AI part but the
 * original -dev's F9 fly mode (0x147d594, toggled by 0x48c0c0 with VK_F9 under -dev): player 0's car is moved by
 * the input devices (0x482900 on 0x1490234), only its antenna steps and the physics step is skipped; the fly mode's
 * other parts (carcam.c 0x500bf0 / 0x5012f0, 0x4f6c90, burst.c 0x508400) are left out too, so the switch is never
 * on; and the debug recorder 0x4f3450. */
/* ---- Lua API 1.32: the script-controlled multi-racer CarProfiles / GhostRecords recorder ---- */
static SCRIPTREC *scriptRecForRacer(int index)
{
    int i;
    for (i = 0; i < s_scriptRecCount; i++)
        if (s_scriptRec[i].racerIndex == index)
            return &s_scriptRec[i];
    return NULL;
}

static int scriptRecGrowFrames(SCRIPTREC *r)
{
    int cap = r->frameCap ? r->frameCap * 2 : 512;
    float *p;
    if (cap > GHOST_CAPACITY)
        cap = GHOST_CAPACITY;
    if (cap <= r->frameCap)
        return 0;
    p = (float *)memRealloc(r->rec.frames, (size_t)cap * GHOST_FRAME_FLOATS * sizeof(float));
    if (!p)
        return 0;
    r->rec.frames = p;
    r->frameCap = cap;
    r->rec.count = cap;
    return 1;
}

static int scriptRecGrowTable(SCRIPTREC *r)
{
    int cap = r->tableCap ? r->tableCap * 2 : 64;
    float *p;
    if (cap > GHOST_CAPACITY)
        cap = GHOST_CAPACITY;
    if (cap <= r->tableCap)
        return 0;
    p = (float *)memRealloc(r->rec.table, (size_t)cap * 3 * sizeof(float));
    if (!p)
        return 0;
    r->rec.table = p;
    r->tableCap = cap;
    return 1;
}

static void scriptRecFrame(RACER *r, float dt)
{
    SCRIPTREC *take = scriptRecForRacer(r->index);
    CARPHYS *c = &r->phys;
    float state[32];
    unsigned hit[3], flags;
    int force;
    /* The first frame is captured immediately by racersScriptRecordStart(), including before GO (state 0). */
    if (!take || take->done || (r->rc.state != 0 && r->rc.state != 1 && r->rc.state != 2))
        return;
    if (take->rec.frame >= take->frameCap && !scriptRecGrowFrames(take)) {
        take->full = 1;
        take->done = 1;
        return;
    }
    if (c->hitLog.surface && take->rec.nTable >= take->tableCap && !scriptRecGrowTable(take)) {
        take->full = 1;
        hit[0] = 0;     /* keep the frame, but report that this contact was omitted */
    } else
        hit[0] = (unsigned)c->hitLog.surface;
    hit[1] = (unsigned)c->hitLog.hit;
    memcpy(&hit[2], &c->hitLog.speed, sizeof(hit[2]));
    carPhysSaveState(c, state);
    flags = ghostFrameFlags((int)c->ctrl[CTRL_FORW].flags, (int)c->ctrl[CTRL_BACK].flags,
                            (int)c->ctrl[CTRL_JUMP].flags, c->brake, c->boost.firing,
                            (int)c->ctrl[CTRL_LEFT].flags, (int)c->ctrl[CTRL_RIGHT].flags);
    force = r->rc.state == 2;  /* preserve the finish state even if the last 20 ms sample was just written */
    ghostRecordAdd(&take->rec, force, dt, state, flags, hit);
    if (force)
        take->done = 1;
}

int racersScriptRecordStart(void)
{
    int i;
    if (!s_running || s_count < 1 || s_scriptRecOn)
        return 0;
    for (i = 0; i < s_scriptRecCount; i++) {
        memFree(s_scriptRec[i].rec.frames);
        memFree(s_scriptRec[i].rec.table);
    }
    memset(s_scriptRec, 0, sizeof(s_scriptRec));
    s_scriptRecCount = 0;
    s_scriptRecIncomplete = 0;
    s_scriptRecElapsed = 0.0f;
    for (i = 0; i < s_count && s_scriptRecCount < 6; i++) {
        RACER *car = &s_racers[i];
        SCRIPTREC *take;
        if (!car->inst || !car->phys.inst) {
            s_scriptRecIncomplete = 1;
            continue;
        }
        take = &s_scriptRec[s_scriptRecCount];
        memset(take, 0, sizeof(*take));
        take->racerIndex = i;
        take->car = car->car;
        take->tires = car->tires;
        take->booster = car->booster;
        take->reson = car->reson;
        take->paint = car->paint;
        lstrcpynA(take->name, car->name, sizeof(take->name));
        if (car->modCar >= 0)
            modLookName(car->modCar, take->vehicle, sizeof(take->vehicle));
        if (!take->vehicle[0] && !carInfo(car->car, take->vehicle, NULL, NULL, NULL, NULL))
            _snprintf(take->vehicle, sizeof(take->vehicle) - 1, "Car%i", car->car + 1);
        take->vehicle[sizeof(take->vehicle) - 1] = 0;
        take->rec.frames = (float *)memAlloc((size_t)512 * GHOST_FRAME_FLOATS * sizeof(float));
        take->rec.table = (float *)memAlloc((size_t)64 * 3 * sizeof(float));
        if (!take->rec.frames || !take->rec.table) {
            memFree(take->rec.frames);
            memFree(take->rec.table);
            memset(take, 0, sizeof(*take));
            s_scriptRecIncomplete = 1;
            continue;
        }
        take->frameCap = 512;
        take->tableCap = 64;
        take->rec.count = take->frameCap;
        s_scriptRecCount++;
        scriptRecFrame(car, 0.0f);     /* preserve the actual start pose as CarProfile frame zero */
    }
    if (!s_scriptRecCount)
        return 0;
    if (s_scriptRecCount < s_count)
        s_scriptRecIncomplete = 1;
    s_scriptRecOn = 1;
    logLevel(2, "LUA: profile recorder started for %i racer(s)\n", s_scriptRecCount);
    return 1;
}

void racersScriptRecordStop(void)
{
    if (s_scriptRecOn)
        logLevel(2, "LUA: profile recorder stopped after %.2f s\n", (double)s_scriptRecElapsed);
    s_scriptRecOn = 0;
}

void racersScriptRecordStatus(int *active, float *seconds, int *cars, int *frames, int *full)
{
    int i, n = 0, f = 0, atLimit = s_scriptRecIncomplete;
    for (i = 0; i < s_scriptRecCount; i++) {
        n++;
        f += s_scriptRec[i].rec.frame;
        atLimit |= s_scriptRec[i].full;
    }
    if (active) *active = s_scriptRecOn;
    if (seconds) *seconds = s_scriptRecElapsed;
    if (cars) *cars = n;
    if (frames) *frames = f;
    if (full) *full = atLimit;
}

int racersScriptRecordCount(void)
{
    return s_scriptRecCount;
}

int racersScriptRecordInfo(int take, int *racerIndex, int *car, int *frames, float *seconds,
                           char *name, int size, char *vehicle, int vehicleSize)
{
    SCRIPTREC *r;
    if (take < 0 || take >= s_scriptRecCount)
        return 0;
    r = &s_scriptRec[take];
    if (racerIndex) *racerIndex = r->racerIndex;
    if (car) *car = r->car;
    if (frames) *frames = r->rec.frame;
    if (seconds) *seconds = r->rec.time;
    if (name && size > 0) lstrcpynA(name, r->name, size);
    if (vehicle && vehicleSize > 0) lstrcpynA(vehicle, r->vehicle, vehicleSize);
    return 1;
}

int racersScriptRecordWrite(int take)
{
    SCRIPTREC *r;
    GHOSTPARTS parts;
    int count, ok;
    if (take < 0 || take >= s_scriptRecCount)
        return 0;
    r = &s_scriptRec[take];
    count = r->rec.count;
    r->rec.count = r->rec.frame;
    parts.reson = r->reson;
    parts.booster = r->booster;
    parts.tires = r->tires;
    parts.paint = r->paint;
    ok = r->rec.frame > 0 && ghostWrite(&r->rec, 0, r->car, &parts);
    r->rec.count = count;
    return ok;
}

void racersFrame(float dt)
{
    int i, running = 0;
    if (!s_running || s_count < 1)
        return;
    if (s_racers[0].rc.state == 0) {
        for (i = 0; i < s_count; i++)   /* (the network modes: 0x4f4b90 still runs for the own car) */
            if (s_racers[i].kind == 0 && s_racers[i].phys.inst && (gsGetMode() == 7 || gsGetMode() == 8))
                netCarSend(&s_racers[i].net, &s_racers[i].phys, &s_racers[i].rc, netEvents(&s_racers[i]), dt);
        carSndFrame(0, dt);
        for (i = 0; i < s_count; i++)
            netCarClearFresh(&s_racers[i].net);
        plantsFrame(dt);                /* (modern: a converted level's plants sway before the start too) */
        periscopeFrame(dt);
        vanimFrame(dt);
        return;
    }
    for (i = 0; i < s_count; i++) {
        RACER *r = &s_racers[i];
        if (!r->inst || !r->phys.inst || (r->kind == 0 && !s_physOn))
            continue;
        if (r->phys.resets != r->resetsSeen)    /* (put back between two frames, as by "Race again": 0x508cc0 does its
                                                 * part at once, so an AI car leaves its path before it is stepped. Until
                                                 * 2026-12-29 that came after the step: at GO the cars jumped to where
                                                 * they had been on their paths) */
            afterReset(r);
        r->phys.hitTime = dt + r->phys.hitTime;     /* car data + 0x56f4 */
        r->phys.stoneTime = dt + r->phys.stoneTime; /* + 0x56f0 */
        r->phys.objTime = dt + r->phys.objTime;     /* + 0x56f8 */
        r->phys.godTime = dt + r->phys.godTime;     /* + 0x56fc (the Dog's "Great hit!") */
        r->phys.dogChatTime = dt + r->phys.dogChatTime;     /* + 0x5700 (the Dog's chat line) */
        r->phys.roadcarChatTime = dt + r->phys.roadcarChatTime;     /* + 0x5704 (the road car's chat line) */
        r->phys.msgGreatHit = 0;                    /* 0x4f7153: + 0x56ec, + 0x56e8 (and + 0x12c .. + 0x13c) */
        r->phys.msgHit = 0;
        if (r->kind == 0 && r->rc.state == 1)
            playerKeys(r);
        /* (modern air tricks, API 1.25, src\modern\airtrick.c): the local players' cars have their airtime's turns
         * followed; Jump held in the air spins them only while racing in a mode with airTricks */
        r->phys.trick.car = r->kind == 0 && racerPlayer(r) >= 0 && r->phys.mode == 0
                                ? (r->rc.state == 1 && modeAirTricks() ? 2 : 1) : 0;
        carInputFrame(r, dt);
        if (r->kind == 0 && r->rc.state == 1)       /* 0x4f3970's test of the controller's state */
            carPhysBoost(&r->phys, dt);
    }
    if (s_scriptRecOn) {
        int active = 0;
        for (i = 0; i < s_count; i++)
            if (s_racers[i].rc.state == 1) { active = 1; break; }
        if (active)
            s_scriptRecElapsed += dt;
    }
    for (i = 0; i < s_count; i++) {
        RACER *r = &s_racers[i];
        float rest = dt;
        if (!r->inst || !r->phys.inst || (r->kind == 0 && !s_physOn))
            continue;
        if (r->ant)
            antPreStep(r->ant, r->inst, racerLod(r), r->kind == 0,
                       (float)((double)len3(r->phys.rb.vel) * 3.6), r->lmValue);   /* 0x50b810 */
        if (r->phys.mode == 4) {        /* 0x4f7010: a network car is played out (0x4f4170), no physics steps */
            int ev;
            float m[16];
            netCarPlay(&r->net, &r->phys, &r->rc, dt, &ev);
            if (ev >= 0)
                frameControls(&r->phys, (unsigned)ev);  /* 0x502b30 */
            carPhysMatrix(&r->phys, m);
            memcpy(r->inst->matrix, m, sizeof(m));
            instMark(r->inst, 0x144);
            if (r->ant)
                antStep(r->ant, r->inst, racerLod(r), 0, dt);
        } else if (dt >= 0.02f) {
            for (; rest > 0.038f; rest -= 0.02f)
                carSubStep(r, 0.02f);
            carSubStep(r, rest * 0.5f);
            carSubStep(r, rest * 0.5f);
        } else
            carSubStep(r, dt);
        if (r->rc.state == 1)
            carPhysWheelSpin(&r->phys, dt);
        if (r->kind == 0 && (gsGetMode() == 7 || gsGetMode() == 8)) {  /* 0x4f4b90: the own car's state out */
            netCarSend(&r->net, &r->phys, &r->rc, netEvents(r), dt);
            netCarContactAge(&r->net, dt);
        }
        if (s_scriptRecOn)
            scriptRecFrame(r, dt);
        if (r->recOn && r->rec.time > -0.5f) {  /* 0x4f7383 .. 0x4f742e: the recording (0x502d00) with the frame's dt.
                                                 * (Its start at the player's own path, + 0x4388 with + 0x43b8, needs a
                                                 * recording time below -0.5, which nothing sets; the player's path is
                                                 * freed after its start anyway.) */
            float st[32];
            unsigned hit[3];
            const CARPHYS *c = &r->phys;
            carPhysSaveState(c, st);                                            /* 0x4f52f0 */
            hit[0] = (unsigned)c->hitLog.surface;                               /* car data + 0x4554 */
            hit[1] = (unsigned)c->hitLog.hit;
            memcpy(&hit[2], &c->hitLog.speed, 4);
            ghostRecordAdd(&r->rec, 0, dt, st, ghostFrameFlags((int)c->ctrl[CTRL_FORW].flags,
                           (int)c->ctrl[CTRL_BACK].flags, (int)c->ctrl[CTRL_JUMP].flags, c->brake, c->boost.firing,
                           (int)c->ctrl[CTRL_LEFT].flags, (int)c->ctrl[CTRL_RIGHT].flags), hit);
        }
        if (r->phys.resets != r->resetsSeen)
            afterReset(r);
        if (r->rc.state == 1)
            running |= 1 << i;
        if (r->kind == 0 && racerPlayer(r) >= 0 && g_modern.gamepad)   /* (modern) the pad's rumble and light bar:
                                                                         * player 1's pad, player 2's (split) */
            padRaceFeedback(modernPadSlot(racerPlayer(r)), &r->phys, &r->rc, dt);
        luaEvCarStep(r->index, r->phys.onGround, r->phys.boost.firing, dt);    /* (modern Lua: onBoost / onJump /
                                                                                 * onLand) */
        if (r->phys.trick.landed) {     /* (modern Lua API 1.25: onLanding, a local player's car while racing) */
            CARTRICK *t = &r->phys.trick;
            t->landed = 0;
            if (t->car && r->rc.state == 1 && t->landAir >= 0.3f) {
                logLevel(5, "CAR: racer %i landed after %.2f s: turns pitch %.2f roll %.2f yaw %.2f, up . y %.2f\n",
                         r->index, t->landAir, t->turns[0], t->turns[1], t->turns[2], t->landUp);
                luaEvLanding(r->index, t->landAir, t->turns, t->landUp);
            }
        }
        if (r->kind == 0) {
            static float logT;
            if ((logT += dt) >= 2.0f) {
                const RBODY *b = &r->phys.rb;
                logT = 0.0f;
                logLevel(5, "CAR: player at %.3f %.3f %.3f v %.4f w %.4f, s %.3f %.3f %.3f %.3f, %s%s\n",
                         b->pos[0], b->pos[1], b->pos[2],
                         sqrtf(b->vel[0] * b->vel[0] + b->vel[1] * b->vel[1] + b->vel[2] * b->vel[2]),
                         sqrtf(b->omega[0] * b->omega[0] + b->omega[1] * b->omega[1] + b->omega[2] * b->omega[2]),
                         r->phys.w[0].s, r->phys.w[1].s, r->phys.w[2].s, r->phys.w[3].s,
                         r->phys.onGround ? "on the ground" : "in the air", r->phys.brake ? ", braking" : "");
            }
        }
    }
    carSndFrame(running, dt);           /* 0x4fc57b / 0x4fca66: the cars' sounds (0x509ea0, then 0x50a160 per car) */
    /* the original: '$CAR' number 0's message 0x80 (after every car's message 100 and message 3), while its
     * controller state is not 0 */
    collRegFrame(dt);
    parkTest(dt);                       /* (rebuild only, a test aid: RCCARSRE_PARKTEST) */
    aiEmuFrame(dt);                     /* 'GAIE' 0x80 -> 0x4a12c0 (interim place of the broadcast 0x80) */
    for (i = 0; i < s_count; i++)       /* 0x4f6fa0: the fresh flags (car data + 0x7e0) cleared */
        netCarClearFresh(&s_racers[i].net);
    /* modern (not in the original): the plants of a converted level, src\modern\plants.c */
    for (i = 0; i < s_count; i++)
        if (s_racers[i].inst && s_racers[i].phys.inst)
            plantsCar(s_racers[i].phys.rb.pos, s_racers[i].phys.rb.vel);
    plantsFrame(dt);
    periscopeFrame(dt);                 /* (modern: the extension mod's PS2 periscopes, src\modern\periscope.c) */
    vanimFrame(dt);                     /* (modern: vertex frames of mods' models, src\modern\vanim.c) */
}

/* ---- what the level's other game objects ask of the cars (the People class, people.c) ---- */

/* the i-th car of the race (the original walks the scene's '$CAR' instances, 0x452520): its matrix (instance
 * + 0xf8), its mode (car data + 0x50), its velocity (car data + 0x58e0) and its collision object; 0: no such car */
int racerCar(int i, const float **matrix, int *mode, const float **vel, COLLOBJ **obj)
{
    RACER *r;
    if (i < 0 || i >= s_count || !s_racers[i].inst)
        return 0;
    r = &s_racers[i];
    if (matrix)
        *matrix = r->inst->matrix;
    if (mode)
        *mode = r->phys.mode;
    if (vel)
        *vel = r->phys.rb.vel;
    if (obj)
        *obj = &r->coll;
    return 1;
}

/* the car's '$CAR' address number (the game object's, as the network's car messages carry it) */
int racerNumber(COLLOBJ *car)
{
    RACER *r = car ? (RACER *)car->data : NULL;
    return r && r->obj ? r->obj->nmb : -1;
}

/* the car one of whose instances this is (its own, its LODs Car<n>LOD1 .. 3, its antenna's), NULL none */
COLLOBJ *racerOfInst(struct R3DINST *inst)
{
    int i, k;
    for (i = 0; inst && i < s_count; i++) {
        RACER *r = &s_racers[i];
        if (r->inst == inst || (r->ant && r->ant->inst == inst))
            return &r->coll;
        for (k = 0; k < 3; k++)
            if (r->lod[k] == inst)
                return &r->coll;
    }
    return NULL;
}

#ifdef RC_NATIVE_RENDER
/* (native renderer, nrain.c) the model of racer i a view draws */
struct R3DINST *racersDrawnInst(int i, int view)
{
    if (i < 0 || i >= s_count || view < 0 || view > 9 || !s_racers[i].inst)
        return NULL;
    return racerDrawn(&s_racers[i], s_racers[i].lodView[view]);
}

#endif
/* the car's scene instance */
struct R3DINST *racerInst(COLLOBJ *car)
{
    RACER *r = car ? (RACER *)car->data : NULL;
    return r ? r->inst : NULL;
}

/* the car of a '$CAR' address number (0x43e730('$CAR', nmb) -> the car), NULL none */
COLLOBJ *racerByNumber(int nmb)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_racers[i].obj && s_racers[i].obj->nmb == nmb)
            return &s_racers[i].coll;
    return NULL;
}

/* @ 0x4fd5b0  1 when a view sees the car: a network game's remote car (car data + 0x50 == 4) always; else its
 * place (instance + 0xf8's position) no farther than far_ from a view's camera and no more than angle degrees off
 * its direction (0x406ab0) */
int racerCarSeen(COLLOBJ *car, float far_, float angle)
{
    RACER *r = car ? (RACER *)car->data : NULL;
    float p[3];
    if (!r || !r->inst)
        return 0;
    if (r->phys.mode == 4)
        return 1;
    mtxGetPos(r->inst->matrix, p);
    return offSeen(p, far_, angle);
}

/* the physics of a car of the class-pair collisions (car data) */
CARPHYS *racerPhys(COLLOBJ *car)
{
    return &((RACER *)car->data)->phys;
}

/* the car object's name (obj + 0x14), as the chat lines print it */
const char *racerName(COLLOBJ *car)
{
    return ((RACER *)car->data)->name;
}

/* @ 0x4fdb40 for a response outside this file: the car leaves its path */
void racerOffPath(COLLOBJ *car)
{
    offStart((RACER *)car->data);
}

/* car data + 0x4398: the car is off its path (runs the rigid body step); read by the car-spider response 0x5348e0 */
int racerIsOffPath(COLLOBJ *car)
{
    return ((RACER *)car->data)->off.free;
}

/* rebuild only (modern Lua, src\modern\luamod.c rc.car; not in the original): racer i's kind (+0x00: 0 a player,
 * 1 an AI, 2 a ghost), its player (0 / 1 by 0x4870c0, -1 none), its gear (car data + 0x57f0) and its speed in km/h
 * (0x50b570 of the body's velocity, 0 without physics); 0 without the racer */
int racersScriptInfo(int i, int *kind, int *player, int *gear, float *kmh)
{
    RACER *r;
    if (i < 0 || i >= s_count || !s_racers[i].obj)
        return 0;
    r = &s_racers[i];
    *kind = r->kind;
    *player = racerPlayer(r);
    *gear = r->phys.inst ? r->phys.gear : 0;
    *kmh = r->phys.inst ? (float)gaugeSpeedKmh(r->phys.rb.vel) : 0.0f;
    return 1;
}

/* rebuild only (Lua rc.car().spin / rc.addSpin, API 1.9): racer i's angular velocity (world axes, rad/s), and a
 * change of it (its angular momentum with it); only a car with its own physics step, 0 otherwise */
int racersScriptSpin(int i, float *w, const float *add)
{
    RACER *r;
    float I[16], dL[3];
    w[0] = w[1] = w[2] = 0.0f;
    if (i < 0 || i >= s_count || !s_racers[i].obj)
        return 0;
    r = &s_racers[i];
    if (!r->phys.inst || r->phys.mode != 0 || r->phys.frozen)
        return 0;
    if (add) {
        rbInertiaWorld(&r->phys.rb, I);
        mat3MulVec(I, add, dL);
        r->phys.rb.L[0] += dL[0], r->phys.rb.L[1] += dL[1], r->phys.rb.L[2] += dL[2];
        r->phys.rb.omega[0] += add[0], r->phys.rb.omega[1] += add[1], r->phys.rb.omega[2] += add[2];
    }
    memcpy(w, r->phys.rb.omega, 12);
    return 1;
}

/* rebuild only (Lua rc.car().trick, API 1.25; src\modern\airtrick.c) */
int racersScriptTrick(int i, float *turns, int *active)
{
    const RACER *r;
    turns[0] = turns[1] = turns[2] = 0.0f;
    *active = 0;
    if (i < 0 || i >= s_count || !s_racers[i].obj)
        return 0;
    r = &s_racers[i];
    if (!r->phys.inst || !r->phys.trick.car)
        return 0;
    memcpy(turns, r->phys.trick.turns, 12);
    *active = r->phys.trick.inAir;
    return 1;
}

/* rebuild only (Lua rc.car().airTime / vy, API 1.8): the seconds since a wheel of racer i last touched and its
 * vertical speed; 0 for a car without its own physics step (an AI on its path) */
void racersScriptAir(int i, float *airTime, float *vy)
{
    RACER *r;
    *airTime = *vy = 0.0f;
    if (i < 0 || i >= s_count || !s_racers[i].obj)
        return;
    r = &s_racers[i];
    if (r->phys.inst && r->phys.mode == 0 && !r->phys.frozen) {
        *airTime = r->phys.noWheelTime;
        *vy = r->phys.rb.vel[1];
    }
}

/* rebuild only (modern game modes, src\modern\modeai.c's road graph; not in the original): racer i's recorded path
 * p (0 .. 2: an AI's <AI path>.dat, _2, _3; the player's racer has only its start path in `path`): its frames
 * (stride floats each, the position at + 1) and their count, 0 none */
int racersPathFrames(int i, int p, const float **frames, int *stride)
{
    const CARPATH *cp;
    if (i < 0 || i >= s_count || p < 0 || p > 2)
        return 0;
    cp = s_racers[i].paths[0].frames ? &s_racers[i].paths[p] : p == 0 ? &s_racers[i].path : NULL;
    if (!cp || !cp->frames || cp->count < 1 || s_racers[i].kind == 2)
        return 0;
    *frames = cp->frames;
    *stride = FRAME_FLOATS;
    return cp->count;
}

#ifdef RC_NATIVE_RENDER  /* (native renderer only, 2026-12-14, the user: "the main menu's background follows an AI race") */
/* ---- rebuild only (the 3D menu's background race, src\modern\menu3d.c; not in the original as such): a racer's
 * look and recorded path replayed without a race - no '$CAR' object, no physics, controls, sounds, race logic,
 * results or saves. The data and the playback are the demo race's (mode 6, 0x4a5430 / 0x4a9740: Demo<n>Ref and
 * Demo<n>Path of AIRace<track + 1>, the cars of kind 3 going on by time, 0x5035b0's time mode with the
 * coefficient 1 of 0x4fd630) or an AI racer's (AI<n>Ref / AI<n>Path, 0x4a9880's data; played by time as well, not
 * by 0x5039f0's distance with the catch-up). Interim: only the first path (<path>.dat; the _2 / _3 ones and their
 * choice 0x502de0 are not loaded); at the path's end the car goes on at the loop frame with a plain 1 s blend of
 * the state (position lerp, rotation slerp), not 0x4fdb80 / 0x503300's blend. ---- */
struct RACERSREPLAY {
    CARPATH path;
    float cm;                       /* the centre of mass height (0x4f12c0) */
    int car, paint;                 /* AIPlayer<ref> Car / Skin */
    char name[0x10];
    float from[32];                 /* the state the wrap blends from */
    float blend;                    /* seconds of the blend left */
    float last[3];                  /* the position a frame ago (the distance driven) */
    float dist;                     /* metres driven since the start */
};

/* source 0: the demo race's car n (1 .. 5), 1: AI racer n (1 .. 5) of the track; NULL: no such car or no path */
struct RACERSREPLAY *racersReplayLoad(int track, int source, int n)
{
    INIFILE *ini = modTrackAiIni(track, g_aiLayoutsIni);
    char sect[0x20], key[0x20], ref[0x20], file[0x110], full[MAX_PATH];
    int refNo = 0;
    struct RACERSREPLAY *r;
    float state[32];
    if (!ini)
        return NULL;
    _snprintf(sect, sizeof(sect), "AIRace%i", modTrackAiSect(track));
    sect[sizeof(sect) - 1] = 0;
    _snprintf(key, sizeof(key), source ? "AI%iRef" : "Demo%iRef", n);
    if (iniGetInt(ini, sect, key, &refNo) != 1)
        return NULL;
    if (!(r = (struct RACERSREPLAY *)memCalloc(1, sizeof(*r))))
        return NULL;
    if (refNo >= 1 && refNo <= 7)
        crsGetString(NULL, 0x9e33 + (unsigned)refNo, r->name, sizeof(r->name));
    _snprintf(ref, sizeof(ref), "AIPlayer%i", refNo);
    ref[sizeof(ref) - 1] = 0;
    _snprintf(key, sizeof(key), source ? "AI%iPath" : "Demo%iPath", n);
    if (iniGetInt(ini, ref, "Skin", &r->paint) != 1 || iniGetInt(ini, ref, "Car", &r->car) != 1 ||
        iniGetString(ini, sect, key, sizeof(file) - 8, file) < 0) {
        memFree(r);
        return NULL;
    }
    strcat(file, ".dat");
    if (!pathMake("CarProfiles", file, full) || !profileLoad(full, file, &r->path)) {
        logLevel(2, "Menu3d: race: the path %s of %s %i not found\n", file, source ? "AI racer" : "demo car", n);
        memFree(r);
        return NULL;
    }
    if (r->car < 0 || r->car > 2)
        r->car = 0;
    r->cm = centreOfMass(r->car);
    r->path.frame = 0;
    r->path.time = r->path.frames[0];
    pathState(&r->path, state);
    memcpy(r->last, state, sizeof(r->last));
    logLevel(5, "Menu3d: race: %s %i (%s, car %i, paint %i): %s, %i frames, %.1f s, loop frame %i\n",
             source ? "AI racer" : "demo car", n, r->name, r->car + 1, r->paint, file, r->path.count,
             (double)(r->path.frames[(r->path.count - 1) * FRAME_FLOATS] - r->path.frames[0]), r->path.loop);
    return r;
}

void racersReplayInfo(const struct RACERSREPLAY *r, int *car, int *paint, char *name, int size)
{
    *car = r->car;
    *paint = r->paint;
    if (name && size > 0)
        lstrcpynA(name, r->name, size);
}

/* back to the path's first frame, no blend */
void racersReplayRestart(struct RACERSREPLAY *r)
{
    float state[32];
    r->path.frame = 0;
    r->path.time = r->path.frames[0];
    r->blend = 0.0f;
    r->dist = 0.0f;
    pathState(&r->path, state);
    memcpy(r->last, state, sizeof(r->last));
}

/* dt seconds on (0x5035b0's time mode); the car's matrix (0x503010 -> 0x475030), its metres driven and its speed
 * in m/s. 1: the path ended this step (and went on at its loop frame, blending) */
int racersReplayStep(struct RACERSREPLAY *r, float dt, float *m, float *dist, float *speed)
{
    float state[32], d[3], v;
    int ended = 0, i;
    if (pathAdvanceTime(&r->path, 1.0f, dt)) {
        int lp = r->path.loop;
        pathState(&r->path, r->from);
        if (lp < 0 || lp > r->path.count - 1)
            lp = 0;
        r->path.frame = lp;
        r->path.time = r->path.frames[lp * FRAME_FLOATS];
        r->blend = 1.0f;
        ended = 1;
    }
    pathState(&r->path, state);
    if (r->blend > 0.0f) {
        float f = 1.0f - r->blend, q[4];
        for (i = 0; i < 3; i++)
            state[i] = r->from[i] + (state[i] - r->from[i]) * f;
        quatSlerp(r->from + 3, state + 3, f, q);
        memcpy(state + 3, q, sizeof(q));
        r->blend -= dt;
    }
    stateMatrix(state, r->cm, m);
    for (i = 0; i < 3; i++)
        d[i] = state[i] - r->last[i];
    v = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (v < 5.0f)                       /* (a jump of the path is not driven) */
        r->dist += v;
    memcpy(r->last, state, sizeof(r->last));
    *dist = r->dist;
    *speed = dt > 1e-6f && v < 5.0f ? v / dt : 0.0f;
    return ended;
}

/* the recorded position `ahead` seconds on from the car's time (the path's last frame at most; no wrap) */
void racersReplayPeek(const struct RACERSREPLAY *r, float ahead, float *pos)
{
    const float *fr = r->path.frames;
    float t = r->path.time + ahead;
    int i = r->path.frame;
    while (i < r->path.count - 1 && fr[i * FRAME_FLOATS] < t)
        i++;
    memcpy(pos, fr + i * FRAME_FLOATS + 1, 3 * sizeof(float));
}

void racersReplayFree(struct RACERSREPLAY *r)
{
    if (!r)
        return;
    if (r->path.file)
        memFree(r->path.file);
    memFree(r);
}
#endif
