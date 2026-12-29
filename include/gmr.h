/* The game's interface (menus): resources (src\game\gmr.c), dialogs and widgets. */
#ifndef GMR_H
#define GMR_H

#include "tex.h"
#include "mod.h"

/* gmdb.c: texture state, flags and surface bits of a GLTX object (shared by the database and the interface) */
void gltxTexBits(const MODOBJ *o, unsigned *state, unsigned *flags);    /* 0x48e8d0 */
int gltxSurfaceBits(const MODOBJ *o, TEXTURE *t);                       /* 0x4dfa20 */

/* gmr.c */
int gmrCreateGif(void);                                                 /* 'G_IF' (game event 0xb) */
int gmrLoadInterface(void);                                             /* 0x4dd750 */
int gmrUnloadInterface(void);                                           /* 0x4ddba0 */
#ifdef RC_NATIVE_RENDER
int gmrRaceTextures(int on);            /* native renderer: the race's textures (InRace) on / off for the 3D menu's level */
#endif
void gmrPlaySound(int n, int ctlId);                                    /* 0x4ddcf0 */
int gmrIsProtectedTex(const TEXTURE *t);        /* rebuild only: the mods' live reload (modreload.c) */
int gmrReloadProtectedTex(TEXTURE *t);

#endif
