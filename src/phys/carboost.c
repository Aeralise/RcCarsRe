/* The booster of a car: its full charge 0x50b960 and its frame step 0x4f3970, read from the disassembly
 * (0x50b960 - 0x50ba70, 0x4f3970 - 0x4f3b4c). Apart from carphys.c so the 32-bit harness can compare both with the
 * original (harness\posetest.c).
 *  - The charge (car data + 0x5740) is full after the physics reset (0x4f2910) and goes back up every frame at
 *    ENGINE boostSpeedUp x the booster upgrade's factor (UPGRADES.ini [BOOSTERS]) x 0.95 per second;
 *  - while the booster fires (+0x573c: the engine's boost terms in 0x4eebc0) it also falls at ENGINE
 *    boostSpeedDown per second;
 *  - it fires while Boost and Forw are held, the timer + 0x5734 is over 0.9 s and the charge is at least 0.01; when
 *    the charge runs out with the keys still held it is locked (+0x572c) until the charge is over 10.000001 (the
 *    timer restarts there, and letting the keys go clears the lock). */
#include <math.h>
#include "carboost.h"

double moveTowards(float cur, float target, float rate, float dt);     /* 0x49d8d0 (src\game\follow.c) */

/* 0x4f7540 */
static const CARENGINE *entry(const CARENGINE *tab, int model)
{
    return &tab[model >= 0 && model < 3 ? model : 0];
}

/* @ 0x50b960  the full charge: boostSpeedUp x the booster factor of this car, placed between the Buggy's with its
 * first booster (50) and the Hummer's with its last (100), rounded to a whole number */
double boostMax(const CARENGINE *tab, int model, int booster)
{
    const CARENGINE *e = entry(tab, model);
    float a = e->boostSpeedUp * e->booster[booster & 3];
    float lo = tab[1].boostSpeedUp * tab[1].booster[0];
    float hi = tab[2].boostSpeedUp * tab[2].booster[3];
    double r;
    if (a < lo)
        r = 50.0f;
    else if (a > hi)
        r = 100.0f;
    else {
        double d = (double)hi - lo;
        r = fabs(d) < 1e-06f ? 0.0 : ((double)a - lo) * 50.0f / d + 50.0f;
    }
    return (double)(int)(r + 0.5f);                     /* __ftol */
}

/* @ 0x4f3970  one frame of the booster (the caller has tested the controller state, car data + 0x5d3c -> + 4 == 1) */
void boostStep(CARBOOST *b, const CARENGINE *tab, int model, int booster, int on, float dt)
{
    const CARENGINE *e = entry(tab, model);
    float max = (float)boostMax(tab, model, booster), rate;
    double t = (double)dt + b->held, r;
    int idle = 1;
    b->held = (float)t;
    if (!on) {
        b->on = 0;
        b->lock = 0;
    } else if (t > 0.9f) {
        if (b->lock) {
            if (b->level > 10.000001f) {                /* [0x5549a8] 0x41200001 */
                idle = 0;
                b->lock = 0;
            }
        } else if (b->level < 0.01f) {
            b->lock = 1;
            b->held = 0.0f;
        } else
            idle = 0;
        b->on = 1;
    }
    r = (double)e->boostSpeedUp * e->booster[booster & 3] * 0.95f;
    rate = (float)r;
    if (r > -1e-06f)
        b->level = (float)moveTowards(b->level, max, rate, dt);
    else
        b->level = (float)moveTowards(b->level, 0.0f, (float)fabs((double)rate), dt);
    if (idle) {
        b->firing = 0;
        b->time = 0.0f;
        return;
    }
    b->time = (float)((double)dt + b->time);
    b->level = (float)moveTowards(b->level, 0.0f, e->boostSpeedDown, dt);
    b->firing = 1;
}
