/* The race's loading of the native renderer (RC_NATIVE_RENDER; new code, not in the original game): nload.c. How a feature joins in:
 * research\reimpl\loading_stutter.md. */
#ifndef NLOAD_H
#define NLOAD_H

struct R3D_CAMERA;

/* gmload.c's steps of its own: -1 again next frame, 1 done (LOAD_TEXTURES: 0 a texture is refused, as texLoadAll) */
int nloadTextures(void);
int nloadWarm(void);
void nloadBegin(void);                          /* a level starts to load */
void nloadClosing(void);                        /* the game is being closed */
void nloadRace(void);                           /* it is loaded, the race screen is up */
void nloadLevelGone(int failed);                /* its environment goes (gmscene.c GMP_TERM_MAP); 1: the load failed */
int nloadProgress(int step, int last);          /* the bar, 0 .. 100 */
int nloadBusy(void);                            /* a level loads: no frame cap */
int nloadStepAlone(int step);                   /* 1: the step ends the frame's steps */
void nloadDraw(void);                           /* gmload.c GMP_RENDER, before the loading screen: the hidden view */
void gmSceneWarmDraw(void);                      /* gmscene.c: the race's views */
int nloadCamera(struct R3D_CAMERA *cam, int view);      /* gmwin.c, after the owner's 0x66: the hidden view's place */

#endif
