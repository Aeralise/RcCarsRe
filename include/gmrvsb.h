/* GMR_VSrollBar [sic] (`&VSB`, class proc 0x4bd600, registered by 0x4a3600 as "GMR_VSrollBar"): the vertical
 * scroll bar of the tables (gmrtable.c, 0x4bc290). Its user data and the geometry (src\game\gmrvsbmath.c, compared
 * in the harness), the widget in src\game\gmrvsb.c. */
#ifndef GMRVSB_H
#define GMRVSB_H

#include "gmp.h"

struct TEXTURE;

typedef struct VSBPART {            /* 0x58 bytes: a sprite of the bar (tables 0x56e1a0 / 0x56e1f8 / 0x56e2a8 /
                                     * 0x56e250 copied at the create) */
    float rect[4];                  /* +0x00 */
    struct TEXTURE *tex;            /* +0x10 "scrollbar" (message 0x69 writes it into the four tables) */
    float uv[4][4];                 /* +0x14 by the state */
    int state;                      /* +0x54 the arrows: 0 inactive, 1 active, 2 under the mouse */
} VSBPART;

typedef struct GMRVSB {             /* 0x188 bytes (the offsets of the 32-bit original) */
    GMPADDR *owner;                 /* +0x000 the table that gets 0x274 with the step (0x4bd930) */
    int count;                      /* +0x004 the rows (0x4bd970) */
    int pos;                        /* +0x008 the first row shown (0x4bda10) */
    int page;                       /* +0x00c the rows shown at once (0x4bd9b0) */
    float top;                      /* +0x010 the up arrow's share of the height (38 px of 600) */
    float bottom;                   /* +0x014 1 - top */
    VSBPART up;                     /* +0x018 */
    VSBPART down;                   /* +0x070 */
    VSBPART thumb;                  /* +0x0c8 its rect: the track's (0x4bdb00); drawn at 0x4bde60's */
    VSBPART track;                  /* +0x120 */
    float mouse[2];                 /* +0x178 the last mouse message's position */
    float press;                    /* +0x180 0.2 s after a step, counts down */
    unsigned flags;                 /* +0x184 0x100000 stepped up, 0x400000 stepped down (while press runs) */
} GMRVSB;

#ifdef _M_IX86
typedef char gmrvsb_size_check[sizeof(GMRVSB) == 0x188 ? 1 : -1];
typedef char vsbpart_size_check[sizeof(VSBPART) == 0x58 ? 1 : -1];
#endif

/* gmrvsbmath.c */
void vsbLayout(GMRVSB *v, const float *rect);           /* 0x4bdb00 after its gmpGetRect */
int vsbThumbRect(const GMRVSB *v, float *out);          /* 0x4bde60 */

/* gmrvsb.c */
int gmrVsbProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4bd600 */
int gmrVsbSetOwner(GMPADDR *a, GMPADDR *owner, float top, float bottom);         /* 0x4bd930 */
int gmrVsbSetCount(GMPADDR *a, int count);                                        /* 0x4bd970 */
int gmrVsbSetPage(GMPADDR *a, int page);                                          /* 0x4bd9b0 */
int gmrVsbGetPos(GMPADDR *a);                                                     /* 0x4bd9f0 */
int gmrVsbSetPos(GMPADDR *a, int pos);                                            /* 0x4bda10 */
int gmrVsbStepUp(GMPADDR *a);                                                     /* 0x4bda50 */
int gmrVsbStepDown(GMPADDR *a);                                                   /* 0x4bdaa0 */

#endif
