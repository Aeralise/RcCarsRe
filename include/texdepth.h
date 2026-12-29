/* Texture depth (RcCarsRe.ini [Surfaces] NormalMaps, DetailTexture, Specular, Parallax; src\modern\texdepth.c;
 * added 2026-11-17, not in the original game). */
#ifndef TEXDEPTH_H
#define TEXDEPTH_H

#include "tex.h"
#include "d3d8emu.h"

/* after the driver made a 2D texture (drv.c texUpload): its companion (normal, height, gloss) made from its levels
 * (B, G, R, A rows) or from a <name>_n / <name>_h picture, attached to hw (d8TexDepthAttach); nothing when every
 * option is off or the texture does not qualify */
/* a picture by its name (a mod's first) as B, G, R, A rows (memFree); NULL: none (nfur.c) */
unsigned char *texDepthPicture(const char *name, const char *suffix, int *w, int *h);
void texDepthUpload(TEXTURE *t, D8TEXTURE *hw, const unsigned char *const *levels, int width, int height, int mips);
/* (modern) a mod's emissive companion <name>_emit (or <name without trailing digits>_emit) attached to hw */
void texEmitUpload(TEXTURE *t, D8TEXTURE *hw);
/* a level is loaded (GMP_INIT_MAP, after rtShadowLevel): the light the relief is lit by */
void texDepthLevel(void);
#ifdef RC_NATIVE_RENDER
/* (native renderer) on: the companions of the textures uploaded from now on are made by the workers (njobs.c); off again after the
 * last is there */
void texDepthAsync(int on);
/* the finished ones to their textures (wait: all of them); the number still being made */
int texDepthCollect(int wait);
#endif
/* drv3d.c objDraw: the following draws lay down a surface's own colour (on), of an instance */
void texDepthPass(int on, int instance);
/* once a frame (a test aid: RCCARSRE_TDTOGGLE=<s> switches the effects off and on every s seconds and logs the mean
 * wall-clock frame time of each half) */
void texDepthFrame(void);
/* the Godot export (src\modern\lvlexport.c): the companion's level 0 of a texture's picture (w x h B, G, R, A rows) as
 * texDepthUpload makes it without an override - r, g the normal (DirectX's convention), b the height, a the gloss;
 * *kind its D8TD_* bits. NULL when the texture does not qualify. Free with memFree. Works with the options off. */
unsigned char *texDepthBake(TEXTURE *t, const unsigned char *bgra, int w, int h, unsigned *kind);
#ifdef RC_NATIVE_RENDER
/* (native renderer DepthTracks) the height of a texture's relief under Materials (memAlloc'ed bytes), its size; NULL: none */
unsigned char *texMatHeight(TEXTURE *t, int *w, int *h);
/* (LampLights) the picture's colour around u, v, its brightest channel raised to 1; 0: no picture (rgb untouched) */
int texMatColour(const TEXTURE *t, float u, float v, float *rgb);
#endif

#endif
