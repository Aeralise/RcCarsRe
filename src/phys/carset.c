/* The cars' physics settings (0x4f78d0): Settings\MAX_IMPULSE, CDT<n> (0x4f8570) and Springs<n> (0x4f9320). The
 * sliders (1 .. 100) map linearly onto the ranges below; a value below 1 gives the low end, above 100 the high
 * end. The other tables of 0x4f78d0 live with their users: engine / tires / resistance / booster here (0x4f7b10,
 * 0x4f8010, 0x4f8110, 0x4f91f0), the AI coefficients racers.c (0x4f7660), the camera carcam.c (0x4f9f10), the
 * stones' shapes stone.c (0x4fa8d0, 0x4fab30, 0x4fae20, 0x4fb1c0, 0x4fa760, 0x4fa450), the environment map
 * carenv.c (0x4f9a50, 0x4f9c10). Left out: NoiseParams 0x4f79b0 (its two values, 0x14c5240 / 0x14c5244, are read by
 * nothing) and Particles 0x4fa2d0 (IsWork is read but 0x14c5250 always set 0; CarSpeed matters only when it is not
 * 0, see carphys.c engine). The tail's Settings\XXX momentFloorBackABS (the roll-over recovery's torque) is read. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmscript.h"
#include "settings.h"
#include <math.h>
#include "splfile.h"
#include "carset.h"

CARCDT g_carCdt[CAR_PROFILES];
CARSPRINGS g_carSprings[CAR_PROFILES];
float g_maxImpAng, g_maxImpLinear, g_coeffPeople;
float g_momentFloorBackABS;

/* the slider of key in section, mapped from 1 .. 100 onto lo .. hi (the original's lines: (v - 1) * step + lo) */
static float slider(const char *sect, const char *key, float lo, float hi, float step)
{
    int v = 0;
    float f;
    setGetInt(sect, key, &v);
    f = (float)v;
    if (f < 1.0f)
        return lo;
    if (f > 100.0f)
        return hi;
    return (f - 1.0f) * step + lo;
}

/* 0x40ba70 (lo, hi, 1, 100, v): the same through the general mapping */
static float sliderMap(const char *sect, const char *key, float lo, float hi)
{
    int v = 0;
    float f;
    setGetInt(sect, key, &v);
    f = (float)v;
    if (f < 1.0f)
        return lo;
    if (f > 100.0f)
        return hi;
    return (float)(((double)f - 1.0) * ((double)hi - lo) / 99.0 + lo);
}

/* @ 0x4f8570 */
static void cdtLoad(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        CARCDT *c = &g_carCdt[i];
        char s[0x34];
        float r, k;
        sprintf(s, "CDT%d", i + 1);
        c->nWheels = i == 2 ? 6 : 4;
        r = slider(s, "CdtRadWheel", 0.01f, 0.1f, 0.0009090909f);
        c->wheelRad[0] = c->wheelRad[1] = r;
        k = slider(s, "coeffRadBackWheels", 1.0f, 2.0f, 0.01010101f) * c->wheelRad[0];
        c->wheelRad[2] = c->wheelRad[3] = c->wheelRad[4] = c->wheelRad[5] = k;
        c->bodyRad[0] = slider(s, "CdtRadUp", 0.1f, 3.0f, 0.02929293f) * 0.1f;
        c->bodyPos[0][0] = slider(s, "CdtDeltaX", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->bodyPos[0][1] = slider(s, "CdtDeltaY", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->bodyPos[0][2] = slider(s, "CdtDeltaZ", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->centralZ[0] = slider(s, "CdtDeltaZ_CENTRAL", -3.0f, 3.0f, 0.060606062f) * 0.1f;      /* [0x20] */
        c->bodyRad[1] = slider(s, "CdtRadUp2", 0.1f, 3.0f, 0.02929293f) * 0.1f;
        c->bodyPos[1][0] = slider(s, "CdtDeltaX2", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->bodyPos[1][1] = slider(s, "CdtDeltaY2", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->bodyPos[1][2] = slider(s, "CdtDeltaZ2", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->unk8c[0] = slider(s, "CdtDeltaZ_CENTRAL2", -3.0f, 3.0f, 0.060606062f) * 0.1f;     /* [0x23] */
        c->bodyRad[2] = slider(s, "CdtRadUp3", 0.1f, 3.0f, 0.02929293f) * 0.1f;
        c->bodyPos[2][0] = slider(s, "CdtDeltaX3", -3.0f, 3.0f, 0.060606062f) * 0.1f;
        c->bodyPos[2][1] = sliderMap(s, "CdtDeltaY3", -3.0f, 3.0f) * 0.1f;
        c->bodyPos[2][2] = sliderMap(s, "CdtDeltaZ3", -3.0f, 3.0f) * 0.1f;
        c->unk8c[3] = sliderMap(s, "CdtDeltaZ_CENTRAL3", -3.0f, 3.0f) * 0.1f;                 /* [0x26] */
        c->bodyRad[3] = sliderMap(s, "CdtRadUp4", 0.1f, 3.0f) * 0.1f;
        c->bodyPos[3][0] = sliderMap(s, "CdtDeltaX4", -3.0f, 3.0f) * 0.1f;
        c->bodyPos[3][1] = sliderMap(s, "CdtDeltaY4", -3.0f, 3.0f) * 0.1f;
        c->bodyPos[3][2] = sliderMap(s, "CdtDeltaZ4", -3.0f, 3.0f) * 0.1f;
        {
            int v = 0;
            float f;
            setGetInt(s, "CenterMassOY", &v);           /* 0x4f9180 (0, 0.2, 1, 100) */
            f = (float)v;
            c->centreMass = f < 1.0f ? 0.0f : f > 100.0f ? 0.2f : (float)(((double)f - 1.0) * 0.2 / 99.0);
        }
        setGetFloat(s, "shiftRoofBaseLefter", &c->roofLeft);
        setGetFloat(s, "shiftRoofBaseRighter", &c->roofRight);
    }
}

/* @ 0x4f9320 */
static void springsLoad(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        CARSPRINGS *p = &g_carSprings[i];
        char s[0x34];
        sprintf(s, "Springs%d", i + 1);
        p->length = slider(s, "length", 0.01f, 0.5f, 0.0049494947f);
        p->lenMin = p->length * slider(s, "lenMin", 0.1f, 0.9f, 0.0080808075f);
        p->lenMax = p->length * slider(s, "lenMax", 1.1f, 2.0f, 0.009090909f);
        p->kPos = (p->length - p->lenMin) * slider(s, "kPos", 0.1f, 0.9f, 0.0080808075f);
        p->kSpeed = slider(s, "kSpeed", 1.0f, 10.0f, 0.09090909f);
        p->dx = sliderMap(s, "dx", 0.0f, 1.0f);
        p->touchPoint = sliderMap(s, "touchPoint", 0.0f, 1.0f);
        p->dz = sliderMap(s, "dz", 0.0f, 1.0f);
        p->coeffMomentOX = sliderMap(s, "coeffMomentOX", 0.5f, 2.0f);
        p->coeffMomentOZ = sliderMap(s, "coeffMomentOZ", 1.0f, 3.0f);
        p->lenAxe = sliderMap(s, "lenAxe", 0.05f, 0.2f);
        p->angleUpMax = sliderMap(s, "angleProcUpMax", 0.0f, 90.0f);
        {
            int v = 0;
            float f;
            setGetInt(s, "angleProcDownMax", &v);       /* 0x4f9180 */
            f = (float)v;
            p->angleDownMax = f < 1.0f ? 0.0f : f > 100.0f ? 90.0f : (float)(((double)f - 1.0) * 90.0 / 99.0);
        }
    }
}

CARTYRES g_carTyres[CAR_PROFILES];
CARRESIST g_carResist[CAR_PROFILES];

/* a 1 .. 100 slider with the original's clamp: below 1 lo, above top hi, else (v - 1) * step + lo */
static float sliderTop(const char *sect, const char *key, float top, float lo, float hi, float step)
{
    int v = 0;
    float f;
    setGetInt(sect, key, &v);
    f = (float)v;
    if (f < 1.0f)
        return lo;
    if (f > top)
        return hi;
    return (f - 1.0f) * step + lo;
}

/* @ 0x4f8110  Tires<n> and UPGRADES.ini [TIRES] */
static void tyresLoad(void)
{
    static const char *const keys[3] = {"OverkillUpgrades", "BuggyUpgrades", "HummerUpgrades"};
    INIFILE *ini;
    int i;
    for (i = 0; i < 3; i++) {
        CARTYRES *t = &g_carTyres[i];
        char s[0x34];
        sprintf(s, "Tires%d", i + 1);
        t->front = sliderTop(s, "CoeffFrontTires", 10.0f, 0.1f, 1.0f, 0.1f);
        t->rear = t->rearNow = sliderTop(s, "CoeffRearTires", 10.0f, 0.1f, 1.0f, 0.1f);
        t->angleDriftOn = sliderTop(s, "angleDriftOn", 45.0f, 1.0f, 45.0f, 1.0f);
        t->speedDriftOn = sliderTop(s, "speedDriftOn", 50.0f, 1.0f, 50.0f, 1.0f);
        {
            int v = 0;
            float f;
            setGetInt(s, "coeffDriftRear", &v);
            f = (float)v;
            t->coeffDriftRear = f < 1.0f ? 1.0f : f > 100.0f ? 0.1f : 1.0f - (f - 1.0f) * 0.009090909f;
        }
        t->coeffDeepSand = sliderTop(s, "coeffDeepSand", 100.0f, 0.0f, 1.0f, 0.01010101f);
        t->coeffWater = sliderTop(s, "coeffWater", 100.0f, 0.0f, 1.0f, 0.01010101f);
        setGetFloat(s, "SpeedAngMaxREL", &t->speedAngMaxRel);
    }
    ini = gmcFindScript("UPGRADES.ini");         /* 0x4875a0 (the scripts' table, gmscript.c) */
    for (i = 0; ini && i < 3; i++)
        if (iniGetFloats(ini, "TIRES", keys[i], 4, g_carTyres[i].upgrade) == -1)
            break;
}

/* @ 0x4f91f0  RESISTANCE<n> */
static void resistLoad(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        char s[0x34];
        sprintf(s, "RESISTANCE%d", i + 1);
        g_carResist[i].bearings = sliderTop(s, "coeffFrictionBearings", 100.0f, 0.0f, 10.0f, 0.1010101f);
        g_carResist[i].air = sliderTop(s, "coeffAirResistance", 100.0f, 0.0f, 0.1f, 0.001010101f);
    }
}

CARENGINE g_carEngine[CAR_PROFILES];
CARSTEER g_carSteer[CAR_PROFILES];

/* @ 0x4f7b10  ENGINE<n>, UPGRADES.ini [RESONATORS] / [BOOSTERS], the engine curves */
static void engineLoad(void)
{
    static const char *const cars[3] = {"OVERKILL", "BUGGY", "HUMMER"};
    static const char *const keys[3] = {"OverkillUpgrades", "BuggyUpgrades", "HummerUpgrades"};
    char name[0x34];
    INIFILE *ini;
    int i;
    for (i = 0; i < 3; i++) {
        CARENGINE *e = &g_carEngine[i];
        char s[0x34];
        sprintf(s, "ENGINE%d", i + 1);
        e->boostSpeedUp = sliderTop(s, "boostSpeedUp", 100.0f, 0.1f, 1.5f, 0.014141414f);
        e->boostSpeedDown = sliderTop(s, "boostSpeedDown", 100.0f, 1.0f, 10.0f, 0.09090909f);
        e->speedBaseMax = sliderTop(s, "speedBaseMax", 100.0f, 1.0f, 100.0f, 1.0f) + 0.1f;
        e->speedBoostMax = sliderTop(s, "speedBoostMax", 100.0f, 1.0f, 100.0f, 1.0f) + 0.1f;
        e->boostRatio = fabsf(e->speedBaseMax) <= 1e-6f ? 1.0f : e->speedBoostMax / e->speedBaseMax;
    }
    ini = gmcFindScript("UPGRADES.ini");         /* 0x4875a0 (the scripts' table, gmscript.c) */
    for (i = 0; ini && i < 3; i++) {
        _snprintf(name, sizeof(name), "%s_SPL_OY", keys[i]);
        if (iniGetFloats(ini, "RESONATORS", keys[i], 4, g_carEngine[i].reson) == -1 ||
            iniGetFloats(ini, "RESONATORS", name, 4, g_carEngine[i].resonOy) == -1 ||
            iniGetFloats(ini, "BOOSTERS", keys[i], 4, g_carEngine[i].booster) == -1)
            return;
    }
    for (i = 0; i < 3; i++) {
        g_carEngine[i].curve = splFind(cars[i]);
        _snprintf(name, sizeof(name), "%s_RESTRICT", cars[i]);
        g_carEngine[i].restrict_ = splFind(name);
        if (g_carEngine[i].curve && g_carEngine[i].curve->spline)
            logLevel(5, "carset: %s curve type %#x, %i keys, at 0 / 10 / 30: %.3f %.3f %.3f\n", cars[i],
                     g_carEngine[i].curve->spline->type, g_carEngine[i].curve->spline->count,
                     splEval(g_carEngine[i].curve->spline, 0.0f, NULL), splEval(g_carEngine[i].curve->spline, 10.0f, NULL),
                     splEval(g_carEngine[i].curve->spline, 30.0f, NULL));
    }
}

/* @ 0x4f8010  STEERING<n> angleSteer, the steering<n> curves */
static void steerLoad(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        char s[0x34];
        sprintf(s, "STEERING%d", i + 1);
        g_carSteer[i].angleSteer = sliderTop(s, "angleSteer", 100.0f, 0.0f, 100.0f, 1.010101f);
        sprintf(s, "steering%d", i + 1);
        g_carSteer[i].curve = splFind(s);
    }
}

const CARENGINE *carEngine(int model)
{
    return &g_carEngine[model >= 0 && model < CAR_PROFILES ? model : 0];
}

const CARSTEER *carSteer(int model)
{
    return &g_carSteer[model >= 0 && model < CAR_PROFILES ? model : 0];
}

CARTYRES *carTyres(int model)
{
    return &g_carTyres[model >= 0 && model < CAR_PROFILES ? model : 0];
}

const CARTYRES *carTyresC(int model)
{
    return carTyres(model);
}

const CARRESIST *carResist(int model)
{
    return &g_carResist[model >= 0 && model < CAR_PROFILES ? model : 0];
}

/* @ 0x4f78d0 (the parts rebuilt) */
void carSettingsLoad(void)
{
    int i;
    setGetFloat("MAX_IMPULSE", "maxImpAng", &g_maxImpAng);
    setGetFloat("MAX_IMPULSE", "maxImpLinear", &g_maxImpLinear);
    setGetFloat("MAX_IMPULSE", "coeffPeople", &g_coeffPeople);
    engineLoad();
    steerLoad();
    tyresLoad();
    cdtLoad();
    springsLoad();
    resistLoad();
    /* (0x4f7660 is in racers.c, 0x4f9c10 in carshadow.c and carenv.c) the tail of 0x4f78d0:
     * 0x404950(3, "XXX", "momentFloorBackABS", 0x14c54c4),
     * a float slider (Settings\XXX.ini: 30 of 1 .. 100 over 0.01 .. 1 -> 0.30) */
    setGetFloat("XXX", "momentFloorBackABS", &g_momentFloorBackABS);
    for (i = 0; i < 3; i++)
        logLevel(5, "carset: model %i: engine %.1f / %.1f km/h, curve %s, restrict %s, resonators %.2f %.2f %.2f %.2f "
                    "(force %.2f %.2f %.2f %.2f); steering %.1f, curve %s\n", i, g_carEngine[i].speedBaseMax,
                 g_carEngine[i].speedBoostMax, g_carEngine[i].curve ? "yes" : "no",
                 g_carEngine[i].restrict_ ? "yes" : "no", g_carEngine[i].reson[0], g_carEngine[i].reson[1],
                 g_carEngine[i].reson[2], g_carEngine[i].reson[3], g_carEngine[i].resonOy[0],
                 g_carEngine[i].resonOy[1], g_carEngine[i].resonOy[2], g_carEngine[i].resonOy[3],
                 g_carSteer[i].angleSteer, g_carSteer[i].curve ? "yes" : "no");
    for (i = 0; i < 3; i++)
        logLevel(5, "carset: model %i: tyres front %.2f rear %.2f drift %.0f deg / %.0f x %.3f, sand %.3f water %.3f, "
                    "upgrades %.2f %.2f %.2f %.2f; resistance bearings %.3f air %.5f\n", i, g_carTyres[i].front,
                 g_carTyres[i].rear, g_carTyres[i].angleDriftOn, g_carTyres[i].speedDriftOn,
                 g_carTyres[i].coeffDriftRear, g_carTyres[i].coeffDeepSand, g_carTyres[i].coeffWater,
                 g_carTyres[i].upgrade[0], g_carTyres[i].upgrade[1], g_carTyres[i].upgrade[2],
                 g_carTyres[i].upgrade[3], g_carResist[i].bearings, g_carResist[i].air);
    for (i = 0; i < 3; i++)
        logLevel(5, "carset: model %i: %i wheels r %.4f / %.4f, body r %.3f %.3f %.3f, centre of mass %.4f; "
                    "springs length %.3f (%.3f .. %.3f) kPos %.4f kSpeed %.2f\n", i, g_carCdt[i].nWheels,
                 g_carCdt[i].wheelRad[0], g_carCdt[i].wheelRad[2], g_carCdt[i].bodyRad[0], g_carCdt[i].bodyRad[1],
                 g_carCdt[i].bodyRad[2], g_carCdt[i].centreMass, g_carSprings[i].length, g_carSprings[i].lenMin,
                 g_carSprings[i].lenMax, g_carSprings[i].kPos, g_carSprings[i].kSpeed);
    logLevel(5, "carset: max impulse angular %.3f linear %.3f, people %.3f; momentFloorBackABS %.3f\n", g_maxImpAng,
             g_maxImpLinear, g_coeffPeople, g_momentFloorBackABS);
}

const CARCDT *carCdt(int model)
{
    return &g_carCdt[model >= 0 && model < CAR_PROFILES ? model : 0];
}

const CARSPRINGS *carSprings(int model)
{
    return &g_carSprings[model >= 0 && model < CAR_PROFILES ? model : 0];
}

/* ---- rebuild only (modern added cars): the profiles of the mods' cars ---- */

CARJET g_carJet[CAR_PROFILES];

const CARJET *carJet(int model)
{
    return &g_carJet[model >= 0 && model < CAR_PROFILES ? model : 0];
}

int carProfileCopy(int p, int base)
{
    if (base < 0 || base > 2 || p < 3 || p >= CAR_PROFILES)
        return 0;
    memset(&g_carJet[p], 0, sizeof(CARJET));
    g_carJet[p].coeffSand = g_carJet[p].coeffGrass = 1.0f;
    g_carJet[p].leverLen = 1.0f;
    g_carJet[p].stabYawSpeed = 180.0f;
    g_carEngine[p] = g_carEngine[base];
    g_carSteer[p] = g_carSteer[base];
    g_carTyres[p] = g_carTyres[base];
    g_carResist[p] = g_carResist[base];
    g_carCdt[p] = g_carCdt[base];
    g_carSprings[p] = g_carSprings[base];
    return 1;
}

/* a value of a profile by its name (the engine's own units, not the 1 .. 100 sliders); index: the element of the
 * lists (wheelRad 0 .. 5, bodyRad 0 .. 3, bodyPos 0 .. 11 = sphere * 3 + axis, the upgrade lists 0 .. 3) */
int carProfileSet(int p, const char *key, int index, float v)
{
    CARENGINE *e;
    CARTYRES *t;
    CARSPRINGS *sp;
    CARCDT *c;
    int mul;
    if (p < 3 || p >= CAR_PROFILES || !key)
        return 0;
    mul = key[0] == '*';            /* "*name": a factor on the value there (the base car's) */
    if (mul)
        key++;
    e = &g_carEngine[p], t = &g_carTyres[p], sp = &g_carSprings[p], c = &g_carCdt[p];
#define V(field) (mul ? (field) * v : v)
#define F(name, field) if (!strcmp(key, name)) { field = V(field); return 1; }
#define A(name, field, n) if (!strcmp(key, name)) { if (index < 0 || index >= (n)) return 0; field[index] = V(field[index]); return 1; }
    F("boostSpeedUp", e->boostSpeedUp)
    F("boostSpeedDown", e->boostSpeedDown)
    if (!strcmp(key, "speedBaseMax") || !strcmp(key, "speedBoostMax")) {
        if (key[5] == 'B' && key[6] == 'a')
            e->speedBaseMax = V(e->speedBaseMax);
        else
            e->speedBoostMax = V(e->speedBoostMax);
        e->boostRatio = e->speedBaseMax > 1e-6f ? e->speedBoostMax / e->speedBaseMax : 1.0f;
        return 1;
    }
    A("boosters", e->booster, 4)
    A("resonators", e->reson, 4)
    A("resonatorsForce", e->resonOy, 4)
    F("angleSteer", g_carSteer[p].angleSteer)
    F("tyresFront", t->front)
    if (!strcmp(key, "tyresRear")) { t->rear = t->rearNow = V(t->rear); return 1; }
    F("angleDriftOn", t->angleDriftOn)
    F("speedDriftOn", t->speedDriftOn)
    F("coeffDriftRear", t->coeffDriftRear)
    F("coeffDeepSand", t->coeffDeepSand)
    F("coeffWater", t->coeffWater)
    F("speedAngMaxRel", t->speedAngMaxRel)
    A("tyreUpgrades", t->upgrade, 4)
    F("frictionBearings", g_carResist[p].bearings)
    F("airResistance", g_carResist[p].air)
    F("springLength", sp->length)
    F("springLenMin", sp->lenMin)
    F("springLenMax", sp->lenMax)
    F("springKPos", sp->kPos)
    F("springKSpeed", sp->kSpeed)
    F("springDx", sp->dx)
    F("springTouchPoint", sp->touchPoint)
    F("springDz", sp->dz)
    F("coeffMomentOX", sp->coeffMomentOX)
    F("coeffMomentOZ", sp->coeffMomentOZ)
    F("lenAxe", sp->lenAxe)
    F("angleUpMax", sp->angleUpMax)
    F("angleDownMax", sp->angleDownMax)
    A("wheelRad", c->wheelRad, 6)
    A("bodyRad", c->bodyRad, 4)
    if (!strcmp(key, "bodyPos")) {
        if (index < 0 || index >= 12)
            return 0;
        c->bodyPos[index / 3][index % 3] = V(c->bodyPos[index / 3][index % 3]);
        return 1;
    }
    F("centreMass", c->centreMass)
    if (!strncmp(key, "jet", 3)) {  /* the jet drive: any of its values switches it on */
        CARJET *j = &g_carJet[p];
        j->on = 1;
        F("jetForceForward", j->forceForw)
        F("jetForceRotate", j->forceRotate)
        F("jetLeverLen", j->leverLen)
        F("jetMaxYawImpulse", j->maxYImp)
        F("jetStabYawSpeed", j->stabYawSpeed)
        F("jetStabRollSpeed", j->stabRollSpeed)
        F("jetStabRollAngle", j->stabRollAngle)
        F("jetPitchDecayTime", j->pitchDecay)
        F("jetSideDecayTime", j->pitchDecay)
        A("jetGravitySpeed", j->gravSpeed, 6)
        A("jetGravity", j->grav, 6)
        F("jetRotateMinSpeed", j->rotateMinSpeed)
        F("jetCoeffSand", j->coeffSand)
        F("jetCoeffGrass", j->coeffGrass)
    }
#undef F
#undef A
#undef V
    return 0;
}
