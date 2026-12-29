/* The cars' environment map (RCCARS.exe): the strengths of the CarEnvMap sliders (0x4f9c10), set on the car's
 * objects at its creation (0x5072a0) and again for every view by the light value and the distance (0x507d10 ->
 * 0x508220 / 0x507ef0), and the texture matrix of the environment's stage 1 while the car is drawn (0x507640:
 * D3DTS_TEXTURE1 = rotY(yaw) x rotX(roll), the roll growing with the distance driven). Pure arithmetic in
 * src\game\carenvmath.c (bit-exact harness, harness\envtest.c), the rest in src\game\carenv.c. */
#ifndef CARENV_H
#define CARENV_H

struct R3DOBJ;
struct R3DINST;
struct R3D_CAMERA;

typedef struct CARENV {             /* the car data's + 0x5ca8 .. (0x5072a0 clears it) */
    float roll;                     /* +0x00 degrees: -20 x the distance driven along the car's z */
    float yaw;                      /* +0x04 the car's heading (0x410150 of its z axis) */
    float prev[3];                  /* +0x0c the car's position at the last draw */
} CARENV;

/* the strengths' record 0x14ee6a0: [1] body, [2] GRE1, [3] GRE2 (alpha << 24 | 0xffffff), [4] the upgrades (the
 * value in all four bytes); an object takes [its env field (+8) & 7] */
extern unsigned g_carEnvRec[8];
extern unsigned char g_carEnvBody, g_carEnvGre1, g_carEnvGre2, g_carEnvUpgrades;  /* 0x14c4f0c, 0x14c54e9 .. */

/* carenvmath.c */
void carEnvPack(unsigned *rec, int body, int gre1, int gre2, int upgrades);           /* 0x508220 */
double carEnvFactor(const float *camPos, const float *carPos, float light, float lodNear, float lodFar,
                    int lod);       /* 0x507d10's factor (camPos NULL: no camera); lod >= 1 is not asked */
int carEnvScale(int value, double factor);                                             /* __ftol(value x f) */
void carEnvTexMatrix(CARENV *e, const float *carMatrix, const float *carInverse, float *out); /* 0x507640 */
/* 0x501d80: the model drawn for a camera, -1 the main model, 0 .. 2 Car<n>LOD1 .. 3 (dist: 0x14c51c8 ..; model car
 * data + 0x54, mode + 0x50) */
int carLodPick(const float *camPos, const float *carPos, int model, int mode, const float *dist);
/* 0x507950's arithmetic (the light on, lod < 1; camPos NULL: no fade): the AMBIENT render state, the directional
 * light's diffuse colour (both 0xffvvvvvv) and its direction */
void carLightCalc(const float *camPos, const float *carPos, float light, int lod, int ambientI, int directI,
                  float az, float el, float lodNear, float lodFar, unsigned *ambient, unsigned *direct, float *dir);

/* carenv.c */
void carEnvLoadSettings(void);                                                         /* 0x4f9c10 (part) */
void carLightLoadSettings(void);                                    /* 0x4f9c10 (the CarLight sliders) */
/* 0x507950(view's camera, car, lod, on): the car light around the drawn model's draw */
int carLightDraw(const struct R3D_CAMERA *cam, const struct R3DINST *car, int lod, int on, float light);
void carEnvSetup(CARENV *e, struct R3DOBJ *root, struct R3DOBJ *const *lodRoots);       /* 0x5072a0 (part) */
int carEnvView(const struct R3D_CAMERA *cam, const struct R3DINST *car, struct R3DOBJ *drawnRoot, float light,
               int lod, float lodNear, float lodFar);                                  /* 0x507d10 */
void carEnvDrawBegin(CARENV *e, const struct R3DINST *car);                             /* 0x507640 */
void carEnvDrawEnd(void);                                                              /* 0x507640 */
extern float g_carLodDist[3];      /* 0x14c51c8 / 0x14c51cc / 0x14c51d0: the LOD distances (0x4f9a50) */
void carLodLoadSettings(void);                                                         /* 0x4f9a50 */

#endif
