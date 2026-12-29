#ifndef PELOAD_H
#define PELOAD_H

#include <stdint.h>

/* Map RCCARS.exe at 0x400000 (sections + optional import resolution); returns 1 on success. */
int pe_map(const char *path, int resolve_imports);

/* Restart the current program suspended with base..base+size reserved; -1 in the child, else exit code. */
int pe_relaunch_reserved(uint32_t base, uint32_t size);

#define RCCARS_BASE 0x400000u
#define RCCARS_SIZE 0x1265000u

#define ORIG_FN(type, addr) ((type)(uintptr_t)(addr))

#endif
