/* modern: the local Steam client's profile (src\modern\steamprof.c). */
#ifndef STEAMPROF_H
#define STEAMPROF_H

/* the signed-in user's profile name (UTF-8), 0: no Steam here. *bgra: the profile picture (memFree), NULL when the client
 * has none stored */
int steamProfile(char *name, int size, unsigned char **bgra, int *w, int *h);

#endif
