/* The water ('WTRL', src\game\water.c). */
#ifndef WATER_H
#define WATER_H

#include "r3dobj.h"

int waterCreateAddress(void);       /* game event 0xb (0x4a29f6) */
/* 0x535240: 1 when p is under water; *h = p.y - the water's y (interim ray, see water.c) */
int waterUnder(const float *p, float *h);
/* 0x5352a0 (fOnlyWater): 1 when there is water within 10 over / under p; *y its height there, *depth = p.y - y
 * (interim ray, see water.c; the hit's normal, 0x455480, is not given) */
int waterLevel(const float *p, float *y, float *depth);
/* the same with the hit's normal (the 4th argument of 0x5352a0; interim: the drawn triangle's, turned upwards) */
int waterLevelN(const float *p, float *y, float *depth, float *normal);
/* not in the original (the modern reflections, src\modern\reflect.c): the mean height of the sea's wave grid now
 * (0 without a sea), whether an object is one of the sea's meshes, and the sea's meshes drawn in a camera pass */
int waterMeanLevel(float *y);
int waterIsSea(const R3DOBJ *o);
int waterLevelNear(const float *eye, float *y);
/* not in the original (the Godot link, src\modern\lvlexport.c): the meshes whose vertices, texture coordinates and
 * colours this code writes every frame - the sea's levels, the coast strips, the streams; shown[i]: drawn now (a
 * sea mesh: its level is the listed one). Returns their count (at most max) */
/* modern Snow (src\modern\snow.c): every frozen water triangle (the seas' finest levels flat at their drawn mean
 * height, the stream and pool meshes as they lie) to tri; their number, -1 while a sea is not ready yet */
int waterIceList(void (*tri)(void *ctx, const R3DOBJ *o, int face, const float *a, const float *b, const float *c),
                 void *ctx);
int waterDynMeshes(const R3DOBJ **objs, unsigned char *shown, int max);
void waterDrawSea(void);

/* ---- the waterfalls' mist (0x51d500 .. 0x51eca1; src\game\waterfall.c, leaves in src\game\lvlmath.c) ---- */

struct MODOBJ;
struct R3D_CAMERA;

typedef struct MISTSET {            /* the sliders of Settings `WLOD_<level>_wtr_fall` (0x51e740) */
    float lenX, lenY;               /* 0x165b168 / 0x165b170 LenX, LenY x 0.01: the base quad's half sizes */
    float offX, offY;               /* 0x165b16c / 0x165b174 (OffsetX, OffsetY - 100) x 0.01 */
    float tLenX, tLenY;             /* 0x165b178 / 0x165b17c TLenX, TLenY x 0.01: the twist quads' half sizes */
    float lenZFar, lenZNear;        /* 0x165b180 / 0x165b184 x 0.01: the mist box behind / in front of the mark */
    float offsetZ;                  /* 0x165b190 OffsetZ x 0.01: the largest depth offset towards the camera */
    float alpha;                    /* 0x165b188 Alpha x 0.01: the fade's value at the mark's plane */
    float fogAlpha;                 /* 0x165b18c FogAlpha x 0.01 */
    float twistAlpha[4];            /* 0x165b14c + 4 n: TwistAlpha_n x 0.01 (n = 1 .. 3) */
    float tOffX[4];                 /* 0x165b140 + 4 n: (TOffsetX_n - 300) x 0.01 */
    float tOffY[4];                 /* 0x165b134 + 4 n: (TOffsetY_n - 100) x 0.01 */
    float twistSpeed[4];            /* 0x14efd34 + 4 n: TwistSpeed_n, degrees a second */
} MISTSET;

typedef struct MISTVERT {           /* a pre-transformed vertex of 0x45bc50, 0x54 bytes (as RENDVERTEX) */
    float x, y, z, rhw;
    unsigned color;
    float u0, v0, u1, v1;
    float extra[12];
} MISTVERT;

typedef struct MISTLAYER {          /* 0xe4c bytes: one quad of a mark */
    float lenX, lenY;               /* +0x000 half sizes across / up */
    float offX, offY;               /* +0x008 the centre's offset from the mark across / up */
    float centre[3];                /* +0x010 */
    int nVerts;                     /* +0x01c 4 */
    float v[20][3];                 /* +0x020 the corners in the world */
    int visible;                    /* +0x110 */
    int front, back;                /* +0x114 / +0x118 the two triangles left something on the screen */
    int nFront, nBack;              /* +0x11c / +0x120 */
    MISTVERT sFront[20];            /* +0x124 the first triangle (corners 0, 1, 2) on the screen */
    MISTVERT sBack[20];             /* +0x7b4 the second one (corners 2, 3, 0) */
    float zAdd;                     /* +0xe44 added to the screen vertices' depth (0) */
    int pad;
} MISTLAYER;

typedef struct MISTBOX {            /* +0x3970: the mist box, a prism (as PRISM of frustum.h) */
    int count;
    float pt[20][2];
    float y0, y1;                   /* +0xa4 */
} MISTBOX;

typedef struct MISTREC {            /* 0x3a1c bytes (0x14efe48, at most 100; their count 0x165b15c) */
    float pos[3];                   /* +0x0000 the mark's place */
    float dir[3];                   /* +0x000c its direction (local + z) */
    float up[3];                    /* +0x0018 (0, 1, 0) */
    float side[3];                  /* +0x0024 up x dir */
    float zOff;                     /* +0x0030 this view's depth offset towards the camera */
    int nLayers;                    /* +0x0034 4 */
    MISTLAYER layer[4];             /* +0x0038 fog_base, then three fog_twist */
    int inside;                     /* +0x3968 the view's camera is in the box */
    unsigned white;                 /* +0x396c the white screen's colour */
    MISTBOX box;                    /* +0x3970 */
} MISTREC;

typedef char mist_layout_check[(sizeof(MISTLAYER) == 0xe4c && sizeof(MISTREC) == 0x3a1c &&
                                offsetof(MISTREC, inside) == 0x3968 && offsetof(MISTLAYER, sBack) == 0x7b4) ? 1 : -1];

/* src\game\lvlmath.c (harness\sfx3test.c) */
double mistFade(const float *pos, const float *dir, float alpha, float len, const float *eye);  /* 0x51e390 */
void mistQuad(const float *pos, const float *side, const float *up, MISTLAYER *l, float zAdd);  /* 0x51e5e0 */
void mistBox(MISTREC *r, const MISTSET *s);                                                     /* 0x51e470 */
int mistRecInit(MISTREC *r, const MISTSET *s);                                                  /* 0x51d720 */
int mistSpin(MISTREC *r, const MISTSET *s, float dt);                                           /* 0x51d870 */
float mistZOffset(float minDepth, float zn, float offsetZ);                 /* 0x51dd40 (0x51de70 ..) */

/* src\game\waterfall.c, called by the water's handler */
int mistInitMap(struct MODOBJ *level);                                      /* 0x51d500 */
void mistTermMap(void);                                                     /* 0x51d680 */
void mistTick(float dt);                                                    /* 0x51d6a0 */
void mistDraw(struct R3D_CAMERA *view);                                     /* 0x51d6e0 */

/* ---- the coast strips (0x51c6b0 ..): the foam along the shore, objects whose name holds "coast" ---- */

typedef struct COASTSET {           /* 0x14efd14: the sliders of Settings `WaterLOD_Coast` (0x51d060) */
    float heightOn;                 /* +0x00 (HeightOn - 100) / 100: the wave height where the foam is thinnest */
    float heightOff;                /* +0x04 (HeightOff - 100) / 100 (not read by the update) */
    float scrollVel;                /* +0x08 ScrollVel / 100: the base texture's v per second */
    float alphaMin;                 /* +0x0c AlphaMin / 255 */
    float alphaMax;                 /* +0x10 AlphaMax / 255 */
    float activeRad;                /* +0x14 ActiveRad (not read by the update) */
} COASTSET;

typedef struct COAST {              /* 0x2c bytes (0x14efa50, 16 of them; their count 0x14efd10) */
    int active;                     /* +0x00 */
    R3DOBJ *obj;                    /* +0x04 the strip's mesh */
    void *water;                    /* +0x08 the water record whose wave it follows (`more1`, else the first) */
    float uMin, uMax;               /* +0x0c / +0x10 the range of the base layer's u */
    int baseFirst, baseCount;       /* +0x14 / +0x18 the base layer's texture coordinates in the object's array */
    int alphaFirst, alphaCount;     /* +0x1c / +0x20 the alpha layer's */
    int *edge;                      /* +0x24 per vertex: 1 at the base layer's smallest / largest u (colour
                                     * 0x00ffffff; beach_1: the strip's two ends, u runs along the strip) */
    int culled;                     /* +0x28 the last draw's visibility test (0x457600): not 0, no update */
} COAST;

/* 0x51c800 (src\game\lvlmath.c, in the bit-exact harness): set = the water record's settings (+0x40), time its
 * clock (+0x90), cs = 0x14efd14 */
int coastUpdate(COAST *c, const float *set, float time, const COASTSET *cs, float dt);

/* ---- the streams (0x5233e0 ..): running water, objects whose name holds "stream", "wtr_fall" or "pool" ---- */

typedef struct STREAMKIND {         /* 0x3c bytes: the table 0x575a68 (its count 0x575a60 = 3) */
    char name[0x20];                /* +0x00 the object's name holds this */
    int scroll;                     /* +0x20 every v coordinate runs by ScrollVel / 2 per second */
    int move;                       /* +0x24 the texture coordinates move about their modelled places */
    int edge;                       /* +0x28 the outline's vertices are transparent */
    int water;                      /* +0x2c the mesh is in the water collision list (0x523580) */
    int sound;                      /* +0x30 a channel of the database's SNCH `water_fall` */
    int alpha;                      /* +0x34 (a byte) the vertices' alpha */
    int noise;                      /* +0x38 with move: random jitter (0x49d990) instead of the circle */
} STREAMKIND;

#define STREAM_KINDS 3
extern const STREAMKIND g_streamKind[STREAM_KINDS];

typedef struct STREAMSET {          /* 0x165b43c: the sliders of Settings `WaterLOD_Stream` (0x523b80) */
    float scrollVel;                /* +0x00 ScrollVel / 100 */
    float noise;                    /* +0x04 Noise x 0.004 */
    float poolLen;                  /* +0x08 PoolNoiseLen x 0.002: the circle's radius in texture units */
    float poolFreq;                 /* +0x0c PoolNoiseFreq / 100: radians per second */
} STREAMSET;

typedef struct STREAM {             /* 0x24 bytes (0x165b318, 8 of them; their count 0x165b438) */
    int kind;                       /* +0x00 index into the table */
    R3DOBJ *obj;                    /* +0x04 the mesh */
    float time;                     /* +0x08 */
    void *noise;                    /* +0x0c the random generator of a noise kind (0x49db40; none in the table) */
    int nOrig;                      /* +0x10 */
    float (*orig)[2];               /* +0x14 the modelled texture coordinates (move kinds) */
    int nEdge;                      /* +0x18 */
    int *edge;                      /* +0x1c the outline's vertices (0x525ea0) */
    void *chan;                     /* +0x20 the sound channel (SNDCHAN) */
} STREAM;

/* 0x525ea0 (src\game\lvlmath.c, in the bit-exact harness): the vertices of the mesh's outline (the loop of edges
 * used by one face that starts at the first such edge), in the loop's order; their number, 0: none / not a loop.
 * out has room for nVerts + 1 */
int objOutline(const R3DOBJ *o, int *out);
/* 0x5235f0 without its visibility test (seen: 0x523830's result) and its sound (src\game\lvlmath.c, harness) */
int streamUpdate(STREAM *s, const STREAMSET *set, float dt, int seen);

#endif
