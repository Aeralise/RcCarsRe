/* The rebuild's own save folder (not in the original; the user's decision, 2026-11-15).
 *
 * The original writes its saves into the game folders: the profiles Players\<name>.scp (+ <name>.bak, 0x4e7fe0;
 * deleted by 0x4e83c0 / a corrupt one by 0x4e78b0), the ghost records GhostRecords\*.scg (GhostPath) and the
 * configuration RCCars.crs (+ RCCars.crs.bak, 0x403f40). The rebuild never writes there: every save goes to
 *   <exe dir>\Saves\Players\       the profiles (the same .scp format, written by the port of 0x4e7fe0)
 *   <exe dir>\Saves\GhostRecords\  the ghost records (when the ghost race is rebuilt)
 *   <exe dir>\Saves\RCCars.crs     the configuration (cfg.c: read from here when present, else the game's
 *                                  file; written on pause-menu changes and at exit by the port of 0x403f40)
 * for the DVD and the Steam copy alike. At the first start (no *.scp in Saves\Players) the game's own profiles
 * (every PlayerPath folder of Config.gm) are copied there, read only, so the player keeps them; from then on only
 * Saves is read and written. savesMayWrite is the guard every writer / deleter of the rebuild asks first.
 *
 * Test aids (rebuild only, default off): RCCARSRE_SAVES=<folder> uses that folder instead of <exe dir>\Saves;
 * RCCARSRE_ORIGPLAYERS=<folder> makes the first-start copy look for the "original" profiles in that folder instead
 * of the PlayerPath folders (an empty folder simulates an install without profiles). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "saves.h"
#include "devmode.h"
#include "net.h"

static char s_dir[MAX_PATH];
static char s_players[MAX_PATH];
static char s_ghosts[MAX_PATH];

static void makeDir(const char *dir)
{
    if (platFileAttr(dir) == PLAT_ATTR_NONE && platMkdir(dir))
        logLevel(2, "saves: folder %s created\n", dir);
}

/* (modern developer mode) the files of src copied into dst, folders too, but not the folder named skip */
static int copyTree(const char *src, const char *dst, const char *skip)
{
    char mask[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    PLATFINDDATA fd;
    HANDLE f;
    int n = 0;
    makeDir(dst);
    _snprintf(mask, sizeof(mask) - 1, "%s\\*", src);
    mask[sizeof(mask) - 1] = 0;
    f = platFindFirst(mask, &fd);
    if (f == PLAT_FIND_NONE)
        return 0;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..") || (skip && !_stricmp(fd.cFileName, skip)))
            continue;
        if (skip && !_strnicmp(fd.cFileName, "Instance", 8) && (fd.dwFileAttributes & PLAT_ATTR_DIR))
            continue;                   /* (the -instance copies are never copied into each other) */
        _snprintf(from, sizeof(from) - 1, "%s\\%s", src, fd.cFileName);
        from[sizeof(from) - 1] = 0;
        _snprintf(to, sizeof(to) - 1, "%s\\%s", dst, fd.cFileName);
        to[sizeof(to) - 1] = 0;
        if (fd.dwFileAttributes & PLAT_ATTR_DIR)
            n += copyTree(from, to, NULL);
        else if (platCopyFile(from, to, 0))
            n++;
    } while (platFindNext(f, &fd));
    platFindClose(f);
    return n;
}

/* (modern developer mode, src\modern\devmode.c) a -dev session saves into <Saves>\Dev, a fresh copy of <Saves> made
 * at the start (-devkeep: the last session's copy kept), so its cheats and test races never reach the real
 * profiles, records or configuration */
static void devSavesDir(void)
{
    char base[MAX_PATH], dev[MAX_PATH];
    int n = 0;
    lstrcpynA(base, s_dir, sizeof(base));
    makeDir(base);
    _snprintf(dev, sizeof(dev) - 1, "%s\\Dev", base);
    dev[sizeof(dev) - 1] = 0;
    if (!devKeepSaves() || platFileAttr(dev) == PLAT_ATTR_NONE)
        n = copyTree(base, dev, "Dev");
    lstrcpynA(s_dir, dev, sizeof(s_dir));
    logMsg("saves: developer mode: the save folder is %s (%s, %i file(s) copied from %s)", s_dir,
           devKeepSaves() ? "kept" : "a fresh copy", n, base);
}

const char *savesDir(void)
{
    if (!s_dir[0]) {
        char path[MAX_PATH];
        const char *env = getenv("RCCARSRE_SAVES");
        if (env && *env) {
            lstrcpynA(path, env, sizeof(path));
        } else {
            char *slash;
            platExePath(path, MAX_PATH - 16);
            path[MAX_PATH - 17] = 0;
            slash = strrchr(path, '\\');
            if (slash)
                slash[1] = 0;
            else
                path[0] = 0;
            lstrcatA(path, "Saves");
        }
        if (!platFullPath(path, s_dir, sizeof(s_dir)))
            lstrcpynA(s_dir, path, sizeof(s_dir));
        if (env && *env)
            logLevel(2, "saves: RCCARSRE_SAVES: the save folder is %s\n", s_dir);
        if (g_dev)
            devSavesDir();
        if (g_netCfg.instance) {    /* (modern, -instance N: a scratch copy <Saves>\Instance<N>, made fresh at the
                                     * start from <Saves>, which is only read; src\net\netinst.c) */
            char base[MAX_PATH], inst[MAX_PATH];
            int n;
            lstrcpynA(base, s_dir, sizeof(base));
            makeDir(base);
            _snprintf(inst, sizeof(inst) - 1, "%s\\Instance%i", base, g_netCfg.instance);
            inst[sizeof(inst) - 1] = 0;
            n = copyTree(base, inst, "Dev");
            lstrcpynA(s_dir, inst, sizeof(s_dir));
            logMsg("saves: instance %i: the save folder is %s (%i file(s) copied from %s)", g_netCfg.instance, s_dir,
                   n, base);
        }
    }
    makeDir(s_dir);
    return s_dir;
}

static const char *subDir(char *buf, const char *name)
{
    if (!buf[0])
        _snprintf(buf, MAX_PATH - 1, "%s\\%s", savesDir(), name);
    else
        savesDir();
    makeDir(buf);
    return buf;
}

const char *savesPlayersDir(void)
{
    return subDir(s_players, "Players");
}

const char *savesGhostDir(void)
{
    return subDir(s_ghosts, "GhostRecords");
}

int savesMayWrite(const char *path)
{
    char full[MAX_PATH];
    const char *dir = savesDir();
    size_t n = strlen(dir);
    if (!path || !platFullPath(path, full, sizeof(full)))
        return 0;
    return n && !_strnicmp(full, dir, n) && (full[n] == '\\' || full[n] == '/');
}

static int hasProfiles(const char *dir)
{
    char mask[MAX_PATH];
    PLATFINDDATA fd;
    HANDLE f;
    _snprintf(mask, sizeof(mask) - 1, "%s\\*.scp", dir);
    mask[sizeof(mask) - 1] = 0;
    f = platFindFirst(mask, &fd);
    if (f == PLAT_FIND_NONE)
        return 0;
    platFindClose(f);
    return 1;
}

/* the *.scp of one folder (and each one's .bak) copied into Saves\Players; the source is only read */
static int copyFrom(const char *src, const char *dst)
{
    char mask[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    PLATFINDDATA fd;
    HANDLE f;
    int n = 0;
    _snprintf(mask, sizeof(mask) - 1, "%s\\*.scp", src);
    mask[sizeof(mask) - 1] = 0;
    f = platFindFirst(mask, &fd);
    if (f == PLAT_FIND_NONE)
        return 0;
    do {
        char *dot;
        if (fd.dwFileAttributes & PLAT_ATTR_DIR)
            continue;
        _snprintf(from, sizeof(from) - 1, "%s\\%s", src, fd.cFileName);
        from[sizeof(from) - 1] = 0;
        _snprintf(to, sizeof(to) - 1, "%s\\%s", dst, fd.cFileName);
        to[sizeof(to) - 1] = 0;
        if (!platCopyFile(from, to, 1)) {
            logLevel(2, "saves: %s not copied (error %lu)\n", from, (unsigned long)platLastError());
            continue;
        }
        logLevel(2, "saves: profile %s copied to %s\n", from, to);
        n++;
        if ((dot = strrchr(from, '.')) != NULL && (dot - from) + 5 < (int)sizeof(from)) {
            strcpy(dot, ".bak");
            if ((dot = strrchr(to, '.')) != NULL && (dot - to) + 5 < (int)sizeof(to)) {
                strcpy(dot, ".bak");
                if (platFileAttr(from) != PLAT_ATTR_NONE)
                    platCopyFile(from, to, 1);
            }
        }
    } while (platFindNext(f, &fd));
    platFindClose(f);
    return n;
}

int savesMigratePlayers(void)
{
    const char *dst = savesPlayersDir(), *env = getenv("RCCARSRE_ORIGPLAYERS"), *dir;
    int n = 0, k;
    if (hasProfiles(dst))
        return 0;
    if (env && *env) {
        logLevel(2, "saves: RCCARSRE_ORIGPLAYERS: the game's profiles are looked for in %s\n", env);
        n = copyFrom(env, dst);
    } else {
        for (k = 0; (dir = pathGet("PlayerPath", k, 0)) != NULL; k++)
            n += copyFrom(dir, dst);
    }
    logLevel(2, "saves: first start: %i profile(s) of the game copied into %s\n", n, dst);
    return n;
}
