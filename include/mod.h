/* mod: the scene database library (RCCARS.exe 0x424480 - 0x43c720, exports mod*, modb*, modp*). A `.sb` file is a
 * tio chunk stream: a header (version, name, the module declarations of the object kinds it uses) and an entry
 * object (chunk 0x9200) whose payload holds its fields and its child objects. Every object kind is registered with
 * its size and a procedure (modInit 0x43baa0) that creates, destroys, copies and reads / writes the kind's own
 * chunks. RCCars.sb is the game's database (the root `DESC` with folders of textures, models, sounds, scripts,
 * cameras); models and levels live in the external files of RCCarsDB. */
#ifndef MOD_H
#define MOD_H

#include "csi.h"
#include "spline.h"
#include "tio.h"

#define MOD_FOURCC(a, b, c, d) (((unsigned)(a) << 24) | ((unsigned)(b) << 16) | ((unsigned)(c) << 8) | (unsigned)(d))
#define MOD_DESC MOD_FOURCC('D', 'E', 'S', 'C')
#define MOD_MESH MOD_FOURCC('M', 'E', 'S', 'H')
#define MOD_LITD MOD_FOURCC('L', 'I', 'T', 'D')
#define MOD_CAMR MOD_FOURCC('C', 'A', 'M', 'R')
#define MOD_TEXR MOD_FOURCC('T', 'E', 'X', 'R')
#define MOD_MATR MOD_FOURCC('M', 'A', 'T', 'R')
#define MOD_GLTX MOD_FOURCC('G', 'L', 'T', 'X')
#define MOD_HHID MOD_FOURCC('H', 'H', 'I', 'D')
#define MOD_COLL MOD_FOURCC('C', 'O', 'L', 'L')
#define MOD_EMPT MOD_FOURCC('E', 'M', 'P', 'T')
#define MOD_INST MOD_FOURCC('I', 'N', 'S', 'T')
#define MOD_MARK MOD_FOURCC('M', 'A', 'R', 'K')
#define MOD_ASEQ MOD_FOURCC('A', 'S', 'E', 'Q')
#define MOD_ANIM MOD_FOURCC('A', 'N', 'I', 'M')
#define MOD_SPLN MOD_FOURCC('S', 'P', 'L', 'N')
#define MOD_DYNM MOD_FOURCC('D', 'Y', 'N', 'M')
#define MOD_CNST MOD_FOURCC('C', 'N', 'S', 'T')
#define MOD_CVOL MOD_FOURCC('C', 'V', 'O', 'L')
#define MOD_EVOL MOD_FOURCC('E', 'V', 'O', 'L')
#define MOD_SCRI MOD_FOURCC('S', 'C', 'R', 'I')
#define MOD_MODL MOD_FOURCC('M', 'O', 'D', 'L')
#define MOD_MSHD MOD_FOURCC('M', 'S', 'H', 'D')
#define MOD_FOLD MOD_FOURCC('F', 'O', 'L', 'D')
#define MOD_SOND MOD_FOURCC('S', 'O', 'N', 'D')
#define MOD_SNCH MOD_FOURCC('S', 'N', 'C', 'H')
#define MOD_ANY MOD_FOURCC('0', '0', '0', '0')      /* the user's kind / every kind */
#define MOD_TRSKINDS MOD_FOURCC('S', 'O', 'P', 'M') /* modFindObj: the kinds with a transform */

/* kind procedure messages */
enum {
    MODM_REGISTER = 1, MODM_UNREGISTER = 2, MODM_CREATE = 3, MODM_DESTROY = 4, MODM_CHILD = 5, MODM_READ = 6,
    MODM_WRITE = 7, MODM_SAVESTART = 8, MODM_WRONGCHUNK = 9, MODM_LOADSTART = 10, MODM_COPY = 0xb, MODM_EMPTY = 0xc,
    MODM_SETNAME = 0xd, MODM_NAMED = 0xe, MODM_DUPLICATE = 0xf, MODM_DUPLICATE2 = 0x10, MODM_14 = 0x14
};

/* MODKIND.flags */
#define MODK_TRS        1           /* the objects carry a transform (+0x88 'SOPM') */
#define MODK_HIERARCHY  2           /* new objects get flag 8 */
#define MODK_4          4

/* MODOBJ.flags (+0x0c) */
#define MODF_NAMED      8           /* the name is set by the kind (MODM_NAMED) */
#define MODF_FOLDED     0x10        /* read later from its file (modbUnfoldImage) */

typedef struct MODOBJ MODOBJ;
typedef struct MODKIND MODKIND;

/* the procedure of a kind and of modForAllChild: 1 continue, 0 stop, -1 the child list changed (start again) */
typedef int (*MODPROC)(MODOBJ *obj, int msg, void *param);

typedef struct MODHOOK {            /* a hook: called before the kind's procedure */
    unsigned unk00;
    void (*proc)(MODOBJ *obj, int msg, void *param, struct MODHOOK *hook);  /* +0x04 */
    struct MODHOOK *next;           /* +0x08 */
} MODHOOK;

struct MODKIND {                    /* 0x68 bytes, table 0x70fbf8 */
    unsigned cls;                   /* +0x00 */
    unsigned flags;                 /* +0x04 MODK_* */
    int size;                       /* +0x08 the object's bytes (with the header) */
    int appSize;                    /* +0x0c extra bytes for the application (modAppendStruct) */
    MODPROC userProc;               /* +0x10 modLinkUserFunc: called instead of the procedure */
    MODPROC proc;                   /* +0x14 */
    char name[0x40];                /* +0x18 MOD_* */
    unsigned unk58;
    MODHOOK *hook;                  /* +0x5c */
    unsigned unk60, unk64;
};

typedef struct MODKEY {             /* 0x44 bytes */
    char key[0x40];
    char *value;                    /* +0x40 */
} MODKEY;

struct MODOBJ {                     /* the header of every object, 0x88 bytes in the original */
    unsigned cls;                   /* +0x00 class FourCC */
    int id;                         /* +0x04 chunk 0x3004 / header [0] */
    unsigned unk08;                 /* +0x08 0x3007 / header [1] */
    unsigned flags;                 /* +0x0c MODF_*, 0x3005 / header [2] */
    unsigned flags10;               /* +0x10 0x3006 / header [3] (MESH: 0x800 collision only) */
    unsigned flags14;               /* +0x14 header [4] (MODL: 1 loaded at startup) */
    char name[0x40];                /* +0x18 */
    MODOBJ *parent;                 /* +0x58 */
    MODOBJ *child;                  /* +0x5c first child */
    MODOBJ *prev;                   /* +0x60 siblings form a ring */
    MODOBJ *next;                   /* +0x64 */
    MODKIND *kind;                  /* +0x68 */
    int filePos;                    /* +0x6c the entry's offset in its file */
    int nKeys;                      /* +0x70 user keys (0x0604: 0x0a05 entries of 0x4806 key, 0x4807 value) */
    MODKEY *keys;                   /* +0x74 */
    TIOHANDLE *tio;                 /* +0x78 the file it came from */
    int appSize;                    /* +0x7c */
    int id80;                       /* +0x80 0x300a (TRS kinds) */
    MODHOOK *hook;                  /* +0x84 */
};

typedef struct MODTRS {             /* +0x88 of the TRS kinds, 0xac bytes */
    unsigned magic;                 /* +0x88 'SOPM' */
    unsigned unk8c;
    float pos[3];                   /* +0x90 chunk 0x540b: position, scale, rotation (degrees) */
    float scale[3];                 /* +0x9c 1 */
    float rot[3];                   /* +0xa8 */
    float ltm[16];                  /* +0xb4 identity */
    float world[16];                /* +0xf4 identity */
} MODTRS;

typedef struct MODDESC {            /* DESC 0xcc bytes */
    MODOBJ h;
    unsigned version;               /* +0x88 0x3054 (0x10000) */
    char scene[0x40];               /* +0x8c 0x4100 */
} MODDESC;

typedef struct MODCOLL {            /* COLL 0xd0 bytes: the level's collision voxels (0x424e90) */
    MODOBJ h;
    int n[3];                       /* +0x88 0x3498 the voxels along x, y, z */
    float min[3];                   /* +0x94 0x7099 */
    float max[3];                   /* +0xa0 0x709a */
    unsigned unkac[3];
    unsigned short *count;          /* +0xb8 0x809d (0x809b: bytes) the entries of each voxel */
    unsigned *start;                /* +0xbc the voxel's first entry (the counts summed) */
    unsigned short *obj;            /* +0xc0 0x809c each entry's mesh */
    unsigned nEntries;              /* +0xc4 0x309e */
    unsigned char **faceBits;       /* +0xc8 0x1500 each entry's faces in the voxel, a bit each ([0]: the block) */
    unsigned *nFaces;               /* +0xcc 0x349f each entry's mesh's face count */
} MODCOLL;

typedef struct MODFOLD {            /* FOLD 0x90 bytes */
    MODOBJ h;
    unsigned kind;                  /* +0x88 0x307b ('0000') */
    char *text;                     /* +0x8c 0x407c */
} MODFOLD;

typedef struct MODGLTX {            /* GLTX 0x9c bytes */
    MODOBJ h;
    unsigned size[2];               /* +0x88 0x2431 */
    csiPICTURE *pic;                /* +0x90 0x8232 an embedded picture (palette 0x1433) */
    char *source;                   /* +0x94 0x4034 the artist's file */
    struct TEXTURE *tex;            /* +0x98 its texture (modLoadLevelTextures) */
} MODGLTX;

typedef struct MODMODL {            /* MODL 0x154 bytes */
    MODOBJ h;
    char db[0x40];                  /* +0x88 0x404d */
    char s40[0x40];                 /* +0xc8 0x404b */
    char s40b[0x40];                /* +0x108 0x404c */
    int n148;                       /* +0x148 0x3049 (-1) */
    float f14c;                     /* +0x14c 0x504a */
    char *file;                     /* +0x150 0x4048 the external database ("RCCarsDB\Car.sb") */
} MODMODL;

typedef struct MODINST {            /* INST 0x1b8 bytes: a placed object of a prototype */
    MODOBJ h;
    MODTRS trs;                     /* +0x088 (0x540b; 0x7070 position, 0x7071 direction, 0x5073 scale) */
    char model[0x40];               /* +0x134 0x4072 the prototype's MODL name */
    char s174[0x40];                /* +0x174 0x4074 the game object class's name ("" = the prototype's) */
    unsigned u1b4;
} MODINST;

typedef struct MODCAMR {            /* CAMR 0xb8 bytes */
    MODOBJ h;
    float pos[3];                   /* +0x88 0x7080 */
    float dir[3];                   /* +0x94 0x7081 */
    float roll;                     /* +0xa0 0x5082 */
    float nearZ;                    /* +0xa4 0x5083 (0.7) */
    float f_a8;                     /* +0xa8 0x5084 (1) */
    float farZ;                     /* +0xac 0x5085 (50000) */
    float fov;                      /* +0xb0 0x5086 (65) */
    float aspect;                   /* +0xb4 0x5087 (4:3) */
} MODCAMR;

typedef struct MODLAYER {           /* 0x14 bytes, a face's texture layer */
    int tex;                        /* +0x00 0x303c the model's GLTX index (-1 none) */
    int *uv;                        /* +0x04 0x343f the corners' indices into the mesh's uv list */
    unsigned channel;               /* +0x08 0x303d 'BAS1', 'BAS2', 'ALP1', 'LM_1' ... */
    unsigned n0c;                   /* +0x0c 0x303e */
    MODOBJ *gltx;                   /* +0x10 its GLTX (modpMeshSetTexPtr) */
} MODLAYER;

typedef struct MODFACE {            /* 0x38 bytes */
    int n;                          /* +0x00 corners */
    int *idx;                       /* +0x04 0x3419 (0x2419 words) */
    float (*normals)[3];            /* +0x08 0x741a per corner */
    unsigned char *b0c;             /* +0x0c 0x1428 a byte per corner */
    unsigned color;                 /* +0x10 0x3020 (0x2022: the alpha of every face) */
    int *d14;                       /* +0x14 0x3423 a dword per corner */
    float normal[3];                /* +0x18 0x7027 */
    int n24;                        /* +0x24 0x3025 */
    int nLayers;                    /* +0x28 */
    MODLAYER *layers;               /* +0x2c 0x063a list of 0x023b */
    int n30;                        /* +0x30 0x3022 (-1) */
    unsigned n34;
} MODFACE;

typedef struct MODWEIGHT {          /* 0x10 bytes per vertex, 0x062a list of 0x322b */
    int n;                          /* +0x00 bones */
    int *bones;                     /* +0x04 0x342c */
    float *weights;                 /* +0x08 0x542d */
    MODOBJ **objs;                  /* +0x0c the bones' MESH objects (modpMeshSetWeightRef) */
} MODWEIGHT;

typedef struct MODENV {             /* 0x18 bytes, 0x0632 list of 0x3233 */
    int n;                          /* +0x00 vertices */
    int *d04;                       /* +0x04 0x3437 */
    float *f08;                     /* +0x08 0x5434 */
    float *f0c;                     /* +0x0c 0x5435 */
    float *f10;                     /* +0x10 0x5436 */
    unsigned n14;
} MODENV;

typedef struct MODSTRIPE {          /* 0x18 bytes, 0x0640 list of 0x0241 {0x3442 five dwords} */
    unsigned d[5];
    unsigned n14;
} MODSTRIPE;

typedef struct MODMESH {            /* MESH 0x290 bytes */
    MODOBJ h;
    MODTRS trs;                     /* +0x088 (0x540b / 0x5410) */
    float bmin[3];                  /* +0x134 0x7414 */
    float bmax[3];                  /* +0x140 */
    int nPrism;                     /* +0x14c 0x8215: a prism of 4 corners and two heights */
    float prism[4][2];              /* +0x150 */
    unsigned char pad170[0x80];
    float prismY[2];                /* +0x1f0 */
    float sphere[4];                /* +0x1f8 0x8216 centre, radius */
    float p208[3];                  /* +0x208 0x7029 */
    int nVerts;                     /* +0x214 0x7411 */
    int nUVs;                       /* +0x218 0x7413 */
    float (*verts)[3];              /* +0x21c */
    float (*normals)[3];            /* +0x220 0x7412 */
    float (*uvs)[2];                /* +0x224 */
    int nFaces;                     /* +0x228 0x0617 list of 0x8218 */
    MODFACE *faces;                 /* +0x22c */
    int n230;                       /* +0x230 0x3422 */
    unsigned (*d234)[2];            /* +0x234 */
    MODWEIGHT *weights;             /* +0x238 */
    int n23c;                       /* +0x23c 0x3031 */
    int nEnv;                       /* +0x240 */
    MODENV *env;                    /* +0x244 */
    float t248[9];                  /* +0x248 0x5438 three vectors, the last a scale (1) */
    int n26c;                       /* +0x26c 0x302e */
    int n270;                       /* +0x270 0x302f */
    float p274[3];                  /* +0x274 0x7030 */
    int nShapes;                    /* +0x280 0x7439 vertex sets of nVerts */
    float (*shapes)[3];             /* +0x284 */
    int nStripes;                   /* +0x288 */
    MODSTRIPE *stripes;             /* +0x28c */
} MODMESH;

/* modern: the colours of the mesh's vertices from its chunk 0x34f0 (NULL: none, the usual), mod.c */
const unsigned *modMeshVertexColors(const MODOBJ *mesh, int *n);
/* modern: another of the rebuild's own mesh chunks by its tag (0x74f1 / 0x74f2: plants), n its element count */
const void *modMeshExtra(const MODOBJ *mesh, unsigned tag, int *n);
MODLAYER *modpMeshFaceFindInfoType(MODOBJ *mesh, int face, unsigned channel);   /* 0x432450 */
MODLAYER *modpMeshFaceAddInfoType(MODOBJ *mesh, int face, unsigned channel);    /* 0x4324c0 */
int modpMeshSetTexPtr(MODOBJ *obj, unsigned mode);                  /* 0x432400 */
void modpMeshSetWeightRef(MODOBJ *obj);                             /* 0x432910 */
int modpTRSCalcLTMObj(MODOBJ *obj);                                 /* 0x434730 */
void modpTRSCalcLTM(MODOBJ *obj);                                   /* 0x434710 */
int modpTRSGetPosDir(MODOBJ *obj, float *pos, float *dir);          /* 0x434880 */
void modpMeshFreezeLTM(MODOBJ *obj);                                /* 0x431af0 */
MODOBJ *modFindRoot(MODOBJ *obj, unsigned cls);                     /* 0x438580 */
void modSetStateYes(MODOBJ *root, unsigned state, unsigned cls);    /* 0x438cb0 */
MODOBJ *modFindState(MODOBJ *root, unsigned state, unsigned cls);   /* 0x4388d0 */

typedef struct MODSCRI {            /* SCRI 0x90 bytes: a script's text (0x42cd80) */
    MODOBJ h;
    int size;                       /* +0x88 */
    char *text;                     /* +0x8c chunk 0x807e ("Section Keys \"Geom\" ... End") */
} MODSCRI;

typedef struct MODSPLN {            /* SPLN 0x90 bytes */
    MODOBJ h;
    int n88;                        /* +0x88 0x3057 the channel: 'TRNX' .. 'SCLZ', 'VERT' / 'VDON' (0x436600) */
    SPLINE *spline;                 /* +0x8c */
} MODSPLN;

typedef struct MODASEQ {            /* ASEQ 0xa8 bytes: a named sequence of the model (0x42d1b0) */
    MODOBJ h;                       /* h.id: the sequence's index; h.flags10: 1 not driven, 2 ranged, 4 ranged, wraps */
    int fps;                        /* +0x88 0x3050 frames per second (30) */
    int frames;                     /* +0x8c 0x3051 length in frames */
    float speed;                    /* +0x90 0x5052 playback speed (1) */
    unsigned unk94[3];
    int rangeStart;                 /* +0xa0 0x3055 the sub-range's first frame (types 1 / 2) */
    int rangeEnd;                   /* +0xa4 0x3056 (older: 0x5053, 0x5054) */
} MODASEQ;

typedef struct MODANIM {            /* ANIM 0xb4 bytes: a MESH's rest transform in a sequence (h.id), its SPLN
                                     * children the animated channels (0x424480) */
    MODOBJ h;
    float trs[9];                   /* +0x88 0x5410 position, rotation (degrees), scale */
    int nList;                      /* +0xac 0x8611 (not in the game's data) */
    void *list;                     /* +0xb0 */
} MODANIM;

typedef struct MODEVOL {            /* EVOL 0x17c bytes: a volume of the level or of an INST (0x42f160) */
    MODOBJ h;
    int type;                       /* +0x88 0x30d0: 1 box, 2 prism, 3 cylinder, 4 sphere, 5 oriented box */
    float shape[0x2b];              /* +0x8c 0x80d3 {min, max}; 0x80d4 a PRISM (count 4, corners x / z, bottom and
                                     * top y); 0x80d5 {base centre, radius, height}; 0x80d6 {centre, radius};
                                     * 0x80d7 {origin, three edges} */
    float f138;                     /* +0x138 0x50df (-1) */
    char s13c[0x40];                /* +0x13c 0x40d2 */
} MODEVOL;

/* MARK 0x134 bytes: a MODOBJ and its MODTRS; the classes read the position (+0x90) */
#define modMarkPos(mark) (((MODTRS *)((MODOBJ *)(mark) + 1))->pos)

int modpVolIsBelongPoint(const MODOBJ *evol, const float *p);       /* 0x434fd0 */
void *modVolGet(const MODOBJ *evol, void *volume);                  /* 0x42f7d0 (a VOLUME of volume.h; name ours) */

typedef struct MODSNCH {            /* SNCH 0xd4 bytes: a sound channel (its SOND children are its sounds) */
    MODOBJ h;                       /* h.flags10 (+0x10): 2 autoplay, 4 2D, 8 plays in pause, 0x10 FX, 0x20 own files */
    float maxDist;                  /* +0x88 0x50e0 */
    float minDist;                  /* +0x8c 0x50e1 */
    char bone[0x40];                /* +0x90 0x40e2 */
} MODSNCH;

typedef struct MODSOND {            /* SOND 0xec bytes: a sound, its name is the file's base name */
    MODOBJ h;                       /* h.flags10 (+0x10): see 0x4956d0 (src\sound\snd.c) */
    int loops;                      /* +0x94 0x30ea */
    int pause;                      /* +0x9c 0x30ec ms before each loop */
    char next[0x40];                /* +0xa0 0x40ed the name of the following sound */
    int fadeIn;                     /* +0xe4 0x30e7 ms */
    int fadeOut;                    /* +0xe8 0x30e6 ms */
} MODSOND;

/* user key access used by the game */
#define modKeyValue(o, i) ((o)->keys[i].value)

int modInit(void);                                                  /* 0x43baa0 */
void modTerm(void);                                                 /* 0x43bdc0 */
int modRegisterType(unsigned cls, unsigned flags, int size, MODPROC proc, const char *name);   /* 0x43be70 */
void modUnRegisterType(unsigned cls);                               /* 0x43bf60 */
MODKIND *modFindKind(unsigned cls);                                 /* 0x43bfe0 */
MODKIND *modGetKind(int i);                                         /* 0x43c080 */
void modLinkUserFunc(unsigned cls, MODPROC proc);                   /* 0x43c0c0 */
int modCallCBFunc(MODKIND *kind, MODOBJ *obj, int msg, void *param);   /* 0x43c180 */
MODOBJ *modCreate(unsigned cls);                                    /* 0x439520 */
void modDestroy(MODOBJ *obj);                                       /* 0x439600 */
void modEmpty(MODOBJ *obj);                                         /* 0x439630 */
int modCopy(MODOBJ *dst, const MODOBJ *src);                        /* 0x439650 */
MODOBJ *modDuplicate(const MODOBJ *src);                            /* 0x439800 */
MODOBJ *modDuplicateTree(MODOBJ *src);                              /* 0x439990 */
void modSetName(MODOBJ *obj, const char *name);                     /* 0x4399d0 */
void modAttach(MODOBJ *obj, MODOBJ *parent);                        /* 0x439a10 */
void modReattach(MODOBJ *from, MODOBJ *to);                         /* 0x439ad0 */
void modDetach(MODOBJ *obj);                                        /* 0x439b20 */
int modAddKey(MODOBJ *obj, const char *key, const char *value);     /* 0x43b470 */
const char *modFindKey(const MODOBJ *obj, const char *key, int *found);  /* 0x43b600 */
unsigned modFindObjStart(unsigned cls);                             /* 0x439b80 */
int modFindObj(MODOBJ *obj, int msg, void *param);                  /* 0x439bc0 */
MODOBJ *modFindName(MODOBJ *root, const char *name, unsigned cls, unsigned mode);    /* 0x438840 */
MODOBJ *modFindID(MODOBJ *root, int id, unsigned cls);              /* 0x438720 */
int modGetNObjects(MODOBJ *root, unsigned cls);                     /* 0x438b10 */
int modForAllChild(MODOBJ *obj, MODPROC proc, void *param);         /* 0x43c2c0 */
void modWrongChunk(MODOBJ *obj, const TIOCHUNK *c, unsigned cls);   /* 0x43a460 */
void modWrongChunkLen(MODOBJ *obj, const TIOCHUNK *c, int expected);    /* 0x43a530 */
MODOBJ *modbLoadFile(char *name, int size, unsigned *ver, unsigned *ver2, MODOBJ **header);  /* 0x439ed0 */
MODOBJ *modbLoadEntry(void);                                        /* 0x43a2e0 */
MODOBJ *modbLoadImage(char *name, int size, unsigned *ver, unsigned *ver2, MODOBJ **header); /* 0x43a330 */
int modbUnfoldImage(MODOBJ *obj);                                   /* 0x43a3d0 */
SPLINE *modbLoadSpl(const char *path);                              /* 0x43b990 */
MODOBJ *modGetDBRoot(void);                                         /* 0x43c700 */
void modSetDBRoot(MODOBJ *root);                                    /* 0x43c710 */
void modAddExtPath(const char *dir);                                /* 0x437fc0 */
int modCheckFile(const char *path);                                 /* 0x439df0 */
const char *modFindExtFile_Path(const char *name);                  /* 0x438080 */
int modLoadExtFile(const char *name);                               /* 0x4383c0 */
MODOBJ *modLoadExtModel(MODOBJ *model);                             /* 0x4382b0 */
/* rebuild only (modern added cars, src\modern\modcars.c): a model the game's database does not list, kept in a
 * database file of a mod; gmLoadModel asks for it when the database has no such model */
void modExtraModel(const char *name, const char *file);
MODOBJ *modLoadExtraModel(const char *name);
MODOBJ *modpModFind1stModel(MODOBJ *root, unsigned flags);          /* 0x4340f0 */
int modFindExtFile(const char *name, char *path);                   /* the game folder's file (interim helper) */

#endif
