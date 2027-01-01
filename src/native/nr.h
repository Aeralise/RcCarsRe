/* The native Direct3D 11 renderer (new code, not in the original; built only by build_game.bat with
 * RC_NATIVE_RENDER). The engine's driver (src\native\ndrv.c, ndrv3d.c: the ports of the original's Direct3D 8 driver
 * 0x45c000 - 0x46d000) talks to Direct3D 11 through this small API, without the Direct3D 8 device emulation
 * (src\render\d3d8emu.c) in between:
 * - a draw is described by one NRPASS: the texture combiner the original's pass procedures set up (its stages with
 *   the Direct3D 8 operation / argument numbers the original uses, so the ports can be compared line by line with the
 *   decompiles), the textures and their sampling, the blend, depth, cull, depth bias, fog and the texture factor;
 * - every distinct combiner the game actually uses gets its own generated HLSL pixel / vertex shader, compiled once
 *   and cached (no interpreter shader with the stage ops in constant buffers);
 * - the blend / depth / rasterizer / sampler objects are created up front (the game's blend modes, depth and cull
 *   modes) or on the first use of a new combination, and are looked up by small packed keys;
 * - the 3D objects get static vertex and index buffers made once per mesh (fans turned into triangle lists, so a
 *   shader entry is one indexed draw); a mesh updated often becomes a dynamic buffer;
 * - the pre-transformed 2D polygons (menus, HUD, text, sprites) are batched: consecutive polygons with the same pass
 *   become one draw.
 * research\reimpl\testapp_native_render.md documents the design and the original behaviour it relies on. */
#ifndef NR_H
#define NR_H

#include <windows.h>

#define NR_STAGES 4

/* Direct3D 8 texture operations (D3DTOP_*) and arguments (D3DTA_*), the numbers the original's driver writes */
enum {
    NRTOP_DISABLE = 1, NRTOP_SELECTARG1 = 2, NRTOP_SELECTARG2 = 3, NRTOP_MODULATE = 4, NRTOP_MODULATE2X = 5,
    NRTOP_ADD = 7, NRTOP_BLENDFACTORALPHA = 0xe, NRTOP_MODULATEALPHA_ADDCOLOR = 0x12, NRTOP_DOTPRODUCT3 = 0x18
};
enum { NRTA_DIFFUSE = 0, NRTA_CURRENT = 1, NRTA_TEXTURE = 2, NRTA_TFACTOR = 3, NRTA_COMPLEMENT = 0x10 };
/* generated texture coordinates (D3DTSS_TCI_* >> 16) */
enum { NRGEN_NONE = 0, NRGEN_NORMAL = 1, NRGEN_POSITION = 2, NRGEN_REFLECT = 3 };
/* primitives (D3DPT_*) */
enum { NRPT_LINELIST = 2, NRPT_TRIANGLELIST = 4, NRPT_TRIANGLEFAN = 6 };

typedef struct NRTEX NRTEX;         /* a 2D or cube texture */
typedef struct NRMESH NRMESH;       /* a static vertex + index buffer of one vertex layout (an FVF) */

typedef struct NRSTAGE {            /* one stage of the combiner */
    unsigned char cop, ca1, ca2;    /* colour operation and arguments */
    unsigned char aop, aa1, aa2;    /* alpha operation and arguments */
    unsigned char set;              /* the vertex's texture coordinate set (0 .. 3) */
    unsigned char gen;              /* NRGEN_*: coordinates generated in camera space instead */
    unsigned char xform;            /* the stage's texture matrix applies (D3DTTFF count 2 / 3), 0 none */
    unsigned char addrU, addrV;     /* D3DTADDRESS: 1 wrap, 3 clamp */
    unsigned char magF, minF, mipF; /* D3DTEXF: 0 none, 1 point, 2 linear, 3 anisotropic */
    float lodBias;                  /* MIPMAPLODBIAS */
} NRSTAGE;

typedef struct NRPASS {             /* everything one draw needs; the driver keeps it like the device kept its states */
    NRSTAGE st[NR_STAGES];
    NRTEX *tex[NR_STAGES];
    unsigned char blendOn, srcBlend, dstBlend;  /* D3DBLEND numbers */
    unsigned char zWrite, zFunc;    /* zFunc D3DCMP: 4 LESSEQUAL, 8 ALWAYS */
    unsigned char cull;             /* D3DCULL: 1 none, 2 CW, 3 CCW */
    unsigned char zBias;            /* D3DRS_ZBIAS 0 .. 16 */
    unsigned char fill;             /* D3DFILL: 2 wireframe, 3 solid */
    unsigned char fogOn, fogMode;   /* fogMode D3DFOG: 1 EXP, 3 LINEAR (table fog, per pixel) */
    unsigned char lighting;         /* the vertex lighting of the 3D path (the car light) */
    unsigned char localViewer;      /* D3DRS_LOCALVIEWER (modern Reflections=realtime's cube only; the original: 0) */
    unsigned char alphaOn, alphaFunc, alphaRef;     /* the alpha test (modern AlphaCutout only; the original: off) */
    unsigned char pad[3];
    unsigned tfactor;               /* D3DRS_TEXTUREFACTOR 0xAARRGGBB */
    unsigned fogColor;              /* 0xAARRGGBB */
    float fogStart, fogEnd, fogDensity;
} NRPASS;

extern NRPASS g_nrPass;             /* the pass the driver is setting up; a draw takes it as it is */

typedef struct NRVERTEX2D {         /* the driver's pre-transformed vertex (D3DFVF_XYZRHW | DIFFUSE | TEX2, 36 bytes) */
    float x, y, z, rhw;
    unsigned color;                 /* 0xAARRGGBB */
    float u0, v0, u1, v1;
} NRVERTEX2D;

/* device */
int nrInit(HWND hwnd, int width, int height, int vsync);
void nrTerm(void);
int nrWidth(void);
int nrHeight(void);
void nrSetVSync(int on);
void nrPassDefaults(void);          /* g_nrPass = Direct3D 8's defaults of a new device */
void nrBeginFrame(void);
void nrPresent(void);
int nrFrameNo(void);
void nrClear(int target, int zbuffer, unsigned color, float z);
void nrClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1);
void nrViewport(int x, int y, int w, int h);
/* the camera: row-vector view and projection (D3DTS_VIEW / D3DTS_PROJECTION) */
void nrCamera(const float *view, const float *proj);
void nrMotionCamera(const void *cameraKey, const float *view, const float *proj); /* main-view history, keyed by R3D_CAMERA */
void nrMotionObject(const void *key, const float *world); /* previous world matrix for temporal object blur */
void nrWorld(const float *m);       /* D3DTS_WORLD of the following 3D draws */
void nrTexMatrix(int stage, const float *m);    /* D3DTS_TEXTURE0 + stage */
void nrGetTexMatrix(int stage, float *m);
/* the vertex lighting (the car light 0x507950): one directional light slot per index, the ambient colour */
void nrLight(int index, int type, const float *diffuse, const float *ambient, const float *direction);
void nrLightEnable(int index, int on);
void nrAmbient(unsigned color);

/* textures: B, G, R, A rows per mip level (pitch = width * 4); cube: levels[face * mips + level] */
/* (Foliage's shadow casters) the following casters leave out the texels of t with an alpha below 0.5 and sway as
 * the object nvegFoliageObject named; NULL: solid casters again */
void nrCasterTex(NRTEX *t);
void nrCasterGrid(NRTEX *t);         /* (PropShadows) the same for a lattice or net: plain alpha, no sway */
NRTEX *nrTexCreate(int width, int height, int mips, const unsigned char *const *levels);
NRTEX *nrTexCreateCube(int size, int mips, const unsigned char *const *levels);
void nrTexRelease(NRTEX *t);

/* meshes: the vertices of one FVF (D3DFVF_XYZ based), drawn as triangles through 16 / 32-bit indices */
NRMESH *nrMeshCreate(unsigned fvf, int stride, int nVerts, int nIndices);
void *nrMeshVertices(NRMESH *m);    /* the CPU copy to fill; nrMeshCommit uploads it */
unsigned *nrMeshIndices(NRMESH *m); /* the CPU copy of the indices (32-bit here; stored 16-bit when they fit) */
void nrMeshCommit(NRMESH *m);
void nrMeshRelease(NRMESH *m);
void nrDrawMesh(NRMESH *m, int firstIndex, int nIndices);
/* (Snow3D, nsnow.c nsnowRound) a value -1 .. 1 a vertex for the snow; without it the shader reads 0 */
void nrMeshRound(NRMESH *m, const float *v, int n);
/* RCCARSRE_GPUTIME only: what -1 asks whether the CPU timers run; 0 adds ticks to the objects' draw time */
int nrCpuTimer(int what, long long ticks);
/* vertices of an FVF drawn once (the dynamic polygon buffer of 0x463c50): a fan or a list */
void nrDrawUser(unsigned fvf, int stride, int primitive, const void *v, int count);
/* pre-transformed polygons: batched with the previous ones while the pass is the same */
void nrDraw2D(int primitive, const NRVERTEX2D *v, int count);

/* the generated shaders (nrshpool.h): what a draw does whose shader is not there yet - it is made now, the draw is left
 * out and counted, or the nearest shader stands in while a worker makes it */
enum { NRSH_SYNC, NRSH_WARM, NRSH_RACE };
void nrShaderMode(int mode);
int nrShaderMissed(int *nearN, int *nowN);
int nrShadersBusy(void);
int nrShadersAsked(void);
float nrShadersAskedWork(void);
int nrShadersAskedAll(void);        /* ... since the start, the finished ones too */
/* the features' start work on the workers (nrd3d11.c fxWarm): waited for; 1 while some is left */
void nrWarmJoin(void);
int nrWarmBusy(void);

/* the camera / world as set last (d8GetTransform), the first directional light on (to the light; 0: none) */
void nrGetCamera(float *view, float *proj);
void nrGetWorld(float *m);
int nrLitDir(float *toLight);

/* debug / test aids (rebuild only): the frame dumps (RCCARSRE_FRAMEDUMP*), GPU / CPU times (RCCARSRE_GPUTIME) */
int nrSaveBackBuffer(const char *path);
unsigned char *nrCopyBackBuffer(int *w, int *h);
void nrDumpNextFrame(const char *path);
void nrDumpRebase(void);

#endif
