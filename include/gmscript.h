/* The scripts' table (src\core\gmscript.c): the compiled scripts of ScriptPath and the level's own SCRI objects,
 * found by name (0x4875a0). */
#ifndef GMSCRIPT_H
#define GMSCRIPT_H

#include "gm.h"

struct MODOBJ;

INIFILE *gmcFindScript(const char *name);                   /* 0x4875a0 gmcFindScript */
int gmcAddScript(INIFILE *script, const char *name, int level); /* 0x487620 (with 0x4877f0) */
void gmcFreeLevelScripts(void);                             /* 0x487660 */
INIFILE *gmcReloadScript(const char *name);                 /* rebuild only (modreload.c): a file read again */
int gmcReloadFiles(void);                                   /* rebuild only: every file's script read again */
int gmLevelScripts(struct MODOBJ *model);                   /* the GLOA step SCRIPTS: 0x48e380 on every child */

#endif
