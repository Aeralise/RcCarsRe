/* The booster of a car (src\phys\carboost.c): the charge and the firing state in the car's data (+0x5728 ..
 * +0x5740), stepped once a frame by 0x4f3970. */
#ifndef CARBOOST_H
#define CARBOOST_H

#include "carset.h"

typedef struct CARBOOST {           /* car data + 0x5728 */
    int on;                         /* +0x5728 Boost (with Forw) held and past the 0.9 s gate */
    int lock;                       /* +0x572c the charge ran out while held: no firing until it is over 10 */
    int unk5730;                    /* +0x5730 not referenced by 0x4f3970 */
    float held;                     /* +0x5734 a timer: every frame + dt, 0 when the charge runs out */
    float time;                     /* +0x5738 seconds of the current firing */
    int firing;                     /* +0x573c the booster fires (the engine's boost terms, 0x4eebc0) */
    float level;                    /* +0x5740 the charge, 0 .. boostMax */
} CARBOOST;

/* 0x50b960: the full charge, 50 .. 100, of a car's booster upgrade; tab: the three ENGINE entries (0x14c5010) */
double boostMax(const CARENGINE *tab, int model, int booster);
/* 0x4f3970 (after its test of the controller state): one frame; on = Boost and Forw held */
void boostStep(CARBOOST *b, const CARENGINE *tab, int model, int booster, int on, float dt);

#endif
