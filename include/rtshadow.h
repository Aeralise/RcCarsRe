/* Shadows=realtime (RcCarsRe.ini [Lighting]; not in the original): a shadow map of the dynamic objects per view
 * (src\modern\rtshadow.c). */
#ifndef RTSHADOW_H
#define RTSHADOW_H

struct R3D_CAMERA;

void rtShadowLevel(void);                       /* the level is loaded: the light's direction and the darkness */
void rtShadowRuntime(void);                     /* (Lua rc.graphics) Shadows switched to realtime in a level */
void rtShadowLevelEnd(void);
void rtShadowView(struct R3D_CAMERA *cam);      /* after the view's rendCamBegin: the map, the receivers on */
void rtShadowViewEnd(void);                     /* the receivers off */
void rtShadowViewAgain(void);                   /* VR's second eye: the first eye's map, the receivers as then */
void rtShadowFrame(void);                       /* test aid: RCCARSRE_SSAOTOGGLE / RCCARSRE_CASTTOGGLE */
int rtShadowIsCharacter(unsigned cls);          /* people, animals, guards ..: the characters' caster map */
int rtShadowMarkerDir(float *out);              /* the level's SUN_AF direction (1: there is one; texdepth.c) */
int rtShadowLightDir(float *out);               /* the realtime shadow's light (1: Shadows=realtime set it up) */
/* test aid RCCARSRE_PEOPCAM=1: view 0 circles the nearest person (1: the camera was moved, saved holds it) */
int rtShadowCamAid(struct R3D_CAMERA *cam, int view, struct R3D_CAMERA *saved);

#endif
