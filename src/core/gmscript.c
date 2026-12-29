/* The scripts' table (RCCARS.exe 0x487410 - 0x4878f0; the table 0x1486848, its count 0x148684c, its room 0x1486844):
 * the "Section Keys" scripts of ScriptPath, compiled at _GM_INIT_LOAD_SCRP (0x487410: "Loading scripts from %s",
 * "Compiling script %s"), and the level's own SCRI objects (the map loader's step SCRIPTS, 0x48e380). The game finds
 * them by name with gmcFindScript 0x4875a0 ("intro1.ini", "aiShiftsFuncWaitAccel.ini", "aiCommonCoeffs.ini",
 * "UPGRADES.ini"; the rebuild's race.c also takes "championship.ini" and "AIlayouts.ini" from here). An entry
 * (0x130 bytes): + 4 the file's path, + 0x108 its name, + 0x128 the compiled script, + 0x12c 1 when it is a level's.
 * - 0x4877f0 gives the entry of a name: the one that has it, else the first empty one, else a new one (the table
 *   grows by 10). So a level's SCRI named as a file of ScriptPath takes that file's entry: the level's script
 *   stands for the file's while the level is loaded.
 * - 0x487660 (at the map's unload, gmunload.c) frees the level's scripts and clears their whole entries - the
 *   name with them, so after such an override the file's script is gone too (in the original: "gmcFindScript():
 *   Script %s not found" from then on).
 * - 0x48e380 (the step SCRIPTS, run by 0x43c2c0 on every child of the level's model): a FOLD is searched, a SCRI
 *   without the header flag 4 (the flag of the GLEX timelines, glex.c) is compiled from its text (tio memory
 *   0x1101, scrpConvert) and added as the level's (0x487620(script, 1)). Nothing else is searched (an EVOL's or a
 *   MODL's SCRI children are the objects' own, 0x437910). None of the ten shipped levels has such a SCRI (their
 *   SCRIs at that level are the GLEX timelines DemoEntry, ChampionshipEntry, ChampionshipWin); a mod's level may.
 * Interim: the scripts are the ini reader's INIFILE (src\core\ini.c; scrpConvert 0x437910 / scrpConvertText are not
 * rebuilt); a file of ScriptPath is compiled when it is first asked for instead of every one at
 * _GM_INIT_LOAD_SCRP, so after a level's override has gone the file is read again on the next ask. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "mod.h"
#include "gmscript.h"

typedef struct SCRIPTENT {
    char name[0x20];                /* + 0x108 */
    INIFILE *script;                /* + 0x128 */
    int level;                      /* + 0x12c */
} SCRIPTENT;

static SCRIPTENT *s_tab;            /* 0x1486848 */
static int s_count;                 /* 0x148684c */
static int s_room;                  /* 0x1486844 */

/* @ 0x4877f0  the entry of a name: the one with that name, else the first empty one, else a new one */
static SCRIPTENT *entryOf(const char *name)
{
    int i;
    SCRIPTENT *e;
    logLevel(5, "Adding script (%s)...\n", name);
    for (i = 0; i < s_count; i++)
        if (s_tab[i].name[0] && !_stricmp(name, s_tab[i].name))
            return &s_tab[i];
    for (i = 0; i < s_count; i++)
        if (!s_tab[i].name[0]) {
            e = &s_tab[i];
            goto fill;
        }
    if (s_room <= s_count) {
        SCRIPTENT *t = (SCRIPTENT *)memRealloc(s_tab, (size_t)(s_room + 10) * sizeof(SCRIPTENT));
        if (!t)
            return NULL;
        s_tab = t;
        s_room += 10;
    }
    e = &s_tab[s_count++];
fill:
    memset(e, 0, sizeof(*e));
    lstrcpynA(e->name, name, sizeof(e->name));
    return e;
}

/* @ 0x487620  a compiled script into the table under its name; level: 1 = a level's (0x487660 frees it) */
int gmcAddScript(INIFILE *script, const char *name, int level)
{
    SCRIPTENT *e = entryOf(name);
    if (!e)
        return 0;
    e->script = script;
    e->level = level;
    return 1;
}

/* the file of ScriptPath compiled into its entry (interim: on the first ask, see the header) */
static INIFILE *loadFile(const char *name)
{
    char path[MAX_PATH];
    INIFILE *f;
    if (!pathScript(name, path) || !(f = iniOpen(path)))
        return NULL;
    logLevel(5, "Compiling script (%s)...\n", name);
    if (!gmcAddScript(f, name, 0)) {
        free(f);
        return NULL;
    }
    return f;
}

/* @ 0x4875a0 */
INIFILE *gmcFindScript(const char *name)
{
    int i;
    INIFILE *f;
    if (!name)
        return NULL;
    for (i = 0; i < s_count; i++)
        if (s_tab[i].script && !_stricmp(s_tab[i].name, name))
            return s_tab[i].script;
    if ((f = loadFile(name)) != NULL)
        return f;
    logErr("gmcFindScript(): Script %s not found", name);
    return NULL;
}

/* @ 0x487660  at the map's unload: the level's scripts freed, their entries cleared */
void gmcFreeLevelScripts(void)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_tab[i].level) {
            free(s_tab[i].script);
            memset(&s_tab[i], 0, sizeof(s_tab[i]));
        }
}

/* rebuild only (the Mods screen's live reload, modreload.c): a file of ScriptPath read again into its entry; the
 * old script is freed. NULL: not found (the old one stays) */
INIFILE *gmcReloadScript(const char *name)
{
    char path[MAX_PATH];
    INIFILE *f = pathScript(name, path) ? iniOpen(path) : NULL;
    SCRIPTENT *e;
    if (!f)
        return NULL;
    e = entryOf(name);
    if (!e) {
        free(f);
        return NULL;
    }
    if (e->script && e->script != f)
        free(e->script);
    e->script = f;
    e->level = 0;
    return f;
}

/* rebuild only: every script of ScriptPath in the table read again (the Mods screen's live reload: a mod may have
 * brought another UPGRADES.ini, ...); the count read */
int gmcReloadFiles(void)
{
    char name[0x20];
    int i, n = 0;
    for (i = 0; i < s_count; i++)
        if (s_tab[i].name[0] && !s_tab[i].level) {
            lstrcpynA(name, s_tab[i].name, sizeof(name));
            n += gmcReloadScript(name) != NULL;
        }
    return n;
}

/* @ 0x48e380  one object of the level's model (the step SCRIPTS: 0x43c2c0(model, 0x48e380, 0)); 0: a script that
 * cannot be compiled (the map's load fails) */
static int levelScript(MODOBJ *o, int msg, void *param)
{
    MODSCRI *s;
    char *text;
    INIFILE *f;
    (void)msg;
    if (o->cls == MOD_FOLD)
        return modForAllChild(o, levelScript, param);
    if (o->cls != MOD_SCRI || (o->flags10 & 4))
        return 1;
    s = (MODSCRI *)o;
    if (!s->text || s->size < 0 || !(text = (char *)memAlloc((size_t)s->size + 1)))
        return 0;
    memcpy(text, s->text, (size_t)s->size);
    text[s->size] = 0;
    f = iniOpenText(text);
    memFree(text);
    if (!f)
        return 0;
    logMsg("GLOA: the level's script %s", o->name);
    return gmcAddScript(f, o->name, 1);
}

int gmLevelScripts(MODOBJ *model)
{
    return model ? modForAllChild(model, levelScript, NULL) : 1;
}
