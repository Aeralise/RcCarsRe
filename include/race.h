/* The race system (src\game\race.c): the 'RACE' address (0x4a4840) with the championship and AI layout tables,
 * and the checks a race start makes (track open, valid choices). */
#ifndef RACE_H
#define RACE_H

#include "gm.h"
#include "players.h"

extern INIFILE *g_champIni;         /* 0x149afb0 Scripts\championship.ini */
extern INIFILE *g_aiLayoutsIni;     /* 0x149af58 Scripts\AIlayouts.ini */
int raceCreateAddress(void);                                        /* the 'RACE' part of game event 0xb */
int trackCosts(int track, int *access, int *tariff, int *prizes);   /* 0x4a9090 */
int plrTrackOpen(PLAYER *p, int track);                             /* 0x4e8610 */
int plrTracksDone(PLAYER *p, int *done);                            /* 0x4e86f0 */
int raceVerify(void);                                               /* 0x4e0520 */

/* racescr.c: the race's widgets and screen */
extern struct GMPADDR *g_raceProgress;                              /* 0x149afc0 '&PGS' 0x2718 */
int raceWidgetsCreate(void);                                        /* 0x4a5f60 (_GM_INIT_REND_USER) */
void raceWidgetsDestroy(void);                                      /* 0x4a6190 */
int raceScreenProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);   /* 0x4c8aa0 */
struct GMPGROUP *gmRaceScreen(void);                                /* 0x148fe18 (mapevent.c) */

/* racepause.c: the pause menu (0x4c73d0 on 0x4de690) and the quick pause (0x4caa60) */
int racePauseHandler(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);  /* 0x4c73d0 */
void racePauseOpen(void);                                           /* the race screen's Esc (0x4c91e7) */
int racePauseQuick(int how);                                        /* 0x4caa60: 0 off, 1 on, 2 the other way */
int racePauseIsQuick(void);                                         /* 0x14a4b44 */
void racePauseSign(void);                                           /* the race screen's GMP_TIMER (0x4c90f9) */

#endif
