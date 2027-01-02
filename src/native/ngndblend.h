/* the native renderer (RC_NATIVE_RENDER), [Surfaces] GroundBlend: the foot of rocks, walls and ramps runs into the loose ground
 * they stand in (ngndblend.c). Not in the original game. */
#ifndef NGNDBLEND_H
#define NGNDBLEND_H
struct R3DOBJ;
struct TEXTURE;
struct ID3D11Device;
struct ID3D11DeviceContext;
void ngbLevelGone(void);            /* r3d/scene.c: the level's meshes go */
/* ndrv3d.c: the entry's pass about to be drawn (tex: its picture); NULL: none */
void ngbDraw(const struct R3DOBJ *o, const struct TEXTURE *tex);
/* cartrace.c (DepthTracks): a wheel on a mesh whose foot the ground covers: the ground's material there, its ruts as deep as the
 * cover allows; 0: none */
struct MATDEF;
int ngbRuts(const struct R3DOBJ *o, int face, const float *p, struct MATDEF *out, const struct TEXTURE **tex);
int nsmokeTexMean(const struct TEXTURE *t, float *rgb);    /* nsmoke.c: a picture's mean colour, 0 unknown */
int ngbWanted(void);                /* GroundBlend, or Snow3D while it snows */
int ngbOn(void);                    /* nrd3d11.c fxOf: the draw is blended (PF_GB) */
void ngbBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx);
void ngbRelease(void);
void d8GroundBlendDirty(void);      /* nd8compat.c */
extern const char g_ngbLib[], g_ngbPre[], g_ngbPs[], g_ngbPsMat[];
#endif
