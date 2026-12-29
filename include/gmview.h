/* The views (0x487190 - 0x4873c0): up to 10 cameras the scene ('&SCN', GMR_StatScene 0x4804a0) draws every frame,
 * one per player on the screen (two in split screen); see src\core\gmscene.c. */
#ifndef GMVIEW_H
#define GMVIEW_H

#include "r3d_camera.h"

typedef struct GMVIEW {             /* 0x240 bytes */
    R3D_CAMERA cam;                 /* +0x000 */
    struct GMPADDR *owner;          /* +0x234 the address that moves it: the holder of focus slot 12 + index */
    void *ownerParam;               /* +0x238 the parameter of 0x487320 (0 when the focus changed elsewhere) */
    int index;                      /* +0x23c */
} GMVIEW;

R3D_CAMERA *viewCreate(const float *rect, int index);              /* 0x487190 rect x0, y0, x1, y1 in pixels */
int viewDestroy(R3D_CAMERA *view);                                  /* 0x487280 */
int viewCount(void);                                                /* 0x4872f0 */
R3D_CAMERA *viewGet(int index);                                     /* 0x487300 */
int viewSetOwner(R3D_CAMERA *view, struct GMPADDR *addr, void *param);  /* 0x487320 */
struct GMPADDR *viewGetOwner(R3D_CAMERA *view, void **param);          /* 0x487370 */
R3D_CAMERA *viewFindByOwner(struct GMPADDR *addr);                     /* 0x4873c0 (by the object's address) */

int gmrStatSceneProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);   /* 0x4804a0 */
extern struct GMPADDR *g_sceneAddr;                                 /* 0x147ff3c '&SCN' 0x2713 */
int gmSceneCreateAddress(void);                                     /* the '&SCN' part of 0x48f350 */
#ifdef RC_NATIVE_RENDER
void gmSceneDrawMenuView(R3D_CAMERA *view);                         /* native renderer: the 3D menu's view, as a race view */
int gmSceneFixCam(R3D_CAMERA *view, int index);                     /* native renderer test aid RCCARSRE_FIXCAM */
#endif

#endif
