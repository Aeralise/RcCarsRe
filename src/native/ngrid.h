/* the native renderer (RC_NATIVE_RENDER), [Surfaces] DepthGrids: lattices, wire fences, barbed wire, railings and grates with real
 * thickness (ngrid.c). Not in the original game, where they are flat pictures with holes. The keys of materials.ini:
 * docs\modding\MATERIALS.en.md. */
#ifndef NGRID_H
#define NGRID_H
struct TEXTURE;
struct D8TEXTURE;
struct ID3D11Device;
struct ID3D11DeviceContext;
void ngridReset(void);              /* material.c: the mods' materials.ini are read (again) */
int ngridKey(const char *mod, const char *pat, const char *key, const char *val);   /* ... one key; 1: it was mine */
/* ndrv.c texUpload: a texture was made (level 0: B, G, R, A rows); nrd3d11.c nrTexRelease: it goes */
int ngridPending(void);             /* nload.c: fields the workers still make */
void ngridTexUpload(const struct TEXTURE *t, struct D8TEXTURE *hw, const unsigned char *bgra, int w, int h);
void ngridTexGone(const struct D8TEXTURE *hw);
/* nrd3d11.c fxOf: the draw's stage 0 texture is a grid (PF_GRID); its constants and distance field bound */
int ngridFx(const struct D8TEXTURE *t);
void ngridBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx, const struct D8TEXTURE *t);
void ngridRelease(void);
extern const char g_ngridLib[];     /* the pixel shader: declarations, grdTex */
extern const char g_ngridPs[];      /* ... stage 0's texel t replaced */
#endif
