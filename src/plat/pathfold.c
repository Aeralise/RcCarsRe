/* The Linux path resolution of the platform layer (new code, not in the original; 2026-11-17; include\pathfold.h):
 * a game path (backslashes, any letter case) -> the POSIX path whose parts exist with their real letter case. The
 * file system is reached only through the two callbacks, so tools\pathtest.c can run the same code over a made-up
 * case-sensitive tree on Windows; src\plat\platsys_posix.c gives it stat() and opendir() / readdir().
 * Rules: '\' -> '/'; a path that exists as written is taken as it is; otherwise part by part: a part that exists
 * with its exact name is kept, else the folder's entry whose name matches case-insensitively (the first one the
 * listing gives when there are several), else the part as written (a file about to be created, a missing folder:
 * the rest stays as written). "." and ".." are kept. An absolute path starts at "/", a relative one at ".". */
#include <stdio.h>
#include <string.h>
#include "pathfold.h"

static int eqNoCase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z')
            x += 32;
        if (y >= 'A' && y <= 'Z')
            y += 32;
        if (x != y)
            return 0;
    }
    return *a == *b;
}

typedef struct FINDCTX {
    const char *want;
    char found[PATHFOLD_MAX];
    int done;
} FINDCTX;

static int onEntry(void *user, const char *name)
{
    FINDCTX *c = (FINDCTX *)user;
    if (!c->done && eqNoCase(name, c->want)) {
        snprintf(c->found, sizeof(c->found), "%s", name);
        c->done = 1;
        return 1;                   /* (enough) */
    }
    return 0;
}

void pathFold(const char *in, char *out, size_t size, const PATHFOLDFS *fs)
{
    char tmp[PATHFOLD_MAX], cand[PATHFOLD_MAX];
    size_t n, len;
    const char *part;
    char *p;
    snprintf(tmp, sizeof(tmp), "%s", in);
    for (n = 0; tmp[n]; n++)
        if (tmp[n] == '\\')
            tmp[n] = '/';
    if (!tmp[0] || fs->exists(fs->user, tmp)) {
        snprintf(out, size, "%s", tmp);
        return;
    }
    out[0] = 0;
    if (tmp[0] == '/')
        snprintf(out, size, "/");
    for (p = tmp; *p;) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        part = p;
        while (*p && *p != '/')
            p++;
        if (*p)
            *p++ = 0;
        len = strlen(out);
        snprintf(cand, sizeof(cand), "%s%s%s", out, len && out[len - 1] != '/' ? "/" : "", part);
        if (strcmp(part, ".") && strcmp(part, "..") && !fs->exists(fs->user, cand)) {
            FINDCTX c;
            memset(&c, 0, sizeof(c));
            c.want = part;
            fs->list(fs->user, len ? out : ".", onEntry, &c);
            if (c.done)
                snprintf(cand, sizeof(cand), "%s%s%s", out, len && out[len - 1] != '/' ? "/" : "", c.found);
        }
        snprintf(out, size, "%s", cand);
    }
}
