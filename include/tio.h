/* tio: the engine's file layer (RCCARS.exe 0x417000 - 0x422000). Rebuilt so far: CREAT Studio pack files (the
 * Steam release keeps Scripts, Settings, Sound, Splines, Textures.1-3 ... in RCCars.pack) and reading a whole
 * file from a pack or from the disk, packs first like tioInitFile 0x41d380 does for reading. */
#ifndef TIO_H
#define TIO_H

#include <stdio.h>

#define TIO_PACK_MAGIC 0x5458494fu  /* 'OIXT' */
#define TIO_PACK_MAX 20             /* 0x70de4c table */

typedef struct TIOPACKENTRY {       /* 0x10 bytes */
    char *name;                     /* +0x00 relative to the pack's folder, '\' separated */
    unsigned size;                  /* +0x04 */
    unsigned offset;                /* +0x08 of its 0x1431 data chunk */
    unsigned type;                  /* +0x0c 0x20 = encrypted with the pack key */
} TIOPACKENTRY;

typedef struct TIOPACK {            /* 0x154 bytes in the original */
    unsigned magic;                 /* +0x000 TIO_PACK_MAGIC */
    int mode;                       /* +0x004 -100 read (tioPackLoadRoot), -99 write (tioPackInitFile) */
    char path[0x104];               /* +0x008 */
    char key[0x20];                 /* +0x10c base name, the decryption key ("CREATSTUDIOGames") */
    int count;                      /* +0x12c */
    TIOPACKENTRY *entries;          /* +0x130 */
    unsigned dataTag, dataEnd;      /* +0x134 the 0x630 data chunk */
    int dataCount;                  /* +0x13c */
    FILE *file;                     /* +0x140 the original keeps a tio handle */
    unsigned reserved144;           /* +0x144 */
    char *names;                    /* +0x148 name buffer (0x3012 size + 10) */
    unsigned namesSize;             /* +0x14c */
    unsigned namesUsed;             /* +0x150 */
} TIOPACK;

TIOPACK *tioPackLoadRoot(const char *path, const char *key);                         /* 0x4200d0 */
int tioPackFreeRoot(TIOPACK *pack);                                                 /* 0x4205a0 */
int tioPackFindFile(TIOPACK *pack, const char *name, unsigned *offset, unsigned *size, TIOPACK **found,
                    unsigned *type);                                                /* 0x420d50 */
int tioPackDecrypt(const TIOPACK *pack, unsigned char *data, int size);             /* 0x421190 */
int tioPackFindMask(const char *mask, int index, char *name, unsigned *type);       /* 0x420ff0 */

/* ---- handles (src\tio\tio.c) ---- */

#define TIO_MAGIC           0x5458494fu /* 'TXIO' */
#define TIOF_READ           0x00000001
#define TIOF_WRITE          0x00000002
#define TIOF_BINARY         0x00000004
#define TIOF_APPEND         0x00000008
#define TIOF_UPDATE         0x00000040  /* "+": reading and writing */
#define TIOF_KEEPPOS        0x00004000  /* text read with fgets: the position from ftell */
#define TIOF_HF             0x00008000  /* high byte first */
#define TIOF_NOPACK         0x00080000
#define TIOF_BUFFERED       0x00800000  /* the whole file in memory */

/* the procedure slots of a handle (+0x4a0 ..) */
enum {
    TIOP_READBYTE, TIOP_READWORD, TIOP_READDWORD, TIOP_READWORDHF, TIOP_READDWORDHF, TIOP_READSTRING,
    TIOP_READPOINT2, TIOP_READPOINT3, TIOP_READFLOAT, TIOP_READFLOATHF, TIOP_READ, TIOP_WRITEBYTE, TIOP_WRITEWORD,
    TIOP_WRITEDWORD, TIOP_WRITEWORDHF, TIOP_WRITEDWORDHF, TIOP_WRITESTRING, TIOP_WRITEPOINT2, TIOP_WRITEPOINT3,
    TIOP_WRITEFLOAT, TIOP_WRITEFLOATHF, TIOP_WRITE, TIOP_TELL, TIOP_SEEK, TIOP_EOF, TIOP_COUNT
};

typedef void (*TIOPROC)(void);
typedef void (__cdecl *TIOMSGPROC)(const char *fmt, ...);

typedef struct TIOCHUNK {           /* tiohbReadChunk */
    unsigned tag;                   /* +0x00 u16: kind << 12 | 0x800 module | 0x400 array | 0x200 value then
                                     * chunks | id */
    unsigned end;                   /* +0x04 absolute offset after the chunk */
    unsigned extra;                 /* +0x08 element count (0x400) or class (kind 9) */
} TIOCHUNK;

typedef struct TIOHANDLE {          /* 0x504 bytes in the original */
    unsigned magic;                 /* +0x000 TIO_MAGIC */
    unsigned flags;                 /* +0x004 TIOF_*, bit 31 the error state */
    TIOMSGPROC onError;             /* +0x008 the default handle's message callbacks */
    TIOMSGPROC onWarning;           /* +0x00c */
    unsigned unk10;
    void *vars;                     /* +0x014 the text parser's variables */
    int type;                       /* +0x018 0 none, 1 C stream, 2 Win32 handle, 3 memory */
    char eol;                       /* +0x01c 10 for text, 0 for binary */
    unsigned textFlags;             /* +0x020 0x20000000 case sensitive */
    char *dup24;                    /* +0x024 */
    int chunkStack[0x40];           /* +0x028 -1 */
    char name[0x104];               /* +0x128 */
    int lineNo;                     /* +0x228 */
    FILE *file;                     /* +0x22c (type 1) */
    unsigned char *mem;             /* +0x22c (type 3) */
    int pos;                        /* +0x230 */
    char *line;                     /* +0x234 0x1000 bytes (text) */
    unsigned size;                  /* +0x23c memory: bytes in use */
    unsigned capacity;              /* +0x240 memory: allocated */
    char *buf1;                     /* +0x24c 0x400 bytes */
    char *buf2;                     /* +0x49c 0x400 bytes */
    TIOPROC proc[TIOP_COUNT];       /* +0x4a0 */
} TIOHANDLE;

extern int g_tioError;              /* 0x57dcc0 */

int tioInit(void);                                                          /* 0x41f070 */
void tioTerm(void);                                                         /* 0x41fc70 */
void tioSetErrorCB(TIOMSGPROC proc);                                        /* 0x420010 */
void tioSetWarningCB(TIOMSGPROC proc);                                      /* 0x420020 */
int tioSetHandle(TIOHANDLE *h);                                             /* 0x41cbb0 */
TIOHANDLE *tioGetHandle(void);                                              /* 0x41cbf0 */
TIOHANDLE *tioInitFile(const char *name, unsigned flags);                   /* 0x41d380 */
TIOHANDLE *tioInitMemory(const void *data, int size, unsigned flags);       /* 0x41d5c0 */
int tiohTermHandle(TIOHANDLE *h);                                           /* 0x41d770 */
void tiohSetCaseSensitive(TIOHANDLE *h, int on);                            /* 0x41d980 */
const char *tiohFileName(TIOHANDLE *h);                                     /* 0x41cc10 */
void tiohChangeFileName(TIOHANDLE *h, const char *name);                    /* 0x41cc30 */
long tiohGetFileSize(TIOHANDLE *h);                                         /* 0x41cc70 */
void *tiohGetMemoryPtr(TIOHANDLE *h);                                       /* 0x41ccf0 */
int tiohGetErrorState(TIOHANDLE *h);                                        /* 0x420040 */
void tiohSetErrorState(TIOHANDLE *h, int on);                               /* 0x420060 */
void __cdecl tioError(const char *fmt, ...);                                /* 0x41fd00 */
void __cdecl tioWarning(const char *fmt, ...);                              /* 0x41fe10 */
int tiohbReadByte(TIOHANDLE *h);                                            /* 0x421cd0 */
unsigned tiohbReadWord(TIOHANDLE *h);                                       /* 0x421ce0 */
unsigned tiohbReadDWord(TIOHANDLE *h);                                      /* 0x421cf0 */
unsigned tiohbReadWordHF(TIOHANDLE *h);                                     /* 0x421d00 */
unsigned tiohbReadDWordHFHF(TIOHANDLE *h);                                  /* 0x421d10 */
int tiohbReadString(TIOHANDLE *h, char *buf, int size);                     /* 0x421d20 */
int tiohbReadPoint2D(TIOHANDLE *h, float *p);                               /* 0x421d40 */
int tiohbReadPoint3D(TIOHANDLE *h, float *p);                               /* 0x421d60 */
float tiohbReadFloat(TIOHANDLE *h);                                         /* 0x421db0 */
float tiohbReadFloat3210(TIOHANDLE *h);                                     /* 0x421dc0 */
int tiohbRead(TIOHANDLE *h, void *buf, int size, int count);                /* 0x421dd0 */
int tiohbWriteByte(TIOHANDLE *h, int c);                                    /* 0x421df0 */
int tiohbWriteWord(TIOHANDLE *h, unsigned v);                               /* 0x421e10 */
int tiohbWriteDWord(TIOHANDLE *h, unsigned v);                              /* 0x421e30 */
int tiohbWriteWordHF(TIOHANDLE *h, unsigned v);                             /* 0x421e50 */
int tiohbWriteDWordHFHF(TIOHANDLE *h, unsigned v);                          /* 0x421e70 */
int tiohbWriteString(TIOHANDLE *h, const char *s);                          /* 0x421e90 */
int tiohbWritePoint2D(TIOHANDLE *h, const float *p);                        /* 0x421ef0 */
int tiohbWritePoint3D(TIOHANDLE *h, const float *p);                        /* 0x421f10 */
int tiohbWriteFloat(TIOHANDLE *h, float f);                                 /* 0x421f70 */
int tiohbWriteFloat3210(TIOHANDLE *h, float f);                             /* 0x421f90 */
int tiohbWrite(TIOHANDLE *h, void *buf, int size, int count);               /* 0x421fb0 */
int tiohbTell(TIOHANDLE *h);                                                /* 0x421fd0 */
int tiohbSeek(TIOHANDLE *h, int offset, int whence);                        /* 0x421ff0 */
int tiohbEof(TIOHANDLE *h);                                                 /* 0x422010 */
void tiohbReadChunk(TIOHANDLE *h, TIOCHUNK *c);                             /* 0x417e90 */
void tiohbChReadString(TIOHANDLE *h, unsigned id, char *out, int size);     /* 0x418350 */
void tiohbWriteChunk(TIOHANDLE *h, TIOCHUNK *c, unsigned tag, unsigned extra);  /* 0x417ee0 */
void tiohbWriteChunk_S(TIOHANDLE *h, unsigned tag, unsigned size);          /* 0x417f70 */
void tiohbUpdateChunk(TIOHANDLE *h, TIOCHUNK *c);                           /* 0x417fd0 */
void tiohbChWriteWord(TIOHANDLE *h, unsigned id, unsigned v);               /* 0x418120 */
void tiohbChWriteDWord(TIOHANDLE *h, unsigned id, unsigned v);              /* 0x418160 */
void tiohbChWriteString(TIOHANDLE *h, unsigned id, const char *s);          /* 0x418190 */
void tiohbChWriteFloat(TIOHANDLE *h, unsigned id, unsigned bits);           /* 0x4181d0 (the float's bits) */

/* tiocmd.c: the command line tokenizer */
int tioCmdBegin(const char *line);                                          /* 0x418a20 */
void tioCmdEnd(void);                                                       /* 0x418a50 */
int tioCmdToken(char *out, int size, int strip);                            /* 0x418a70 */

/* a whole file (zero-terminated, free with memFree): from a pack (0x41e0a0), else from the disk */
void *tioLoadFile(const char *path, unsigned *size);
int tioFileExists(const char *path);
int tioFindFile(const char *mask, int index, char *name);
/* the game's own file (a pack's or the disk's) exists, mods left out (modern: the mod support, modfs.h) */
int tioGameFileExists(const char *path);

#endif
