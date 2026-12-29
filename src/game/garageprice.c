/* The garage's prices (Scripts\championship.ini through g_champIni 0x149afb0): a car's price (section "Car<n>",
 * AccessCash), the booster's and the engine's ("resonator") prices per level ("Boost-Car<n>" / "Resonator-Car<n>",
 * Level1 .. Level3), what the player gets back when selling (the price times 0.9f, fild / fmul / __ftol, so
 * truncated), and the whole value of a player's car (0x4d64f0). The original's tires pages and its car sale price
 * the tires with the resonator's table too (0x4d7230, 0x4d64f0: 0x4a0690 for value[2]); the "Tires-Car<n>" sections
 * are only read by 0x4e69d0. Kept as the original. Pure arithmetic on the profile, compared bit for bit in
 * harness\garagetest.c. */
#include <stdio.h>
#include "gm.h"
#include "race.h"
#include "players.h"
#include "garage.h"

static const float kSell = 0.9f;        /* 0x554768 */

/* fild / fmul dword [0x554768] / __ftol (0x547e2c, truncation): exact in double for every int */
static int sellOf(int price)
{
    return (int)((double)price * (double)kSell);
}

/* @ 0x49fce0  the price of car 0 .. 2 (championship.ini "Car%i" AccessCash) */
int garageCarPrice(int car, int *out)
{
    char sect[0x10];
    if (car < 0 || car >= 3)
        return 0;
    sprintf(sect, "Car%i", car + 1);
    return iniGetInt(g_champIni, sect, "AccessCash", out) == 1;
}

/* @ 0x49fd30  what selling the bare car gives back */
int garageCarSellPrice(int car, int *out)
{
    *out = 0;
    if (!garageCarPrice(car, out))
        return 0;
    *out = sellOf(*out);
    return 1;
}

static int levelPrice(const char *fmt, int car, int level, int *out)
{
    char sect[0x20], key[0x20];
    if (car < 0 || car >= 3 || level < 0 || level >= 3)
        return 0;
    sprintf(sect, fmt, car + 1);
    sprintf(key, "Level%i", level + 1);
    return iniGetInt(g_champIni, sect, key, out) == 1;
}

/* @ 0x4a0220  the price of booster level + 1 (level 0 .. 2) */
int garageBoosterPrice(int car, int level, int *out)
{
    return levelPrice("Boost-Car%i", car, level, out);
}

/* @ 0x4a02a0 */
int garageBoosterSellPrice(int car, int level, int *out)
{
    *out = 0;
    if (!garageBoosterPrice(car, level, out))
        return 0;
    *out = sellOf(*out);
    return 1;
}

/* @ 0x4a0a80  the price of engine (resonator) level + 1; the tires' pages use it too */
int garageEnginePrice(int car, int level, int *out)
{
    return levelPrice("Resonator-Car%i", car, level, out);
}

/* @ 0x4a0690 */
int garageEngineSellPrice(int car, int level, int *out)
{
    *out = 0;
    if (!garageEnginePrice(car, level, out))
        return 0;
    *out = sellOf(*out);
    return 1;
}

/* @ 0x4d64f0  the player's car sold with its upgrades: the car's sell price and every installed level's (the
 * tires' levels at the resonator's prices, as the original) */
int garageSellValue(const PLAYER *p, int car)
{
    const PLAYERCAR *c = &p->cars[car];
    int sum, part, i;
    garageCarSellPrice(car, &sum);
    for (i = 0; i < c->value[0]; i++) {
        garageBoosterSellPrice(car, i, &part);
        sum += part;
    }
    for (i = 0; i < c->value[1]; i++) {
        garageEngineSellPrice(car, i, &part);
        sum += part;
    }
    for (i = 0; i < c->value[2]; i++) {
        garageEngineSellPrice(car, i, &part);
        sum += part;
    }
    return sum;
}

/* a part's price table: the booster's own, the engine's and the tires' both the resonator's (0x4d6940 / 0x4d7230,
 * 0x4d65d0 / 0x4d6ec0: 0x4a0a80 / 0x4a0690 for value[1] and value[2]) */
static int partPrice(int part, int car, int level, int *out)
{
    return part == 0 ? garageBoosterPrice(car, level, out) : garageEnginePrice(car, level, out);
}

static int partSellPrice(int part, int car, int level, int *out)
{
    return part == 0 ? garageBoosterSellPrice(car, level, out) : garageEngineSellPrice(car, level, out);
}

/* @ 0x4d5050 / 0x4d6b60 / 0x4d7450 (their decision)  the shown level idx (the level enum's index 0 .. 2) of a part
 * of which `have` levels are installed: above the next one "Not available" (0x9f00, blinking 0.5 s - only the
 * booster page blinks, 0x4d52c8), the next one buyable with its price ("Price:" 0x9eff), the installed one sellable
 * ("INSTALLED" 0x9f01, "Sell part for" 0x9f02 + its sell price), below it "You have to sell previous upgrade
 * first!" (0x9f03). Upgrade (0x9c4) / Downgrade (0x9c5) selectable (0x2000) only for the next / installed level. */
void garageUpgradeView(int have, int idx, GARAGEUPVIEW *v)
{
    v->buy = v->sell = 0;
    v->blink = 0.0f;
    v->status = v->status2 = v->priceLine = 0;
    if (have < idx) {
        v->state = GU_LOCKED;
        v->status = 0x9f00;
        v->blink = 0.5f;                /* 0x3f000000 */
    } else if (have == idx) {
        v->state = GU_NEXT;
        v->buy = 1;
        v->priceLine = 0x9eff;
    } else if (have == idx + 1) {
        v->state = GU_INSTALLED;
        v->sell = 1;
        v->status = 0x9f01;
        v->status2 = 0x9f02;
    } else {
        v->state = GU_BELOW;
        v->status2 = 0x9f03;
    }
}

/* @ 0x4d46b1 / 0x4d67a8 / 0x4d7098 (0x266 Upgrade of 0x4d44e0 / 0x4d65d0 / 0x4d6ec0, its arithmetic)  the level
 * `level` (the enum's index) of part 0 booster / 1 engine / 2 tires bought for car: refused for a car outside 0 .. 2
 * or when the price is beyond the cash; else the price paid and the installed count + 1 (the original does not
 * compare the level with the installed count: the page only lets Upgrade through for the next level). The original's
 * price stays unset when championship.ini has no price (then the stack slot of the message, 0x266); 0 here. */
int garageUpgradeBuy(PLAYER *p, int car, int part, int level)
{
    int price = 0;
    if (car < 0 || car >= 3)
        return 0;
    partPrice(part, car, level, &price);
    if (p->points < price)
        return 0;
    p->points -= price;
    p->cars[car].value[part]++;
    return 1;
}

/* @ 0x4d4628 / 0x4d6718 / 0x4d7008 (0x266 Downgrade, its arithmetic)  the installed level of the part sold: its sell
 * price paid back, the installed count - 1 (no checks in the original: the page only lets Downgrade through for the
 * installed level) */
void garageUpgradeSell(PLAYER *p, int car, int part)
{
    int *have = &p->cars[car].value[part], price;
    partSellPrice(part, car, *have - 1, &price);
    p->points += price;
    (*have)--;
}

/* @ 0x4d6190 (its arithmetic)  the car bought: the price paid, the car owned; 0 when the player has it already or
 * cannot pay */
int garageBuyCar(PLAYER *p, int car)
{
    PLAYERCAR *c = &p->cars[car];
    int price = 0;                      /* the original's stays unset when the ini has no price */
    if (c->owned)
        return 0;
    garageCarPrice(car, &price);
    if (p->points < price)
        return 0;
    p->points -= price;
    c->owned = 1;
    return 1;
}

/* @ 0x4d6220 (its arithmetic)  the car sold: every level sold from the top down, the car's sell price, the car and
 * its upgrades cleared (the paint value[3] stays) */
int garageSellCar(PLAYER *p, int car)
{
    PLAYERCAR *c = &p->cars[car];
    int carSell, booster = 0, engine = 0, tires = 0, part;
    if (!c->owned)
        return 0;
    garageCarSellPrice(car, &carSell);
    while (c->value[0] > 0) {
        garageBoosterSellPrice(car, c->value[0] - 1, &part);
        c->value[0]--;
        booster += part;
    }
    while (c->value[1] > 0) {
        garageEngineSellPrice(car, c->value[1] - 1, &part);
        c->value[1]--;
        engine += part;
    }
    while (c->value[2] > 0) {
        garageEngineSellPrice(car, c->value[2] - 1, &part);
        c->value[2]--;
        tires += part;
    }
    p->points += carSell + tires + engine + booster;
    c->owned = 0;
    c->value[0] = 0;
    c->value[1] = 0;
    c->value[2] = 0;
    return 1;
}
