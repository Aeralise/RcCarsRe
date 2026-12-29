/* A racer turned into another RC car while it drives (modern, not in the original game; Lua API 1.4 rc.setCar,
 * include\luamode.h). The new look is an instance of the game's own car model Car<n> (0 Overkill, 1 Buggy,
 * 2 Warhammer) with the racer's upgrades (resonator, booster, tyres) and the chosen paint (carSetup 0x50bcd0: the
 * car_askin<n><paint> / car_bskin skins), made once per racer and drawn by the car's '$CAR' 0x68 in place of its own
 * model (racers.c hook), with the car's matrix and its wheels / suspension posed from the physics (carpose.c
 * 0x504070). With physics on (the default) the car also takes that model's physics profile (carphys.c
 * carPhysChangeModel: the model's CDT / springs / tyres / engine / steering profile, its wheels and its body), so a
 * Warhammer drives as a Warhammer; its motion goes on. rc.setCar(car, nil) gives the racer its own model and
 * profile again; leaving the race or "Race again" does the same.
 * Interim (look only): the new model is always the main model (no LOD1 .. 3), without the environment map, the car
 * light, the dirt layer and the antenna (the car's own antenna is not drawn either); the car keeps its own sounds,
 * effects and tyre traces, which the original makes once per car at its creation (0x509cc0, 0x5317c0). */
#include <windows.h>
#include <math.h>
#include <string.h>
#include "rc_base.h"
#include "gm.h"
#include "mem.h"
#include "mod.h"
#include "rend.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "carphys.h"
#include "carpose.h"
#include "carsetup.h"
#include "collreg.h"
#include "racers.h"
#include "luamode.h"

typedef struct MODEVIS {
    R3DINST *inst;                  /* NULL: the car's own model */
    R3DSCENE *scene;                /* the scene it was made in */
    int model, paint;               /* 0 .. 2, 0 .. 3 */
    int physics;                    /* the physics profile was changed too */
    int ownModel;                   /* the racer's own model (its physics profile before the change) */
    CARPOSE *pose;
} MODEVIS;

static MODEVIS s_vis[MODE_CARS];
static const char *const s_names[3] = {"Overkill", "Buggy", "Warhammer"};

/* a model's name ("Overkill", "Buggy", "Warhammer" or "Hummer", "Car1" .. "Car3"; any case) as 0 .. 2, -1 none */
int modeCarModelIndex(const char *name)
{
    int i;
    if (!name)
        return -1;
    for (i = 0; i < 3; i++)
        if (!_stricmp(name, s_names[i]))
            return i;
    if (!_stricmp(name, "Hummer"))
        return 2;
    if (!_strnicmp(name, "Car", 3) && name[3] >= '1' && name[3] <= '3' && !name[4])
        return name[3] - '1';
    return -1;
}

static CARPHYS *physOf(int car, R3DINST **inst)
{
    COLLOBJ *obj = NULL;
    if (!racerCar(car, NULL, NULL, NULL, &obj) || !obj)
        return NULL;
    if (inst)
        *inst = racerInst(obj);
    return racerPhys(obj);
}

static void forget(int car, int restore)
{
    MODEVIS *v = &s_vis[car];
    if (v->inst && v->scene == g_scene) {
        R3DINST *own = NULL;
        CARPHYS *c = physOf(car, &own);
        if (restore && v->physics && c && own && c->inst)
            carPhysChangeModel(c, own, v->ownModel);   /* (the own instance at the car's matrix: its profile) */
        instDestroy(g_scene, v->inst);
    }
    memFree(v->pose);
    memset(v, 0, sizeof(*v));
}

void modeCarResetAll(void)
{
    int i;
    for (i = 0; i < MODE_CARS; i++)
        forget(i, 1);
}

const char *modeCarModel(int car)
{
    return car >= 0 && car < MODE_CARS && s_vis[car].inst ? s_names[s_vis[car].model] : "";
}

int modeCarPaint(int car)
{
    return car >= 0 && car < MODE_CARS && s_vis[car].inst ? s_vis[car].paint : -1;
}

int modeCarSet(int car, int model, int paint, int physics)
{
    MODEVIS *v;
    R3DPROTO *p;
    R3DINST *own = NULL;
    CARPHYS *c;
    char name[0x10];
    int v8 = 0, ownModel;
    if (car < 0 || car >= MODE_CARS || !g_scene || !(c = physOf(car, &own)) || !own)
        return 0;
    v = &s_vis[car];
    if (v->inst && v->scene != g_scene)
        memset(v, 0, sizeof(*v));                   /* (the old scene went with its instances) */
    ownModel = v->inst ? v->ownModel : c->model;
    forget(car, 1);
    if (model < 0) {
        logLevel(5, "Game modes: racer %i is its own car again\n", car);
        return 1;
    }
    if (model > 2 || paint < 0 || paint > 3)
        return 0;
    _snprintf(name, sizeof(name), "Car%i", model + 1);
    name[sizeof(name) - 1] = 0;
    if (!(p = sceneFindProto(g_scene, name)) && modGetDBRoot())
        p = gmLoadProto(modGetDBRoot(), g_scene, name);
    if (!p || !(v->inst = instCreate(g_scene, p, NULL))) {
        logErr("Game modes: rc.setCar: no model %s", name);
        memset(v, 0, sizeof(*v));
        return 0;
    }
    v->scene = g_scene;
    v->model = model;
    v->paint = paint;
    v->ownModel = ownModel;
    objAllocVertNormals(v->inst->root, NULL);   /* (lit as createCar lights the main model) */
    instUpdate(v->inst, 5);
    objCalcVertNormals(v->inst->root, NULL);
    if (cfgGetInt("Video", "VIDEO_Light", &v8) && v8)
        objOrFlags(v->inst->root, 0x40000);
    else
        objClearFlags(v->inst->root, 0x40000);
    carSetup(0, -1, v->inst, v->inst, model, (unsigned)c->reson & 3, (unsigned)c->booster & 3, (unsigned)c->tyres & 3,
             (unsigned)paint);
    memcpy(v->inst->matrix, own->matrix, sizeof(own->matrix));
    instMark(v->inst, 0x144);
    instUpdate(v->inst, 5);
    objSetDirty(v->inst->root, 0xffffffffu);
    if ((v->pose = (CARPOSE *)memCalloc(1, sizeof(CARPOSE))) != NULL) {
        carPoseCreate(v->pose, v->inst, NULL, model);
        carPoseInit(v->pose);
    }
    if (physics && model != c->model)
        v->physics = carPhysChangeModel(c, v->inst, model);
    logMsg("Game modes: racer %i drives as %s, paint %i%s", car, s_names[model], paint + 1,
           v->physics ? ", with its physics profile" : physics ? "" : " (look only)");
    return 1;
}

/* the wheels need nothing a frame: the pose follows the physics at the draw */
void modeCarFrame(float dt)
{
    (void)dt;
}

int modeCarDraw(int car, R3DINST *carInst, int casting)
{
    MODEVIS *v;
    CARPHYS *c;
    (void)casting;
    if (car < 0 || car >= MODE_CARS || !carInst)
        return 0;
    v = &s_vis[car];
    if (!v->inst)
        return 0;
    if (v->scene != g_scene) {
        memFree(v->pose);
        memset(v, 0, sizeof(*v));
        return 0;
    }
    if (v->pose && (c = physOf(car, NULL)) != NULL && c->nWheels > 0)
        carPoseApply(v->pose, c, -1);           /* (0x504070 for the main model) */
    instSetMatrix(v->inst, carInst->matrix, MTX_SET);
    rendInstDraw(v->inst, NULL);
    return 1;
}
