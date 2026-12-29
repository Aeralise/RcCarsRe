/* Render objects: the engine's drawables (src\r3d\r3dobj.c), built from the database's MESH objects by
 * mod2ConvertObj 0x4358f0 and drawn by the renderer through the driver's object procedures. */
#ifndef R3DOBJ_H
#define R3DOBJ_H

#include "geom.h"
#include "tex.h"
#include "mod.h"

/* R3DOBJ.flags */
#define R3DF_HIDDEN     0x00000001  /* also a mirrored transform */
#define R3DF_DIRTY      0x00000100  /* the driver's buffers need an update */
#define R3DF_LIT        0x00008000
#define R3DF_PRISM      0x30000000  /* the bounds are a prism */
#define R3DF_ENV        0x40000000  /* environment mapped (car bodies) */

/* R3DOBJ.share: the arrays an instance shares with its prototype (not freed with it) */
#define R3DS_VERTDATA   0x0010      /* vertex normals, vertices, vertex colours, uvs */
#define R3DS_VERTS      0x0020
#define R3DS_FACES      0x0040
#define R3DS_WEIGHTS    0x0080
#define R3DS_STRIPS     0x0100
#define R3DS_POOLS      0x0200      /* the faces' vertex and uv index pools */

typedef struct R3DFACE {            /* 0x18 bytes */
    unsigned char n;                /* +0x00 corners */
    unsigned char nLayers;          /* +0x01 layers with a texture slot */
    unsigned char nAll;             /* +0x02 layers of the database face */
    unsigned char pad3;
    unsigned short *idx;            /* +0x04 vertex indices */
    TEXTURE **tex;                  /* +0x08 a texture per layer */
    unsigned short *uv;             /* +0x0c uv indices, corner * nAll + layer */
    int *slot;                      /* +0x10 render slots (layerToRenderSlot) */
    int shader;                     /* +0x14 the face's shader (-1) */
} R3DFACE;

typedef struct R3DPACKET {          /* 0x18 bytes: a run of faces with the same textures */
    int type;                       /* +0x00 0 faces, 2 a strip list entry */
    int start;                      /* +0x04 */
    int count;                      /* +0x08 */
    struct R3DOBJ *obj;             /* +0x0c */
    int pad[2];
} R3DPACKET;

typedef struct R3DSHADER {          /* 0x14 bytes: a run of packets with the same shader */
    int shader;                     /* +0x00 */
    int start;                      /* +0x04 first packet */
    int count;                      /* +0x08 */
    struct R3DOBJ *obj;             /* +0x0c */
    void *material;                 /* +0x10 the driver's material procedures */
} R3DSHADER;

typedef struct R3DBONEW {           /* 0x18 bytes: a vertex's weight for a bone (R3DOBJ + 0x1fc) */
    float weight;                   /* +0x00 0 .. 1 (the database's percent * 0.01) */
    float off[3];                   /* +0x04 the vertex in the bone's frame (bind pose) */
    struct R3DOBJ *bone;            /* +0x10 the bone's object in the same tree (0x4528b0) */
    int ref;                        /* +0x14 the bone's mesh id */
} R3DBONEW;

typedef struct R3DVERTW {           /* 8 bytes: a vertex's weights (R3DOBJ + 0x1f4) */
    int n;                          /* +0x00 */
    R3DBONEW *w;                    /* +0x04 */
} R3DVERTW;

typedef struct R3DPRISM {           /* 0xac bytes */
    POLY2 poly;                     /* +0x00 four corners in x / z */
    float y0, y1;                   /* +0xa4 */
} R3DPRISM;

typedef struct R3DOBJ R3DOBJ;
struct R3DOBJ {                     /* 0x330 bytes in the original */
    unsigned flags;                 /* +0x000 R3DF_* */
    unsigned share;                 /* +0x004 R3DS_* */
    unsigned env;                   /* +0x008 1 environment, 2 / 3 the GRE1 / GRE2 kinds */
    int id;                         /* +0x00c -1 */
    unsigned dirty;                 /* +0x010 the driver's update flags */
    unsigned draw;                  /* +0x014 1 skip, 3 / 5 / 0x21 blended, 0x4000, 0x10000 */
    char name[0x40];                /* +0x018 */
    short meshId;                   /* +0x058 */
    short pad05a;
    R3DOBJ *parent;                 /* +0x05c */
    R3DOBJ *child;                  /* +0x060 */
    R3DOBJ *prev;                   /* +0x064 */
    R3DOBJ *next;                   /* +0x068 */
    float world[16];                /* +0x06c */
    float local[16];                /* +0x0ac the mesh's TRS */
    int nFaces;                     /* +0x0ec */
    R3DFACE *faces;                 /* +0x0f0 */
    float (*normals)[3];            /* +0x0f4 face normals */
    void *strips;                   /* +0x0f8 */
    int nVerts;                     /* +0x0fc */
    float (*verts)[3];              /* +0x100 */
    float (*vnormals)[3];           /* +0x104 vertex normals (objCalcVertNormals) */
    int *vcolor;                    /* +0x108 vertex colours ARGB (-1: white) */
    int nUVs;                       /* +0x10c */
    float (*uvs)[2];                /* +0x110 */
    int nIdx, nUVIdx, nLayers;      /* +0x114 pool sizes */
    unsigned short *idxPool;        /* +0x120 */
    unsigned short *uvPool;         /* +0x124 */
    TEXTURE **texPool;              /* +0x128 */
    int *slotPool;                  /* +0x12c */
    unsigned char pad130[0xc4];
    struct R3DVERTW *vertW;         /* +0x1f4 per vertex: its bone weights (0x436230) */
    int nWeights;                   /* +0x1f8 */
    struct R3DBONEW *weights;       /* +0x1fc the weight records */
    unsigned unk200;
    void *unk204;
    struct R3DINST *inst;           /* +0x208 the instance the tree belongs to */
    int unk20c;                     /* +0x20c -1 */
    float bbox[6];                  /* +0x210 min, max */
    R3DPRISM prism;                 /* +0x228 */
    float sphere[4];                /* +0x2d4 */
    unsigned char pad2e4[0xc];
    float (*frames)[16];            /* +0x2f0 per face: world -> face frame (0x4508a0; the collision's 0x409760) */
    float (*invFrames)[16];         /* +0x2f4 per face: its inverse */
    void *localPolys;               /* +0x2f8 per face local polygons (0xf4 each); never written by the game */
    unsigned color;                 /* +0x2fc ARGB */
    unsigned unk300;
    int unk304;                     /* +0x304 -1 */
    int cull;                       /* +0x308 */
    int nShaders;                   /* +0x30c */
    R3DSHADER *shaders;             /* +0x310 */
    int nPackets;                   /* +0x314 */
    R3DPACKET *packets;             /* +0x318 */
    int (*drawCB)(R3DOBJ *, void *);    /* +0x31c */
    void *drawData;                 /* +0x320 */
    void *hw;                       /* +0x324 the driver's buffers */
    int light;                      /* +0x328 */
    unsigned unk32c;
};

extern unsigned g_mod2Flags;        /* 0x70f07c */
extern void (*g_mod2Hook)(R3DOBJ *obj, MODOBJ *mesh);   /* 0x70f078 */
extern void (*g_objHwRelease)(R3DOBJ *obj);  /* interim: frees the driver's buffers with the object */
extern void (*g_objShaderRelease)(R3DOBJ *obj);  /* interim: frees the driver's materials of the shader list */

R3DOBJ *objCreate(void);                                            /* 0x44ed20 */
void objFreeData(R3DOBJ *obj);                                      /* 0x44ee60 */
void objFree(R3DOBJ *obj);                                          /* 0x44ee20 */
void objAttach(R3DOBJ *parent, R3DOBJ *child);                      /* 0x44ed80 */
void objDetach(R3DOBJ *obj);                                        /* 0x44edc0 */
R3DOBJ *objClone(R3DOBJ *src, unsigned share, int children);        /* 0x44f160 */
int objForAll(R3DOBJ *obj, int (*proc)(R3DOBJ *, void *), void *param);    /* 0x44f7f0 */
int objUpdateWorld(R3DOBJ *obj, void *param);                       /* 0x44f850 */
int objAllocVertNormals(R3DOBJ *obj, void *param);                  /* 0x4507e0 */
int objCalcVertNormals(R3DOBJ *obj, void *param);                   /* 0x450b80 */
int objSumVertNormals(R3DOBJ *obj, void *param);                    /* 0x4510f0 */
int objWorldFaceNormals(R3DOBJ *obj, float (*tmp)[3]);              /* 0x452720 */
int objAllocFaceFrames(R3DOBJ *obj, void *param);                   /* 0x450830 */
int objCalcFaceFrames(R3DOBJ *obj, void *param);                    /* 0x4508a0 */
void objSetDirty(R3DOBJ *obj, unsigned what);                       /* 0x457960 */
int objSetInst(R3DOBJ *obj, struct R3DINST *inst);                  /* 0x448c80 */
int objBindBones(R3DOBJ *obj, void *root);                          /* 0x4528b0 */
int objSkin(R3DOBJ *obj, void *param);                              /* 0x44bbe0 */
R3DOBJ *objFindMeshId(R3DOBJ *root, int id);                        /* 0x451520 */
int objStripOrder(const R3DFACE *f, int *out);                      /* the corner order of 0x450b80 */
R3DOBJ *mod2ConvertObj(MODOBJ *mesh, TEXTURE **texTable);           /* 0x4358f0 */
int objVertexLit(const R3DOBJ *obj);    /* modern: vertex colours from the mesh's chunk 0x34f0 (r3dobj.c) */
int objBuildPackets(R3DOBJ *obj, int strips);                       /* 0x451930 */
int objBuildShaderList(R3DOBJ *obj);                                /* 0x451c10 */
int objForAllChild(R3DOBJ *obj, int (*proc)(R3DOBJ *, void *), void *param);   /* 0x44f780 */
void objSetTransparency(R3DOBJ *obj, int mode, unsigned alpha);    /* 0x4512e0 */
void objSetColor(R3DOBJ *root, unsigned color);                     /* 0x451390 */
void gmObjConverted(R3DOBJ *obj, MODOBJ *mesh);                     /* 0x48e590 */
int prismIsValid(R3DPRISM *p);                                      /* 0x411c20 */
int prismGrow(R3DPRISM *p, const float *grow1, const float *grow2); /* 0x4123d0 */

#endif
