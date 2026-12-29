/* Common definitions for the RC Cars (CREAT Studio, 2003) source reconstruction.
 *
 * Every reconstructed function carries the address of the original in RCCARS.exe in a comment
 * ("@ 0x40c7f0"); harness\difftest.c calls both and compares the results.
 *
 * Data that has not been reconstructed yet is reached through ORIG(type, address): during the
 * transition the code runs inside (or next to) the original image, so it shares the original globals.
 * When a module's data is reconstructed, its ORIG() uses are replaced by real variables.
 */
#ifndef RC_BASE_H
#define RC_BASE_H

#include <stdint.h>

#define ORIG(type, addr) (*(type *)(uintptr_t)(addr))
#define ORIG_PTR(type, addr) ((type *)(uintptr_t)(addr))

typedef float MTX[16];  /* 4x4 row-major, row vectors (D3D style): v' = v * M */
typedef float VEC3[3];
typedef float QUAT[4];  /* w, x, y, z */

/* mode argument of the matrix helpers (0x40c880 ...): */
#define MTX_SET  0      /* overwrite the affected elements / copy */
#define MTX_PRE  1      /* m = op * m */
#define MTX_POST 2      /* m = m * op */

#endif
