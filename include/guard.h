/* The Guard class ('GUAM' 0x51a540, src\game\guard.c). */
#ifndef GUARD_H
#define GUARD_H

struct GMPADDR;

int guardProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);    /* 0x51a540 */
int guardCollRegister(void);        /* the Guard's part of 0x534e70 (its class, car-GUAM) */

#endif
