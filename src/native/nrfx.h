/* the native renderer (RC_NATIVE_RENDER): the modern renderer features on the native renderer (native renderer, phase 2; new code, not in
 * the original). nd8compat.c keeps the emulation's front end of these features (src\render\d3d8emu.c: the d8Shadow*,
 * d8PointLight*, d8Night*, d8TexDepth*, d8Snow*, d8Ssao*, d8Cutout*, d8GhostMode .. functions, which keep their state
 * in g_d8 as there); nrd3d11.c is their backend, the native counterpart of src\render\d8d3d11.c's (the same targets,
 * passes and HLSL, see research\reimpl\testapp_native_render.md "Phase 2"). */
#ifndef NRFX_H
#define NRFX_H

#include "d3d8emu.h"
#include "d8be.h"
#include "nr.h"

/* the draw's modern constants (the pixel shaders' cbuffer CbFx, b5): the tail of the emulation's CBSTATE (d8be.h)
 * with the same meaning */
typedef struct NRFXC {
    unsigned shadowCtl[4];          /* receive, the light map's stage + 1 */
    float shadowParam[4];           /* the light left in a shadow */
    unsigned shInst[4];             /* ShadowSelf: an instance, its tint, a lit car, a character */
    float shInstP[4];
    unsigned aoCtl[4];              /* SSAO: weights written (the frame's own target), blending on */
    float aoP[4];                   /* light-mapped, an instance */
    unsigned tdCtl[4];              /* texture depth (see d8be.h CBSTATE) */
    float tdP[4], tdL[4], tdQ[4];
    unsigned emCtl[4];              /* the emissive companion's stage */
    float emP[4];
    unsigned snCtl[4];              /* Snow; w: g_nrGroundLayer */
    float snP[4], snE[4];
    float snQ[4], snR[4];           /* (snCtl[0] 2, a road car: the world -> its own x and z, for the snow's pattern) */
} NRFXC;

/* (native renderer, the material system and the depth effects, nrdepthfx.h; cbuffer CbDfx b11 of the pixel shaders) */
typedef struct NRDFXC {
    float mtA[4];                   /* the deformation map is on it (1; under snow 2, 3 where the ground itself takes ruts), roughness, metalness, MATF_* flags */
    float mtB[4];                   /* detail slice (kind - 1), detail strength, repeats per metre, fade distance (m) */
    float mtC[4];                   /* wetness 0 .. 1, the detail's height (m), self-shadow on, the clock (s) */
    float eye[4];                   /* the eye in the world; w: the ambient share of the particles' light */
    float sun[4];                   /* the sun's colour (rgb), its strength */
    float sunDir[4];                /* to the sun (world, unit); w: above the horizon 0 .. 1 */
    float invView[16];              /* view -> world (row vectors) */
    float shVP[16];                 /* world -> the shadow map's light space (g_d8.xf.shadowVP) */
    float proj[4];                  /* the projection's _11, _22, _33, _43 */
    float part[4];                  /* particles: the soft distance (m), the light's share, the shadow on, no soft edge */
    float partL[4];                 /* ... the sun in view space (xyz), its reach (w) */
    float cloud[4];                 /* clouds: coverage, base above the eye (m), thickness (m), density */
    float sky[4];                   /* the sky's colour (the fog's), for the wet reflections */
    float wrView[16], wrProj[4], wrVp[4];   /* Wetness: the frame before (t16, t17): its view, _11 _22 _33 _43, viewport */
    float wrOn[4];                  /* ... it is there */
    float dmWin[8];                 /* DepthTracks: the deformation map's window: its middle x, z, half its side (m), on; 1 / its
                                     * side, 1 / the tread map's, half of that, - */
} NRDFXC;
/* the draw's NRDFXC and its feature blocks (nrd3d11.c PF_MAT / PF_PART ...; 0 none) from the pass about to be
 * drawn and its NRFXC (texture depth's choice of stage) */
unsigned nrfDfxConstants(const NRPASS *p, unsigned fvf, const NRFXC *fc, NRDFXC *c);
/* (Materials) a two-layer ground's pass (ndrv3d.c): 0 none, 1 its lower layer x the vertex colour (0x464620), 2 the upper x
 * (1 - it), 3 / 4 the same by the mask texture on stage 1 (0x463e70), + 8 when a light-map pass follows; 5 that pass (ZERO /
 * SRCCOLOR). The rule for every effect on "the surface's own colour": it runs in both layers' passes, and what it ADDS
 * (gloss, reflections, snow) is scaled by the shader's gndShare, else a light or bare strip with the faces' edges shows
 * between two grounds */
extern int g_nrGroundLayer;
/* the backend's depth effects (nrdepthfx.h) */
int nrDfxWetView(float *view, float *proj, float *vp);  /* (Wetness) the kept frame's camera, 0: none */
void nrDfxDepthCopy(void);          /* the scene's depth now, t21 of the particles */
void nrDfxOpaqueDone(void);         /* the view's opaque scene is drawn: the ruts, the grass, the clouds */
typedef struct RUTVERT {            /* a rut mesh's vertex (world): position; x (m from the tyre's middle to the side),
                                     * y (m along the strip), the strength 0 .. 1, the ground's kind (0 dry sand, 1 wet
                                     * sand, 2 mud, 3 straw) */
    float p[3], x, y, f, kind;
    float g[3], depth;              /* the ground's normal (the flat surface the rut lies in), the groove's depth (m) */
    float half, turn, slip, slice;  /* half the tread's width (m), its turns per metre (signed), slipping, its strip */
} RUTVERT;
/* the deformation map (nrdeform.h): the view's window (0: none), a wheel's print (again: of the kept strips, for ground
 * that comes into the window), the prints' clock, no prints */
int nrDfxDeform(float *win8);
void nrDfxStamp(const D8RUTSTAMP *s, int again);
void nrDfxStampClock(float dt);
void nrDfxStampReset(void);
void nrDfxRuts(const RUTVERT *v, int nVerts);  /* the view's rut triangles (nd8compat.c d8RutQuad) */
float nrDfxClock(void);             /* the effects' clock (s) */
void nrDfxCamera(float *view, float *proj);    /* the last perspective camera (view, projection) */

/* the front end (nd8compat.c): the draw's texture depth, emissive and snow constants from the pass about to be
 * drawn (the emulation's tdConstants / emConstants / snConstants on the native pass) */
void nrSnowOf(const float *matrix);  /* (Snow3D: the road car the next draws with snow surface 4 belong to) */
void nrfFxConstants(const NRPASS *p, unsigned fvf, NRFXC *c);
/* (modern Night) g_d8.plDraw for the pass about to be bound: the asked lights with the night's light (the emulation's
 * nightApply, which it runs per draw) */
void nrfNightApply(const NRPASS *p);

/* the backend (nrd3d11.c) */
NRTEX *nrTexOf(D8TEXTURE *t);       /* (a D8TEXTURE is the head of an NRTEX) */
D8TEXTURE *nrD8Of(NRTEX *t);
int nrShadowBegin(int size, int layers, const float *basis);
void nrShadowLayer(int layer, const float *lightView, const float *lightProj);
void nrShadowEnd(void);
int nrShadowExtraSize(int k);
void nrShadowExtraLayer(int k);
int nrFoliageShadow(int on);        /* (veg, Foliage) the casters after it go into the trees' own map, seen as the layer
                                     * open now; 0: back to that layer. 0 when there is none */
int nrShadowStats(int layer, int *covered, float *minDepth);
int nrShadowReady(void);
void nrShadowParams(void);          /* g_d8.shc changed */
void nrSsaoBegin(void);
void nrSsaoApply(float radius, float strength);
void nrPostFx(void);
void nrDfxViewEnd(void);
void nrPointLightsSet(const CBPLIGHTS *d);
int nrPointLightShader(int on);
int nrPointLightsReady(void);
NRTEX *nrCreateRenderCube(int size);
NRTEX *nrCreateRenderTexture(int width, int height);
int nrTargetBegin(NRTEX *t, int face, unsigned color);
void nrTargetEnd(void);
void nrGenerateMips(NRTEX *t);
int nrWaterCapture(void);
int nrWaterBegin(const D8WATER *p, NRTEX *reflection);
void nrWaterEnd(void);
void nrModernDirty(void);           /* a modern state of g_d8 changed: the next draw binds its pass again */

#endif
