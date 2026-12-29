/* The noise generators of RCCARS.exe (0x49d970 .. 0x49e740; the function table 0x1493d30, filled by 0x49d9c0) and
 * the stone wind 0x50d560 that reads one: src\math\noise.c, src\game\windmath.c. Compared with the original by
 * harness\noisetest.c. */
#ifndef NOISE_H
#define NOISE_H

typedef struct NOISE {              /* 0x14 bytes (0x49db40: 0x402ab0(0x14, 1)) */
    int type;                       /* +0x00 the table's entry (0x1493d30 + type * 0x10): 0 .. 4 */
    unsigned flags;                 /* +0x04 1: the value mapped to 0 .. 1 (0x49d990); 2: type 0's clamp (set by
                                     * 0x49db40 for type 0) */
    int n;                          /* +0x08 the entries (the lookups mask with n - 1: a power of two) */
    float *grad;                    /* +0x0c n x the type's entry size (type 0: 0xc, a unit vector) */
    int *perm;                      /* +0x10 n: a permutation of 0 .. n - 1 (0x49dc40) */
} NOISE;

#ifdef _M_IX86
typedef char noise_layout_check[(sizeof(NOISE) == 0x14) ? 1 : -1];
#endif

/* the random generator the generators draw from: the C runtime's srand / rand (0x548264 / 0x54826e) unless a test
 * sets its own */
void noiseSetRandom(void (*seed)(unsigned), int (*next)(void));

NOISE *noiseCreate(int type, int n);                    /* 0x49db40 (interim: type 0 only) */
void noiseFree(NOISE *g);                               /* 0x49dc00 */
int noisePermute(int *out, int n);                      /* 0x49dc40 */
void noiseInit(NOISE *g, unsigned seed);                /* 0x49d970 -> the type's init (type 0: 0x49dcf0) */
double noiseEval0(const NOISE *g, const float *p);      /* 0x49df90 (type 0, 3D gradient noise) */
double noiseValue(const NOISE *g, const float *p);      /* 0x49d990 */

/* @ 0x50d560  the stone wind's two forces (fWindBlow): *time += dt x 0.03; the noise at (0, time, 0) x 360 degrees
 * turns (0, 0, 1) about y: force 1 that direction x mass; force 2 towards home (3D, normalised) x mass, 0 nearer
 * than 3 (x / z) and growing linearly to full at 5. Both at the body's point; *n grows by 2. */
void stoneWind(const NOISE *g, float *time, float dt, float mass, const float *point, const float *home,
               const float *matrix, int *n, float (*pts)[3], float (*forces)[3]);

#endif
