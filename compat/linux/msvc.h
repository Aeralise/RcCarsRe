/* compat\linux\msvc.h - the MSVC spellings the rebuild's sources use without including windows.h (new code, not in
 * the original; 2026-11-17, _re\research\reimpl\linux.md). Force-included in the Linux build (-include msvc.h), as
 * MSVC's string.h / stdio.h always offer them; compat\linux\windows.h includes it too. */
#ifndef RCRE_COMPAT_MSVC_H
#define RCRE_COMPAT_MSVC_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <ctype.h>

/* calling conventions, MSVC keywords */
#define WINAPI
#define CALLBACK
#define APIENTRY
#define __cdecl
#define __stdcall
#define __fastcall
#define __declspec(x)
#define __int64 long long
#define __int32 int
#define __int16 short
#define __int8 char

/* the MSVC CRT spellings */
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _strdup strdup
#define _finite(x) __builtin_isfinite(x)
#define _isnan(x) __builtin_isnan(x)

/* the CRT's file calls of the game: through the platform layer (src\plat\platsys_posix.c), which turns the game's
 * Windows paths into POSIX ones (backslashes, case-insensitive names) */
FILE *platFopen(const char *path, const char *mode);
int platAccess(const char *path, int mode);
#define fopen platFopen
#define _access platAccess
#define _fseeki64 fseeko
#define _ftelli64 ftello

#include <time.h>
#include <errno.h>
static inline int gmtime_s(struct tm *r, const time_t *t)
{
    return gmtime_r(t, r) ? 0 : EINVAL;
}
static inline int localtime_s(struct tm *r, const time_t *t)
{
    return localtime_r(t, r) ? 0 : EINVAL;
}

/* rand() / srand() as the MSVC CRT's (the original's 0x54826e and 0x548264 are the same generator): seed * 214013 +
 * 2531011, bits 16..30, RAND_MAX 0x7fff. glibc's rand() returns 0 .. 0x7fffffff, and the game scales rand() by
 * 1 / 32767 (3.051851e-05) in many places: noisePermute (src\math\noise.c, the stones' GMP_CREATE at a race's
 * LOAD_INST) then walked ~14 million entries past its 256-entry table - the first Steam Deck run's crash at the
 * race start (_re\research\reimpl\linux.md 11). One process-wide state (MSVC's is per thread; the game draws only on
 * the main thread). */
#include <stdlib.h>
extern unsigned g_rcreRandSeed;     /* src\plat\platsys_posix.c */
static inline int rcreRand(void)
{
    g_rcreRandSeed = g_rcreRandSeed * 214013u + 2531011u;
    return (int)((g_rcreRandSeed >> 16) & 0x7fffu);
}
static inline void rcreSrand(unsigned seed)
{
    g_rcreRandSeed = seed;
}
#undef RAND_MAX
#define RAND_MAX 0x7fff
#define rand rcreRand
#define srand rcreSrand

static inline char *_strupr(char *s)
{
    char *p;
    for (p = s; *p; p++)
        *p = (char)toupper((unsigned char)*p);
    return s;
}

#endif
