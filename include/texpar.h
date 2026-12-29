/* The parallel texture decoding (not in the original game; src\modern\texpar.c, the user's request of 2026-12-03:
 * the 4K mod packs started a track slowly). While a map's textures load (tex.c texLoadAll), worker threads read and
 * decode the mods' pictures ahead (PNG / DDS / HDR / EXR to .csi, then the picture); the main thread takes each in
 * the textures' own order and uploads it as before. [Graphics] TexThreads: auto (default) = every logical processor,
 * 1 = the original serial loading. */
#ifndef TEXPAR_H
#define TEXPAR_H

struct csiPICTURE;

int texParThreads(void);                    /* the decoding threads, the main thread counted (1: serial) */
/* start decoding these paths (texFindFile's, in the order texLoad will ask for them; copied): those a mod serves
 * become jobs; 0 when nothing runs (serial: TexThreads=1, no mod, or no mod picture among them) */
int texParBegin(const char *const *paths, int n);
/* the prefetched picture of path (taken: the caller owns it), NULL when there is none (not a job, decoding failed,
 * or the mod file serving the path changed since): the caller loads it the serial way. Jobs before it that were
 * never asked for are dropped. Waits while a worker still decodes it. */
struct csiPICTURE *texParTake(const char *path);
void texParEnd(void);                       /* the workers stopped, what was not taken freed, the numbers logged */

#endif
