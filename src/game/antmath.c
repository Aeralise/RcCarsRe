/* The antenna's leaf math (research\reimpl\wheels_antenna.md 8.1, 8.3), apart from src\game\antenna.c so that the
 * 32-bit harness can link it (harness\anttest.c). */
#include <math.h>
#include "rc_base.h"
#include "antenna.h"

double x87_sin(double x);

/* @ 0x4ff3d0  the solver's force callback (0x713e28) while the antenna steps: nothing but on the last point, which
 * is pushed along the car's z axis (0x14c58b0) by (sin(angle 0x14c5900) + 1) * -100: the full push back (-200) at
 * pi / 2 (a low ceiling), about -11 with free sky (Car1's last table angle 4.24) */
void antTipForce(float angle, const float *axis, int i, int n, float *out)
{
    out[0] = 0.0f;                  /* 0x70c998 */
    out[1] = 0.0f;
    out[2] = 0.0f;
    if (i == n - 1) {
        double k = (x87_sin(angle) + 1.0f) * -100.0f;
        out[0] = (float)(axis[0] * k);
        out[1] = (float)(axis[1] * k);
        out[2] = (float)(axis[2] * k);
    }
}

/* @ 0x4fe760 (the table part)  the angle for the height h: the first row below the table's start (+ 1e-6), the last
 * above its end (- 1e-6), else the lower row of the pair around h found by bisection (no interpolation) */
float antH2FAngle(const ANTH2F *t, int n, float h)
{
    int hi = n - 1, lo = 0;
    if (!(t[0].height + 1e-06f <= h))
        return t[0].angle;
    if (!(h <= t[hi].height - 1e-06f))
        return t[hi].angle;
    do {
        int mid = (hi + lo) / 2;
        if (t[mid].height <= h) {
            if (h <= t[mid].height)
                break;              /* exactly on a row: the lower bound so far */
            lo = mid;
        } else {
            hi = mid;
        }
    } while (hi - lo > 1);
    return t[lo].angle;
}

/* @ 0x5003a0 (the conversion)  an int slider as hundredths, kept in 0 .. top (the value is read unsigned) */
float antSlider(int v, float top)
{
    float f = (float)(unsigned)v;
    if (f < 0.0f)
        return 0.0f;
    if (f <= top * 100.0f)
        return f * 0.01f;
    return top;
}
