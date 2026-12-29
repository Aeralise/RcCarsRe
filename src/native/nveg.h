/* the native renderer (RC_NATIVE_RENDER): the vegetation - [Nature] Grass and Foliage (src\native\nveg.c; new code, not in
 * the original game, whose grass is the ground's flat texture and whose foliage is blended leaf cards).
 * research\reimpl\vegetation_levels.md lists the levels' grass and foliage; research\reimpl\compatibility_notes.md
 * what differs from the original. */
#ifndef NVEG_H
#define NVEG_H

struct TEXTURE;
struct R3D_CAMERA;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

/* ndrv.c texUpload / texRelease: a small CPU copy of the grass textures and the light maps (Grass && Materials
 * only), for the blades' colour; levels are B, G, R, A rows (pitch width * 4) */
void nvegTexUpload(struct TEXTURE *t, const unsigned char *const *levels, int width, int height, int mips);
void nvegTexRelease(struct TEXTURE *t);
/* ndrv.c texUpload, before the texture is made: Foliage's coverage-keeping mips of a leaf / cut-out texture */
void nvegFoliageMips(struct TEXTURE *t, unsigned char *const *levels, int width, int height, int mips);
/* scene.c: a level's environment is about to be freed */
struct R3DOBJ;
void nvegLevelGone(const struct R3DOBJ *env);
/* gmscene.c drawView, just before rendFlushBlended: the view's grass (after the opaque scene, before SSAO and the
 * blended queue) */
void nvegView(struct R3D_CAMERA *cam, int index);
struct ID3D11Device;
void nvegWarm(struct ID3D11Device *dev);        /* nrd3d11.c fxWarm, a worker: the grass's shaders and states */
/* the foliage's shaders (Foliage=1): ndrv3d.c objDrawNow names the object about to be drawn (its crown measured
 * once); nrd3d11.c fxOf asks whether a draw with stage 0's texture t gets the foliage blocks (PF_FOL) and then has
 * nvegFoliageBind bind the object's constants (b13, VS and PS; samples: the frame's MSAA samples) */
struct R3DOBJ;
struct D8TEXTURE;
void nvegFoliageObject(const struct R3DOBJ *o);
int nvegFoliageTex(const struct D8TEXTURE *t);         /* a foliage material's texture */
int nvegFoliageFx(const struct D8TEXTURE *t);
void nvegFoliageBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx, int samples, const struct D8TEXTURE *t);
/* ndrv3d.c, after a shader entry of a foliage object was drawn (the first pass; also the casters'): the geometry that
 * fills its crowns out (nvegfill.h), in the same state. m, first, count: the entry's mesh and indices, fvf, stride,
 * normal, nUV: its vertices' format; tex: its leaf texture */
void nvegFillDraw(const struct R3DOBJ *o, int entry, struct NRMESH *m, unsigned fvf, int stride, int normal, int nUV,
                  int first, int count, const struct TEXTURE *tex);
/* rtshadow.c, a cascade's casters' pass open: the foliage objects that reach the square (its middle qx, qy along the
 * light's axes x, y, its half side h) into the dynamic casters' map (Foliage=1) */
void nvegCast(const float *x, const float *y, float qx, float qy, float h);
int nrFoliageShadow(int on);                            /* nrd3d11.c */
void d8ShadowBakedVertex(int on);                        /* nd8compat.c */
struct NRTEX *drvTexHw(struct TEXTURE *t);              /* ndrv.c */
int drvCastFoliage(struct R3DOBJ *o);                   /* ndrv3d.c */
/* cartrace.c (DepthTracks on straw, MATF_HAY): the straw pressed flat in a wheel's track from a to b (world), half:
 * half the band's width, life: the track's (s); nvegTrackEnd: that piece is not drawn any more though left seconds of
 * its life remain (the ring of the strip is full) */
void nvegTrack(const float *a, const float *b, float half, float life);
void nvegTrackEnd(const float *a, const float *b, float half, float left);
/* the weather's wind for the grass and the foliage (1 calm, more in rain and storm) */
float nvegWind(void);
/* the game clock of the vegetation's motion (s) */
float nvegClock(void);

/* the backend's part (nrd3d11.c): the device, its context and the dynamic shadow map of the view now (NULL when
 * the realtime shadow is not drawn); nrVegEnv draws the 2D batch first; 0 when there is no device. nrVegDone after
 * the vegetation's own draws: the next draw binds its whole pipeline again. veg's register slots: b13, t30, t31,
 * s14, s15 (nrd3d11.c keeps b0 .. b11 bound across passes) */
typedef struct NRVEGENV {
    struct ID3D11Device *dev;
    struct ID3D11DeviceContext *ctx;
    struct ID3D11ShaderResourceView *shadow;    /* Texture2DArray of the cascades (g_d8.shc, g_d8.xf.shadowVP) */
    struct ID3D11ShaderResourceView *shadowFol; /* the trees' own map (one layer, the last cascade's square); NULL */
    int samples;                    /* the frame target's samples (MSAA) */
} NRVEGENV;
int nrVegEnv(NRVEGENV *e);
void nrVegDone(void);

#endif
