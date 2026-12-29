/* The championship's arithmetic (src\game\champmath.c, compared by harness\champtest.c). */
#ifndef CHAMP_H
#define CHAMP_H

#include <windows.h>
#include "players.h"

int champLapRecord(PLAYER *p, int track, int car, float bestLap, const SYSTEMTIME *st);         /* 0x4c56e7 */
int champRaceRecord(PLAYER *p, int track, int laps, int mode, int car, float raceTime, int place, float odometer,
                    int bonus, const int *prizes, const SYSTEMTIME *st, int *prizeOut);               /* 0x4c5841 */

typedef struct CHAMPBONUS {         /* the results page's championship bonus (0x4c48e0's mode-5 branch) */
    int gap, gapPts;                /* the gap to the next racer in seconds (esi), its points (ebx) */
    int hits, hitPts;               /* the player's hits (edi), their points (ebp) */
    int bonus;                      /* 0x14a48e4 */
    int score;                      /* the race score shown (0x1712): the place's prize + the bonus */
} CHAMPBONUS;
void champBonus(float mine, float next, float hits, int prize, int maxBonus, CHAMPBONUS *out);    /* 0x4c4c45 */
void champBonusRects(const int *widths, const int *lineH, float rect[3][4]);                     /* 0x4c4e7c */

#endif
