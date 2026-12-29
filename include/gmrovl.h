/* The engine's message overlay '&MSG' and desktop '&DSK' (src\core\gmrovl.c) */
#ifndef GMROVL_H
#define GMROVL_H

struct GMPADDR;

extern struct GMPADDR *g_msgAddr;   /* 0x148fe28 '&MSG' */
extern struct GMPADDR *g_dskAddr;   /* 0x148fe24 '&DSK' */

int gmrMessagesProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);    /* 0x47fb60 */
int gmrDesktopProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);     /* 0x47e4b0 */
void msgOverlaySet(struct GMPADDR *a, unsigned flags, const char *fmt, ...);                         /* 0x47ff40 */
void msgOverlayPrint(struct GMPADDR *a, int col, int row, unsigned color, const char *fmt, ...);     /* 0x47fe20 */
void dskSet(struct GMPADDR *a, const char *tex, const char *text, unsigned spriteFlags);              /* 0x47e6c0 */
int gmrOverlayCreate(void);         /* the '&DSK' / '&MSG' part of 0x48f350 */
void gmrOverlayTerm(void);          /* the part of 0x48f4a0 */

#endif
