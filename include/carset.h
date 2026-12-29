/* The cars' physics settings (0x4f78d0 and its loaders, src\phys\carset.c): per car model (0 Overkill, 1 Buggy,
 * 2 Hummer) the collision shape (CDT<n>) and the springs (Springs<n>), and the impulse limits (MAX_IMPULSE). */
#ifndef CARSET_H
#define CARSET_H

typedef struct CARCDT {             /* 0x14c5640 + model * 0xb4 (0x4f75e0) */
    int nWheels;                    /* [0x00] 4, the Hummer 6 */
    float wheelRad[6];              /* [0x01] front 2 (CdtRadWheel), the others x coeffRadBackWheels */
    float unk1c[4];
    float bodyRad[4];               /* [0x0b] +0x2c CdtRadUp .. CdtRadUp4 (x 0.1): the body's spheres */
    float unk3c[3];                 /* [0x0f] +0x3c (0x4ef7f0: the front wheels' x shift) */
    float bodyPos[4][3];            /* [0x12] +0x48 CdtDeltaX/Y/Z .. 4 (x 0.1): their centres in the car frame */
    float unk78[2];
    float centralZ[3];              /* [0x20] +0x80 CdtDeltaZ_CENTRAL .. 3 (with gaps, see carset.c) */
    float unk8c[7];                 /* [0x23] CENTRAL2, [0x26] CENTRAL3 */
    float centreMass;               /* [0x2a] +0xa8 CenterMassOY 1 .. 100 -> 0 .. 0.2 */
    float roofLeft, roofRight;      /* [0x2b] +0xac shiftRoofBaseLefter / Righter */
} CARCDT;


typedef struct CARSPRINGS {         /* 0x14c5598 + model * 0x38 (0x4f7610) */
    float coeffMomentOX;            /* [0] 0.5 .. 2 */
    float coeffMomentOZ;            /* [1] 1 .. 3 */
    float length;                   /* [2] +0x08 0.01 .. 0.5 */
    float lenMin;                   /* [3] +0x0c length x 0.1 .. 0.9 */
    float lenMax;                   /* [4] +0x10 length x 1.1 .. 2 */
    float kPos;                     /* [5] +0x14 (length - lenMin) x 0.1 .. 0.9: the travel under the car's weight */
    float unk18;                    /* [6] */
    float kSpeed;                   /* [7] +0x1c 1 .. 10 */
    float dx, touchPoint, dz;       /* [8] +0x20 0 .. 1: the attach points' shift */
    float lenAxe;                   /* [11] 0.05 .. 0.2 */
    float angleUpMax, angleDownMax; /* [12] 0 .. 90 degrees */
} CARSPRINGS;

#ifdef _M_IX86
typedef char carcdt_size_check[sizeof(CARCDT) == 0xb4 ? 1 : -1];
typedef char carsprings_size_check[sizeof(CARSPRINGS) == 0x38 ? 1 : -1];
#endif

typedef struct CARTYRES {           /* 0x14c5428 + model * 0x34 (0x4f7590, loaded by 0x4f8110) */
    float front;                    /* [0] CoeffFrontTires 0.1 .. 1 */
    float rear;                     /* [1] CoeffRearTires 0.1 .. 1 */
    float rearNow;                  /* [2] the rear grip of the last 0x4ee2f0 call */
    float angleDriftOn;             /* [3] 1 .. 45 degrees of steering */
    float speedDriftOn;             /* [4] 1 .. 50 */
    float coeffDriftRear;           /* [5] 1 .. 0.1 */
    float coeffDeepSand;            /* [6] 0 .. 1 */
    float coeffWater;               /* [7] 0 .. 1 */
    float upgrade[4];               /* [8] UPGRADES.ini [TIRES] <car>Upgrades: the grip of each tyre upgrade */
    float speedAngMaxRel;           /* [12] SpeedAngMaxREL */
} CARTYRES;

typedef struct CARRESIST {          /* 0x14c54d0 + model * 8 (0x4f75c0, loaded by 0x4f91f0) */
    float bearings;                 /* coeffFrictionBearings 0 .. 10: a force against the velocity */
    float air;                      /* coeffAirResistance 0 .. 0.1: times the speed squared */
} CARRESIST;

#ifdef _M_IX86
typedef char cartyres_size_check[sizeof(CARTYRES) == 0x34 ? 1 : -1];
#endif

struct SPLENTRY;

typedef struct CARENGINE {          /* 0x14c5010 + model * 0x4c (0x4f7540, loaded by 0x4f7b10) */
    float boostSpeedUp;             /* [0] 0.1 .. 1.5 */
    float boostSpeedDown;           /* [1] 1 .. 10 */
    float speedBaseMax;             /* [2] km/h 1 .. 100, + 0.1 */
    float speedBoostMax;            /* [3] km/h 1 .. 100, + 0.1 */
    float boostRatio;               /* [4] speedBoostMax / speedBaseMax */
    struct SPLENTRY *restrict_;     /* [5] +0x14 Splines\<CAR>_RESTRICT: the climbing help over the speed */
    struct SPLENTRY *curve;         /* [6] +0x18 Splines\<CAR>: the force over the speed */
    float booster[4];               /* [7] UPGRADES.ini [BOOSTERS] */
    float reson[4];                 /* [11] +0x2c [RESONATORS] <car>Upgrades: the top speed's factor */
    float resonOy[4];               /* [15] +0x3c [RESONATORS] <car>Upgrades_SPL_OY: the force's factor */
} CARENGINE;

typedef struct CARSTEER {           /* 0x14c51a8 + model * 8 (0x4f7570, loaded by 0x4f8010) */
    struct SPLENTRY *curve;         /* Splines\steering<n>: the wheels' angle over the steering input */
    float angleSteer;               /* STEERING<n> angleSteer 0 .. 100 */
} CARSTEER;

/* rebuild only (modern added cars, src/modern/modcars.c): the profiles 3 .. are copies of a game car's six
 * records with values of a mod's own (rc.registerCar{physics = {..}}); a car's physics reads its profile through
 * the same accessors (CARPHYS.profile, else its model). The game's three are loaded as in the original. */
#define CAR_PROFILES 19
int carProfileCopy(int profile, int base);          /* profile 3 .. becomes a copy of the game's car 0 .. 2; 1 ok */
int carProfileSet(int profile, const char *key, int index, float value);    /* 1 ok, 0 unknown key / index */

/* rebuild only (modern added cars; not in the PC game): a jet drive, after the PS2 game's fourth car (CCCP, its
 * Settings block jet_control4; the names below are that block's). Used as the PS2 code uses them (carphys.c
 * jetDrive / jetStabilize, research\ps2\ps2_jet.md): forceForw, forceRotate, leverLen, maxYImp, pitchDecay; the
 * others are kept for the mods' values but the PS2 functions read do not use them. Only a mod's profile has one. */
typedef struct CARJET {
    int on;
    float forceForw;                /* forceForw 2: the jets' push along the car, m/s2, on the ground and in the air */
    float forceRotate;              /* forceRotate 0.7 and jetLeverLen 1: the turning torque of the steering */
    float leverLen;
    float maxYImp;                  /* maxYImp4JetRotate 0.04: no more turning push over this angular momentum */
    float stabYawSpeed;             /* STABILIZATION_OY_SPEED 180 degrees / s: the jets' top turning rate */
    float stabRollSpeed;            /* STABILIZATION_OZ_SPEED 50 degrees / s: the levelling of the roll in the air */
    float stabRollAngle;            /* ANGLE_OZ_STAB_WORKS 3.6 degrees: no levelling under this roll */
    float pitchDecay;               /* decayOXImpulseTime 2e-7 s: the momentum across the heading dies in the air */
    float rotateMinSpeed;           /* speedXZ_StopRotation 5 m/s: on the ground the jets turn only above it */
    float gravSpeed[6], grav[6];    /* carSetGravity_M4 0x22ab70: the car's gravity by its level speed (km/h): the
                                     * points of the PS2 spline, joined by straight lines here; unused points have
                                     * a speed of 0 after the first (none: the game's 10) */
    float coeffSand, coeffGrass;    /* coeffSand4 0.5 / coeffGrass4 1: the push's factor on deep sand / elsewhere */
} CARJET;
extern CARJET g_carJet[CAR_PROFILES];
const CARJET *carJet(int model);

extern CARENGINE g_carEngine[CAR_PROFILES];
extern CARSTEER g_carSteer[CAR_PROFILES];
const CARENGINE *carEngine(int model);  /* 0x4f7540 */
const CARSTEER *carSteer(int model);    /* 0x4f7570 */

extern CARTYRES g_carTyres[CAR_PROFILES];
extern CARRESIST g_carResist[CAR_PROFILES];
const CARTYRES *carTyresC(int model);
CARTYRES *carTyres(int model);      /* 0x4f7590 */
const CARRESIST *carResist(int model);  /* 0x4f75c0 */

extern CARCDT g_carCdt[CAR_PROFILES];
extern CARSPRINGS g_carSprings[CAR_PROFILES];
extern float g_maxImpAng, g_maxImpLinear, g_coeffPeople;    /* 0x572080 / 0x572084 / 0x572088 */
extern float g_momentFloorBackABS;  /* 0x14c54c4 Settings\XXX: the roll-over recovery's torque (0x509320) */

void carSettingsLoad(void);         /* 0x4f78d0 (the parts rebuilt) */
const CARCDT *carCdt(int model);    /* 0x4f75e0 */
const CARSPRINGS *carSprings(int model);    /* 0x4f7610 */

#endif
