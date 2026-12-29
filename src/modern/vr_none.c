/* VR in the Linux build (new code, not in the original; 2026-11-17): none. VR is OpenXR with Direct3D 11
 * (src\modern\vr.c, d8d3d11.c), which stays Windows-only; these are its entry points answering "no session", so the
 * game's calls (the frame pacing, the cameras, the poll) take their non-VR paths. [VR] Vr=1 is logged and
 * ignored (d3d8emu.c). */
#include <windows.h>
#include "vr.h"

int vrInstanceInit(LUID *luid, int *minLevel)
{
    (void)luid, (void)minLevel;
    return 0;
}

int vrSessionInit(struct ID3D11Device *dev, int deskW, int deskH)
{
    (void)dev, (void)deskW, (void)deskH;
    return 0;
}

void vrTerm(void)
{
}

int vrRunning(void)
{
    return 0;
}

double vrFrameStep(void)
{
    return 0.0;
}

void vrPoll(void)
{
}

void vrRecentre(void)
{
}

int vrMirrorBand(void)
{
    return 0;
}

int vrMirrorEye(void)
{
    return 0;
}

void vrFrameBegin(void)
{
}

int vrFrameShouldRender(void)
{
    return 0;
}

int vrFrameStereoOk(void)
{
    return 0;
}

void vrFrameEnd(int stereo, int quad)
{
    (void)stereo, (void)quad;
}

int vrEyeSetup(int eye, struct R3D_CAMERA *cam, const struct R3D_CAMERA *base, int *w, int *h)
{
    (void)eye, (void)cam, (void)base, (void)w, (void)h;
    return 0;
}

struct ID3D11Texture2D *vrEyeImage(int eye)
{
    (void)eye;
    return NULL;
}

void vrEyeRelease(int eye)
{
    (void)eye;
}

float vrVignette(void)
{
    return 0.0f;
}

struct ID3D11Texture2D *vrQuadImage(void)
{
    return NULL;
}

void vrQuadRelease(void)
{
}

void vrNoteCar(const struct R3D_CAMERA *cam, const float *com, const float *matrix)
{
    (void)cam, (void)com, (void)matrix;
}
