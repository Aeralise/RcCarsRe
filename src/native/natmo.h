/* the native renderer (RC_NATIVE_RENDER): the atmosphere on the native renderer - RcCarsRe.ini [Nature] DepthClouds
 * (volumetric clouds over the track's own sky dome) and Volumetrics (sun shafts through the haze and the fog).
 * New code, not in the original game (whose sky is one painted panorama texture on a dome). The design and the
 * measurements: research\reimpl\testapp_atmosphere.md. With both keys 0 nothing here is made, bound or drawn. */
#ifndef NATMO_H
#define NATMO_H

#include "nr.h"
#include "d3d8emu.h"
#include "d8be.h"

/* D8TEXTURE.tdFlags: a sky texture (sky*, *_sky*, *cloud*), marked by natmoTexUpload; the stats slot + 1 above */
#define NATMO_TD_SKY 0x10000u
#define NATMO_TD_SLOT(f) ((int)((f) >> 20 & 0x3f) - 1)

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;
struct ID3D11Texture2D;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;
struct ID3D10Blob;

/* what the backend (nrd3d11.c nrAtmoEnv) hands to a pass of the atmosphere */
typedef struct NRATMOENV {
    struct ID3D11Device *dev;
    struct ID3D11DeviceContext *ctx;
    struct ID3D11RenderTargetView *rtv;     /* the target drawn into now (the frame's) */
    struct ID3D11DepthStencilView *dsv;
    struct ID3D11Texture2D *depth;          /* the frame's depth (R24G8 typeless; multisampled when samples > 1) */
    int samples, width, height;             /* the frame's */
    int vp[4];                              /* the viewport: x, y, w, h */
    int offTarget;                          /* a modern off-screen target (reflections) is being drawn */
    struct ID3D11ShaderResourceView *shadow[3]; /* the realtime shadow maps (dynamic, the level's, the characters') */
    struct ID3D11SamplerState *shadowCmp;   /* their comparison sampler */
    int shadowArrayCmp;                     /* the device compares in arrays (feature level 10.1 up) */
} NRATMOENV;

/* the backend (nrd3d11.c) */
void nrAtmoEnv(NRATMOENV *e);
void nrAtmoDone(void);              /* a pass of its own was bound: the next draw binds everything again */
struct ID3D10Blob *nrAtmoCompile(const char *src, size_t len, const char *entry, const char *target);

/* natmo.c */
/* ndrv.c texUpload: a texture made from its BGRA level 0 (the sky ones are marked and their colours read) */
void natmoTexUpload(const char *name, D8TEXTURE *t, const unsigned char *bgra, int width, int height);
/* ndrv.c texUpload, before the texture is made: the painted clouds taken out of a sky's levels (BGRA, in memory) */
void natmoSkyClean(const char *name, unsigned char *const *levels, int width, int height, int mips);
/* nrd3d11.c drawMeshNow, before the draw's bind: 1 when the draw is the sky dome and the atmosphere wants it (the
 * low-resolution clouds are made then, once per view); after the draw natmoSkyAfter draws the clouds over the
 * dome's pixels with the dome's own mesh (still bound) */
int natmoSkyBefore(const NRPASS *p);
void natmoSkyAfter(unsigned nIndices, unsigned firstIndex);
/* nd8compat.c d8PostFx: the view is finished (before tone mapping): the sun shafts */
void natmoViewEnd(void);
/* nrd3d11.c bindPassNow, a PF_SKY pass (Sky=1): the cleaned sky's colour by the view's direction into t53 (nskyhlsl.h skySmooth) */
void natmoSmoothBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx, const NRPASS *p);
void natmoRelease(void);            /* the device goes */
unsigned drvTrackFog(float *density);  /* ndrv.c: the fog as fog.c set it, 0xRRGGBB (g_nrPass.fogColor: the last pass's) */
int drvCamView(int *vp);            /* ndrv3d.c: the rectangle of the view just drawn */
void natmoWarm(const NRATMOENV *e); /* nrd3d11.c fxWarm, a worker: the shaders and the noise */

#endif
