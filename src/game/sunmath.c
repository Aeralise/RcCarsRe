/* The sun and lens flare's leaf functions (the address 'SUN$', src\game\sunflare.c): the projection of a camera-space
 * point onto the near-plane window (0x406f20), the window to the viewport's pixels (0x479b20), the flare's alpha
 * by the sun's distance from the view's centre (0x479538 .. 0x479777, inline in 0x479250) and the fade of the
 * flare's state (0x4797c0's first part). 0x406f20 and 0x479b20 are compared with the original in the harness
 * (harness\suntest.c). */
#include <math.h>
#include "r3d_camera.h"
#include "sunflare.h"

/* @ 0x406f20  a camera-space point on the near-plane window: times nearZ, divided by its depth for a perspective
 * camera (flag 1; a depth under 1e-6 multiplies by 1e6 instead) */
void camViewToWin(const R3D_CAMERA *cam, const float *p, float *out)
{
    float n = cam->nearZ;
    if (!(cam->flags & 1)) {
        out[0] = n * p[0];
        out[1] = n * p[1];
        return;
    }
    if (fabsf(p[2]) < 1e-06f) {
        out[0] = (float)((double)(n * p[0]) * 1e+06);
        out[1] = (float)((double)(n * p[1]) * 1e+06);
        return;
    }
    out[0] = n * p[0] / p[2];
    out[1] = n * p[1] / p[2];
}

/* @ 0x479b20  the near-plane window to the viewport's pixels (y downwards) */
void sunWinToScreen(const R3D_CAMERA *cam, float *out, const float *win)
{
    out[0] = (win[0] - cam->winX) * cam->scaleX + cam->vpX;
    out[1] = ((cam->winH + cam->winY) - win[1]) * cam->scaleY + cam->vpY;
}

/* one axis of 0x479538 ..: 255 at the centre, falling linearly to 0 at lim (d < 0: 255; d > lim: 0; |lim| < 1e-6:
 * 0) */
static double axisAlpha(float d, float lim)
{
    if (d < 0.0f)
        return 255.0;
    if (!(d <= lim))
        return 0.0;
    if (fabsf(lim) < 1e-06f)
        return 0.0;
    return 255.0 - (double)d * 255.0 / (double)lim;
}

/* @ 0x479538 (inside 0x479250)  the flare's alpha 0 .. 255: the smaller of the two axes' alphas, each by the sun's
 * distance |s - c| from the viewport's centre c against c plus half the sun disc's size there (the disc's half
 * width vpW * SizeSun / 2, its half height that / (vpW / vpH * 0.75)); truncated (__ftol) */
int sunFlareAlpha(const R3D_CAMERA *cam, const float *scr, float sizeSun)
{
    float cx = cam->vpW * 0.5f + cam->vpX, cy = cam->vpH * 0.5f + cam->vpY;
    float hw = cam->vpW * sizeSun * 0.5f;
    float hh = hw / (cam->vpW / cam->vpH * 0.75f);
    float dx = fabsf(scr[0] - cx), dy = fabsf(scr[1] - cy);
    double ax = axisAlpha(dx, cx + hw), ay = axisAlpha(dy, hh + cy);
    return (int)(unsigned char)(int)(ay <= ax ? ay : ax);
}

/* @ 0x4797c0 (its first part)  the flare's fade 0 .. 1 by its state: 3 shown 1; 2 fading out: timer / fadeTime
 * (1 above it, 0 below 0); 1 fading in: 1 - timer / fadeTime (1 below 0, 0 above fadeTime); a fade time under 1e-6
 * gives 0; any other state 0 (nothing is drawn) */
float sunFlareFade(int state, float timer, float fadeTime)
{
    switch (state) {
    case 3:
        return 1.0f;
    case 2:
        if (timer < 0.0f)
            return 0.0f;
        if (!(timer <= fadeTime))
            return 1.0f;
        if (fabsf(fadeTime) < 1e-06f)
            return 0.0f;
        return timer / fadeTime;
    case 1:
        if (timer < 0.0f)
            return 1.0f;
        if (!(timer <= fadeTime))
            return 0.0f;
        if (fabsf(fadeTime) < 1e-06f)
            return 0.0f;
        return 1.0f - timer / fadeTime;
    }
    return 0.0f;
}
