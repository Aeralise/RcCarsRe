/* GMR_AnimPreview (`&APV`): a 3D object turning in a widget's rectangle, seen by its own camera
 * (src\game\gmrapv.c); the main menu's cars (loaded with the interface, 0x4dd750). */
#ifndef GMRAPV_H
#define GMRAPV_H

#include "gmp.h"
#include "r3d_camera.h"

struct R3DINST;

extern struct R3DINST *g_menuCar[3];    /* 0x14ab01c instances of the prototypes Car1 .. Car3 */
extern struct R3DINST *g_menuCar2[3];   /* 0x14aa60c a second set */
extern R3D_CAMERA *g_menuCam[3];        /* 0x14aaefc from the database's CarPreview1 .. 3 */
extern R3D_CAMERA *g_menuCam2[3];       /* 0x14aa600 */

int gmrAnimPreviewProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4a9f80 */
int gmrApvSet(GMPADDR *a, struct R3DINST *obj, R3D_CAMERA *cam);                         /* 0x4aa2c0 */
int gmrApvHide(GMPADDR *a, int hide);                                                    /* 0x4aa360 */
int menuCarsLoad(void);                 /* the cars part of 0x4dd750 */
void menuCarsUnload(void);              /* the cars part of 0x4de180 */

#endif
