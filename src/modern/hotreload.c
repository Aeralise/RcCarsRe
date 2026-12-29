/* The mods' hot reload (modern, not in the original game; the user's wish 2026-12-13 for mod development, native renderer
 * only for now). RcCarsRe.ini [Mods] HotReload: auto (the default: only with -dev), 1 always, 0 never.
 *
 * Every loaded mod is watched while the game runs:
 *  - a folder mod by a change notification on its tree (FindFirstChangeNotification); when it fires, after 0.5 s
 *    without a further change (an editor's save in several writes), the tree is listed again and compared, file by
 *    file (size and write time), with the last listing;
 *  - an archive (<name>.zip) by the archive's own size and write time.
 * What a change does:
 *  - scripts (*.lua anywhere, *.json, and *.ini / *.txt under scripts\ or at the mod's top): luamod.c's own watcher
 *    reloads that mod's scripts (with onReload: the state kept; see luamod.c hotReload);
 *  - a picture that a texture of the game reads (png, dds, csi, hdr, exr, tga, bmp, jpg: a file the texture manager
 *    finds by the texture's name) changed in place: that texture loses its picture and is read again (on the
 *    hardware again when it was), as the Mods screen's live reload does (modreload.c); the scripts' HUD pictures are
 *    read again at their next use; this works in the menus and in a race;
 *  - a scene database (.sb): the menus' 3D scene is loaded again (menu3d.c); a race's level file is read at the next
 *    race start anyway (GLOA ANALYZE reads it every time);
 *  - anything else (sounds and music, settings and other data, fonts, a file added or removed, any change of an
 *    archive): the Mods screen's live reload (modsApplyLive: the mod table again, textures, sounds, settings, texts,
 *    fonts, faces, scripts of the game, every mod's Lua); it runs only in the menus, so in a race it waits (logged)
 *    until the menus show again.
 * Every reload is logged ("Hot reload: ..."). mod.ini is not watched (the Mods screen's text). */
#ifdef RC_NATIVE_RENDER  /* (2026-12-13, the user: "in the test exe first": the Vulkan build has none of this) */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tex.h"
#include "gmr.h"
#include "gmload.h"
#include "modern.h"
#include "modfs.h"
#include "modreload.h"
#include "devmode.h"
#include "luamod.h"
#include "menu3d.h"
#include "hotreload.h"

#define HR_MODS 64
#define HR_QUIET 0.5                /* seconds without a change before the tree is listed */
#define HR_LOOK 0.25                /* seconds between looks */

typedef struct HRFILE {
    char *key;                      /* relative, lower case, backslashes */
    unsigned size;
    unsigned long long time;
} HRFILE;

typedef struct HRMOD {
    char name[MAX_PATH];
    char path[MAX_PATH];            /* the folder (with its backslash) or the archive */
    int zip;
    HANDLE watch;
    HRFILE *files;
    int n, cap;
    unsigned zipSize;
    unsigned long long zipTime;
    int dirty;
    double dirtyAt;
} HRMOD;

static HRMOD s_m[HR_MODS];
static int s_n = -1;                /* -1: not listed yet */
static unsigned s_epoch;
static double s_last;
static int s_live, s_liveWarned;

int hotReloadOn(void)
{
    return g_modern.hotReload > 0 || (g_modern.hotReload < 0 && g_dev);
}

static double now(void)
{
    return (double)platCounter() / (double)platCounterFreq();
}

static const char *extOf(const char *k)
{
    const char *d = strrchr(k, '.'), *s = strrchr(k, '\\');
    return d && (!s || d > s) ? d + 1 : "";
}

static void add(HRMOD *m, const char *key, unsigned size, unsigned long long time)
{
    if (m->n == m->cap) {
        HRFILE *g = (HRFILE *)memRealloc(m->files, (size_t)(m->cap + 256) * sizeof(HRFILE));
        if (!g)
            return;
        m->files = g;
        m->cap += 256;
    }
    m->files[m->n].key = memStrdup(key);
    m->files[m->n].size = size;
    m->files[m->n].time = time;
    if (m->files[m->n].key)
        m->n++;
}

static void scan(HRMOD *m, const char *rel, int depth)
{
    PLATFINDDATA fd;
    char mask[MAX_PATH * 2], sub[MAX_PATH];
    void *h;
    if (depth > 8)
        return;
    _snprintf(mask, sizeof(mask), "%s%s*", m->path, rel);
    mask[sizeof(mask) - 1] = 0;
    if ((h = platFindFirst(mask, &fd)) == PLAT_FIND_NONE)
        return;
    do {
        char *c;
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, ".."))
            continue;
        _snprintf(sub, sizeof(sub), "%s%s", rel, fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        if (fd.dwFileAttributes & PLAT_ATTR_DIR) {
            lstrcatA(sub, "\\");
            scan(m, sub, depth + 1);
            continue;
        }
        for (c = sub; *c; c++)
            *c = *c == '/' ? '\\' : *c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c;
        add(m, sub, fd.nFileSizeLow,
            (unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32 | fd.ftLastWriteTime.dwLowDateTime);
    } while (platFindNext(h, &fd));
    platFindClose(h);
}

static int cmpFile(const void *a, const void *b)
{
    return strcmp(((const HRFILE *)a)->key, ((const HRFILE *)b)->key);
}

static void freeFiles(HRFILE *f, int n)
{
    int i;
    for (i = 0; i < n; i++)
        memFree(f[i].key);
    memFree(f);
}

static void list(HRMOD *m)
{
    m->files = NULL;
    m->n = m->cap = 0;
    scan(m, "", 0);
    if (m->n > 1)
        qsort(m->files, (size_t)m->n, sizeof(HRFILE), cmpFile);
}

static void zipStamp(HRMOD *m, unsigned *size, unsigned long long *time)
{
    PLATFINDDATA fd;
    void *h = platFindFirst(m->path, &fd);
    *size = 0, *time = 0;
    if (h == PLAT_FIND_NONE)
        return;
    *size = fd.nFileSizeLow;
    *time = (unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32 | fd.ftLastWriteTime.dwLowDateTime;
    platFindClose(h);
}

static void forget(void)
{
    int i;
    for (i = 0; i < s_n; i++) {
        if (s_m[i].watch)
            FindCloseChangeNotification(s_m[i].watch);
        freeFiles(s_m[i].files, s_m[i].n);
    }
    memset(s_m, 0, sizeof(s_m));
    s_n = -1;
}

/* the loaded mods listed (at the first look and after every live reload: the table was made again) */
static void start(void)
{
    int i, total = modsOwnCount();
    forget();
    s_n = 0;
    for (i = 0; i < total && s_n < HR_MODS; i++) {
        HRMOD *m = &s_m[s_n];
        if (!modsOwnInfo(i, m->name, sizeof(m->name), &m->zip, m->path, sizeof(m->path)) || !m->path[0])
            continue;
        if (m->zip)
            zipStamp(m, &m->zipSize, &m->zipTime);
        else {
            HANDLE h = FindFirstChangeNotificationA(m->path, TRUE, FILE_NOTIFY_CHANGE_FILE_NAME |
                                                    FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE |
                                                    FILE_NOTIFY_CHANGE_LAST_WRITE);
            m->watch = h == INVALID_HANDLE_VALUE ? NULL : h;
            list(m);
        }
        s_n++;
    }
    s_epoch = modsReloadEpoch();
    logMsg("Hot reload: on (HotReload=%s): %i mod(s) watched", g_modern.hotReload < 0 ? "auto, -dev" : "1", s_n);
}

static int isPicture(const char *e)
{
    static const char *const k[] = {"png", "dds", "csi", "hdr", "exr", "tga", "bmp", "jpg", NULL};
    int i;
    for (i = 0; k[i]; i++)
        if (!_stricmp(e, k[i]))
            return 1;
    return 0;
}

/* a script's file: luamod.c's watcher takes it */
static int isScript(const char *key)
{
    const char *e = extOf(key);
    if (!_stricmp(e, "lua") || !_stricmp(e, "json"))
        return 1;
    if (_stricmp(e, "ini") && _stricmp(e, "txt"))
        return 0;
    return !strncmp(key, "scripts\\", 8) || !strchr(key, '\\');
}

/* the texture read from that picture, read again in place; 1 when there was one */
static int retexture(const char *key)
{
    char name[0x40];
    const char *b = strrchr(key, '\\');
    TEXTURE *t;
    int up;
    lstrcpynA(name, b ? b + 1 : key, sizeof(name));
    if (strrchr(name, '.'))
        *strrchr(name, '.') = 0;
    if (!(t = texFind(name)))
        return 0;
    if (gmrIsProtectedTex(t))
        return gmrReloadProtectedTex(t);
    if (t->pic && t->source == 0) {
        logMsg("Hot reload: texture %s keeps its embedded picture (a scene database's own)", t->name);
        return 0;
    }
    up = (t->state & TEXS_UPLOADED) != 0;
    texUnload(t);
    texSetPicture(t, NULL, 0);
    if (up) {
        unsigned manual = t->flags & TEXF_MANUAL;
        t->flags &= ~TEXF_MANUAL;
        if (!texLoad(t, gmTexCheck))
            logWarn("Hot reload: texture %s can't be loaded (error %i)", t->name, g_texError);
        t->flags |= manual;
    }
    logMsg("Hot reload: texture %s read again%s", t->name, up ? "" : " (when next used)");
    return 1;
}

/* the folder's new listing against the last one */
static void compare(HRMOD *m)
{
    HRMOD fresh = *m;
    int i = 0, j = 0, tex = 0, sb = 0, live = 0, scripts = 0;
    list(&fresh);
    while (i < m->n || j < fresh.n) {
        int c = i >= m->n ? 1 : j >= fresh.n ? -1 : strcmp(m->files[i].key, fresh.files[j].key);
        const char *key = c > 0 ? fresh.files[j].key : m->files[i].key;
        int changed = c == 0 && (m->files[i].size != fresh.files[j].size || m->files[i].time != fresh.files[j].time);
        if (c != 0 || changed) {
            const char *e = extOf(key);
            if (!strcmp(key, "mod.ini"))
                ;
            else if (isScript(key))
                scripts++;
            else if (!_stricmp(e, "sb"))
                sb++;
            else if (changed && isPicture(e)) {
                if (!retexture(key))
                    logLevel(5, "Hot reload: %s: %s changed, no texture uses it now\n", m->name, key);
                tex++;
            } else {
                live++;
                logMsg("Hot reload: %s: %s %s", m->name, key, c < 0 ? "removed" : c > 0 ? "added" : "changed");
            }
        }
        if (c <= 0)
            i++;
        if (c >= 0)
            j++;
    }
    freeFiles(m->files, m->n);
    m->files = fresh.files;
    m->n = fresh.n;
    m->cap = fresh.cap;
    if (tex)
        luaModsDropPictures();          /* (the scripts' HUD pictures: read again at their next use) */
    if (sb) {
        logMsg("Hot reload: %s: %i scene file(s) changed: the menu's scene again; a race level at the next race start",
               m->name, sb);
        menu3dFilesChanged();
    }
    if (scripts)
        logLevel(5, "Hot reload: %s: %i script file(s) changed (the scripts' own reload)\n", m->name, scripts);
    if (live)
        s_live = 1;
}

void hotReloadFrame(void)
{
    double t;
    int i;
    if (!hotReloadOn())
        return;
    t = now();
    if (t - s_last < HR_LOOK)
        return;
    s_last = t;
    if (s_n < 0 || s_epoch != modsReloadEpoch())
        start();
    for (i = 0; i < s_n; i++) {
        HRMOD *m = &s_m[i];
        if (m->zip) {
            unsigned size;
            unsigned long long time;
            zipStamp(m, &size, &time);
            if (size != m->zipSize || time != m->zipTime) {
                m->zipSize = size, m->zipTime = time;
                logMsg("Hot reload: the archive %s changed", m->path);
                s_live = 1;
            }
            continue;
        }
        if (m->watch && WaitForSingleObject(m->watch, 0) == WAIT_OBJECT_0) {
            FindNextChangeNotification(m->watch);
            m->dirty = 1;
            m->dirtyAt = t;
        }
        if (m->dirty && t - m->dirtyAt >= HR_QUIET) {
            m->dirty = 0;
            compare(m);
        }
    }
    if (!s_live)
        return;
    if (g_gameFlags & 0x20) {           /* (a map runs: the live reload waits for the menus) */
        if (!s_liveWarned)
            logMsg("Hot reload: changed files that need the mods' live reload: done when the menus show again");
        s_liveWarned = 1;
        return;
    }
    s_live = s_liveWarned = 0;
    logMsg("Hot reload: the mods' live reload (sounds, settings, data, added / removed files, archives)");
    modsApplyLive(NULL);
}

#endif /* RC_NATIVE_RENDER */
