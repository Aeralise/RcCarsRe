/* the native renderer (RC_NATIVE_RENDER), [Lighting] Subsurface: light in and through skin, fur, cloth, paper, balls (nsss.c).
 * Not in the original. */
#ifndef NSSS_H
#define NSSS_H
struct TEXTURE;
struct R3DOBJ;
int nsssNormals(const struct R3DOBJ *o);                        /* ndrv3d.c: this object needs vertex normals */
float (*nsssSmooth(const struct R3DOBJ *o))[3];                 /* ... smoothed ones, valid until the next call; NULL */
struct D8TEXTURE;
struct ID3D11Device;
struct ID3D11DeviceContext;
int nsssKey(const char *mod, const char *pat, const char *key, const char *val); /* material.c: a materials.ini key; 1: mine */
void nsssKeysReset(void);                                       /* ... the mods' files are read again */
void nsssTexture(const struct TEXTURE *t, struct D8TEXTURE *hw);/* texdepth.c: a texture was uploaded */
typedef struct NSSSC {              /* cbuffer CbSss b13 */
    float k[4];                     /* stage of the picture, kind, strength, the sun's reach */
    float col[4];                   /* the colour of the light that comes through; w: a canopy */
    float dir[4];                   /* to the sun / the draw's own light (world); w: a lit draw */
    float sun[4];                   /* its colour */
    float area[4];                  /* where in the picture: u0 v0 u1 v1 (all 0: everywhere) */
} NSSSC;
/* nrd3d11.c fxOf: the stage whose texture lets light through, -1 none; fills c */
int nsssFx(struct D8TEXTURE *const *tex, int stages, int lit, const float *litDir, const float *litCol, NSSSC *c);
void nsssBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx, const NSSSC *c);
void nsssRelease(void);
extern const char g_nsssLib[];      /* the shader: functions, declarations */
extern const char g_nsssPs[];       /* ... the block in psmain, after the lights, before the fog */
#endif
