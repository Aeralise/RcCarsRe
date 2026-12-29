/* The game's fonts (0x4a17e0). */
#ifndef GAMEFONT_H
#define GAMEFONT_H

#include "font.h"

extern FONT *g_fontCockpit;         /* 0x149a690 cockpit digits */
extern FONT *g_fontSmash20;         /* 0x149a694 */
extern FONT *g_fontSmash26;         /* 0x149a698 */
extern FONT *g_sysFont;             /* 0x148fe2c the system font albet16 (_GM_INIT_REND_SYS, gmrender.c) */

int gameFontsInit(void);            /* 0x4a17e0 */
int gameFontsReload(void);          /* rebuild only: the mods' live reload (the Smash fonts' pages read again) */

#endif
