/* The cars of the network game (src\game\netcar.c): the own car's state out at the bpsLevel's rate, a remote car
 * (car data + 0x50 == 4) played out from its samples, the contacts with remote cars, the finish's best lap, the
 * host's race table (RCCARS.exe 0x4f3ec0 .. 0x4f5180, 0x4ea360 / 0x4ea3d0, 0x4ea630). */
#ifndef NETCAR_H
#define NETCAR_H

#include "netwire.h"

struct CARPHYS;
struct RACECAR;
struct GSRVPART;

void netCarReset(NETCAR *c);
/* @ 0x4f4b90 / 0x4f4bd0: the own car's clock goes on and, when the rate allows, its state is sent (net id 0) */
void netCarSend(NETCAR *c, const struct CARPHYS *p, const struct RACECAR *rc, unsigned events, float dt);
/* @ 0x4f3f50: a received state into the ring */
void netCarGot(NETCAR *c, const void *data, unsigned size);
/* @ 0x4f4170: a remote car's step; *events gets the played sample's event byte (-1: none, 0x502b30 not called);
 * the caller sets the instance's matrix from the body afterwards */
void netCarPlay(NETCAR *c, struct CARPHYS *p, struct RACECAR *rc, float dt, int *events);
void netCarClearFresh(NETCAR *c);                                       /* 0x4f6fa0's loop */
/* @ 0x4f5050: a contact sent by another machine for the own car (number carNumber) */
void netCarContactIn(NETCAR *c, struct CARPHYS *own, int carNumber, const void *data, unsigned size);
/* @ 0x4f5180: the momentum a local contact gave a remote car, to its owner */
void netCarContactOut(NETCAR *own, int fromNumber, int toNumber, const float *dP, const float *dL);
void netCarContactAge(NETCAR *c, float dt);
/* @ 0x4f5180 from no object (0x4f34e0): a remote car's kick to its owner */
void netCarKickOut(int toNumber, const float *dP, const float *dL);
/* @ 0x4f4b20: the own car finished: its best lap to the others (net id 2) */
void netCarFinish(int carNumber, const struct RACECAR *rc);
/* @ 0x4f4ad0: a remote car's best lap */
void netCarBestLap(const struct RACECAR *rc, int carNumber, int mode, const void *data, unsigned size);
/* @ 0x4ea630: the race table, sent by the host (mode 7) / applied by a client (mode 8); raceTime as 0x4ea440's */
void netRaceTable(float raceTime);
void netRaceTableGot(const struct GSRVPART *part);                      /* RACE 0x25b (0x4ea340) */
int netRaceRateOf(int bps);                                             /* RACE's GSRV rate (0x56c19c) */

#endif
