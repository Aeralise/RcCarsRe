/* The Spider class ('SPDR' 0x514eb0, src\game\spider.c). */
#ifndef SPIDER_H
#define SPIDER_H

struct GMPADDR;

int spiderProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);   /* 0x514eb0 */
int spiderCollRegister(void);       /* the Spider's part of 0x534e70 (its class, car-SPDR) */

#endif
