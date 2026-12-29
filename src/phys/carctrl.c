/* The value of a car's control (car data + 0x574c + 8 * action), as the steering 0x4f2ed0 reads it through
 * 0x4f3220; compared with the original by harness\inptest.c. */
#include <math.h>
#include "gminput.h"

/* @ 0x4f3220 (the arithmetic; the original finds sens itself: Input/Joy1Sens for the car of 0x4870c0(0),
 * Joy2Sens for 0x4870c0(1), else 50)  the value clamped to [0, 1]; with flag 4 (an analogue joystick key, the car's
 * copy 0x4fc823 of the map's bit 1) it is raised to the power 2 ^ s with s = (sens - 50) * -0.02 in [-1, 1]: the
 * sensitivity 50 is linear, 0 squares the value, 100 takes its square root. The original keeps the x87 result
 * (the CRT's _CIpow 0x547a70 twice) unrounded for its caller. */
double carCtrlValue(float value, unsigned flags, int sens)
{
    float v = value, s;
    if (v < 0.0f)
        v = 0.0f;
    else if (v > 1.0f)
        v = 1.0f;
    if (!(flags & 4))
        return v;
    s = (float)(((double)(unsigned)sens - 50.0f) * -0.02f);
    if (s < -1.0f)
        s = -1.0f;
    else if (s > 1.0f)
        s = 1.0f;
    return pow((double)v, pow(2.0, (double)s));
}
