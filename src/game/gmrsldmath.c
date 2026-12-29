/* The value steps of GMR_Slider (`&SLD`, include\gmrslider.h): leaves without the gmp calls, compared bit for bit
 * with the original's functions in the harness (harness\sldtest.c; the original's notification and sound are
 * skipped there by a NULL address). The press animation (+0xbc 0.2 s, +0xc0 the direction) is set by every step,
 * changed or not, as in the original. */
#include <math.h>
#include "gmrslider.h"

#define FTOL(x) ((int)(x))          /* the original's _ftol 0x547e2c: truncation */

static void pressed(GMRSLIDER *s, int down)
{
    s->press = 0.2f;                /* 0x3e4ccccd */
    s->pressDown = down;
}

/* @ 0x4bae60  one step down, at least to the minimum */
int sldDec(GMRSLIDER *s)
{
    int changed = 0;
    if (s->min < s->value) {
        int v = s->value - s->step;
        s->value = v <= s->min ? s->min : v;
        changed = 1;
    }
    pressed(s, 1);
    return changed;
}

/* @ 0x4baef0  one step up, at most to the maximum */
int sldInc(GMRSLIDER *s)
{
    int changed = 0;
    if (s->value < s->max) {
        int v = s->value + s->step;
        s->value = v < s->max ? v : s->max;
        changed = 1;
    }
    pressed(s, 0);
    return changed;
}

/* @ 0x4baf80 */
int sldToMin(GMRSLIDER *s)
{
    int changed = 0;
    if (s->min < s->value) {
        s->value = s->min;
        changed = 1;
    }
    pressed(s, 1);
    return changed;
}

/* @ 0x4bafd0 */
int sldToMax(GMRSLIDER *s)
{
    int changed = 0;
    if (s->value < s->max) {
        s->value = s->max;
        changed = 1;
    }
    pressed(s, 0);
    return changed;
}

/* @ 0x4bb020  the value v (a click on the bar: the offset from the bar's left end in value units, the minimum is
 * not added - as in the original) rounded to the step, then clamped; the press shows the way it went */
int sldSetStepped(GMRSLIDER *s, int v)
{
    int old = s->value, changed = 0;
    if (old != v) {
        float step = (float)s->step;
        double x = (double)v;       /* (fild: exact) */
        int r;
        if (fabsf(step) >= 1e-06f) {
            if (x > 0.0)
                x = (double)FTOL(x / step + 0.5) * step;
            else if (x < 0.0)
                x = (double)FTOL(x / step - 0.5) * step;
            else
                x = 0.0;
        }
        r = FTOL(x);
        if (r < s->min)
            r = s->min;
        if (s->max <= r)
            r = s->max;
        s->value = r;
        changed = 1;
    }
    if (old < s->value)
        pressed(s, 0);
    else if (s->value < old)
        pressed(s, 1);
    return changed;
}

/* @ 0x4bad70  the range and the step (at least 1); the value clamped into it */
void sldSetRange(GMRSLIDER *s, int min, int max, int step)
{
    int v;
    s->min = min;
    s->max = max;
    s->step = step < 1 ? 1 : step;
    v = s->value <= s->min ? s->min : s->value;
    s->value = s->max <= v ? s->max : v;
}

/* @ 0x4bae00 */
void sldSetValue(GMRSLIDER *s, int v)
{
    if (v <= s->min)
        v = s->min;
    if (s->max <= v)
        v = s->max;
    s->value = v;
}
