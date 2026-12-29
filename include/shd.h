/* shd: the projected light / shadow sources of the scene (RCCARS.exe 0x44c410 - 0x44c750, src\render\shd.c), the
 * projection of a source onto a face (0x45a220 with the circle / polygon test 0x413750, src\render\shdmath.c) and
 * the car's blob shadow (0x507460, src\game\carshadow.c). research\graphics\shadows.md describes the system. */
#ifndef SHD_H
#define SHD_H

#include "collmath.h"

struct TEXTURE;
struct R3DSCENE;

#define SHD_MAX 100                 /* the source records 0x83a158 .. 0x83d358 */

/* source types (0x466350's states): */
#define SHD_SPOT    1               /* additive light spot (`shex_wht`) */
#define SHD_SPOT2   2               /* the face's own texture x `shex_wht_inv` on stage 1 (no caller) */
#define SHD_SHADOW  3               /* the frame multiplied by 1 - texture x colour x intensity */
#define SHD_FLAGGED 4               /* only meshes with object flag 0x4000, no intensity (no caller) */

typedef struct SHDSOURCE {          /* 0x80 bytes in the 32-bit original */
    void *owner;                    /* +0x00 */
    int type;                       /* +0x04 SHD_* */
    int param6;                     /* +0x08 the sixth argument of shdAddSource (no reader found) */
    float pos[3];                   /* +0x0c */
    float posCopy[3];               /* +0x18 the position again, copied by the frame's mark (0x44c750) */
    float radius;                   /* +0x24 */
    unsigned pad28[3];
    unsigned color;                 /* +0x34 ARGB */
    struct TEXTURE *tex;            /* +0x38 type 3 only, else NULL */
    float uv[16];                   /* +0x3c the matrix of the projected texture coordinates */
    unsigned char *marks;           /* +0x7c a byte per scene mesh: the source reaches the mesh */
} SHDSOURCE;

typedef struct SHDHIT {             /* what 0x45a220 / 0x45a170 write for a face (0x48 bytes apart in 0x466350's
                                     * frame: room for 8 corners there, 20 here) */
    float intensity;                /* +0x00 types 1 .. 3 */
    int src;                        /* +0x04 the source's index (0x45a170) */
    float uv[20][2];                /* +0x08 a pair per corner */
} SHDHIT;

extern int g_shdCount;                      /* 0x83a154 */
extern SHDSOURCE g_shdSources[SHD_MAX];     /* 0x83a158 */
extern struct TEXTURE *g_shdTexChar;        /* 0x83d3b8 `sh_char` */
extern struct TEXTURE *g_shdTexSpot;        /* 0x83d3b0 `shex_wht` */
extern struct TEXTURE *g_shdTexSpotInv;     /* 0x83d3b4 `shex_wht_inv` */

int shdInit(void);                                          /* 0x44c410 */
void shdTerm(void);                                         /* 0x44c510 */
int shdInitMap(struct R3DSCENE *scene);                     /* 0x44c550 */
void shdTermMap(void);                                      /* 0x44c600 */
void shdAddSource(void *owner, const float *pos, float radius, unsigned color, int type, int param6,
                  struct TEXTURE *tex, const float *uvMatrix);     /* 0x44c640 */
void shdDropAllSources(void);                               /* 0x44c740 */
void shdMark(struct R3DSCENE *scene);                       /* 0x44c750 */
int shdMapReady(void);                                      /* 0x83d3d8 */
int shdMeshCount(void);                                     /* 0x713e20 */

/* shdmath.c (in the bit-exact harness) */
void shdPolyBoxXZ(const float *pts, int n, float *box);     /* 0x411660 */
int shdCircleEdgesXZ(const CPOLY *poly, const float *p, float r);   /* 0x413830 */
int shdCirclePolygonXZ(const CPOLY *poly, const float *p, float r); /* 0x413750 */
void shdProjectNewFace(void);                               /* 0x83d3d4 = 0 (0x45a170 with its reset argument) */
int shdProject(const CPOLY *poly, const float *normal, SHDHIT *out, const SHDSOURCE *src, int noTest);
                                                            /* 0x45a220 */

/* carshadow.c */
struct R3DINST;
void carShadowLoadSettings(void);                           /* 0x4f9c10 (the shadow sliders) */
void carShadowFindTextures(void);                           /* 0x5072a0 (the shadow textures) */
void carShadowTimer(const struct R3DINST *car, int model, int player, float *heading);     /* 0x507460 */

#endif
