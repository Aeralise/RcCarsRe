/* The sun and lens flare: the address 'SUN$' (src\game\sunflare.c, handler 0x478cd0) and its leaf functions
 * (src\game\sunmath.c). */
#ifndef SUNFLARE_H
#define SUNFLARE_H

struct R3D_CAMERA;

/* src\game\sunmath.c */
void camViewToWin(const struct R3D_CAMERA *cam, const float *p, float *out);       /* 0x406f20 */
void sunWinToScreen(const struct R3D_CAMERA *cam, float *out, const float *win);   /* 0x479b20 */
void sunDiscColor(float rgb[3]);            /* (native renderer Sky) the disc's colour, ColorRSun / G / B: 0 .. 1 */
int sunMark(float pos[3], float *size);     /* (modern Night) the level's SUN_AF mark and SizeSun / 100: 0 none */
int sunFlareAlpha(const struct R3D_CAMERA *cam, const float *scr, float sizeSun);  /* 0x479538 (in 0x479250) */
float sunFlareFade(int state, float timer, float fadeTime);                        /* 0x4797c0 (its first part) */

/* src\game\sunflare.c */
int sunCreateAddress(void);         /* game event 0xb (0x4a2a99 -> 0x478bf0): 'SUN$' x 2 views, flags 1, priority 0x51 */

#endif
