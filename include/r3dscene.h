/* The scene (src\r3d\scene.c): the prototypes of the models (render object trees converted from the database's
 * MODL objects, mod2ConvertProto 0x436780) and their instances (0x452300). The game's scene is 0x148fc48. */
#ifndef R3DSCENE_H
#define R3DSCENE_H

#include "mod.h"
#include "r3dobj.h"

#define R3D_PROTOS 300
#define R3D_INSTANCES 500

typedef struct R3DVOL {             /* 0xf8 bytes: a bounding / collision volume of an object of the tree */
    unsigned unk00;                 /* +0x00 bit 0 (0x449500: 0x450110 on the tree) */
    R3DOBJ *obj;                    /* +0x04 its object (NULL: the instance's place, 0x449fc0) */
    float centre[3];                /* +0x08 the bounding sphere (0x449500 / 0x449700) */
    float size;                     /* +0x14 its radius */
    int type;                       /* +0x18 1 box, 2 oriented box, 3 cylinder, 4 sphere, 5 mesh, 6 */
    float box[6];                   /* +0x1c type 1: the world box {min, max} (type 4: centre, +0x28 radius) */
    unsigned char pad34[0xc8 - 0x34];
    float local[6];                 /* +0xc8 type 1: the box less the object's place at the set-up (0x413180) */
    unsigned char padE0[0xf8 - 0xe0];
} R3DVOL;
#ifdef _M_IX86
typedef char r3dvol_check[sizeof(R3DVOL) == 0xf8 ? 1 : -1];
#endif

typedef struct SEQNODE {            /* 0x150 bytes: a node's track in a sequence (0x437bb0 fills, 0x44ba60 reads) */
    unsigned flags;                 /* +0x00 1 the sequence does not drive the node, 2 constant (no channel spline) */
    float rest[9];                  /* +0x04 position, rotation (degrees), scale */
    float matrix[16];               /* +0x28 the rest transform */
    SPLINE *channel[9];             /* +0x68 TRNX, TRNY, TRNZ, ROTX, ROTY, ROTZ, SCLX, SCLY, SCLZ */
    SPLINE *visibility;             /* +0x8c 'VERT' / 'VDON' (a 0x111 spline; 0 = hidden) */
    float blendFrom[16];            /* +0x90 the node's local matrix when a transition began (0x44c120) */
    float blendTo[16];              /* +0xd0 the new sequence's pose (0x44c1a0) */
} SEQNODE;

typedef struct R3DSEQ {             /* 0x3c bytes: a sequence of a prototype (0x436780) */
    float length;                   /* +0x00 seconds (frames / fps) */
    float speed;                    /* +0x04 ASEQ 0x5052 */
    int type;                       /* +0x08 0 plain, 1 ranged, 2 ranged with wrap */
    float rangeStart;               /* +0x0c */
    float rangeEnd;                 /* +0x10 */
    short nNodes;                   /* +0x14 the model's MESH count */
    short pad16;
    SEQNODE *nodes;                 /* +0x18 by the node's mesh id (render object +0x58) */
    char name[0x20];                /* +0x1c */
} R3DSEQ;

typedef struct R3DPROTO {           /* 0x94 bytes */
    unsigned magic;                 /* +0x00 'APRO' */
    R3DOBJ *root;                   /* +0x04 the first mesh's object */
    unsigned flags;                 /* +0x08 0x40 no constraints, the conversion flags */
    char name[0x20];                /* +0x0c */
    char name2[0x20];               /* +0x2c the database name, else the name */
    short nSeq;                     /* +0x4c sequences (ASEQ) */
    short pad4e;
    R3DSEQ *seq;                    /* +0x50 0x3c each */
    short n54;                      /* +0x54 MODL +0x148 */
    short pad56;
    float f58;                      /* +0x58 MODL +0x14c */
    float radius;                   /* +0x5c -1 without constraints */
    unsigned unk60;
    int nVol;                       /* +0x64 */
    R3DVOL *vol;                    /* +0x68 */
    float volScale;                 /* +0x6c */
    int volDone;                    /* +0x70 */
    void *seqVol;                   /* +0x74 a volume set per sequence */
    void *script;                   /* +0x78 */
    MODOBJ *model;                  /* +0x7c */
    unsigned hasConstr;             /* +0x80 (unknown in the original; rebuild: the model has constraints CNST, which
                                     * clear flag 0x40 in the original - their conversion is not rebuilt) */
    MODOBJ *snd[4];                 /* +0x84 the sound channel templates: copies of the model's SNCH objects, by
                                     * their id (0x483830 / 0x483c20) */
} R3DPROTO;

typedef struct INSTSTART {          /* 0x110 bytes: an instance's start values (0x436b10 writes, 0x448860 applies) */
    unsigned flags;                 /* +0x00 2 the matrix +0x80 is valid, 1 the scale node's matrix +0x40, 4 a
                                     * sequence with a time range */
    unsigned unk04;
    short seq;                      /* +0x08 the sequence's index (-1) */
    short pad0a;
    float seqArg[3];                /* +0x0c the sequence's arguments (0x44b370 / 0x44b570) */
    float pos[3];                   /* +0x18 position, */
    float dir[3];                   /* +0x24 direction and */
    float up[3];                    /* +0x30 up (0, 1, 0), used without flag 2 */
    float scale;                    /* +0x3c -> instance +0x94 */
    float scaleLocal[16];           /* +0x40 */
    float matrix[16];               /* +0x80 */
    char name[0x24];                /* +0xc0 -> instance +0x14 */
    void *script;                   /* +0xe4 -> instance +0x7c */
    MODOBJ *inst;                   /* +0xe8 the INST object (the classes find its MARK / EVOL children) */
    unsigned unkec[9];
} INSTSTART;

typedef struct R3DINST R3DINST;
struct R3DINST {                    /* 0x2a0 bytes in the original */
    unsigned magic;                 /* +0x000 'SNIA' */
    unsigned flags;                 /* +0x004 the prototype's; 3 hidden, 0x4000 no distance test */
    unsigned update;                /* +0x008 what instUpdate has to do (instMark) */
    unsigned unk00c;                /* +0x00c bit 1: the game object's GMP_INIT succeeded (0x4a4680) */
    R3DOBJ *root;                   /* +0x010 the copy of the prototype's tree */
    char name[0x20];                /* +0x014 */
    char name2[0x20];               /* +0x034 */
    short nSeq;                     /* +0x054 */
    short pad056;
    R3DSEQ *seq;                    /* +0x058 the prototype's sequences */
    float radius;                   /* +0x05c */
    float range;                    /* +0x060 drawn up to this distance (by a 640 x 480 viewport) */
    R3DINST *older;                 /* +0x064 the scene's list */
    R3DINST *newer;                 /* +0x068 */
    int nVol;                       /* +0x06c */
    R3DVOL *vol;                    /* +0x070 */
    float volScale;                 /* +0x074 */
    void *seqState;                 /* +0x078 */
    void *script;                   /* +0x07c the instance's script (start data +0xe4) */
    unsigned unk080;
    struct SNDCHAN *snd[4];         /* +0x084 the sound channels made of the prototype's templates (0x483b00) */
    float scale;                    /* +0x094 */
    short seqCur;                   /* +0x098 the current sequence (-1 none) */
    short pad09a;
    float seqTime;                  /* +0x09c */
    float seqStart;                 /* +0x0a0 the played range */
    float seqEnd;                   /* +0x0a4 */
    int seqType;                    /* +0x0a8 the current sequence's type (R3DSEQ +8) */
    int blending;                   /* +0x0ac a transition runs (0x44be20) */
    int blendPrevSeq;               /* +0x0b0 (0x44bdc0; not read by the rebuilt code) */
    int blendNewSeq;                /* +0x0b4 */
    float blendPrevTime;            /* +0x0b8 */
    float blendNewStart;            /* +0x0bc */
    float blendDur;                 /* +0x0c0 the transition's length */
    float blendTime;                /* +0x0c4 its elapsed time */
    float unk0c8;                   /* +0x0c8 the new start again (0x44bdc0) */
    unsigned unk0cc;                /* +0x0cc 0 */
    int (*boundsCB)(R3DINST *, void *);         /* +0x0d0 */
    void *boundsData;               /* +0x0d4 */
    void (*drawCB)(R3DINST *, void *, void *);  /* +0x0d8 before the tree is drawn (camera, data) */
    void *drawData;                 /* +0x0dc */
    struct R3DSCENE *scene;         /* +0x0e0 */
    R3DPROTO *proto;                /* +0x0e4 */
    void *data;                     /* +0x0e8 the game object class's own data */
    unsigned clsId;                 /* +0x0ec the game object's class FourCC (gmCreateInstance 0x486ef0) */
    int nmb;                        /* +0x0f0 its number */
    struct GMPADDR *addr;           /* +0x0f4 its address (flags 8, user data = the instance) */
    float matrix[16];               /* +0x0f8 object to world */
    unsigned unk138[0x12];
    float sphere[4];                /* +0x180 bounding sphere: centre, radius */
    int boundType;                  /* +0x190 1, 2, 6 boxes, 4 the sphere */
    unsigned char bound[0x10c];     /* +0x194 */
};

typedef struct R3DSCENE {           /* 0x70 bytes */
    R3DOBJ *env;                    /* +0x00 the level's static environment (CONVERT_ENV 0x437160) */
    short nMeshes;                  /* +0x04 the level model's MESH objects */
    short nMeshes2;                 /* +0x06 those under its MESH folder */
    R3DOBJ **meshes;                /* +0x08 the environment's objects by mesh id */
    float hidOrigin[3];             /* +0x0c the visibility grid (HHID, 0x436db0; the game's flag 0x100 skips it) */
    short hidN[3];                  /* +0x18 */
    short pad1e;
    float hidCell[3];               /* +0x20 */
    void *hidData;                  /* +0x2c */
    unsigned unk30;
    void *coll;                     /* +0x34 the collision grid (0x436ec0) */
    char name[0x20];                /* +0x38 the level model's name */
    R3DPROTO *protos;               /* +0x58 R3D_PROTOS */
    R3DINST *instances;             /* +0x5c R3D_INSTANCES */
    R3DINST *list;                  /* +0x60 the newest instance */
    int nInstances;                 /* +0x64 the used entries */
    int tmpCount;                   /* +0x68 the largest object's vertices */
    float (*tmp)[3];                /* +0x6c */
} R3DSCENE;

extern R3DSCENE *g_scene;           /* 0x148fc48 */

/* 0x710f24  the sound layer's hook (set by the sound driver's start 0x4833e0): what 0 a prototype was made, 1 it
 * is freed, 2 an instance was made, 3 it is destroyed; obj is the R3DPROTO / R3DINST */
extern int (*g_sceneSoundHook)(void *obj, int what);

R3DSCENE *sceneCreate(void);                                        /* 0x451ed0 */
void sceneDestroy(R3DSCENE *s);                                     /* 0x451f50 */
void sceneClear(R3DSCENE *s);                                       /* 0x451fe0 */
#ifdef RC_NATIVE_RENDER
void sceneClearEnv(R3DSCENE *s);                                    /* native renderer: the environment alone */
#endif
R3DPROTO *sceneFindProto(R3DSCENE *s, const char *name);            /* 0x4520f0 */
R3DPROTO *mod2ConvertProto(MODOBJ *model, R3DSCENE *s, unsigned flags);  /* 0x436780 */
int mod2ConvertEnv(MODOBJ *model, R3DSCENE *s);                     /* 0x437160 */
void scenePrepareEnv(R3DSCENE *s);                                  /* GLOA PREPARE_ENV */
MODOBJ *gmLoadModel(MODOBJ *root, const char *name);                /* 0x48e260 gmfLoadModel */
R3DPROTO *gmLoadProto(MODOBJ *root, R3DSCENE *s, const char *name);    /* 0x48e710 */
int gmLoadModels(void);                                             /* _GM_INIT_LOAD_MOD, 0x48e550 */
/* rebuild only: gmLoadProto, else the placeholder of a model that exists nowhere (ref: its width; may be NULL) */
R3DPROTO *gmLoadProtoPh(MODOBJ *root, R3DSCENE *s, const char *name, const R3DPROTO *ref);

int modInstToStart(MODOBJ *inst, INSTSTART *out);                   /* 0x436b10 */
void objOrFlags(R3DOBJ *obj, unsigned flags);                       /* 0x4516b0 the object's tree */
void objClearFlags(R3DOBJ *obj, unsigned flags);                    /* 0x451700 the object's tree */
R3DINST *instCreate(R3DSCENE *s, R3DPROTO *p, const void *init);    /* 0x452300 (init: INSTSTART) */
void instDestroy(R3DSCENE *s, R3DINST *inst);                       /* 0x452430 */
void instMark(R3DINST *inst, unsigned what);                        /* 0x448cb0 */
void instUpdate(R3DINST *inst, unsigned what);                      /* 0x448d50 */
void instTranslate(R3DINST *inst, float x, float y, float z, int mode);    /* 0x44c8a0 */
void instSetMatrix(R3DINST *inst, const float *m, int mode);        /* 0x44c8e0 */
void instBounds(R3DINST *inst);                                     /* 0x44bbb0 */
void instVolSetup(R3DINST *inst, R3DVOL *v, float scale);         /* 0x449c90 (type 1) */
void instVolsUpdate(R3DINST *inst);    /* rebuild only: 0x449e30's steps now (ShotsHitObjects) */
void instSetBoundsCB(R3DINST *inst, int (*cb)(R3DINST *, void *), void *data);     /* 0x4487d0 */
void instRotY(R3DINST *inst, float deg, int mode);                  /* 0x44c870 */
void instSetPosDir(R3DINST *inst, const float *pos, const float *dir);     /* 0x44c930 */
R3DINST *instFindName(R3DSCENE *s, const char *name);              /* 0x452540 (the list from the newest) */

/* seq.c: the sequences of an instance */
int instFindSeq(R3DINST *inst, const char *name);                   /* 0x44b2f0 */
void instSetSeq(R3DINST *inst, int seq, float t0);                  /* 0x44b370 */
void instSetSeqRange(R3DINST *inst, int seq, float a, float b, float t0);  /* 0x44b570 */
int instAdvance(R3DINST *inst, float dt, int mode, float *over);    /* 0x44b5d0 (mode 0 loop, 1 once) */
void instBlendTo(R3DINST *inst, int seq, float t0, float blendTime);       /* 0x44bdc0 */
void instEvalSeq(R3DINST *inst);                                    /* 0x44b9a0 */
void mtxBlend(const float *a, const float *b, float t, float *out); /* 0x408240 (src\math\mtx.c) */

#endif
