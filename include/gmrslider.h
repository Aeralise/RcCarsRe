/* GMR_Slider (`&SLD`, 0x4ba0c0 - 0x4bb420): its user data and the value steps (src\game\gmrsldmath.c, compared
 * in the harness), the widget itself in src\game\gmrslider.c. */
#ifndef GMRSLIDER_H
#define GMRSLIDER_H

struct FONT;

typedef struct GMRSLIDER {          /* 0xcc bytes (the offsets of the 32-bit original) */
    struct FONT *font;              /* +0x00 the title's font (0x149a698 Smash26 by default) */
    char title[0x80];               /* +0x04 */
    float split;                    /* +0x84 the title's share of the width */
    int min;                        /* +0x88 */
    int max;                        /* +0x8c */
    int value;                      /* +0x90 */
    int step;                       /* +0x94 at least 1 */
    int mark;                       /* +0x98 the title's arrow mark (1 at the create, no setter) */
    float titleRaise;               /* +0x9c 0.0066666668 */
    float mouse[2];                 /* +0xa0 */
    int hover;                      /* +0xa8 1 the left arrow, 2 the right one, 3 the bar, 0 none */
    float slideDir[2];              /* +0xac */
    float slideAngle;               /* +0xb4 */
    float slideStart;               /* +0xb8 */
    float press;                    /* +0xbc 0.2 s after a change, counts down */
    int pressDown;                  /* +0xc0 1 the value went down, 0 up */
    int fade;                       /* +0xc4 1 out, 2 in */
    float alpha;                    /* +0xc8 0 .. 0.5 */
} GMRSLIDER;

#ifdef _M_IX86
typedef char gmrslider_size_check[sizeof(GMRSLIDER) == 0xcc ? 1 : -1];
#endif

/* the value steps; 1 when the value changed (the caller notifies the group with GMP_NOTIFY and &s->value) */
int sldDec(GMRSLIDER *s);                   /* 0x4bae60 (without the notification and the sound) */
int sldInc(GMRSLIDER *s);                   /* 0x4baef0 */
int sldToMin(GMRSLIDER *s);                 /* 0x4baf80 */
int sldToMax(GMRSLIDER *s);                 /* 0x4bafd0 */
int sldSetStepped(GMRSLIDER *s, int v);     /* 0x4bb020 */
void sldSetRange(GMRSLIDER *s, int min, int max, int step);    /* 0x4bad70 (the user data's part) */
void sldSetValue(GMRSLIDER *s, int v);      /* 0x4bae00 (the user data's part) */

#endif
