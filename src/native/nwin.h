/* the native renderer (RC_NATIVE_RENDER): the lit windows of the houses at night, [Lighting] LampLights (src\native\nwin.c; new
 * code, not in the original game, whose windows are dark paint in the walls' pictures). docs\modding\MATERIALS.en.md
 * documents the keys of materials.ini. */
#ifndef NWIN_H
#define NWIN_H

struct R3D_CAMERA;
struct R3DOBJ;

/* material.c: a mod's materials.ini is about to be read (again); one key of its section [pat] (1: it was a window key) */
void nwinReset(void);
int nwinKey(const char *mod, const char *pat, const char *key, const char *val);
int matGlob(const char *pat, const char *s);            /* material.c: '*' any run, '?' one character, no case */
/* gmscene.c drawView: the view's lit windows, light added over the level. towns 0: after nvegView, the houses'; 1: after
 * rendFlushBlended, the painted towns' (their pictures' sky is see-through, so they are drawn in the blended queue) */
void nwinView(struct R3D_CAMERA *cam, int towns);
struct ID3D11Device;
void nwinWarm(struct ID3D11Device *dev);        /* nrd3d11.c fxWarm, a worker: the shaders and states */
/* scene.c: a level's environment is about to be freed */
void nwinLevelGone(const struct R3DOBJ *env);
struct ID3D11ShaderResourceView *nrTexView(struct NRTEX *t);    /* nrd3d11.c: a game texture for an own pass */

#endif
