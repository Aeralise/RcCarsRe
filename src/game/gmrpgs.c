/* GMR_Progress (`&PGS`, 0x4b8af0 - 0x4b9070): a bar with a range, a value and tick marks, drawn from the
 * Progressor texture (left and right caps, the middle, the filled part, the ticks, the marker). The race's
 * loading screen shows one (address 0x2718, made with the race widgets at _GM_INIT_REND_USER). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rhw.h"
#include "gmrwidget.h"

typedef struct PGSDATA {            /* 0x10 bytes */
    int min;                        /* +0x00 */
    int max;                        /* +0x04 */
    int value;                      /* +0x08 */
    int step;                       /* +0x0c the ticks' distance */
} PGSDATA;

static TEXTURE *s_tex;              /* 0x149ebcc "Progressor" */

/* the parts of the texture (0x56df90 - 0x56dfff) */
static const float s_uvLeft[4] = {0.0f, 0.0f, 1.0f, 0.25f};
static const float s_uvRight[4] = {1.0f, 0.0f, 0.0f, 0.25f};
static const float s_uvLeft2[4] = {0.0f, 0.25f, 1.0f, 0.5f};
static const float s_uvMiddle[4] = {0.5f, 0.0f, 1.0f, 0.25f};
static const float s_uvFill[4] = {0.5f, 0.25f, 1.0f, 0.5f};
static const float s_uvTick[4] = {0.46875f, 0.5f, 0.546875f, 0.75f};
static const float s_uvMarker[4] = {0.0f, 0.75f, 1.0f, 1.0f};

/* @ 0x4b9020  the bar (32 pixels high in the middle of the rectangle) and its inner part (26 pixels in) */
static void pgsRects(GMPADDR *self, float *outer, float *inner)
{
    float r[4], h;
    gmpGetRect(self, r);
    h = (r[3] - r[1] - 32.0f / (float)g_screenH) * 0.5f;
    r[1] += h;
    r[3] -= h;
    memcpy(outer, r, sizeof(r));
    memcpy(inner, r, sizeof(r));
    inner[0] += 26.0f / (float)g_screenW;
    inner[2] -= 26.0f / (float)g_screenW;
}

static void part(float x0, float y0, float x1, float y1, const float *uv)
{
    float r[4];
    r[0] = x0, r[1] = y0, r[2] = x1, r[3] = y1;
    r2dSprite(r, s_tex, 0xffffffffu, 4, uv);
}

static void pgsDraw(const PGSDATA *d, GMPADDR *self)
{
    float o[4], in[4], scale, x, cap = 64.0f / (float)g_screenW;
    int v;
    if (!s_tex)
        s_tex = texFind("Progressor");
    pgsRects(self, o, in);
    scale = (in[2] - in[0]) / (float)(d->max - d->min);
    x = (float)(d->value - d->min) * scale + in[0];
    part(o[0], o[1], o[0] + cap, o[3], s_uvLeft);
    part(o[0], o[1], o[0] + cap, o[3], s_uvLeft2);
    part(o[2] - cap, o[1], o[2], o[3], s_uvRight);
    part(in[0], o[1], o[2] - cap, o[3], s_uvMiddle);
    part(in[0], o[1], x, o[3], s_uvFill);
    for (v = d->min; (float)v <= (float)d->step * 0.5f + (float)d->max; v += d->step) {
        float t = (float)(v - d->min) * scale + in[0];
        part(t - 2.0f / (float)g_screenW, in[1], t + 3.0f / (float)g_screenW, in[3], s_uvTick);
    }
    part(x - 32.0f / (float)g_screenW, in[1], x + 32.0f / (float)g_screenW, in[3], s_uvMarker);
}

/* @ 0x4b8af0 */
int gmrProgressProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};      /* 0x564830 */
    PGSDATA *d = (PGSDATA *)user;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        if (!(d = (PGSDATA *)memCalloc(1, sizeof(PGSDATA)))) {
            logLevel(0, "PROGRESS: No memory\n");
            return 0;
        }
        gmpSetUserData(self, d);
        gmpSetRect(self, s_full);
        d->value = 0;
        d->min = 0;
        d->max = 10;
        d->step = 1;
        return 1;
    case GMP_DESTROY:
        memFree(d);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_RENDER:
        if (d)
            pgsDraw(d, self);
        return 1;
    case GMP_TIMER:
    case 4:
    case 9:
    case GMP_TIMER_CLASS:
    case 0x71:
    case 0x72:
    case 0x73:
    case 0x267:
    case 0x268:
    case 0x26f:
    case 0x270:
        return 1;
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM ? 1 : 0;
}

/* @ 0x4b8f70  the range, the ticks' step (at least 1); the value kept inside */
int gmrProgressSetRange(GMPADDR *a, int min, int max, int step)
{
    PGSDATA *d;
    if (!a || a->id != GMR_PGS)
        return 0;
    d = (PGSDATA *)a->user;
    d->min = min;
    d->max = max;
    d->step = step < 1 ? 1 : step;
    if (d->value < d->min)
        d->value = d->min;
    if (d->value > d->max)
        d->value = d->max;
    return 1;
}

/* @ 0x4b8fe0 */
int gmrProgressSet(GMPADDR *a, int value)
{
    PGSDATA *d;
    if (!a || a->id != GMR_PGS)
        return 0;
    d = (PGSDATA *)a->user;
    if (value < d->min)
        value = d->min;
    if (value > d->max)
        value = d->max;
    d->value = value;
    return 1;
}
