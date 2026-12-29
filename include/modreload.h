/* The mods' live reload (rebuild only, not in the original: src\modern\modreload.c), called by the Mods screen's
 * Apply in the menus. */
#ifndef MODRELOAD_H
#define MODRELOAD_H

typedef struct MODSLIVE {
    int textures, sounds, fonts, faces, scripts, tracks, language;
    int restart;                    /* start-only files that differ from the start's (modsRescan) */
    int lua;                        /* modern Lua: the mods whose scripts were loaded again (luamod.c) */
} MODSLIVE;

/* the mod table built again from [Mods] Mods / ModOrder / ModsDisabled and every file read at the start read
 * again where it can be; 0: refused (a map is loaded) */
int modsApplyLive(MODSLIVE *res);
/* counts the live reloads (a screen built before it may refresh its texts) */
unsigned modsReloadEpoch(void);

#endif
