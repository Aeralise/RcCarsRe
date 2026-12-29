/* A car's look: its upgrades on the model and its paint (src\game\carsetup.c). */
#ifndef CARSETUP_H
#define CARSETUP_H

#include "players.h"

struct R3DINST;

int carSetup(int scaleTires, int hideAll, struct R3DINST *inst, struct R3DINST *inst2, int car, unsigned engine,
             unsigned booster, unsigned tire, unsigned paint);                                  /* 0x50bcd0 */
int carSetupPlayer(PLAYER *p, int car);                                                         /* 0x4acb20 */
/* 0x50c250 (the resonators' ends): the end of resonator `engine` in the instance's frame; 0: no such object */
int carSetupExhaust(struct R3DINST *inst, unsigned engine, float *endPos, float *endDir);
/* the paint's skins car_askin / car_bskin (0x49fd70; the game car's + 0x5cc8 / + 0x5cd4) */
int carSetupSkins(int car, int paint, TEXTURE **a, TEXTURE **b);
int carPaintCount(int car, int paint);      /* 0x49fd70's count: 4 when the paint's skins exist */

#endif
