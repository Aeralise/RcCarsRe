/* A mod that disables itself (not in the original game; rc.disableSelf, Lua API 1.31, src\modern\moddisable.c): its
 * script asks, and in the menus the mod is put into [Mods] ModsDisabled and the mods are loaded again, as if the
 * player had set it to Off on the Mods screen and pressed Apply. */
#ifndef MODDISABLE_H
#define MODDISABLE_H

#include "modreload.h"

#define MODS_NOTICE_MAX 256         /* a notice with its zero, in the game's code page */

/* Asks for the mod (name / zip as modfs lists it). Returns the buffer of MODS_NOTICE_MAX for what the player is told,
 * "" for nothing, or NULL without memory. */
char *modsDisableAsk(const char *name, int zip);
/* 1 from the request until its notice is taken: the mod's scripts must not run. */
int modsDisableAsked(const char *name, int zip);
/* Disables every mod that asked. Only while no map is loaded; res gets the last live reload's counts and stays as it
 * is when no mod asked. */
void modsDisableRequested(MODSLIVE *res);
/* Takes the next notice of a disabled mod into out (MODS_NOTICE_MAX); 0: there is none. */
int modsDisableNotice(char *out);
/* gmwin.c, once a frame after the scripts: the requests and notices outside the Mods screen, which handles its own. */
void modsDisableFrame(void);

#endif
