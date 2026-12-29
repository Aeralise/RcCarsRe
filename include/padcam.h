/* Modern PadCamera ([Controls] PadCamera, not in the original): the pad's right stick orbits the race camera about
 * the car (src\modern\padcam.c), on top of the original follow camera of src\game\carcam.c. */
#ifndef PADCAM_H
#define PADCAM_H

typedef struct PADCAMVIEW {         /* the orbit of this frame for one view (padCamFrame) */
    float yaw;                      /* degrees about the world's vertical through the car, + = to the car's left */
    float pitch;                    /* degrees of elevation added about the car, + = higher */
    float weight;                   /* 0 .. 1: how much of the modern wall / ground fix is applied */
} PADCAMVIEW;

void padCamReset(int player);
/* the orbit of the player's view this frame (dt: the game's frame time); 0: none, the original camera exactly */
int padCamFrame(int player, float dt, PADCAMVIEW *o);
/* before the original's adjust callback: pos and the basis turned about the car's point C */
void padCamRotate(const PADCAMVIEW *o, const float *C, float *pos, float *right, float *up, float *dir);
/* after it: the camera kept in front of the level's walls (from the car) and above the ground under it, the basis
 * turned so the car stays where it was in the picture */
void padCamCollide(const PADCAMVIEW *o, const float *C, float *pos, float *right, float *up, float *dir);

/* MouseCamera ([Controls] MouseCamera): the raw mouse motion (WM_INPUT), its capture once a frame, and the motion
 * since the last read (also the developer mode's noclip steering) */
#include <windows.h>
void mouseCamRawInput(LPARAM lp);
void mouseCamFrameEnd(void);
int mouseCamCaptured(void);
int mouseCamTake(int *dx, int *dy);

#endif
