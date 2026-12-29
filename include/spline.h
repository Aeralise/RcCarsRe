/* Key-framed splines of the MODB "SPL" chunks (0x40ef60 - ...). */
#ifndef SPLINE_H
#define SPLINE_H

#include <stddef.h>

typedef struct SPLINE {
    int type;       /* 0x00 key type: 0x111, 0x211, 0x221, 0x231, 0x311, 0x421, 0x431, 0x511 (0 = none) */
    int a, b;       /* 0x04 */
    int count;      /* 0x0c number of keys */
    int keySize;    /* 0x10 bytes per key, from the type */
    void *keys;     /* 0x14 count * keySize bytes */
    int unk18;      /* 0x18 */
} SPLINE;

#ifdef _M_IX86
typedef char spline_layout_check[(offsetof(SPLINE, keys) == 0x14 && sizeof(SPLINE) == 0x1c) ? 1 : -1];
#endif

SPLINE *splCreate(int type, int a, int b);                     /* 0x40ef60 */
void splFree(SPLINE *s);                                        /* 0x40f010 */
int splAllocKeys(SPLINE *s, int count);                         /* 0x40f040 */
int splInsertKey(SPLINE *s, int i, const void *key);            /* 0x40f320 (0x421 / 0x431) */
float splEval(const SPLINE *s, float t, int *flag);             /* 0x40f120, rounded to float */
double splEvalD(const SPLINE *s, float t, int *flag);           /* 0x40f120 (ST0) */
SPLINE *splCopy(const SPLINE *src);                             /* 0x40f090 */

#endif
