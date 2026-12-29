/* VR through OpenXR (RcCarsRe.ini [VR] Vr=1 or the command line switch -vr; not in the original).
 * src\modern\vr.c talks to the OpenXR runtime (instance, session, swapchains, frame loop, events); the Direct3D 11
 * side (eye targets, the HUD target, the blits into the runtime's images, the desktop mirror) is in d3d8emu.c, the
 * per-eye scene in gmscene.c. See rebuild\README.md (VR) and research\graphics\rendering_pipeline.md section 17. */
#ifndef VR_H
#define VR_H

#include <windows.h>

struct ID3D11Device;
struct ID3D11Texture2D;
struct R3D_CAMERA;

enum { VRHUD_CAMERA, VRHUD_CAR };           /* [VR] VrHud */
enum { VRQUAD_NONE, VRQUAD_HUD, VRQUAD_SCREEN, VRQUAD_MENU };   /* MENU: the HUD target with the pause menu /
                                                                 * the results over the race in stereo */

/* the race's HUD target (and the quad) is this much taller than the game's screen in VR: a band under the screen
 * where the 3D direction arrow and its brackets go (cockpit.c), off the car (the user, 2026-11-15) */
#define VR_HUD_BAND 0.2f
#define VR_HUD_H(h) ((int)((float)(h) * (1.0f + VR_HUD_BAND) + 0.5f))

#define VR_WORLD_SCALE 1.0f                 /* game metres per real metre (the game's units are metres) */
#define CAMF_OFFCENTER 0x40000000u          /* R3D_CAMERA.flags (rebuild only): the projection from the near-plane
                                             * window (an eye's asymmetric field of view), drv3d.c camBegin */

/* ---- vr.c ---- */
/* before the Direct3D 11 device: the loader, a runtime and a headset; *luid: the adapter the runtime wants, *minLevel
 * its least feature level. 0: no VR (logged; the game runs on the desktop as without it); 2: the test aid
 * RCCARSRE_VRFAKE (no runtime, any adapter) */
int vrInstanceInit(LUID *luid, int *minLevel);
/* after the device: the session, its spaces and swapchains (eyes w x h from the runtime x VrFov, the quad deskW x
 * deskH). 0: no VR (logged, everything released) */
int vrSessionInit(struct ID3D11Device *dev, int deskW, int deskH);
void vrTerm(void);
int vrRunning(void);                        /* a session runs: the runtime paces the frames (xrWaitFrame) */
double vrFrameStep(void);                   /* the step of the runtime's predicted display times in seconds (0: none) */
void vrPoll(void);                          /* events, the recentre key / button, focus loss -> the pause menu */
void vrRecentre(void);                      /* the next frame's head pose becomes the seat's centre */
int vrMirrorBand(void);                     /* test aid: the mirror shows the HUD's band too (squeezed) */
int vrMirrorEye(void);                      /* the eye the desktop mirror shows (0; the test aid can ask for 1) */
/* d8BeginScene / d8Present */
void vrFrameBegin(void);                    /* xrWaitFrame + xrBeginFrame, the eyes' and the head's poses */
int vrFrameShouldRender(void);              /* this frame's layers are shown */
int vrFrameStereoOk(void);                  /* ... and both eyes' poses are valid */
void vrFrameEnd(int stereo, int quad);      /* the layers (stereo: both eyes drawn; quad: VRQUAD_*), xrEndFrame */
/* the eyes */
int vrEyeSetup(int eye, struct R3D_CAMERA *cam, const struct R3D_CAMERA *base, int *w, int *h);
struct ID3D11Texture2D *vrEyeImage(int eye);    /* acquired and waited for; vrEyeRelease after the blit */
void vrEyeRelease(int eye);
float vrVignette(void);                     /* the soft edge (fraction of the image) with VrFov < 100, else 0 */
struct ID3D11Texture2D *vrQuadImage(void);  /* the HUD / screen quad's image */
void vrQuadRelease(void);
/* the race camera of view 0 and its car this frame (carcam.c carCamApply): the car HUD's panel follows the car */
void vrNoteCar(const struct R3D_CAMERA *cam, const float *com, const float *matrix);

/* ---- d3d8emu.c ---- */
int d8VrWorld(void);                        /* this frame draws the race scene per eye (the HUD into its own target) */
int d8VrEyeBegin(int eye, int w, int h);    /* the following draws go into the eye's target (cleared) */
void d8VrEyeEnd(int eye);                   /* resolved and copied into the runtime's image; the HUD target again */

/* ---- gmscene.c ---- */
int sceneVrWanted(void);                    /* the race screen with one view, nothing over it hides it: stereo */
int sceneVrMenu(void);                      /* ... and a screen over it (the pause menu, the results, a box) */

#endif
