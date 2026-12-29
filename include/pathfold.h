/* The Linux path resolution (src\plat\pathfold.c; new code, 2026-11-17): the game's Windows paths onto a
 * case-sensitive file system, through callbacks (platsys_posix.c: stat / readdir; tools\pathtest.c: a made-up tree). */
#ifndef PATHFOLD_H
#define PATHFOLD_H

#include <stddef.h>

#define PATHFOLD_MAX 1024

typedef struct PATHFOLDFS {
    void *user;
    int (*exists)(void *user, const char *path);                    /* the path exists exactly as written */
    /* every entry of the folder to fn (fn returns 1: enough); 0 when the folder can't be read */
    int (*list)(void *user, const char *dir, int (*fn)(void *ctx, const char *name), void *ctx);
} PATHFOLDFS;

void pathFold(const char *in, char *out, size_t size, const PATHFOLDFS *fs);

#endif
