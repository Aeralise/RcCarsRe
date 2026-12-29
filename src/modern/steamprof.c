/* The local Steam client's profile (modern, not in the original; the user's wish 2026-12-29: "in Multiplayer everyone's own
 * Steam name, and on the scoreboard their Steam profile picture; who has no Steam: the campaign's name and picture").
 *
 * Only files the client keeps on this PC are read: no Steam library, no network request, nothing written.
 *  - Steam: config\loginusers.vdf (the accounts' PersonaName) and config\avatarcache\<id>.png;
 *  - SteamInRust (an open source client): config\accounts.json (persona_name, avatar_hash) and its picture cache, whose
 *    files are named by the first half of the SHA-256 of the picture's address.
 * The signed-in account is the registry's ActiveUser; with none signed in the last one used. Account names, ids and
 * paths never go into the log or to the other players. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "plat.h"
#include "steamprof.h"

int imgWicDecode(const void *data, size_t size, int *w, int *h, unsigned char **bgra, char *err, int errSize);  /* modimg.c */

#define STEAM_ID0 76561197960265728ull      /* an individual account's 64-bit id less its 32-bit one */
#define FILE_MAX (4u << 20)

typedef struct ACCOUNT {
    unsigned long long id;
    char name[0x80];                /* UTF-8 */
    char hash[41];                  /* SteamInRust: the picture's */
    int recent;
} ACCOUNT;

/* dir (UTF-8) + file, zero-terminated (memFree) */
static char *fileRead(const char *dir, const char *file, unsigned *size)
{
    char path[1024], *b = NULL;
    FILE *f;
    long n;
    _snprintf(path, sizeof(path), "%s%s", dir, file);
    path[sizeof(path) - 1] = 0;
#ifdef _WIN32
    {
        WCHAR w[1024];
        if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024))
            return NULL;
        f = _wfopen(w, L"rb");
    }
#else
    f = fopen(path, "rb");
#endif
    if (!f)
        return NULL;
    if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && (unsigned long)n <= FILE_MAX && !fseek(f, 0, SEEK_SET) &&
        (b = (char *)memAlloc((size_t)n + 1)) != NULL) {
        if (fread(b, 1, (size_t)n, f) != (size_t)n) {
            memFree(b);
            b = NULL;
        } else {
            b[n] = 0;
            *size = (unsigned)n;
        }
    }
    fclose(f);
    return b;
}

static int hexVal(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
}

/* a quoted string at *s (on its first quote), with \" \\ and JSON's \uXXXX; *s goes past it; 0 when there is none */
static int quoted(const char **s, char *out, int size)
{
    const char *p = *s;
    int n = 0;
    if (*p++ != '"')
        return 0;
    while (*p && *p != '"') {
        unsigned c = (unsigned char)*p++;
        if (c == '\\' && *p) {
            c = (unsigned char)*p++;
            if (c == 'u') {
                int k, v = 0, h;
                for (k = 0; k < 4 && (h = hexVal((unsigned char)*p)) >= 0; k++, p++)
                    v = v << 4 | h;
                if (v >= 0x80) {
                    if (v >= 0x800 && n < size - 1)
                        out[n++] = (char)(0xe0 | v >> 12);
                    if (n < size - 1)
                        out[n++] = (char)(v >= 0x800 ? 0x80 | (v >> 6 & 0x3f) : 0xc0 | v >> 6);
                    c = 0x80 | (v & 0x3f);
                } else
                    c = (unsigned)v;
            } else if (c == 'n' || c == 't' || c == 'r')
                c = ' ';
        }
        if (c && n < size - 1)
            out[n++] = (char)c;
    }
    out[n] = 0;
    if (*p != '"')
        return 0;
    *s = p + 1;
    return 1;
}

static const char *blank(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':' || *p == ',')
        p++;
    return p;
}

/* which of the two is the better: the signed-in one, then the last used, then the first */
static void take(ACCOUNT *best, const ACCOUNT *a, unsigned active)
{
    int in = active && a->id == STEAM_ID0 + active, was = active && best->id == STEAM_ID0 + active;
    if (a->name[0] && (!best->name[0] || (in && !was) || (!was && a->recent > best->recent)))
        *best = *a;
}

/* "users" { "<id>" { "key" "value" ... } ... } */
static int vdfUsers(const char *dir, unsigned active, ACCOUNT *best)
{
    unsigned size = 0;
    char *b = fileRead(dir, "/config/loginusers.vdf", &size), key[0x80], val[0x80];
    const char *p = b;
    ACCOUNT a;
    int depth = 0;
    if (!b)
        return 0;
    memset(&a, 0, sizeof(a));
    while (*(p = blank(p))) {
        if (*p == '{')
            depth++, p++;
        else if (*p == '}') {
            if (depth-- == 2)
                take(best, &a, active);
            p++;
        } else if (*p == '"') {
            if (!quoted(&p, key, sizeof(key)))
                break;
            p = blank(p);
            if (depth == 1 && *p == '{') {
                memset(&a, 0, sizeof(a));
                a.id = strtoull(key, NULL, 10);
            } else if (*p == '"') {
                if (!quoted(&p, val, sizeof(val)))
                    break;
                if (depth == 2 && !_stricmp(key, "PersonaName"))
                    lstrcpynA(a.name, val, sizeof(a.name));
                else if (depth == 2 && !_stricmp(key, "MostRecent"))
                    a.recent = atoi(val);
            }
        } else
            p++;
    }
    memFree(b);
    return best->name[0] != 0;
}

/* [ { "steam_id": n, "persona_name": "..", "avatar_hash": ".." , ... } ... ] */
static int jsonAccounts(const char *dir, unsigned active, ACCOUNT *best)
{
    unsigned size = 0;
    char *b = fileRead(dir, "/config/accounts.json", &size), key[0x80], val[0x80];
    const char *p = b;
    ACCOUNT a;
    if (!b)
        return 0;
    memset(&a, 0, sizeof(a));
    while (*(p = blank(p))) {
        if (*p == '{') {
            memset(&a, 0, sizeof(a));
            p++;
        } else if (*p == '}') {
            take(best, &a, active);
            p++;
        } else if (*p == '"') {
            const char *q;
            if (!quoted(&p, key, sizeof(key)))
                break;
            for (q = p; *q == ' ' || *q == '\t' || *q == '\r' || *q == '\n'; q++)
                ;
            if (*q != ':')
                continue;
            p = blank(q);
            val[0] = 0;
            if (*p == '"') {
                if (!quoted(&p, val, sizeof(val)))
                    break;
            } else if (*p >= '0' && *p <= '9')
                lstrcpynA(val, p, 24);
            if (!strcmp(key, "steam_id"))
                a.id = strtoull(val, NULL, 10);
            else if (!strcmp(key, "persona_name"))
                lstrcpynA(a.name, val, sizeof(a.name));
            else if (!strcmp(key, "avatar_hash"))
                lstrcpynA(a.hash, val, sizeof(a.hash));
        } else
            p++;
    }
    memFree(b);
    return best->name[0] != 0;
}

static int pictureRead(const char *dir, const char *file, unsigned char **bgra, int *w, int *h)
{
    unsigned size = 0;
    char err[0x80], *b = fileRead(dir, file, &size);
    int ok;
    if (!b)
        return 0;
    ok = imgWicDecode(b, size, w, h, bgra, err, sizeof(err));
    memFree(b);
    return ok;
}

/* the environment's folder as UTF-8 + tail */
static int envDir(const char *name, const char *tail, char *out, int size)
{
#ifdef _WIN32
    WCHAR n[64], v[512];
    DWORD k;
    MultiByteToWideChar(CP_UTF8, 0, name, -1, n, 64);
    k = GetEnvironmentVariableW(n, v, 512);
    if (!k || k >= 512 || !WideCharToMultiByte(CP_UTF8, 0, v, -1, out, size, NULL, NULL))
        return 0;
#else
    const char *v = getenv(name);
    if (!v || !v[0])
        return 0;
    lstrcpynA(out, v, size);
#endif
    if ((int)(strlen(out) + strlen(tail)) >= size)
        return 0;
    strcat(out, tail);
    return 1;
}

static unsigned activeUser(void)
{
#ifdef _WIN32
    DWORD v = 0, n = sizeof(v);
    if (!RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam\\ActiveProcess", "ActiveUser", RRF_RT_REG_DWORD, NULL, &v, &n))
        return v;
#endif
    return 0;
}

/* the Steam client's folder, i = 0 ..; 0 when there are no more */
static int steamDir(int i, char *out, int size)
{
#ifdef _WIN32
    WCHAR v[512];
    DWORD n = sizeof(v);
    out[0] = 0;
    if (i > 1)
        return 0;
    if (!RegGetValueW(i ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, i ? L"SOFTWARE\\WOW6432Node\\Valve\\Steam" : L"Software\\Valve\\Steam",
                      i ? L"InstallPath" : L"SteamPath", RRF_RT_REG_SZ, NULL, v, &n))
        WideCharToMultiByte(CP_UTF8, 0, v, -1, out, size, NULL, NULL);
    return 1;
#else
    out[0] = 0;
    if (i > 1)
        return 0;
    envDir("HOME", i ? "/.local/share/Steam" : "/.steam/steam", out, size);
    return 1;
#endif
}

int steamProfile(char *name, int size, unsigned char **bgra, int *w, int *h)
{
    static const char *const host[2] = {"https://avatars.steamstatic.com/", "https://avatars.fastly.steamstatic.com/"};
    static const char *const kind[2] = {"_full.jpg", "_medium.jpg"};
    char dir[1024], file[0x100];
    unsigned active = activeUser();
    ACCOUNT a;
    int i, k;
    *bgra = NULL;
    *w = *h = 0;
    name[0] = 0;
    memset(&a, 0, sizeof(a));
    /* (a test aid: a folder laid out as Steam's instead of the clients found) */
    if (envDir("RCCARSRE_STEAMDIR", "", dir, sizeof(dir)))
        vdfUsers(dir, 0, &a);
    else
        for (i = 0; !a.name[0] && steamDir(i, dir, sizeof(dir)); i++)
            if (dir[0])
                vdfUsers(dir, active, &a);
    if (a.name[0]) {
        _snprintf(file, sizeof(file), "/config/avatarcache/%llu.png", a.id);
        pictureRead(dir, file, bgra, w, h);
    }
#ifdef _WIN32
    if (!getenv("RCCARSRE_STEAMDIR") && (!a.name[0] || (active && a.id != STEAM_ID0 + active))) {
        ACCOUNT r;
        memset(&r, 0, sizeof(r));
        if (envDir("APPDATA", "\\SteamInRust\\SteamInRust", dir, sizeof(dir)) && jsonAccounts(dir, active, &r) &&
            (!a.name[0] || r.id == STEAM_ID0 + active)) {
            a = r;
            memFree(*bgra);
            *bgra = NULL;
            for (i = 0; a.hash[i] && hexVal((unsigned char)a.hash[i]) >= 0; i++)
                ;
            if (i == 40 && envDir("LOCALAPPDATA", "\\SteamInRust\\SteamInRust", dir, sizeof(dir)))
                for (k = 0; k < 4 && !*bgra; k++) {
                    unsigned char sha[32];
                    int n;
                    _snprintf(file, sizeof(file), "%s%s%s", host[k & 1], a.hash, kind[k >> 1]);
                    if (!platSha256(file, (unsigned)strlen(file), sha))
                        break;
                    n = _snprintf(file, sizeof(file), "/cache/images/");
                    for (i = 0; i < 16; i++)
                        n += _snprintf(file + n, sizeof(file) - (size_t)n, "%02x", sha[i]);
                    pictureRead(dir, file, bgra, w, h);
                }
        }
    }
#else
    (void)host, (void)kind, (void)k, (void)jsonAccounts;
#endif
    if (!a.name[0])
        return 0;
    lstrcpynA(name, a.name, size);
    return 1;
}
