/* the native renderer (RC_NATIVE_RENDER), [Graphics] DepthParticles: the dust and the smoke as lit puffs with a thickness
 * (src\native\nsmoke.c). New code, not in the original game. */
#ifndef NSMOKE_H
#define NSMOKE_H

/* the kinds: the wheels' and the bullets' dust; exhaust and burst smoke; the hatches' steam */
enum { SMOKE_DUST, SMOKE_EXHAUST, SMOKE_STEAM };

/* part.c partRendDraw: the list begins; x, y, w, h: the view on the screen (pixels); 0: not available (the particles stay the
 * original's quads) */
int nsmokeBegin(float x, float y, float w, float h);
/* a particle: its place, its half width on the screen (pixels) at the depth (m), 0xAARRGGBB, its age 0 .. 1 and a number of its
 * own that stays; vel: its speed (m / s), the smoke is drawn out along it */
void nsmokeAdd(const float *pos, float half, float depth, unsigned color, float age, unsigned seed, int kind,
               const float *vel);
/* cardust.c: the emitter's colour 0 .. 255 towards the ground's under the wheel (nothing without DepthParticles) */
struct R3DOBJ;
struct TEXTURE;
void nsmokeTexture(const struct TEXTURE *t, const unsigned char *const *levels, int w, int h, int mips);   /* texdepth.c: an upload */
/* ndirt.c: the mean colour (0 .. 1) of the ground's own pictures at p, without its light; 0: not known */
int nsmokeGroundMean(const struct R3DOBJ *o, int face, const float *p, float *rgb);
void nsmokeGround(const struct R3DOBJ *o, int face, const float *p, float *r, float *g, float *b);
/* the puffs added so far are drawn (before another particle, at the list's end) */
void nsmokeFlush(void);
/* (Volumetrics=1 too, at night) the lamps' beams in the air, after nsmokeBegin, before the first puff */
int nsmokeBeamsOn(void);
void nsmokeBeams(void);
struct ID3D11Device;
void nsmokeWarm(struct ID3D11Device *dev, int samples); /* nrd3d11.c: the start: everything made before the first race */
void nsmokeRelease(void);                               /* nrd3d11.c: the device goes */

#endif
