/* the native renderer (RC_NATIVE_RENDER): the rain in the world - RcCarsRe.ini [Weather] Rain3D (drops in the whole space round
 * the camera, what they do where they land) and CarWater (the water that stands or runs on the car bodies).
 * New code, not in the original game (which has no rain); src\native\nrain.c has the design. */
#ifndef NRAIN_H
#define NRAIN_H
#ifdef RC_NATIVE_RENDER

struct R3D_CAMERA;
struct R3DOBJ;

/* gmscene.c drawView, before the game objects are drawn: the test aid RCCARSRE_CARTILT only */
void nrainViewBegin(struct R3D_CAMERA *cam, int index);
/* gmscene.c drawView, before the level is drawn: the puddles' rings and their mask (with Rain3D, Wetness, Materials) */
void nrainGroundBegin(int index);
/* nfield.h (HLSL: nfieldhlsl.h): 1 where the open sky reaches the point .. 0 deep under a roof; the snow's depth there
 * (0 .. 1, 1 = 3 cm) by slope, sky and noise, n: the face's normal, cover: the weather's. Without the maps (no snow, no
 * Rain3D rain) all is open */
float nskyOpen(const float *p);
float nsnowDepth(const float *p, const float *n, float cover);
int nrainPuddles(void);                         /* nrd3d11.c: 1 while the ground's shaders draw them (PF_RP) */
/* weather.c weatherViewRain: the view's rain and the water on its cars; step: the clocks move. 1: Rain3D has drawn
 * the rain (weather.c's own drops and splashes are not drawn then) */
int nrainView(struct R3D_CAMERA *cam, int index, int step);
/* nrwater.h, for the sound and the pad (Rain3D): the water wheel 0 .. 5 of a car stands in now, 0 none .. 1; throws: how
 * hard it throws it up, 0 .. 1 (0: it rolls slowly or stands) */
struct COLLOBJ;
float nrainWheelWater(const struct COLLOBJ *car, int wheel, float *throws);
/* the water dripping from the roofs' edges near the views: where (the ground under it, weighed by the distance), how many
 * drops a second; 0: none */
int nrainDripNear(const float *ear, float *pos, float *rate);
struct CARPHYS;
void nrainCarReset(const struct CARPHYS *c);    /* carsfx.c, a race starts (again): no snow and no water on this car */
void nrainLevelGone(const struct R3DOBJ *env);  /* scene.c: a level's environment is about to be freed */
void nrainRelease(void);                        /* nrd3d11.c: the device goes */
struct ID3D11Device;
void nrainWarm(struct ID3D11Device *dev);       /* nrd3d11.c fxWarm, a worker: the shaders and buffers */

/* nrd3d11.c: a mesh's buffers (the position is the first 12 bytes of a vertex); 0 when it has none */
struct NRMESH;
struct ID3D11Buffer;
int nrMeshBuffers(struct NRMESH *m, struct ID3D11Buffer **vb, struct ID3D11Buffer **ib, unsigned *stride, int *ib32);
/* the frame's depth texture (R24G8 typeless, multisampled with MSAA) */
struct ID3D11Texture2D *nrFrameDepth(void);
/* ndrv3d.c: shader entry i of a drawn object: its mesh, index range and base texture; 0 none, -1 past the last */
struct TEXTURE;
int drvObjEntry(const struct R3DOBJ *o, int i, struct NRMESH **m, int *first, int *count, struct TEXTURE **tex);

#endif
#endif
