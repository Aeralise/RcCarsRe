/* the native renderer (RC_NATIVE_RENDER), [Surfaces] DepthDirt: the dirt on the cars with a thickness (src\native\ndirt.c). New code,
 * not in the original game, whose dirt is two flat pictures blended over the body (0x508060, cardirt.c). */
#ifndef NDIRT_H
#define NDIRT_H

struct CARPHYS;
struct R3DINST;
struct R3DOBJ;
struct ID3D11Device;

/* cardust.c: a wheel's dust raised the car's dirt level (0x52e490) by gain on this ground (surf: 0x5351d0's number) */
void ndirtCollect(struct CARPHYS *c, const struct R3DOBJ *o, int face, const float *p, int surf, float gain);
/* racers.c, a car's (and each LOD's) creation: where its parts stand before a spring moves; the dirt is fixed to that */
void ndirtRest(const struct R3DINST *inst);
/* carsfx.c, a car's frame: what the dirt does in water and rain; player: 1 a player's car */
void ndirtFrame(struct CARPHYS *c, int player, float dt);
/* carsfx.c, a race starts (again): the car is clean */
void ndirtRaceReset(struct CARPHYS *c);
/* racers.c, the end of a car's draw in a view: drawn the model drawn (a LOD's), light the light map's value under the car
 * 0 .. 1. 1: this is the car's dirt here, the original's pass is not drawn; 0: the original's pass */
int ndirtDraw(struct CARPHYS *c, const struct R3DINST *drawn, float light);
/* material.c: a key of a materials.ini section (dirtGlass); 1: it was one */
void ndirtKeysReset(void);
int ndirtKey(const char *mod, const char *pat, const char *key, const char *val);
void ndirtWarm(struct ID3D11Device *dev);   /* nrd3d11.c fxWarm, a worker: the shaders, the states, the clods' volume */
void ndirtRelease(void);                    /* nrd3d11.c: the device goes */

#endif
