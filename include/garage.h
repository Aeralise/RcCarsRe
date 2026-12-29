/* The garage (src\game\menugarage.c: the screen 0x4c6000 with its pages; src\game\garageprice.c: the prices). */
#ifndef GARAGE_H
#define GARAGE_H

#include "players.h"

/* garageprice.c (championship.ini through g_champIni) */
int garageCarPrice(int car, int *out);                          /* 0x49fce0 */
int garageCarSellPrice(int car, int *out);                      /* 0x49fd30 */
int garageBoosterPrice(int car, int level, int *out);           /* 0x4a0220 */
int garageBoosterSellPrice(int car, int level, int *out);       /* 0x4a02a0 */
int garageEnginePrice(int car, int level, int *out);            /* 0x4a0a80 */
int garageEngineSellPrice(int car, int level, int *out);        /* 0x4a0690 */
int garageSellValue(const PLAYER *p, int car);                  /* 0x4d64f0 */
int garageBuyCar(PLAYER *p, int car);                           /* 0x4d6190 (its arithmetic) */
int garageSellCar(PLAYER *p, int car);                          /* 0x4d6220 (its arithmetic) */

/* an upgrade page's level (0x4d5050 / 0x4d6b60 / 0x4d7450, their decision) */
enum { GU_LOCKED, GU_NEXT, GU_INSTALLED, GU_BELOW };
typedef struct GARAGEUPVIEW {
    int state;                      /* GU_*: above the next level / the next / the installed / below it */
    int buy, sell;                  /* Upgrade 0x9c4 / Downgrade 0x9c5 selectable (0x2000) */
    float blink;                    /* the status's blink period (the booster page only): 0.5 for GU_LOCKED */
    unsigned status, status2;       /* game string ids (0: empty): 0x9f00 / 0x9f01 and 0x9f02 / 0x9f03 */
    unsigned priceLine;             /* 0x9eff "Price" (GU_NEXT) */
} GARAGEUPVIEW;
void garageUpgradeView(int have, int idx, GARAGEUPVIEW *v);
int garageUpgradeBuy(PLAYER *p, int car, int part, int level);  /* 0x266 Upgrade of 0x4d44e0 / 0x4d65d0 / 0x4d6ec0 */
void garageUpgradeSell(PLAYER *p, int car, int part);           /* 0x266 Downgrade (the same pages) */

#endif
