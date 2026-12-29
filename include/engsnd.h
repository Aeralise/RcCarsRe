/* The live engine ([Sound] EngineSound; new code, not in the original; src\sound\engsnd.c, research\reimpl\
 * sound_modern.md "1"): a car's engine played continuously from the car's own recordings. */
#ifndef ENGSND_H
#define ENGSND_H

enum { EL_IDLE, EL_ON, EL_OFF, EL_REV, EL_SPIN, EL_BOOST, EL_AIR, EL_LAYERS };

typedef struct ENGSET ENGSET;       /* a car's recordings, analysed (shared by the cars with the same files) */
typedef struct ENGINE ENGINE;

typedef struct ENGSRC {
    int layer;                      /* EL_*; several clips of a layer make one body of sound */
    const char *name;               /* the file's name (the log, the cache) */
    const unsigned char *wave;      /* RIFF WAVE PCM, only read while engSetMake runs */
    unsigned size;
    float dB;                       /* its volume in the game */
} ENGSRC;

typedef struct ENGIN {              /* the car, once a frame */
    float speed;                    /* km/h over the ground */
    float wheel;                    /* km/h the driven wheels turn at */
    float throttle;                 /* 0 .. 1 forward or backward */
    int reverse;                    /* driving backwards under power */
    int air;                        /* no wheel on the ground */
    int boost;
    int brake;
    int on;                         /* the engine runs */
    float spin;                     /* 0 .. 1 the wheels spin on the ground */
} ENGIN;

typedef struct ENGINFO {            /* the test aid's log line */
    float freq, load, gain[EL_LAYERS], src;     /* src: the place's own frequency in the recording */
    int gear;
    unsigned jumps;
} ENGINFO;

/* the recordings copied and analysed (in a thread of its own: engSetReady); NULL: out of memory. simple: an AI car's */
ENGSET *engSetMake(const char *key, const ENGSRC *src, int n);
ENGSET *engSetFind(const char *key);            /* the one made before for the same files, a reference more; NULL */
int engSetReady(ENGSET *s);                     /* 1 usable, 0 still working, -1 no engine in it (not pitched) */
void engSetFree(ENGSET *s);                     /* a reference less (the last few stay cached) */
void engSetFlush(void);                         /* every unused one freed */
void engSetWait(ENGSET *s);                     /* (the tests: until it is ready) */

ENGINE *engCreate(ENGSET *s, unsigned seed);
void engFree(ENGINE *e);
void engControl(ENGINE *e, const ENGIN *in, float dt);  /* the game's frame */
void engLevels(ENGINE *e, float gain);
void engRender(void *engine, float *mono, int frames);  /* SMGEN: the mixer's thread, 48 kHz */
void engInfo(ENGINE *e, ENGINFO *i);
/* the recording's own gears: the frequencies at the ends of the speed bands (the tests) */
void engGears(ENGSET *s, float *lo, float *hi, float *idle);

#endif
