/* Air tricks (modern, not in the original game: the user's wish 2026-12-11 for a PS2-style Stunt Race mode; Lua API
 * 1.25). src\modern\airtrick.c. The physics step (src\phys\carphys.c carPhysStep) calls these for a car whose
 * trick.car racers.c set (the local players' cars); with trick.car 0 every call returns at once and the step is the
 * original's. Only in a game mode registered with airTricks = true (luamode.c modeAirTricks) does Jump held in the
 * air change the car's motion; the turn counting and the touchdown report change nothing. */
#ifndef AIRTRICK_H
#define AIRTRICK_H

struct CARPHYS;

/* a pass of the step, after the wheels' contact query: nC the wheel contacts (take-off / touchdown) */
void airTrickContact(struct CARPHYS *c, int nC);
/* once a step (its first pass): the spin of Jump held in the air (trick.car 2 only) */
void airTrickInput(struct CARPHYS *c, float dt, int nC);
/* a pass of the step, after the body moved by `used` seconds: the turns counted while in the air */
void airTrickAccum(struct CARPHYS *c, float used);
/* the car was put somewhere else (a reset, the put back, the roll-over recovery, the developer's placing): the
 * airtime ends without a touchdown report */
void airTrickCancel(struct CARPHYS *c);

#endif
