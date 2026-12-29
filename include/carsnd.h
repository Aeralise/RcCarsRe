/* The cars' sounds (src\game\carsnd.c, src\game\carsndmath.c; 0x509ab0 - 0x50b960): the sound state block of a car
 * (car data + 0xe780) and its channels. research\reimpl\race_sounds.md has the map. */
#ifndef CARSND_H
#define CARSND_H

struct CARPHYS;

typedef struct CARSNDSTATE {        /* car data + 0xe780, 0x25 dwords ("S") */
    int quality;                    /* +0x00 Sound/SoundQuality (0x509ea0) */
    int audible;                    /* +0x04 (0x509ea0) */
    int accelPos;                   /* +0x08 the engine channel's clock while its sound 0 plays, ms; else 0 */
    int running;                    /* +0x0c the controller's state is 1 */
    int forw, back, jump;           /* +0x10 / +0x14 / +0x18 the actions held */
    float speed;                    /* +0x1c km/h */
    int prevState;                  /* +0x20 */
    int state;                      /* +0x24 0 idle, 1 accelerate, 2 driving, 3 decelerate, 4 coast */
    float tAccel, tDecel, tIdle;    /* +0x28 / +0x2c / +0x30 seconds since the last accel / decel start / idle */
    int braking;                    /* +0x34 */
    int boosting;                   /* +0x38 */
    float prevSpeed;                /* +0x3c */
    float fallTime;                 /* +0x40 seconds the speed has been falling */
    int engineOn;                   /* +0x44 */
    int engineChanged;              /* +0x48 this frame */
    float idleTime;                 /* +0x4c */
    int hitSurf;                    /* +0x50 the hit's surface id, 0 none */
    float hitSpeed;                 /* +0x54 the impact speed, km/h */
    int hitKind;                    /* +0x58 1 hit, 0 touch */
    float hitCool;                  /* +0x5c 1 s after a hit */
    int airborne;                   /* +0x60 */
    int bodyInWater;                /* +0x64 */
    int surface;                    /* +0x68 the rolling surface: the largest id over the wheels */
    int surfChanged;                /* +0x6c */
    int evCar, evObject, evSurface, evBullet;   /* +0x70 .. +0x7c collision events, cleared by the channel */
    int tookOff, landed;            /* +0x80 / +0x84 this frame */
    float spinTime;                 /* +0x88 */
    int spin;                       /* +0x8c the wheels spin */
    int tunnel;                     /* +0x90 inside a car_tunnel volume */
} CARSNDSTATE;

typedef char carsndstate_size_check[sizeof(CARSNDSTATE) == 0x94 ? 1 : -1];

/* src\game\carsndmath.c */
int carSndSpeedBand(float speed);                           /* 0x50b510 */
int carSndAccelBand(int ms);                                /* 0x50b540 */
double carSndWheelSlip(float roll, float rollTarget, float slip);   /* 0x501b10 */
int carSndTakeHit(CARSNDSTATE *s, const int *summary);      /* 0x50b4c0 */
extern const int g_carSndAccelEntry[4];                     /* 0x573ad8 */
extern const int g_carSndReverseEntry[4];                   /* 0x573ae8 */
extern const float g_carSndSpeedBands[4];                   /* 0x573af8 */

/* 0x5690e0: the snd8 layer's I3DL2 reverb presets (0x30 bytes each, DirectSound's DSFXI3DL2Reverb layout; the
 * standard I3DL2 environments 0 default .. 23 plate, except that preset 0xe "stone corridor" has lRoom 0 where the
 * standard has -1000). 0x493db0 hands entry [index] to IDirectSoundFXI3DL2Reverb8::SetAllParameters. Kept here with
 * the other sound tables so the harness compares it with the original's bytes. */
typedef struct SNDI3DL2 {
    int room;                       /* +0x00 lRoom, 1/100 dB */
    int roomHF;                     /* +0x04 lRoomHF */
    float roomRolloff;              /* +0x08 flRoomRolloffFactor */
    float decayTime;                /* +0x0c flDecayTime, s */
    float decayHFRatio;             /* +0x10 flDecayHFRatio */
    int reflections;                /* +0x14 lReflections */
    float reflectionsDelay;         /* +0x18 flReflectionsDelay, s */
    int reverb;                     /* +0x1c lReverb */
    float reverbDelay;              /* +0x20 flReverbDelay, s */
    float diffusion;                /* +0x24 flDiffusion, % */
    float density;                  /* +0x28 flDensity, % */
    float hfReference;              /* +0x2c flHFReference, Hz */
} SNDI3DL2;
typedef char sndi3dl2_size_check[sizeof(SNDI3DL2) == 0x30 ? 1 : -1];
#define SND_I3DL2_PRESETS 24
#define CARSND_TUNNEL_FX 0xe        /* 0x50a380: the preset of a car inside a car_tunnel volume */
extern const SNDI3DL2 g_sndI3dl2Presets[SND_I3DL2_PRESETS]; /* 0x5690e0 */

/* src\game\carsnd.c: racer is the car's index (0 .. 5) */
void carSndCreate(int racer, int player, struct CARPHYS *phys, int look);     /* 0x509cc0 (with 0x509ab0) */
void carSndFreeAll(void);                                           /* 0x509e60 / 0x509ca0 */
void carSndFrame(int running, float dt);    /* 0x509ea0, then 0x50a160 for every car; running: a bit per racer */

#endif
