/* Spline files and the engine's spline table (src\anim\splfile.c). */
#ifndef SPLFILE_H
#define SPLFILE_H

#include <windows.h>
#include "spline.h"

typedef struct SPLENTRY {           /* 0x48 bytes in the original: spline, path, name */
    SPLINE *spline;
    char path[MAX_PATH];
    char name[0x40];                /* the file name without its extension, "" when it did not load */
} SPLENTRY;

SPLINE *r3dSplImportTxt(const char *path);      /* 0x415ae0 */
SPLINE *modbLoadSpl(const char *path);          /* 0x43b990 */
int splInitTable(void);                         /* 0x487f70 _GM_INIT_SPLINES */
void splTermTable(void);
SPLENTRY *splFind(const char *name);            /* 0x488070 */

#endif
