/* Offline test of the Linux path resolution (src\plat\pathfold.c; new code, not part of the game, 2026-11-17): a
 * made-up CASE-SENSITIVE tree in memory, laid out like the Steam copy of the game on a Linux disk (the names as the
 * Steam folder lists them: RCCars.pack, Config.gm, Language\Game\english.tbl, Tracks\Intro.dat ...), the working
 * directory its root; the game's own spellings (Language\Game\English.tbl, tracks\intro.dat, rccars.pack ...) must
 * find the real files. No file is touched. Build: tools\build_pathtest.bat. */
#include <stdio.h>
#include <string.h>
#include "pathfold.h"

static const char *const s_tree[] = {       /* the files (their folders exist implicitly) */
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Autoexec.gm",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Config.gm",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/RCCars.crs",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/RCCars.pack",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/RCCars.sb",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Language/Game/english.tbl",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Language/Game/hungarian.tbl",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Tracks/Intro.dat",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Players/Player.scp",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/RCCarsDB/Cars/Hammer.mod",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Saves/a.txt",
    "/home/deck/.local/share/Steam/steamapps/common/RCCars/Saves/A.txt",
    NULL};
#define CWD "/home/deck/.local/share/Steam/steamapps/common/RCCars"

/* the path made absolute and normalised ("." / ".." folded) */
static void absPath(const char *p, char *out, size_t size)
{
    char tmp[PATHFOLD_MAX], res[PATHFOLD_MAX] = "", *part, *save;
    snprintf(tmp, sizeof(tmp), "%s%s%s", p[0] == '/' ? "" : CWD, p[0] == '/' ? "" : "/", p);
    for (part = strtok_s(tmp, "/", &save); part; part = strtok_s(NULL, "/", &save)) {
        if (!strcmp(part, "."))
            continue;
        if (!strcmp(part, "..")) {
            char *s = strrchr(res, '/');
            if (s)
                *s = 0;
            continue;
        }
        strncat(res, "/", sizeof(res) - strlen(res) - 1);
        strncat(res, part, sizeof(res) - strlen(res) - 1);
    }
    snprintf(out, size, "%s", res[0] ? res : "/");
}

static int mockExists(void *user, const char *path)
{
    char a[PATHFOLD_MAX];
    int i;
    size_t n;
    (void)user;
    absPath(path, a, sizeof(a));
    n = strlen(a);
    for (i = 0; s_tree[i]; i++)     /* a file, or a folder (a prefix up to a '/') - case-sensitive */
        if (!strcmp(s_tree[i], a) || (!strncmp(s_tree[i], a, n) && (s_tree[i][n] == '/' || n == 1)))
            return 1;
    return 0;
}

static int mockList(void *user, const char *dir, int (*fn)(void *ctx, const char *name), void *ctx)
{
    char a[PATHFOLD_MAX], seen[64][128];
    int i, k, nSeen = 0;
    size_t n;
    (void)user;
    absPath(dir, a, sizeof(a));
    n = strlen(a);
    if (!mockExists(NULL, a))
        return 0;
    for (i = 0; s_tree[i]; i++) {
        const char *rest, *slash;
        char name[128];
        if (strncmp(s_tree[i], a, n) || (n > 1 && s_tree[i][n] != '/'))
            continue;
        rest = s_tree[i] + n + (n > 1 ? 1 : 0);
        slash = strchr(rest, '/');
        snprintf(name, sizeof(name), "%.*s", slash ? (int)(slash - rest) : (int)strlen(rest), rest);
        for (k = 0; k < nSeen && strcmp(seen[k], name); k++)
            ;
        if (k < nSeen)
            continue;
        if (nSeen < 64)
            strcpy(seen[nSeen++], name);
        if (fn(ctx, name))
            break;
    }
    return 1;
}

static int s_fail, s_ok;

static void t(const char *in, const char *want)
{
    static const PATHFOLDFS fs = {NULL, mockExists, mockList};
    char out[PATHFOLD_MAX];
    pathFold(in, out, sizeof(out), &fs);
    printf("%s  %-60s -> %s\n", strcmp(out, want) ? "FAIL" : "ok  ", in, out);
    if (strcmp(out, want)) {
        printf("      wanted %s\n", want);
        s_fail++;
    } else
        s_ok++;
}

int main(void)
{
    t("Config.gm", "Config.gm");                                   /* as written: unchanged */
    t("config.gm", "Config.gm");
    t("rccars.pack", "RCCars.pack");
    t("RCCARS.CRS", "RCCars.crs");
    t("Language\\Game\\English.tbl", "Language/Game/english.tbl");  /* the game's default "English" */
    t("language\\game\\HUNGARIAN.TBL", "Language/Game/hungarian.tbl");
    t("tracks\\intro.dat", "Tracks/Intro.dat");                   /* intro.ini's "intro.dat" in Track */
    t("RCCarsDB\\cars\\hammer.MOD", "RCCarsDB/Cars/Hammer.mod");
    t("players\\New.scp", "Players/New.scp");                     /* a new file: the folder found, the name kept */
    t("NoSuch\\Sub\\file.txt", "NoSuch/Sub/file.txt");            /* nothing there: as written */
    t("Saves\\a.txt", "Saves/a.txt");                             /* an exact name wins over a case twin */
    t("Saves\\A.txt", "Saves/A.txt");
    t("Tracks\\..\\autoexec.GM", "Tracks/../Autoexec.gm");
    t(".\\Players\\player.scp", "./Players/Player.scp");
    t("\\home\\deck\\.local\\share\\Steam\\steamapps\\common\\rccars\\Players\\player.scp",
      "/home/deck/.local/share/Steam/steamapps/common/RCCars/Players/Player.scp");    /* absolute, mixed case */
    t("/home/deck/.local/share/Steam/steamapps/common/RCCars/RCCars.pack",
      "/home/deck/.local/share/Steam/steamapps/common/RCCars/RCCars.pack");
    printf("%d ok, %d failed\n", s_ok, s_fail);
    return s_fail ? 1 : 0;
}
