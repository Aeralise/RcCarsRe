/* Texture manager (RCCARS.exe 0x46d290 - 0x46e330): a table of named textures, their CSI pictures and the
 * renderer driver's data. Pictures are found in the texture folders (`<folder>\<name>.csi`, through tio, so the
 * Steam release's RCCars.pack works too) and uploaded by the driver's texture procedure. */
#ifndef TEX_H
#define TEX_H

#include "csi.h"

/* TEXTURE.flags (+0x34) */
#define TEXF_FROM_END   0x001       /* allocate from the end of the table */
#define TEXF_FIND       0x002       /* the file must exist */
#define TEXF_DB         0x008       /* a texture of the database (_GM_INIT_DBTEX) */
#define TEXF_LOAD       0x004       /* load the picture now */
#define TEXF_MANUAL     0x010       /* not loaded by texLoadAll */
#define TEXF_KEEP       0x020       /* keep the picture after the upload */
#define TEXF_PRELOAD    0x040       /* loaded by the first preload pass */
#define TEXF_MAP        0x080       /* a texture of the loaded map (freed by the unloading) */
#define TEXF_COPY       0x100       /* keep a second copy of the picture */
/* TEXTURE.state (+0x38) */
#define TEXS_ALPHA      0x0000004   /* a format with alpha */
#define TEXS_CUBE       0x0000080   /* six faces <name>.1 .. .6 */
#define TEXS_UPLOADED   0x1000000
#define TEXS_USED       0x2000000   /* drawn this frame */

/* driver operations of the texture procedure */
enum { TEXOP_ON, TEXOP_OFF, TEXOP_CREATE, TEXOP_DESTROY, TEXOP_UPLOAD, TEXOP_RELEASE, TEXOP_FRAME, TEXOP_FRAME_END };

typedef struct TEXTURE TEXTURE;
typedef int (*TEXPROC)(TEXTURE *tex, int op);
typedef void (*TEXERRPROC)(TEXTURE *tex, int error);

struct TEXTURE {                    /* 0xac bytes in the 32-bit original */
    char name[0x30];                /* +0x00 "" = free entry */
    int source;                     /* +0x30 quality id of the folder it came from */
    unsigned flags;                 /* +0x34 TEXF_* */
    unsigned state;                 /* +0x38 TEXS_* */
    unsigned surface;               /* +0x3c surface bits (gltxSurfaceBits 0x4dfa20) */
    int detail;                     /* +0x40 detail texture 1..6 of a level texture */
    int index;                      /* +0x44 */
    void **driver;                  /* +0x48 driver data; its first pointer is this texture */
    int width, height;              /* +0x4c */
    float uScale, vScale;           /* +0x54 256 for the longer side */
    int lmBrightness;               /* +0x5c */
    int memory;                     /* +0x60 bytes of all mip levels */
    int unk64, unk68;               /* +0x64 -1 */
    csiPICTURE *pic;                /* +0x6c */
    csiPICTURE *copy;               /* +0x70 */
    csiPICTURE *faces[6];           /* +0x74 */
    csiPICTURE *pic8c, *pic90;      /* +0x8c */
    unsigned unk94[6];
};

extern TEXTURE *g_texBlack, *g_texWhite;    /* 0x1476390, 0x1476368 */
extern int g_texError;                      /* 0x147636c */

int texInit(TEXERRPROC onError, int count);                                     /* 0x46d290 */
int texUsedCount(void);                                 /* (rebuild only, the log) slots in use */
int texSlotCount(void);
void texTerm(void);                                                             /* 0x46d390 */
void texSetDriver(int dataSize, TEXPROC proc, void *p3, void *p4, void *lockProc); /* 0x46d420 */
int texDriverOn(void);                                                          /* 0x46d5e0 */
void texDriverOff(void);                                                        /* 0x46d630 */
void texSetUseProcs(int (*use)(TEXTURE *), void *after);                        /* 0x46d670 */
void texFrameBegin(void);                                                       /* 0x46d780 */
void texFrameEnd(void);                                                         /* 0x46d7d0 */
int texAddPath(const char *dir, int quality);                                   /* 0x46d7f0 */
void texClearPaths(void);                                                       /* 0x46d8b0 */
const char *texFindFile(const char *name, int *quality);                        /* 0x46d8f0 */
TEXTURE *texCreate(const char *name, unsigned state, unsigned flags);           /* 0x46da00 */
TEXTURE *texCreateColor(const char *name, int w, int h, int mips, int format, unsigned state, unsigned flags,
                        const imPIXEL *px);                                     /* 0x46dae0 */
int texDestroy(TEXTURE *tex);                                                   /* 0x46dbc0 */
int texDestroyAll(void);                                                        /* 0x46dc80 */
int texLoad(TEXTURE *tex, TEXPROC check);                                       /* 0x46dcd0 */
TEXTURE *texGetByIndex(int n);                                                  /* 0x46df40 */
int texLoadAll(TEXPROC check, unsigned flags);                                  /* 0x46df90 */
/* (modern, native renderer) the same in pieces of about ms milliseconds: -1 more to do (share: how much is done, 0 .. 1), else the
 * number that failed */
void texLoadAllStop(void);          /* the load is given up: the workers' work taken over, the next one starts anew */
int texLoadAllStep(TEXPROC check, unsigned flags, int ms, float *share);
int texUnload(TEXTURE *tex);                                                    /* 0x46e020 */
int texUnloadAll(void);                                                         /* 0x46e060 */
int texSetPicture(TEXTURE *tex, const csiPICTURE *pic, int keep);               /* 0x46e0b0 */
TEXTURE *texFind(const char *name);                                             /* 0x46e180 */
TEXTURE *texAlloc(const char *name, unsigned flags);                            /* 0x46e1e0 */
int texUse(TEXTURE *tex);           /* PTR 0x564538: the driver's "texture used" callback */
int texIsPlaceholder(const TEXTURE *tex);   /* rebuild only: its picture stands in for a file found nowhere */
void texMarkPlaceholder(TEXTURE *tex);      /* rebuild only: after texSetPicture with such a picture */
void texMarkModel(TEXTURE *tex);            /* rebuild only (texture depth): a 3D model's texture (gmDbTexture) */
int texIsModel(const TEXTURE *tex);

#endif
