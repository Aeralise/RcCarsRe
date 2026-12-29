/* The fog address 'FOG$' (0x532630, src\game\fog.c): the level's fog from Settings\fog_<level>.ini to the renderer. */
#ifndef FOG_H
#define FOG_H

int fogCreateAddress(void);         /* game event 0xb (0x4a2a17): 'FOG$' (flags 1, priority 0x14) */

#endif
