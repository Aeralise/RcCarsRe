/* The geometry of GMR_VSrollBar (`&VSB`): the parts' rectangles from the widget's (0x4bdb00) and the thumb's place
 * (0x4bde60). Compared bit for bit with the original in harness\vsbtest.c (x87 order: the intermediates the
 * original keeps on the FPU stay double, the stored ones are floats). */
#include "gmrvsb.h"

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

/* @ 0x4bdb00  (after its gmpGetRect) every part gets the widget's rectangle; the up arrow ends and the track
 * starts at top of the height, the down arrow starts and the track ends at bottom; the thumb's rectangle is the
 * track's span */
void vsbLayout(GMRVSB *v, const float *r)
{
    VSBPART *p[4];
    double t;
    int i;
    p[0] = &v->up;
    p[1] = &v->down;
    p[2] = &v->thumb;
    p[3] = &v->track;
    for (i = 0; i < 4; i++) {
        p[i]->rect[0] = r[0];
        p[i]->rect[1] = r[1];
        p[i]->rect[2] = r[2];
        p[i]->rect[3] = r[3];
    }
    t = ((double)r[3] - (double)r[1]) * (double)v->top + (double)r[1];
    v->up.rect[3] = (float)t;
    v->track.rect[1] = (float)t;
    v->thumb.rect[1] = v->track.rect[1];
    t = ((double)r[3] - (double)r[1]) * (double)v->bottom + (double)r[1];
    v->down.rect[1] = (float)t;
    v->track.rect[3] = (float)t;
    v->thumb.rect[3] = (float)(((double)v->track.rect[3] - (double)v->track.rect[1]) + (double)v->track.rect[1]);
}

/* @ 0x4bde60  the thumb: at most 0.325 of the track's height wide (else as high as 3.0769 x its width), centred,
 * moved along the track by pos of (count - page); at the top when every row fits */
int vsbThumbRect(const GMRVSB *v, float *out)
{
    const float *t;
    double hq, len, off;
    float w;
    if (!v || !out)
        return 0;
    t = v->thumb.rect;
    out[0] = t[0];
    out[1] = t[1];
    out[2] = t[2];
    out[3] = t[3];
    w = (float)((double)t[2] - (double)t[0]);
    hq = ((double)t[3] - (double)t[1]) * (double)kf(0x3ea66666);       /* 0.325 */
    if ((double)w > hq) {                       /* (fcomp: not below, not equal) */
        double x = (((double)t[2] + (double)t[0]) - hq) * (double)kf(0x3f000000);
        out[0] = (float)x;
        out[2] = (float)(x + hq);
        len = (double)t[3] - (double)t[1];
    } else {
        double y;
        len = (double)w * (double)kf(0x4044ec4f);                       /* 3.0769231 */
        y = (((double)t[1] + (double)t[3]) - len) * (double)kf(0x3f000000);
        out[1] = (float)y;
        out[3] = (float)(y + len);
    }
    off = ((double)v->up.rect[3] - (double)v->up.rect[1]) * (double)kf(0x3e3ca1af);   /* 0.18421052 */
    off = off + (((double)t[3] - (double)t[1]) - len) * (double)kf(0x3f000000);
    off = off + len * (double)kf(0x3e100000);                          /* 0.140625 */
    if (v->page < v->count)
        off = (double)v->pos * off * 2.0 / (double)(v->count - v->page) - off;
    else
        off = -off;
    out[1] = (float)(off + (double)out[1]);
    out[3] = (float)(off + (double)out[3]);
    return 1;
}
