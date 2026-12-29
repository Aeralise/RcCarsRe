/* Map loading (src\core\gmload.c): the 'GLOA' address (0x48c900) loads a level in 53 steps, one per frame, with
 * the game's hooks (gmMapEvent, 0x4dfc10) around it; unloading is 'GUNL' (gmUnload, gmunload.c). */
#ifndef GMLOAD_H
#define GMLOAD_H

#include "mod.h"
#include "tex.h"
#include "r3dscene.h"

typedef struct GMMAP {              /* 0x148fc80, 0x14c bytes */
    char name[0x104];               /* +0x000 the level ("Beach_1") or a level file (.sb) */
    char entry[0x40];               /* +0x104 the entry script ("RaceEntry", default "LevelEntry") */
    MODOBJ *root;                   /* +0x144 a level file's database */
    MODOBJ *model;                  /* +0x148 the level's static model (MODL) */
} GMMAP;

int gmLoadMap(const char *name, const char *entry);    /* 0x48c500 */
int gmLoadAborted(void);
void gmLoadAbort(void);                                /* rebuild only: the window is closed */
int gmLoadProgress(void);                               /* 0x48c610 percent */
GMMAP *gmGetMap(void);                                  /* 0x48c640 */
R3DINST *gmCreateInstance(R3DSCENE *s, const char *className, const char *protoName, INSTSTART *data,
                          int sendInit);                /* 0x486ef0 (gminst.c) */
int gmMapEvent(int code);                               /* 0x4dfc10 (src\game\mapevent.c) */
int gmTexCheck(TEXTURE *t, int op);                     /* 0x48fda0 (gmrender.c) */
#ifdef RC_NATIVE_RENDER
int gmLoadWorld(const char *name);                      /* native renderer: the 3D menu's level by GLOA's steps */
void gmUnloadWorld(void);
void gmWorldTick(void);                                 /* native renderer: its frame in the menus (gmp idle there) */
#endif

#endif
