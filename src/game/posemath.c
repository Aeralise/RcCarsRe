/* The table lookups of the Buggy's and the Hummer's wheel poses (src\game\carpose.c), apart from it so the 32-bit
 * harness can compare them with the original (harness\posetest.c). The tables hold a wheel's height for the arm /
 * axle angles -90 .. +89.9 degrees in steps of 0.1 (1800 entries, built by 0x505720 / 0x506730); the lookups are
 * their inverses by bisection: the lower entry of the bracket, no interpolation. Read from the disassembly
 * (0x505ed0 - 0x506017, 0x5071c0 - 0x507275). */
#include "posemath.h"

/* the angle of entry i: fild i, fmul 0.1f [0x554424], fsub 90.0f [0x55448c], left in ST0 */
static double entryAngle(int i)
{
    return (double)i * 0.1f - 90.0f;
}

/* @ 0x505ed0  the Buggy's arm angle (degrees) of wheel k whose centre is at the car-frame height y. tab: the four
 * wheels' tables (0x14dcd24). The left wheels' (0, 2) tables fall with the angle, the right wheels' (1, 3) rise:
 * above the range's high end the first / last entry, below its low end the last / first, else the bisection
 * (the middle is __ftol((hi + lo) * 0.5)). */
double poseArmAngle(const float (*tab)[POSE_STEPS], int k, float y)
{
    const float *t = tab[k];
    int lo = 0, hi = POSE_STEPS - 1;
    if (k == 0 || k == 2) {
        if (y > t[0])
            return entryAngle(0);
        if (y < t[POSE_STEPS - 1])
            return entryAngle(POSE_STEPS - 1);
        do {
            int mid = (int)((double)(hi + lo) * 0.5);
            if (y > t[mid])
                hi = mid;
            else
                lo = mid;
        } while (hi - lo > 1);
        return entryAngle(lo);
    }
    if (y > t[POSE_STEPS - 1])
        return entryAngle(POSE_STEPS - 1);
    if (y < t[0])
        return entryAngle(0);
    do {
        int mid = (int)((double)(hi + lo) * 0.5);
        if (y < t[mid])
            hi = mid;
        else
            lo = mid;
    } while (hi - lo > 1);
    return entryAngle(lo);
}

/* @ 0x5071c0  the Hummer's axle angle (degrees) for the height y in one axle's table t (the roll tables 0x14e3dcc
 * with its third argument not 0, the pitch tables 0x14e922c with 0; + axle * 0x1c20): the tables fall with the
 * angle; above the first entry the first, below the last the last, else the bisection */
double poseAxleAngle(const float *t, float y)
{
    int lo = 0, hi = POSE_STEPS - 1;
    if (y > t[0])
        return entryAngle(0);
    if (y < t[POSE_STEPS - 1])
        return entryAngle(POSE_STEPS - 1);
    do {
        int mid = (int)((double)(hi + lo) * 0.5);
        if (y > t[mid])
            hi = mid;
        else
            lo = mid;
    } while (hi - lo > 1);
    return entryAngle(lo);
}
