/* lvlexport.c - the loaded level written out as glTF 2.0 + PNG, and the live link to the Godot version (new code,
 * not in the original; 2026-11-18, _re\research\reimpl\godot_trial.md and godot_plan.md). Off unless asked for by
 * the environment:
 *   RCCARSRE_EXPORT=<folder>    RCCARSRE_EXPORT_WAIT frames (120) after a level's meshes are there the folder gets
 *     level.gltf / level.bin    the level's meshes merged per (base texture, light map, blended), in the world; and
 *                               every dynamic object (the instances' trees: cars, wheels, stones, people ..) as
 *                               meshes of its own in its local space - node "mNNNN_<group>_<texture>"; TEXCOORD_0
 *                               the base layer's coordinates, TEXCOORD_1 the light map's, COLOR_0 the vertex colours.
 *                               The game's world is right-handed (the camera's right x up is -forward), so glTF's
 *                               axes need no turn.
 *     <texture>.png             every texture used (mip 0), the light maps too
 *     <texture>_td.png          a model texture's depth map as the game's texture depth makes it (texdepth.c): red
 *                               and green the tangent space normal (green turned to OpenGL's convention: +y up the
 *                               picture), blue the height, alpha the roughness (1 - the gloss)
 *     <texture>_th.png          the height alone, for the ground's textures (parallax)
 *     level.json                the camera of the moment, the sun's direction (the SUN_AF marker), per mesh the
 *                               base / light map texture names, the draw flags, every layer (slot:texture) and its
 *                               object's number; per object its instance, names, hidden state and matrix
 *     ..\game.png               the game's own picture of the moment
 *   RCCARSRE_GDLINK=<port>      (with RCCARSRE_EXPORT) after the export the game connects to 127.0.0.1:<port>, where
 *                               the Godot project listens, and sends
 *       'RCL1' + the folder     a level was exported: load it
 *       'RCF1' every frame      the view's camera and every object's hidden state, colour and matrix
 *       'RCE1'                  the level ended
 *                               (each message: the tag, the payload's size as a 32-bit number, the payload)
 * Nothing of this is published: the exported files are the game's data in another form. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
typedef SOCKET LSOCK;
#define LSOCK_NONE INVALID_SOCKET
#define lsockClose closesocket
#else
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
typedef int LSOCK;
#define LSOCK_NONE (-1)
#define lsockClose close
#endif
#include "gm.h"
#include "csi.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "drv.h"
#include "rtshadow.h"
#include "modern.h"
#include "rend.h"
#include "r3d_camera.h"
#include "d3d8emu.h"
#include "gmp.h"
#include "water.h"
#include "mem.h"
#include "texdepth.h"

int devSavePng(const char *path, const unsigned char *bgra, int w, int h);  /* devmode.c */

enum { G_LEVEL, G_SKY, G_SEA, G_INST, G_COUNT };
static const char *const s_groupName[G_COUNT] = {"level", "sky", "sea", "inst"};

#define VFLOATS 14                  /* position 3, normal 3, uv 2, uv2 2, colour 4 */

typedef struct PRIM {
    TEXTURE *tex, *lm, *bas2, *alp; /* (bas2, alp: a moved mesh's second base and alpha layers) */
    int group, blended, image, obj; /* obj: the dynamic object's number (s_lobj), -1 the level's, -2 - k the
                                     * moved mesh k's (s_dynObj) */
    int dyn;                        /* its entry in s_dprim, -1 none */
    unsigned draw, flags;
    char layers[200], name[0x40];
    float *v;
    int n, cap;
} PRIM;

/* a dynamic object: its place in the scene's instance table, the tree's root as it was (the instance may be freed
 * and its entry taken by another). inst -1: a level object the game shows, hides or colours while it runs (draw
 * flag 0x100, the object's own colour counts: the checkpoints' marks on the track, 0x52b2e0) */
typedef struct LOBJ {
    const R3DOBJ *o, *root;
    int inst;
} LOBJ;

/* a mesh the game moves every frame (the water code's: sea, coast strips, streams): its faces of one layer set as
 * an indexed mesh. A vertex of it: the object's vertex vi with the texture coordinates ua (the base layer's), ub
 * (the second base's), uc (the alpha layer's), -1 none; kept after the export for the link's frames */
typedef struct DPRIM {
    const R3DOBJ *o;
    int mesh;                       /* the glTF mesh / node number */
    int nV, capV;
    int (*key)[4];                  /* vi, ua, ub, uc */
    int *head, *next;               /* per object vertex: its first DPRIM vertex; per DPRIM vertex: the next one */
    int nIdx, capIdx;
    int *idx;
} DPRIM;

#define DYN_MAX 256
static PRIM *s_prim;
static int s_nPrim, s_capPrim;
static DPRIM *s_dprim;
static int s_nDprim, s_capDprim;
static const R3DOBJ *s_dynObj[DYN_MAX];
static unsigned char s_dynShown[DYN_MAX];
static int s_nDynObj;
static LOBJ *s_lobj;
static int s_nLobj, s_capLobj;
static char s_dir[MAX_PATH];
static TEXTURE *s_written[1024];    /* the textures whose PNG is there (their index: the glTF image) */
static int s_nWritten;
static TEXTURE *s_noPic[256];       /* the textures found to have no picture to write */
static unsigned short s_td[1024];   /* per written texture: 0x100 | its D8TD_* kind when it has a depth map */
static int s_bakeTd;                /* the export's model textures get their depth maps (not the HUD's) */
static int s_nNoPic;
static LSOCK s_sock = LSOCK_NONE;

static PRIM *primFor(TEXTURE *tex, TEXTURE *lm, TEXTURE *bas2, TEXTURE *alp, int group, int blended, int obj)
{
    int i;
    for (i = s_nPrim - 1; i >= 0; i--)  /* (from the end: an object's meshes are the last ones made) */
        if (s_prim[i].tex == tex && s_prim[i].lm == lm && s_prim[i].bas2 == bas2 && s_prim[i].alp == alp &&
            s_prim[i].group == group && s_prim[i].blended == blended && s_prim[i].obj == obj)
            return &s_prim[i];
    if (s_nPrim == s_capPrim) {
        int cap = s_capPrim ? s_capPrim * 2 : 256;
        PRIM *n = (PRIM *)realloc(s_prim, (size_t)cap * sizeof(PRIM));
        if (!n)
            return NULL;
        s_prim = n;
        s_capPrim = cap;
    }
    memset(&s_prim[s_nPrim], 0, sizeof(PRIM));
    s_prim[s_nPrim].tex = tex;
    s_prim[s_nPrim].lm = lm;
    s_prim[s_nPrim].bas2 = bas2;
    s_prim[s_nPrim].alp = alp;
    s_prim[s_nPrim].dyn = -1;
    s_prim[s_nPrim].group = group;
    s_prim[s_nPrim].blended = blended;
    s_prim[s_nPrim].image = -1;
    s_prim[s_nPrim].obj = obj;
    return &s_prim[s_nPrim++];
}

static int primGrow(PRIM *p, int more)
{
    if (p->n + more > p->cap) {
        int cap = p->cap ? p->cap * 2 : 96;
        float *a;
        while (cap < p->n + more)
            cap *= 2;
        a = (float *)realloc(p->v, (size_t)cap * VFLOATS * sizeof(float));
        if (!a)
            return 0;
        p->v = a;
        p->cap = cap;
    }
    return 1;
}

static void mul4(const float *a, const float *b, float *o)
{
    int r, c;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + a[r * 4 + 3] * b[12 + c];
}

/* the inverse of an affine matrix (row vectors: the translation in the fourth row); 0: singular */
static int invAffine(const float *m, float *o)
{
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g), r;
    if (fabs(det) < 1e-12f)
        return 0;
    r = 1.0f / det;
    memset(o, 0, 16 * sizeof(float));
    o[0] = (e * i - f * h) * r, o[1] = (c * h - b * i) * r, o[2] = (b * f - c * e) * r;
    o[4] = (f * g - d * i) * r, o[5] = (a * i - c * g) * r, o[6] = (c * d - a * f) * r;
    o[8] = (d * h - e * g) * r, o[9] = (b * g - a * h) * r, o[10] = (a * e - b * d) * r;
    o[12] = -(m[12] * o[0] + m[13] * o[4] + m[14] * o[8]);
    o[13] = -(m[12] * o[1] + m[13] * o[5] + m[14] * o[9]);
    o[14] = -(m[12] * o[2] + m[13] * o[6] + m[14] * o[10]);
    o[15] = 1.0f;
    return 1;
}

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

/* a corner of a face into p: the position and the normal by the matrix w (the level's meshes: the object's world,
 * row vectors; a dynamic object's: none, its local space), the coordinates of the layers lBase and lLm (-1: none),
 * the vertex colour */
static void corner(PRIM *p, const R3DOBJ *o, const float *w, int fi, int c, int lBase, int lLm)
{
    const R3DFACE *f = &o->faces[fi];
    const float *v = o->verts[f->idx[c]];
    const float *nn = o->vnormals ? o->vnormals[f->idx[c]] : o->normals ? o->normals[fi] : NULL;
    float *d = p->v + (size_t)p->n * VFLOATS, *dn = d + 3, l;
    unsigned col = o->vcolor ? (unsigned)o->vcolor[f->idx[c]] : 0xffffffffu;
    int k;
    d[0] = v[0] * w[0] + v[1] * w[4] + v[2] * w[8] + w[12];
    d[1] = v[0] * w[1] + v[1] * w[5] + v[2] * w[9] + w[13];
    d[2] = v[0] * w[2] + v[1] * w[6] + v[2] * w[10] + w[14];
    dn[0] = 0.0f, dn[1] = 1.0f, dn[2] = 0.0f;
    if (nn) {
        float x = nn[0] * w[0] + nn[1] * w[4] + nn[2] * w[8], y = nn[0] * w[1] + nn[1] * w[5] + nn[2] * w[9],
              z = nn[0] * w[2] + nn[1] * w[6] + nn[2] * w[10];
        l = (float)sqrt(x * x + y * y + z * z);
        if (l > 1e-6f)
            dn[0] = x / l, dn[1] = y / l, dn[2] = z / l;
    }
    for (k = 0; k < 2; k++) {
        float *u = d + 6 + k * 2;
        int layer = k ? lLm : lBase;
        u[0] = u[1] = 0.0f;
        if (layer >= 0 && layer < f->nAll && o->uvs && f->uv) {
            int ui = f->uv[f->nAll * c + layer];
            if (ui < o->nUVs)
                u[0] = o->uvs[ui][0], u[1] = o->uvs[ui][1];
        }
    }
    d[10] = (float)((col >> 16) & 255) / 255.0f;
    d[11] = (float)((col >> 8) & 255) / 255.0f;
    d[12] = (float)(col & 255) / 255.0f;
    d[13] = (float)(col >> 24) / 255.0f;
    p->n++;
}

static int s_objs, s_tris;

static void dprimFree(void)
{
    int i;
    for (i = 0; i < s_nDprim; i++) {
        free(s_dprim[i].key);
        free(s_dprim[i].head);
        free(s_dprim[i].next);
        free(s_dprim[i].idx);
    }
    s_nDprim = 0;
}

static int dprimNew(const R3DOBJ *o, int mesh)
{
    DPRIM *d;
    int i;
    if (s_nDprim == s_capDprim) {
        int cap = s_capDprim ? s_capDprim * 2 : 64;
        DPRIM *t = (DPRIM *)realloc(s_dprim, (size_t)cap * sizeof(DPRIM));
        if (!t)
            return -1;
        s_dprim = t;
        s_capDprim = cap;
    }
    d = &s_dprim[s_nDprim];
    memset(d, 0, sizeof(*d));
    d->o = o;
    d->mesh = mesh;
    d->head = (int *)malloc((size_t)(o->nVerts > 0 ? o->nVerts : 1) * sizeof(int));
    if (!d->head)
        return -1;
    for (i = 0; i < o->nVerts; i++)
        d->head[i] = -1;
    return s_nDprim++;
}

static int uvIndex(const R3DOBJ *o, const R3DFACE *f, int c, int layer)
{
    int ui;
    if (layer < 0 || layer >= f->nAll || !o->uvs || !f->uv)
        return -1;
    ui = f->uv[f->nAll * c + layer];
    return ui < o->nUVs ? ui : -1;
}

/* a corner of a moved mesh's face: its vertex (made when it is new) into the index list */
static void dprimCorner(DPRIM *d, const R3DOBJ *o, const R3DFACE *f, int c, int lA, int lB, int lC)
{
    int vi = f->idx[c], ua = uvIndex(o, f, c, lA), ub = uvIndex(o, f, c, lB), uc = uvIndex(o, f, c, lC), v;
    if (vi >= o->nVerts)
        return;
    for (v = d->head[vi]; v >= 0; v = d->next[v])
        if (d->key[v][1] == ua && d->key[v][2] == ub && d->key[v][3] == uc)
            break;
    if (v < 0) {
        if (d->nV == d->capV) {
            int cap = d->capV ? d->capV * 2 : 256;
            void *k = realloc(d->key, (size_t)cap * sizeof(d->key[0]));
            void *n;
            if (!k)
                return;
            d->key = (int (*)[4])k;
            n = realloc(d->next, (size_t)cap * sizeof(int));
            if (!n)
                return;
            d->next = (int *)n;
            d->capV = cap;
        }
        v = d->nV++;
        d->key[v][0] = vi, d->key[v][1] = ua, d->key[v][2] = ub, d->key[v][3] = uc;
        d->next[v] = d->head[vi];
        d->head[vi] = v;
    }
    if (d->nIdx == d->capIdx) {
        int cap = d->capIdx ? d->capIdx * 2 : 768;
        int *t = (int *)realloc(d->idx, (size_t)cap * sizeof(int));
        if (!t)
            return;
        d->idx = t;
        d->capIdx = cap;
    }
    d->idx[d->nIdx++] = v;
}

/* a moved mesh's vertices as they are now: nV positions (in the world), 3 x nV texture coordinates (base, second
 * base, alpha layer), nV colours (r, g, b, a floats 0 .. 1) - 52 bytes a vertex */
static void dprimData(const DPRIM *d, float *out)
{
    const R3DOBJ *o = d->o;
    const float *w = o->world;
    float *pos = out, *uv = out + (size_t)d->nV * 3, *col = out + (size_t)d->nV * 9;
    int v, k;
    for (v = 0; v < d->nV; v++) {
        const float *p = o->verts[d->key[v][0]];
        unsigned c = o->vcolor ? (unsigned)o->vcolor[d->key[v][0]] : 0xffffffffu;
        pos[v * 3] = p[0] * w[0] + p[1] * w[4] + p[2] * w[8] + w[12];
        pos[v * 3 + 1] = p[0] * w[1] + p[1] * w[5] + p[2] * w[9] + w[13];
        pos[v * 3 + 2] = p[0] * w[2] + p[1] * w[6] + p[2] * w[10] + w[14];
        for (k = 0; k < 3; k++) {
            int ui = d->key[v][1 + k];
            float *u = uv + (size_t)d->nV * 2 * k + v * 2;
            u[0] = ui >= 0 ? o->uvs[ui][0] : 0.0f;
            u[1] = ui >= 0 ? o->uvs[ui][1] : 0.0f;
        }
        col[v * 4] = (float)((c >> 16) & 255) / 255.0f;
        col[v * 4 + 1] = (float)((c >> 8) & 255) / 255.0f;
        col[v * 4 + 2] = (float)(c & 255) / 255.0f;
        col[v * 4 + 3] = (float)(c >> 24) / 255.0f;
    }
}

/* an object's faces; obj >= 0: a dynamic object's, in its local space; obj <= -2: the moved mesh -2 - obj's */
static void addObject(const R3DOBJ *o, int group, int obj)
{
    const float *w;
    int fi, c, k, blended;
    if (!o || o->nFaces <= 0 || !o->faces || !o->verts)
        return;
    w = obj >= 0 ? s_ident : o->world;
    blended = (o->draw & 1) != 0;   /* (drawn blended, without depth writes: glass, lattices, the sea) */
    s_objs++;
    for (fi = 0; fi < o->nFaces; fi++) {
        const R3DFACE *f = &o->faces[fi];
        LAYERSETUP s;
        TEXTURE *base, *lm;
        PRIM *p;
        int g = group, lBase, lLm;
        if (f->n < 3)
            continue;
        memset(&s, 0, sizeof(s));
        for (k = 0; k < 20; k++)
            s.layer[k] = -1;
        if (f->nLayers > 0 && f->tex && f->slot)
            matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &s);
        base = s.tex[0], lBase = s.layer[0];
        lm = s.tex[4], lLm = s.layer[8];   /* (the layer numbers' order: BAS, ALP, LM - drv3d.c S_LLM1) */
        if (!base)                  /* (no BAS1: the first slot that has a texture, but the light map) */
            for (k = 0; k < 20 && !base; k++)
                if (s.tex[k] && k != 4)
                    base = s.tex[k], lBase = s.layer[k >= 8 && k < 12 ? k - 4 : k];
        if (!base && f->nLayers > 0 && f->tex && f->tex[0])
            base = f->tex[0], lBase = 0;
        if (group == G_LEVEL && base && !_strnicmp(base->name, "sky", 3))
            g = G_SKY;
        p = primFor(base, lm, obj <= -2 && s.tex[1] != base ? s.tex[1] : NULL, obj <= -2 ? s.tex[8] : NULL, g, blended,
                    obj);
        if (!p || !primGrow(p, (f->n - 2) * 3))
            return;
        if (obj <= -2) {
            if (p->dyn < 0)
                p->dyn = dprimNew(o, (int)(p - s_prim));
            if (p->dyn >= 0)
                for (c = 1; c + 1 < f->n; c++) {
                    DPRIM *d = &s_dprim[p->dyn];
                    int lB = p->bas2 ? s.layer[1] : -1, lC = p->alp ? s.layer[4] : -1;
                    dprimCorner(d, o, f, 0, lBase, lB, lC);
                    dprimCorner(d, o, f, c, lBase, lB, lC);
                    dprimCorner(d, o, f, c + 1, lBase, lB, lC);
                }
        }
        if (!p->n) {                /* the first face's layers, for level.json */
            size_t len = 0;
            p->draw = o->draw;
            p->flags = o->flags;
            lstrcpynA(p->name, o->name, sizeof(p->name));
            for (k = 0; k < 20; k++)
                if (s.tex[k] && len + 60 < sizeof(p->layers))
                    len += (size_t)_snprintf(p->layers + len, sizeof(p->layers) - len, "%s%d:%s", len ? " " : "", k,
                                             s.tex[k]->name);
        }
        for (c = 1; c + 1 < f->n; c++) {    /* a fan */
            corner(p, o, w, fi, 0, lBase, lLm);
            corner(p, o, w, fi, c, lBase, lLm);
            corner(p, o, w, fi, c + 1, lBase, lLm);
            s_tris++;
        }
    }
}

/* an instance's tree: every object that has faces gets a number */
static void addTree(const R3DOBJ *o, const R3DOBJ *root, int inst, int depth)
{
    const R3DOBJ *c;
    int n = 0;
    if (!o)
        return;
    if (o->nFaces > 0 && o->faces && o->verts) {
        if (s_nLobj == s_capLobj) {
            int cap = s_capLobj ? s_capLobj * 2 : 512;
            LOBJ *t = (LOBJ *)realloc(s_lobj, (size_t)cap * sizeof(LOBJ));
            if (!t)
                return;
            s_lobj = t;
            s_capLobj = cap;
        }
        s_lobj[s_nLobj].o = o;
        s_lobj[s_nLobj].root = root;
        s_lobj[s_nLobj].inst = inst;
        addObject(o, G_INST, s_nLobj++);
    }
    if ((c = o->child) == NULL || depth >= 64)
        return;
    do {                            /* (the children are a ring: 0x44f780) */
        addTree(c, root, inst, depth + 1);
        c = c->next;
    } while (c && c != o->child && ++n < 4096);
}

static R3D_CAMERA s_cam;            /* the frame's view (lvlExportCamera) */
static int s_haveCam;

/* where a dynamic object is now: m 12 floats (the world matrix's rows without the fourth column); returns its
 * hidden state (1: not drawn by the game). The renderer skips an instance with flags & 3, an object with flags & 6
 * with its children and one with flags & 8 by itself (rend.c 0x459cd0, 0x457650); the tree's walk skips a child
 * with flags & 0x41 and all under it (r3dobj.c 0x44f780). A tree's matrices are brought up
 * to date only when the instance is drawn (flag 0x8000000 of the frame's view): one that was not is placed by the
 * instance's own matrix - inverse(the root's world) x the instance's matrix */
static int objNow(const LOBJ *lo, float *m)
{
    static const R3DOBJ *fixRoot;
    static float fix[16];
    static int fixOk;
    const R3DINST *in = lo->inst >= 0 ? &g_scene->instances[lo->inst] : NULL;
    const R3DOBJ *o = lo->o, *p;
    float w[16];
    int hidden = 0, depth = 0;
    if (!in) {                      /* a level object: its own matrix; hidden as the renderer's test says */
        for (p = o; p && depth < 64; p = p->parent, depth++)
            if ((p->flags & 6) || (p->parent && (p->flags & 0x41)))
                hidden = 1;
        if (o->flags & 8)
            hidden = 1;
        m[0] = o->world[0], m[1] = o->world[1], m[2] = o->world[2];
        m[3] = o->world[4], m[4] = o->world[5], m[5] = o->world[6];
        m[6] = o->world[8], m[7] = o->world[9], m[8] = o->world[10];
        m[9] = o->world[12], m[10] = o->world[13], m[11] = o->world[14];
        return hidden;
    }
    if (!in->magic || in->root != lo->root) {
        memset(m, 0, 12 * sizeof(float));
        m[0] = m[4] = m[8] = 1.0f;
        return 1;
    }
    if (in->flags & 3)
        hidden = 1;
    /* drawn in the frame's view at all: rendInstDraw (0x459cd0) flags an instance 0x8000000 once it passed its
     * range, before the frustum test. Not every instance is drawn by the scene's own loop: a car draws just the
     * model it picked for the view (the main one or LOD1 .. 3, racers.c 0x507640), and nothing else tells the
     * others apart */
    if (!(in->flags & 0x8000000u))
        hidden = 1;
    if (o->flags & 8)
        hidden = 1;
    for (p = o; p && depth < 64; p = p->parent, depth++) {
        if (p->flags & 6)
            hidden = 1;
        if (p == lo->root)
            break;
        if (p->flags & 0x41)        /* (a child with 0x41 is skipped with its subtree by the tree's walk, 0x44f780:
                                     * the parts a car does not wear - the other wheel set, upgrades) */
            hidden = 1;
    }
    if (in->flags & 0x8000000u) {
        memcpy(w, o->world, sizeof(w));
    } else {
        if (fixRoot != lo->root || o == lo->root) {
            float inv[16];
            fixRoot = lo->root;
            fixOk = memcmp(lo->root->world, in->matrix, sizeof(in->matrix)) && invAffine(lo->root->world, inv);
            if (fixOk)
                mul4(inv, in->matrix, fix);
        }
        if (fixOk)
            mul4(o->world, fix, w);
        else
            memcpy(w, o->world, sizeof(w));
    }
    m[0] = w[0], m[1] = w[1], m[2] = w[2];
    m[3] = w[4], m[4] = w[5], m[5] = w[6];
    m[6] = w[8], m[7] = w[9], m[8] = w[10];
    m[9] = w[12], m[10] = w[13], m[11] = w[14];
    return hidden;
}

/* the colour the game draws the object with: its own (ARGB) under draw flag 0x100, else white */
static unsigned objColor(const LOBJ *lo)
{
    return (lo->o->draw & 0x100) ? lo->o->color : 0xffffffffu;
}

static void safeName(const char *in, char *out, size_t n)
{
    size_t i;
    for (i = 0; in[i] && i + 1 < n; i++) {
        char ch = in[i];
        out[i] = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-'
                 ? ch : '_';
    }
    out[i] = 0;
    if (!out[0])
        lstrcpynA(out, "none", (int)n);
}

/* the texture's mip 0 as <name>.png, once; its index in s_written, -1: no picture to write */
static int writeTexture(TEXTURE *t)
{
    char path[MAX_PATH], name[80];
    unsigned char *px;
    csiPICTURE *pic = t ? t->pic : NULL, *own = NULL;
    int i, w, h, ok, q = 0;
    if (!t)
        return -1;
    for (i = 0; i < s_nWritten; i++)
        if (s_written[i] == t)
            return i;
    for (i = 0; i < s_nNoPic; i++)
        if (s_noPic[i] == t)
            return -1;
    if (s_nWritten >= (int)(sizeof(s_written) / sizeof(s_written[0])))
        return -1;
    if (!pic) {                     /* (the picture is freed once it is uploaded: the file again) */
        const char *file = texFindFile(t->name, &q);
        if (file)
            pic = own = csiLoadPicture(file);
    }
    if (!pic || !pic->h.width || !pic->h.height) {
        logLevel(5, "lvlexport: no picture for %s\n", t->name);
        csiDestroyImage(own);
        if (s_nNoPic < (int)(sizeof(s_noPic) / sizeof(s_noPic[0])))
            s_noPic[s_nNoPic++] = t;
        return -1;
    }
    w = (int)pic->h.width;
    h = (int)pic->h.height;
    px = (unsigned char *)malloc((size_t)w * h * 4);
    if (!px) {
        csiDestroyImage(own);
        return -1;
    }
    ok = csiToBGRA(pic, 0, px, w * 4);
    csiDestroyImage(own);
    if (ok) {
        safeName(t->name, name, sizeof(name));
        _snprintf(path, sizeof(path), "%s\\%s.png", s_dir, name);
        path[sizeof(path) - 1] = 0;
        ok = devSavePng(path, px, w, h);
    }
    s_td[s_nWritten] = 0;
    if (ok && s_bakeTd) {
        unsigned kind = 0;
        unsigned char *td = texDepthBake(t, px, w, h, &kind);
        if (td) {
            size_t k, n = (size_t)w * h;
            /* Sand: the game's depth map takes dark for low (right for a rock's cracks), but on sand the dark
             * spots are what lies on it - pebbles, twigs - and came out as pits (the user, 2026-11-18). For the
             * textures named *sand* the height and the normal's slope are turned over: dark stands up. Only in
             * this export; the game's own texture depth (texdepth.c) is as it was. */
            {
                const char *q;
                int sand = 0;
                for (q = t->name; *q && !sand; q++)
                    sand = !_strnicmp(q, "sand", 4);
                if (sand)
                    for (k = 0; k < n; k++) {
                        td[k * 4] = (unsigned char)(255 - td[k * 4]);
                        td[k * 4 + 1] = (unsigned char)(255 - td[k * 4 + 1]);
                        td[k * 4 + 2] = (unsigned char)(255 - td[k * 4 + 2]);
                    }
            }
            for (k = 0; k < n; k++) {   /* (B, G, R, A in memory: green and alpha turned) */
                td[k * 4 + 1] = (unsigned char)(255 - td[k * 4 + 1]);
                td[k * 4 + 3] = (unsigned char)(255 - td[k * 4 + 3]);
            }
            _snprintf(path, sizeof(path), "%s\\%s_td.png", s_dir, name);
            path[sizeof(path) - 1] = 0;
            if (devSavePng(path, td, w, h))
                s_td[s_nWritten] = (unsigned short)(0x100u | (kind & 0xffu));
            if (kind & D8TD_GROUND) {
                for (k = 0; k < n; k++) {
                    td[k * 4 + 1] = td[k * 4 + 2] = td[k * 4];
                    td[k * 4 + 3] = 255;
                }
                _snprintf(path, sizeof(path), "%s\\%s_th.png", s_dir, name);
                path[sizeof(path) - 1] = 0;
                devSavePng(path, td, w, h);
            }
            memFree(td);
        }
    }
    free(px);
    if (!ok)
        return -1;
    s_written[s_nWritten] = t;
    return s_nWritten++;
}


/* gmscene.c, at a view's camera pass: the camera kept for level.json and the link's frames */
void lvlExportCamera(const R3D_CAMERA *c)
{
    if (c && s_dir[0]) {
        s_cam = *c;
        s_haveCam = 1;
    }
}

static void doExport(void)
{
    char path[MAX_PATH], name[80], lmName[80];
    FILE *bin, *js;
    float sun[3] = {0.0f, 1.0f, 0.0f};
    unsigned off = 0;
    int i, k, m, noPic = 0, haveSun, nBase, nInst = 0;
    s_objs = s_tris = s_nWritten = s_nLobj = s_nNoPic = 0;
    dprimFree();
    s_nDynObj = waterDynMeshes(s_dynObj, s_dynShown, DYN_MAX);
    for (m = 0; g_scene->meshes && m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        int dyn = -1;
        if (!o || o->inst)
            continue;
        for (k = 0; k < s_nDynObj; k++)
            if (s_dynObj[k] == o)
                dyn = k;
        if (dyn < 0 && (o->draw & 0x100) && o->nFaces > 0 && o->faces && o->verts) {
            if (s_nLobj == s_capLobj) {     /* a level object with a state of its own: numbered like the instances' */
                int cap = s_capLobj ? s_capLobj * 2 : 512;
                LOBJ *t = (LOBJ *)realloc(s_lobj, (size_t)cap * sizeof(LOBJ));
                if (!t)
                    continue;
                s_lobj = t;
                s_capLobj = cap;
            }
            s_lobj[s_nLobj].o = o;
            s_lobj[s_nLobj].root = NULL;
            s_lobj[s_nLobj].inst = -1;
            addObject(o, G_LEVEL, s_nLobj++);
            continue;
        }
        addObject(o, dyn >= 0 ? G_SEA : G_LEVEL, dyn >= 0 ? -2 - dyn : -1);
    }
    for (i = 0; i < R3D_INSTANCES; i++) {   /* every instance, the hidden ones too: they may be shown later */
        const R3DINST *in = &g_scene->instances[i];
        if (!in->magic || !in->root)
            continue;
        addTree(in->root, in->root, i, 0);
        nInst++;
    }
    haveSun = rtShadowMarkerDir(sun);
    _snprintf(path, sizeof(path), "%s\\level.bin", s_dir);
    bin = fopen(path, "wb");
    _snprintf(path, sizeof(path), "%s\\level.gltf", s_dir);
    js = fopen(path, "wb");
    if (!bin || !js) {
        logErr("lvlexport: cannot write into %s", s_dir);
        if (bin) fclose(bin);
        if (js) fclose(js);
        return;
    }
    for (i = 0; i < s_nPrim; i++) {
        fwrite(s_prim[i].v, VFLOATS * sizeof(float), (size_t)s_prim[i].n, bin);
        off += (unsigned)s_prim[i].n * VFLOATS * 4u;
    }
    fclose(bin);
    /* the base textures first (their s_written index is the glTF image), then the light maps */
    s_bakeTd = 1;
    for (i = 0; i < s_nPrim; i++)
        if (s_prim[i].tex && (s_prim[i].image = writeTexture(s_prim[i].tex)) < 0)
            noPic++;
    s_bakeTd = 0;
    nBase = s_nWritten;
    fprintf(js, "{\n\"asset\":{\"version\":\"2.0\",\"generator\":\"RcCarsRe lvlexport\"},\n\"scene\":0,\n\"scenes\":[{\"nodes\":[");
    for (i = 0; i < s_nPrim; i++)
        fprintf(js, "%s%d", i ? "," : "", i);
    fprintf(js, "]}],\n\"nodes\":[\n");
    for (i = 0; i < s_nPrim; i++) {
        safeName(s_prim[i].tex ? s_prim[i].tex->name : "none", name, sizeof(name));
        fprintf(js, "%s{\"name\":\"m%04d_%s_%s\",\"mesh\":%d}", i ? ",\n" : "", i, s_groupName[s_prim[i].group], name, i);
    }
    fprintf(js, "\n],\n\"meshes\":[\n");
    for (i = 0; i < s_nPrim; i++)
        fprintf(js, "%s{\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"TEXCOORD_0\":%d,\"TEXCOORD_1\":%d,"
                    "\"COLOR_0\":%d},\"material\":%d,\"mode\":4}]}",
                i ? ",\n" : "", i * 5, i * 5 + 1, i * 5 + 2, i * 5 + 3, i * 5 + 4, i);
    fprintf(js, "\n],\n\"buffers\":[{\"uri\":\"level.bin\",\"byteLength\":%u}],\n\"bufferViews\":[\n", off);
    off = 0;
    for (i = 0; i < s_nPrim; i++) {
        unsigned n = (unsigned)s_prim[i].n * VFLOATS * 4u;
        fprintf(js, "%s{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"byteStride\":%d,\"target\":34962}", i ? ",\n" : "",
                off, n, VFLOATS * 4);
        off += n;
    }
    fprintf(js, "\n],\n\"accessors\":[\n");
    for (i = 0; i < s_nPrim; i++) {
        PRIM *p = &s_prim[i];
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (k = 0; k < p->n; k++) {
            int a;
            for (a = 0; a < 3; a++) {
                float x = p->v[(size_t)k * VFLOATS + a];
                if (x < lo[a]) lo[a] = x;
                if (x > hi[a]) hi[a] = x;
            }
        }
        fprintf(js, "%s{\"bufferView\":%d,\"byteOffset\":0,\"componentType\":5126,\"count\":%d,\"type\":\"VEC3\","
                    "\"min\":[%.6g,%.6g,%.6g],\"max\":[%.6g,%.6g,%.6g]},"
                    "{\"bufferView\":%d,\"byteOffset\":12,\"componentType\":5126,\"count\":%d,\"type\":\"VEC3\"},"
                    "{\"bufferView\":%d,\"byteOffset\":24,\"componentType\":5126,\"count\":%d,\"type\":\"VEC2\"},"
                    "{\"bufferView\":%d,\"byteOffset\":32,\"componentType\":5126,\"count\":%d,\"type\":\"VEC2\"},"
                    "{\"bufferView\":%d,\"byteOffset\":40,\"componentType\":5126,\"count\":%d,\"type\":\"VEC4\"}",
                i ? ",\n" : "", i, p->n, (double)lo[0], (double)lo[1], (double)lo[2], (double)hi[0], (double)hi[1],
                (double)hi[2], i, p->n, i, p->n, i, p->n, i, p->n);
    }
    fprintf(js, "\n],\n\"samplers\":[{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":10497,\"wrapT\":10497}],\n\"images\":[");
    for (i = 0; i < nBase; i++) {
        safeName(s_written[i]->name, name, sizeof(name));
        fprintf(js, "%s{\"uri\":\"%s.png\"}", i ? "," : "", name);
    }
    fprintf(js, "],\n\"textures\":[");
    for (i = 0; i < nBase; i++)
        fprintf(js, "%s{\"sampler\":0,\"source\":%d}", i ? "," : "", i);
    fprintf(js, "],\n\"materials\":[\n");
    for (i = 0; i < s_nPrim; i++) {
        PRIM *p = &s_prim[i];
        int alpha = p->tex && (p->tex->state & TEXS_ALPHA);
        safeName(p->tex ? p->tex->name : "none", name, sizeof(name));
        fprintf(js, "%s{\"name\":\"m%04d_%s\",\"pbrMetallicRoughness\":{", i ? ",\n" : "", i, name);
        if (p->image >= 0)
            fprintf(js, "\"baseColorTexture\":{\"index\":%d},", p->image);
        fprintf(js, "\"metallicFactor\":0,\"roughnessFactor\":0.9}");
        if (p->blended && !alpha)
            fprintf(js, ",\"alphaMode\":\"BLEND\"");
        else if (alpha)
            fprintf(js, ",\"alphaMode\":\"MASK\",\"alphaCutoff\":0.5,\"doubleSided\":true");
        fprintf(js, "}");
    }
    fprintf(js, "\n]\n}\n");
    fclose(js);
    {   /* the game's own picture of this moment, for the comparison */
        int w = 0, h = 0;
        unsigned char *px = d8CopyBackBuffer(&w, &h);
        _snprintf(path, sizeof(path), "%s\\..\\game.png", s_dir);
        if (px)
            devSavePng(path, px, w, h);
        free(px);
    }
    _snprintf(path, sizeof(path), "%s\\level.json", s_dir);
    js = fopen(path, "wb");
    if (js) {
        fprintf(js, "{");
        if (s_haveCam) {            /* (camera-to-world rows: right, up, forward, position) */
            const float *w = s_cam.world;
            fprintf(js, "\"cam_right\":[%.6f,%.6f,%.6f],\"cam_up\":[%.6f,%.6f,%.6f],\"cam_fwd\":[%.6f,%.6f,%.6f],"
                        "\"cam_pos\":[%.6f,%.6f,%.6f],\"fov_y\":%.6f,\n",
                    (double)w[0], (double)w[1], (double)w[2], (double)w[4], (double)w[5], (double)w[6], (double)w[8],
                    (double)w[9], (double)w[10], (double)w[12], (double)w[13], (double)w[14], (double)s_cam.fovY);
        }
        fprintf(js, "\"sun_dir\":[%.6f,%.6f,%.6f],\"sun_from_marker\":%d,\n\"meshes\":[\n", (double)sun[0], (double)sun[1],
                (double)sun[2], haveSun);
        _snprintf(path, sizeof(path), "%s\\level_dyn.bin", s_dir);
        bin = fopen(path, "wb");
        off = 0;
        for (i = 0; i < s_nPrim; i++) {
            PRIM *p = &s_prim[i];
            int li = p->lm ? writeTexture(p->lm) : -1;
            safeName(p->tex ? p->tex->name : "", name, sizeof(name));
            safeName(p->lm ? p->lm->name : "", lmName, sizeof(lmName));
            fprintf(js, "%s{\"base\":\"%s\",\"lm\":\"%s\",\"group\":\"%s\",\"blended\":%d,\"draw\":%u,\"flags\":%u,"
                        "\"alpha\":%d,\"verts\":%d,\"obj\":%d,\"object\":\"%s\",\"layers\":\"%s\",\"td\":%d",
                    i ? ",\n" : "", p->tex ? name : "", li >= 0 ? lmName : "", s_groupName[p->group], p->blended, p->draw,
                    p->flags, p->tex && (p->tex->state & TEXS_ALPHA) ? 1 : 0, p->n, p->obj, p->name, p->layers,
                    p->image >= 0 ? (int)s_td[p->image] : 0);
            if (p->dyn >= 0 && bin) {   /* a moved mesh: its indices and its vertices of now, in level_dyn.bin */
                const DPRIM *d = &s_dprim[p->dyn];
                float *data = (float *)malloc((size_t)(d->nV > 0 ? d->nV : 1) * 13 * sizeof(float));
                int shown = p->obj <= -2 && -2 - p->obj < s_nDynObj ? s_dynShown[-2 - p->obj] : 1;
                safeName(p->bas2 && writeTexture(p->bas2) >= 0 ? p->bas2->name : "", name, sizeof(name));
                safeName(p->alp && writeTexture(p->alp) >= 0 ? p->alp->name : "", lmName, sizeof(lmName));
                fprintf(js, ",\"dyn\":%d,\"dyn_nv\":%d,\"dyn_idx_n\":%d,\"dyn_idx_off\":%u,\"dyn_data_off\":%u,"
                            "\"dyn_shown\":%d,\"bas2\":\"%s\",\"alp\":\"%s\"",
                        p->dyn, d->nV, d->nIdx, off, off + (unsigned)d->nIdx * 4u, shown, p->bas2 ? name : "",
                        p->alp ? lmName : "");
                fwrite(d->idx, 4, (size_t)d->nIdx, bin);
                if (data) {
                    dprimData(d, data);
                    fwrite(data, 52, (size_t)d->nV, bin);
                    free(data);
                }
                off += (unsigned)d->nIdx * 4u + (unsigned)d->nV * 52u;
            }
            fprintf(js, "}");
        }
        if (bin)
            fclose(bin);
        fprintf(js, "\n],\n\"objects\":[\n");
        for (i = 0; i < s_nLobj; i++) {
            float mm[12];
            int hidden = objNow(&s_lobj[i], mm);
            safeName(s_lobj[i].inst >= 0 ? g_scene->instances[s_lobj[i].inst].name : "level", name, sizeof(name));
            safeName(s_lobj[i].o->name, lmName, sizeof(lmName));
            fprintf(js, "%s{\"inst\":%d,\"iname\":\"%s\",\"name\":\"%s\",\"hidden\":%d,\"color\":%u,\"m\":[",
                    i ? ",\n" : "", s_lobj[i].inst, name, lmName, hidden, objColor(&s_lobj[i]));
            for (k = 0; k < 12; k++)
                fprintf(js, "%s%.6g", k ? "," : "", (double)mm[k]);
            fprintf(js, "]}");
        }
        fprintf(js, "\n]}\n");
        fclose(js);
    }
    logMsg("lvlexport: %s: %d objects, %d triangles in %d meshes, %d textures written (%d base textures without a "
           "picture); %d instances with %d dynamic objects; %d moved meshes in %d parts; the sun %s %.3f %.3f %.3f",
           s_dir, s_objs, s_tris, s_nPrim, s_nWritten, noPic, nInst, s_nLobj, s_nDynObj, s_nDprim,
           haveSun ? "(marker)" : "(none: up)",
           (double)sun[0], (double)sun[1], (double)sun[2]);
    for (i = 0; i < s_nPrim; i++)
        free(s_prim[i].v);
    free(s_prim);
    s_prim = NULL;
    s_nPrim = s_capPrim = 0;
}

/* ---- the link ---- */

static void linkClose(void)
{
    if (s_sock != LSOCK_NONE) {
        lsockClose(s_sock);
        s_sock = LSOCK_NONE;
    }
}

/* a message: the tag, the payload's size, the payload; a failed send ends the link */
static void linkSend(const char *tag, const void *data, unsigned size)
{
    unsigned char head[8];
    const char *p = (const char *)data;
    unsigned done = 0;
    if (s_sock == LSOCK_NONE)
        return;
    memcpy(head, tag, 4);
    memcpy(head + 4, &size, 4);
    if (send(s_sock, (const char *)head, 8, 0) != 8) {
        logMsg("lvlexport: the link was closed");
        linkClose();
        return;
    }
    while (done < size) {
        int n = (int)send(s_sock, p + done, (int)(size - done), 0);
        if (n <= 0) {
            logMsg("lvlexport: the link was closed");
            linkClose();
            return;
        }
        done += (unsigned)n;
    }
}

static void linkOpen(void)
{
    const char *port = getenv("RCCARSRE_GDLINK");
    struct sockaddr_in a;
    int one = 1;
    if (!port || !port[0] || s_sock != LSOCK_NONE)
        return;
#ifdef _WIN32
    {
        static int started;
        WSADATA wd;
        if (!started && WSAStartup(MAKEWORD(2, 2), &wd))
            return;
        started = 1;
    }
#endif
    s_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_sock == LSOCK_NONE)
        return;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)atoi(port));
    a.sin_addr.s_addr = htonl(0x7f000001u);     /* this computer only */
    if (connect(s_sock, (struct sockaddr *)&a, sizeof(a))) {
        logMsg("lvlexport: nothing listens on 127.0.0.1:%s, no link", port);
        linkClose();
        return;
    }
    setsockopt(s_sock, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
    logMsg("lvlexport: linked to 127.0.0.1:%s", port);
}

/* a frame: the camera's rows (right, up, forward, position) and vertical field of view, the objects' count, then
 * per object its hidden state, its colour (ARGB) and its matrix - 56 bytes */
static void linkFrame(void)
{
    static unsigned char *buf;
    static unsigned cap;
    unsigned need = 13 * 4 + 4 + (unsigned)s_nLobj * 56u, off;
    float cam[13];
    int i;
    if (s_sock == LSOCK_NONE || !s_haveCam)
        return;
    if (need > cap) {
        unsigned char *n = (unsigned char *)realloc(buf, need);
        if (!n)
            return;
        buf = n;
        cap = need;
    }
    for (i = 0; i < 4; i++)
        memcpy(cam + i * 3, s_cam.world + i * 4, 12);
    cam[12] = s_cam.fovY;
    memcpy(buf, cam, sizeof(cam));
    memcpy(buf + 52, &s_nLobj, 4);
    off = 56;
    for (i = 0; i < s_nLobj; i++) {
        float m[12];
        unsigned hidden = (unsigned)objNow(&s_lobj[i], m), color = objColor(&s_lobj[i]);
        memcpy(buf + off, &hidden, 4);
        memcpy(buf + off + 4, &color, 4);
        memcpy(buf + off + 8, m, 48);
        off += 56;
    }
    linkSend("RCF1", buf, off);
}

/* the moved meshes ('RCD1', at most 60 times a second): the parts' count, then per part its mesh number, whether
 * it is drawn, its vertices' count and - when drawn - its data (dprimData) */
static void linkDyn(void)
{
    static unsigned char *buf;
    static unsigned cap;
    static float acc;
    const R3DOBJ *objs[DYN_MAX];
    unsigned char shown[DYN_MAX];
    unsigned need = 4, off = 4;
    int i, k, n;
    if (s_sock == LSOCK_NONE || !s_nDprim)
        return;
    acc += g_gmp.dt;
    if (acc < 1.0f / 60.0f)
        return;
    acc = 0.0f;
    n = waterDynMeshes(objs, shown, DYN_MAX);
    for (i = 0; i < s_nDprim; i++)
        need += 12 + (unsigned)s_dprim[i].nV * 52u;
    if (need > cap) {
        unsigned char *t = (unsigned char *)realloc(buf, need);
        if (!t)
            return;
        buf = t;
        cap = need;
    }
    memcpy(buf, &s_nDprim, 4);
    for (i = 0; i < s_nDprim; i++) {
        const DPRIM *d = &s_dprim[i];
        unsigned on = 0;
        for (k = 0; k < n; k++)
            if (objs[k] == d->o)
                on = shown[k];
        memcpy(buf + off, &d->mesh, 4);
        memcpy(buf + off + 4, &on, 4);
        memcpy(buf + off + 8, &d->nV, 4);
        off += 12;
        if (on) {
            dprimData(d, (float *)(buf + off));
            off += (unsigned)d->nV * 52u;
        }
    }
    linkSend("RCD1", buf, off);
}

/* ---- the pre-transformed draws (the HUD, texts, menus; and the 3D pass's sprites): a frame's list ----
 * d8Draw's hook keeps every draw into the back buffer as triangles with its state; 'RC2D' sends the list of the
 * frame drawn before: the screen's size, the batches' and vertices' counts; per batch: texture number (the PNG's
 * index in the 'RCT1' names; -1 none, -2 a texture without a picture to write), flags (1 depth test, 2 blending,
 * 4 alpha test, 8 on the screen: its first vertex has z 0 - the HUD and the texts; the others are the 3D pass's
 * sprites: sun, mist, tyre tracks, dust, arrows; the alpha reference << 8), source and destination blend, vertex
 * count; then for all vertices: x y (pixels), u v, r g b a, and the place in the world the pixel and its 1 / w give
 * with the frame's camera (x y z). 'RCT1': the first number and the new textures' file names, one a line. */
typedef struct CBATCH {             /* 28 bytes, sent as they are */
    int tex, tex1;                  /* stage 0's and stage 1's texture (tex1 -1: stage 1 is off) */
    unsigned flags, src, dst;
    unsigned ops1;                  /* stage 1: colour op, alpha op, colour arg 1, colour arg 2, alpha arg 1, alpha
                                     * arg 2 - eight bits each of the first two, four of the others; and bits 24 ..
                                     * 31 stage 0's colour arg 2 and alpha arg 2 */
    int n;
} CBATCH;

#define CAP_VERTS 262144
#define CAP_BATCHES 8192
static CBATCH *s_cb;
static float *s_cv;                 /* 12 floats a vertex: x y u v r g b a z rhw u1 v1 */
static int s_nCb, s_nCv, s_texSent;

static void capVertex(const D8VERTEX *v)
{
    float *d = s_cv + (size_t)s_nCv * 12;
    d[0] = v->x, d[1] = v->y, d[2] = v->u0, d[3] = v->v0;
    d[4] = (float)((v->color >> 16) & 255) / 255.0f;
    d[5] = (float)((v->color >> 8) & 255) / 255.0f;
    d[6] = (float)(v->color & 255) / 255.0f;
    d[7] = (float)(v->color >> 24) / 255.0f;
    d[8] = v->z, d[9] = v->rhw;
    d[10] = v->u1, d[11] = v->v1;
    s_nCv++;
}

static void capHook(int primitive, const D8VERTEX *v, int count, D8TEXTURE *tex0, D8TEXTURE *tex1)
{
    CBATCH b, *last;
    int i, tris;
    if (s_sock == LSOCK_NONE || count < 3 || (primitive != D8PT_TRIANGLELIST && primitive != D8PT_TRIANGLESTRIP &&
                                              primitive != D8PT_TRIANGLEFAN))
        return;
    if (!s_cb) {
        s_cb = (CBATCH *)malloc(CAP_BATCHES * sizeof(CBATCH));
        s_cv = (float *)malloc((size_t)CAP_VERTS * 12 * sizeof(float));
        if (!s_cb || !s_cv)
            return;
    }
    tris = primitive == D8PT_TRIANGLELIST ? count / 3 : count - 2;
    if (s_nCv + tris * 3 > CAP_VERTS)
        return;
    b.tex = -1;
    if (tex0) {
        TEXTURE *t = g_drvLastTex[0];
        b.tex = t ? writeTexture(t) : -1;
        if (b.tex < 0)
            b.tex = -2;
    }
    b.tex1 = -1;
    b.ops1 = 1;                     /* (D3DTOP_DISABLE) */
    if (tex1 && d8GetTextureStageState(1, D8TSS_COLOROP) > 1) {
        TEXTURE *t = g_drvLastTex[1];
        b.tex1 = t ? writeTexture(t) : -1;
        if (b.tex1 < 0)
            b.tex1 = -2;
        b.ops1 = (d8GetTextureStageState(1, D8TSS_COLOROP) & 255u) | (d8GetTextureStageState(1, D8TSS_ALPHAOP) & 255u) << 8 |
                 (d8GetTextureStageState(1, D8TSS_COLORARG1) & 3u) << 16 |
                 (d8GetTextureStageState(1, D8TSS_COLORARG2) & 3u) << 18 |
                 (d8GetTextureStageState(1, D8TSS_ALPHAARG1) & 3u) << 20 |
                 (d8GetTextureStageState(1, D8TSS_ALPHAARG2) & 3u) << 22;
    }
    b.ops1 |= (d8GetTextureStageState(0, D8TSS_COLORARG2) & 15u) << 24 | (d8GetTextureStageState(0, D8TSS_ALPHAARG2) & 15u) << 28;
    b.flags = (d8GetRenderState(D8RS_ZENABLE) ? 1u : 0u) | (d8GetRenderState(D8RS_ALPHABLENDENABLE) ? 2u : 0u) |
              (d8GetRenderState(D8RS_ALPHATESTENABLE) ? 4u : 0u) | (d8GetRenderState(D8RS_ALPHAREF) & 255u) << 8;
    if (v[0].z == 0.0f)
        b.flags |= 8u;
    /* stage 0's operations (D3DTOP: 2 SELECTARG1, 3 SELECTARG2, 4 MODULATE, 5 MODULATE2X, 6 MODULATE4X) and first
     * arguments (2 TEXTURE, 0 DIFFUSE): flags bits 16 .. 31, four bits each - colour op, alpha op, colour arg 1,
     * alpha arg 1 */
    b.flags |= (d8GetTextureStageState(0, D8TSS_COLOROP) & 15u) << 16 | (d8GetTextureStageState(0, D8TSS_ALPHAOP) & 15u) << 20 |
               (d8GetTextureStageState(0, D8TSS_COLORARG1) & 15u) << 24 | (d8GetTextureStageState(0, D8TSS_ALPHAARG1) & 15u) << 28;
    b.src = d8GetRenderState(D8RS_SRCBLEND);
    b.dst = d8GetRenderState(D8RS_DESTBLEND);
    b.n = 0;
    last = s_nCb ? &s_cb[s_nCb - 1] : NULL;
    if (!last || last->tex != b.tex || last->tex1 != b.tex1 || last->ops1 != b.ops1 || last->flags != b.flags ||
        last->src != b.src || last->dst != b.dst) {
        if (s_nCb == CAP_BATCHES)
            return;
        s_cb[s_nCb] = b;
        last = &s_cb[s_nCb++];
    }
    for (i = 0; i < tris; i++) {
        if (primitive == D8PT_TRIANGLELIST) {
            capVertex(&v[i * 3]), capVertex(&v[i * 3 + 1]), capVertex(&v[i * 3 + 2]);
        } else if (primitive == D8PT_TRIANGLESTRIP) {
            capVertex(&v[i]), capVertex(&v[i + 1]), capVertex(&v[i + 2]);
        } else {
            capVertex(&v[0]), capVertex(&v[i + 1]), capVertex(&v[i + 2]);
        }
    }
    last->n += tris * 3;
}

static void link2D(void)
{
    static unsigned char *buf;
    static unsigned cap;
    unsigned need = 16 + (unsigned)s_nCb * 28u + (unsigned)s_nCv * 52u, off;
    int i, k, head[4];
    if (s_sock == LSOCK_NONE) {
        s_nCb = s_nCv = 0;
        return;
    }
    if (s_texSent < s_nWritten) {   /* the new textures' names */
        char *names = (char *)malloc((size_t)(s_nWritten - s_texSent) * 84 + 8);
        if (names) {
            size_t len = 4;
            memcpy(names, &s_texSent, 4);
            for (i = s_texSent; i < s_nWritten; i++) {
                char nm[80];
                safeName(s_written[i]->name, nm, sizeof(nm));
                len += (size_t)sprintf(names + len, "%s\n", nm);
            }
            linkSend("RCT1", names, (unsigned)len);
            free(names);
        }
        s_texSent = s_nWritten;
    }
    if (need > cap) {
        unsigned char *t = (unsigned char *)realloc(buf, need);
        if (!t)
            return;
        buf = t;
        cap = need;
    }
    {   /* (the log, about every 600th frame: what the list holds) */
        static int tick;
        if (tick++ % 600 == 0) {
            int z = 0, noTex = 0, noPic = 0;
            for (i = 0; i < s_nCb; i++) {
                z += (s_cb[i].flags & 1) ? 1 : 0;
                noTex += s_cb[i].tex == -1;
                noPic += s_cb[i].tex == -2;
            }
        }
    }
    head[0] = d8Width(), head[1] = d8Height(), head[2] = s_nCb, head[3] = s_nCv;
    memcpy(buf, head, 16);
    off = 16;
    for (i = 0; i < s_nCb; i++) {
        memcpy(buf + off, &s_cb[i], 28);
        off += 28;
    }
    for (k = 0; k < 4; k++) {       /* the blocks: x y, u v, u1 v1, r g b a */
        static const int at[4] = {0, 2, 10, 4}, len[4] = {2, 2, 2, 4};
        for (i = 0; i < s_nCv; i++) {
            memcpy(buf + off, s_cv + (size_t)i * 12 + at[k], (size_t)len[k] * 4);
            off += (unsigned)len[k] * 4u;
        }
    }
    {   /* the world places: view x = (2 (x - vpX) / vpW - 1) tan(fovX / 2) w, y likewise upwards, z = w = 1 / rhw */
        const float *cw = s_cam.world;
        float tx = (float)tan(s_cam.fovX * 0.5f), ty = (float)tan(s_cam.fovY * 0.5f);
        float vw = s_cam.vpW > 1.0f ? s_cam.vpW : (float)d8Width(), vh = s_cam.vpH > 1.0f ? s_cam.vpH : (float)d8Height();
        for (i = 0; i < s_nCv; i++) {
            const float *d = s_cv + (size_t)i * 12;
            float w = d[9] > 1e-6f ? 1.0f / d[9] : 0.0f, p[3];
            float xv = ((d[0] - s_cam.vpX) / vw * 2.0f - 1.0f) * tx * w, yv = (1.0f - (d[1] - s_cam.vpY) / vh * 2.0f) * ty * w;
            p[0] = cw[12] + cw[0] * xv + cw[4] * yv + cw[8] * w;
            p[1] = cw[13] + cw[1] * xv + cw[5] * yv + cw[9] * w;
            p[2] = cw[14] + cw[2] * xv + cw[6] * yv + cw[10] * w;
            memcpy(buf + off, p, 12);
            off += 12;
        }
    }
    linkSend("RC2D", buf, off);
    s_nCb = s_nCv = 0;
}

/* every frame (gmwin.c): the export once per level when asked for, then the link's frames */
void lvlExportFrame(void)
{
    static int state, wait;
    const char *dir;
    if (state == 3)
        return;
    if (!state) {
        dir = getenv("RCCARSRE_EXPORT");
        if (!dir || !dir[0]) {
            state = 3;
            return;
        }
        lstrcpynA(s_dir, dir, sizeof(s_dir));
        state = 1;
    }
    if (!g_scene || !g_scene->meshes || g_scene->nMeshes <= 0) {
        if (state == 2) {           /* the level ended: the next one is exported again */
            linkSend("RCE1", "", 0);
            s_nLobj = 0;
            dprimFree();
            state = 1;
        }
        wait = 0;
        return;
    }
    if (state == 2) {
        linkDyn();
        link2D();
        linkFrame();
        return;
    }
    if (++wait < (getenv("RCCARSRE_EXPORT_WAIT") ? atoi(getenv("RCCARSRE_EXPORT_WAIT")) : 120))
        return;
    doExport();
    if (!getenv("RCCARSRE_GDLINK")) {   /* (no link: one export, as before) */
        state = 3;
        return;
    }
    state = 2;
    linkOpen();
    s_texSent = 0;                  /* (the export numbered the textures again) */
    s_nCb = s_nCv = 0;
    g_d8DrawHook = capHook;
    linkSend("RCL1", s_dir, (unsigned)strlen(s_dir));
}
