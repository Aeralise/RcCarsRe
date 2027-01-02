/* A mod that disables itself (not in the original game; Lua API 1.31 rc.disableSelf). The script host closes the mod's
 * scripts when the call that asked returns (luamod.c); what follows waits for a menu. The Mods screen does it right
 * after its own reload, because it keeps a copy of the mod list (menumods.c); everywhere else modsDisableFrame does.
 * A request lives until its notice is taken, and luamod.c does not start the scripts of a mod with a request. So a mod
 * that can not be disabled (a comma in its name) asks only once and never causes a second reload. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gmrdlg.h"
#include "mem.h"
#include "modern.h"
#include "modfs.h"
#include "net.h"
#include "luapage.h"
#include "moddisable.h"

typedef struct REQUEST {
    struct REQUEST *next;
    char name[260];
    int zip;
    int disabled;                   /* in ModsDisabled; only the notice is left */
    char notice[MODS_NOTICE_MAX];
} REQUEST;

static REQUEST *s_first;

/* the link that points at the mod's request, or the list's end */
static REQUEST **findRequest(const char *name, int zip)
{
    REQUEST **link = &s_first;
    while (*link && ((*link)->zip != zip || _stricmp((*link)->name, name)))
        link = &(*link)->next;
    return link;
}

char *modsDisableAsk(const char *name, int zip)
{
    REQUEST **link = findRequest(name, zip);
    if (!*link) {
        *link = (REQUEST *)memCalloc(1, sizeof(REQUEST));
        if (!*link)
            return NULL;
        lstrcpynA((*link)->name, name, sizeof((*link)->name));
        (*link)->zip = zip;
    }
    return (*link)->notice;
}

int modsDisableAsked(const char *name, int zip)
{
    return *findRequest(name, zip) != NULL;
}

static void dropRequest(REQUEST **link)
{
    REQUEST *r = *link;
    *link = r->next;
    memFree(r);
}

/* At the front: the game reads only as much of the list as g_modern.modsDisabled holds, so an over-long one loses its
 * end. */
static void addDisabled(const char *token)
{
    char list[sizeof(g_modern.modsDisabled)];
    int n = _snprintf(list, sizeof(list), "%s%s%s", token, g_modern.modsDisabled[0] ? "," : "", g_modern.modsDisabled);
    list[sizeof(list) - 1] = 0;
    if (n < 0 || n >= (int)sizeof(list))
        logWarn("Mods: ModsDisabled is longer than the %i characters read at the start; the end is lost",
                (int)sizeof(list) - 1);
    lstrcpynA(g_modern.modsDisabled, list, sizeof(g_modern.modsDisabled));
}

static int loadedMod(const MODSTAT *mods, int n, const REQUEST *r)
{
    int i;
    for (i = 0; i < n; i++)
        if (mods[i].loaded && mods[i].zip == r->zip && !_stricmp(mods[i].name, r->name))
            return i;
    return -1;
}

/* the mods that asked since the last call into ModsDisabled; a request of a mod that the player switched off meanwhile
 * goes without a notice; 0: nothing to load again */
static int disableAsking(void)
{
    REQUEST **link = &s_first, *r;
    MODSTAT *mods;
    int n = modsListCount(), i, added = 0;
    for (r = s_first; r && r->disabled; r = r->next)
        ;
    if (!r || n <= 0 || !(mods = (MODSTAT *)memCalloc((size_t)n, sizeof(MODSTAT))))
        return 0;
    for (i = 0; i < n; i++)
        modsListGet(i, &mods[i]);
    while ((r = *link) != NULL) {
        if (!r->disabled) {
            char token[270];
            i = loadedMod(mods, n, r);
            if (i < 0) {
                dropRequest(link);
                continue;
            }
            modsListToken(mods, n, i, token, sizeof(token));
            addDisabled(token);
            r->disabled = added = 1;
            logMsg("Mods: %s disables itself", token);
        }
        link = &r->next;
    }
    memFree(mods);
    if (added && !modernSaveMods(g_modern.mods, g_modern.modOrder, g_modern.modsDisabled))
        logWarn("Mods: RcCarsRe.ini can't be written: disabled only until the game is closed");
    return added;
}

void modsDisableRequested(MODSLIVE *res)
{
    while (disableAsking())         /* (the reload can make another mod ask) */
        modsApplyLive(res);
}

int modsDisableNotice(char *out)
{
    REQUEST **link = &s_first;
    while (*link) {
        if (!(*link)->disabled) {
            link = &(*link)->next;
            continue;
        }
        lstrcpynA(out, (*link)->notice, MODS_NOTICE_MAX);
        dropRequest(link);
        if (out[0])
            return 1;
    }
    return 0;
}

/* a menu stands still, and the reload takes the mods neither from the open Mods screen nor from a network game */
static int canReload(GMPGROUP *g)
{
    return luaPageIsMenu(g) && !gmpGroupIsBusy(g) && !menuModsOpen() && !netSessionGetActive() &&
           !(g_gameFlags & 0x20);
}

void modsDisableFrame(void)
{
    static int answer;              /* the box writes it when it closes */
    char notice[MODS_NOTICE_MAX];
    GMPGROUP *g = gmpGetTopScreen();
    if (!s_first || !canReload(g))
        return;
    modsDisableRequested(NULL);
    if (!modsDisableNotice(notice))
        return;
    if (gmrDialogHandler(g) == menuMainProc)
        gmpKillTimer(g->addr, 0x26d);   /* no idle demo while the box covers Main */
    gmrMessageBoxResult(notice, NULL, NULL, &answer);
}
