/* the native renderer (RC_NATIVE_RENDER), [Nature] Fur3D: the dog's coat as real hair (src\native\nfur.c). New code, not in the
 * original game. */
#ifndef NFUR_H
#define NFUR_H

struct R3DOBJ;
struct TEXTURE;
struct ID3D11Device;
struct ID3D11DeviceContext;

/* material.c: a key of a materials.ini section (fur, furDensity, furMask); 1: it was one */
void nfurKeysReset(void);
int nfurKey(const char *mod, const char *pat, const char *key, const char *val);
/* ndrv3d.c, after a shader entry of an instance was drawn: the hairs' shells to draw over it (0: none); its buffers and
 * constants are ready for nfurBind then */
int nfurObject(const struct R3DOBJ *o, int first, int count, const struct TEXTURE *tex);
/* nrd3d11.c, a bound draw of the fur: b12, t36 .. t38 (VS), t36, t37, s13 (PS) */
void nfurBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx);
void nfurUnbind(struct ID3D11DeviceContext *ctx);
void nfurWarm(struct ID3D11Device *dev);                /* the start: the hairs' volume, before the first race */
void nfurRelease(void);
void nvegTimerBegin(void *timer, struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx);     /* nveg.c */
void nvegTimerEnd(void *timer, struct ID3D11DeviceContext *ctx, int items);
struct NRMESH;
int nrFurDraw(struct NRMESH *m, int first, int count, int shells);  /* nrd3d11.c */

/* the shader blocks (nrd3d11.c genVS / genPS, PF_FUR) */
extern const char g_nfurLib[], g_nfurVs[], g_nfurPsIn[], g_nfurPs[], g_nfurLight[];

#endif
