/* Leaf functions of the race screen's markers and HUD parts: the checkpoint markers' alpha (0x52b340, compared
 * bit for bit with the original by harness\hudtest.c) and the 3D arrow's colour (inline code of 0x4b10b0, so not
 * comparable as a function). The original keeps intermediate values on the x87 stack; the doubles here follow the
 * disassembly. */
#include <math.h>
#include "racelogic.h"

/* @ 0x52b340  the alpha of checkpoint cp's marker for a view whose next checkpoint is `next`: 50 for the others;
 * the next one's swings between 50 and 250 with the blink timer (0x165c530, 0.4 -> 0) and its phase (0x575f8c):
 * phase != 0: 50 + 500 t (falling), phase 0: 250 - 500 t (rising). (The original returns the truncated value in
 * eax; its callers take the low byte.) */
int cpMarkerAlpha(int cp, int next, float timer, int phase)
{
    double v;
    if (cp != next)
        return 0x32;
    if (phase != 0) {
        if (timer < 0.0f)
            v = 50.0;
        else if (timer > 0.4f)
            v = 250.0;
        else
            v = (double)timer * 500.0f + 50.0f;
    } else {
        if (timer < 0.0f)
            v = 250.0;
        else if (timer > 0.4f)
            v = 50.0;
        else
            v = 250.0f - (double)timer * 500.0f;
    }
    return (int)v & 0xff;
}

/* @ 0x4b10b0 (0x4b1188 - 0x4b1267)  the direction arrow's colour from the share of the way to the next checkpoint
 * still ahead (1 far .. 0 there): w = the value x 512 (0 below 0, 512 above 1) as a 16-bit number; red =
 * min(512 - w, 255), green = min(w, 235), blue 0, alpha 255: green far away, yellow half way, red at the
 * checkpoint. */
unsigned arrowColor(float value)
{
    double f;
    int w, r, g;
    if (value < 0.0f)
        f = 0.0;
    else if (value > 1.0f)
        f = 512.0;
    else
        f = (double)value * 512.0f;
    w = (int)f & 0xffff;
    r = 0x200 - w;
    if (r > 0xff)
        r = 0xff;
    g = w > 0xeb ? 0xeb : w;
    return ((((unsigned)r | 0xffffff00u) << 8) | ((unsigned)g & 0xff)) << 8;
}

/* @ 0x4b3210 (its arithmetic)  the split screen dial's four angles (degrees): out[0] the booster's maximum, out[1]
 * its charge (the half a0 .. a1, values of fullA), out[2] the speed's mark, out[3] the speed (b0 .. b1, of fullB).
 * A full value under 1e-6: the booster's angles are a0, the speed's 0 (the original adds a0 to its 0, not b0). */
void splitDialAngles(float a0, float a1, float b0, float b1, float charge, float chargeMax, float fullA, float speed,
                     float mark, float fullB, float *out)
{
    out[0] = (float)((fabsf(fullA) >= 1e-06f ? (((double)a1 - a0) * chargeMax) / fullA : 0.0) + a0);
    out[1] = (float)((fabsf(fullA) >= 1e-06f ? (((double)a1 - a0) * charge) / fullA : 0.0) + a0);
    out[2] = fabsf(fullB) >= 1e-06f ? (float)((((double)b1 - b0) * mark) / fullB + b0) : 0.0f;
    out[3] = fabsf(fullB) >= 1e-06f ? (float)((((double)b1 - b0) * speed) / fullB + b0) : 0.0f;
}
