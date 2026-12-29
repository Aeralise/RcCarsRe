/* The AI emulation 'GAIE' (0x4a0d90 - 0x4a17d7, src\game\aiemu.c): level objects register callbacks (0x4a0f60) that
 * make things happen to racing AI cars nobody watches: a chat line when an AI car passes a hidden walker, dog or
 * road car, a reset to the last checkpoint (and a chat line) near a hidden guard. */
#ifndef AIEMU_H
#define AIEMU_H

struct COLLOBJ;
struct R3DINST;

typedef int (*AIEMUACTIVE)(void *owner);                            /* the entry works now */
typedef int (*AIEMUPRED)(void *owner, struct COLLOBJ *car);         /* this car is concerned */
typedef int (*AIEMURESET)(void *owner, struct COLLOBJ *car);        /* the event */

int aiEmuCreateAddress(void);       /* 0x4a26b0 event 0xb: 'GAIE' (0x4a1150, priority 0x63) */
int aiEmuRegister(void *owner, AIEMUACTIVE active, AIEMUPRED pred, AIEMURESET reset, float period);  /* 0x4a0f60 */
void aiEmuUnregister(void *owner);                                  /* 0x4a0fe0 */
void aiEmuFrame(float dt);                                          /* 0x4a12c0 ('GAIE' message 0x80) */
int aiEmuUnseen(const float *pos);                                  /* 0x4a1050 */
float aiEmuProbCheck(struct COLLOBJ *car);                          /* 0x4a1290 */
float aiEmuProbAccum(struct COLLOBJ *car);                          /* 0x4a1260 */
/* the common predicate of 0x510ab0 / 0x5179b0 / 0x51a3c0: wait s since *last (car data + 0x44bc ..), the car
 * within 3.5 of the object, a ProbCheck draw; then *last = the race clock */
int aiEmuNearCheck(struct R3DINST *inst, struct COLLOBJ *car, float *last, float wait);
/* the reset of 0x51b090 / 0x509a50 / 0x51d4a0: an AI car not more than 30 s behind player 0 (its record's gap) is
 * put back to its last checkpoint (0x508ca0); the chat line `line` */
int aiEmuResetCar(struct COLLOBJ *car, unsigned line);

#endif
