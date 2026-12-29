/* Render objects (0x44ed20 - 0x452300 and the mod2 converters 0x4358f0 - 0x4366c0): a MESH of the database becomes
 * a render object: its transform, bounds, vertices, uvs and faces (vertex and uv indices as words, a texture and a
 * render slot per layer), the faces grouped into render packets (runs with the same textures) and the packets
 * into a shader list (runs with the same shader), which the driver draws. Bone weights (0x436230) come with the
 * characters. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "geom.h"
#include "mod.h"
#include "r3dobj.h"
#include "plants.h"
#include "vanim.h"

static void vertexLitDrop(R3DOBJ *o);    /* (modern, below) */
static int s_nVlit;

int mtxInverse(const float *m, float *out);     /* 0x40b1f0 (src/phys/rbody.c) */

int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz, float *out);
int layerToRenderSlot(unsigned fourcc, int *slot);
void mtxMul(const float *a, const float *b, float *out);

unsigned g_mod2Flags;                                   /* 0x70f07c (0xa12121 from _GM_INIT_MODELS) */
void (*g_mod2Hook)(R3DOBJ *obj, MODOBJ *mesh);          /* 0x70f078 (0x48e590) */
static int s_packetEach;                                /* 0x56189c a shader entry per packet (debug) */
static int s_transpMode;                                /* 0x7228e4 */
static unsigned s_transpAlpha;                          /* 0x7228c0 */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

/* @ 0x44ed20 */
R3DOBJ *objCreate(void)
{
    R3DOBJ *o = (R3DOBJ *)memCalloc(1, sizeof(R3DOBJ));
    if (!o)
        return NULL;
    o->next = o;
    o->prev = o;
    memcpy(o->local, s_ident, sizeof(s_ident));
    memcpy(o->world, s_ident, sizeof(s_ident));
    o->unk20c = -1;
    o->color = 0xffffffffu;
    o->id = -1;
    return o;
}

void (*g_objHwRelease)(R3DOBJ *obj);
/* Interim: the driver's materials of the shader entries (R3DSHADER.material) are freed before the list goes; the
 * original takes them from its pools 0xe32b08 / 0xe32b0c and only 0x463640 gives them back */
void (*g_objShaderRelease)(R3DOBJ *obj);

/* @ 0x44ee60  the object's arrays, those it does not share with its prototype */
void objFreeData(R3DOBJ *o)
{
    unsigned sh = o->share;
    int own = !(sh & R3DS_VERTDATA);
    if (o->hw && g_objHwRelease)      /* interim: the game releases them through 0x457930 / 0x4900c0 */
        g_objHwRelease(o);
    if (own)
        memFree(o->vnormals);
    o->vnormals = NULL;
    if (own && !(sh & R3DS_VERTS))
        memFree(o->verts);
    o->verts = NULL;
    if (!(sh & R3DS_FACES))
        memFree(o->faces);
    o->faces = NULL;
    if (!(sh & R3DS_POOLS)) {
        memFree(o->idxPool);
        memFree(o->uvPool);
    }
    o->idxPool = NULL;
    o->uvPool = NULL;
    memFree(o->texPool);
    o->texPool = NULL;
    memFree(o->slotPool);
    o->slotPool = NULL;
    memFree(o->normals);
    o->normals = NULL;
    memFree(o->frames);                 /* +0x2f0 / +0x2f4 / +0x2f8 */
    o->frames = NULL;
    memFree(o->invFrames);
    o->invFrames = NULL;
    memFree(o->localPolys);
    o->localPolys = NULL;
    plantsDrop(o);                      /* (modern: src\modern\plants.c) */
    vanimDrop(o);                       /* (modern: src\modern\vanim.c) */
    if (s_nVlit)
        vertexLitDrop(o);
    if (own) {
        memFree(o->vcolor);
        memFree(o->uvs);
    }
    o->vcolor = NULL;
    o->uvs = NULL;
    memFree(o->unk204);
    o->unk204 = NULL;
    if (!(sh & R3DS_WEIGHTS)) {
        memFree(o->vertW);
        memFree(o->weights);
    }
    o->vertW = NULL;
    o->weights = NULL;
    if (!(sh & R3DS_STRIPS))
        memFree(o->strips);             /* (0x42f750 frees a strip list's parts; no model has one) */
    o->strips = NULL;
    if (o->shaders && g_objShaderRelease)
        g_objShaderRelease(o);
    memFree(o->shaders);
    o->shaders = NULL;
    memFree(o->packets);
    o->packets = NULL;
}

/* @ 0x44edc0  out of its parent's child ring */
void objDetach(R3DOBJ *o)
{
    if (o->prev == o) {
        if (o->parent) {
            o->parent->child = NULL;
            o->next = o->prev = o;
            o->parent = NULL;
            return;
        }
    } else {
        o->next->prev = o->prev;
        o->prev->next = o->next;
        if (o->parent && o->parent->child == o)
            o->parent->child = o->next;
    }
    o->prev = o->next = o;
    o->parent = NULL;
}

/* @ 0x44ee20  the object with its children */
void objFree(R3DOBJ *o)
{
    if (!o)
        return;
    while (o->child)
        objFree(o->child);
    objDetach(o);
    objFreeData(o);
    memFree(o);
}

/* @ 0x44ed80  child as the last child of parent */
void objAttach(R3DOBJ *parent, R3DOBJ *child)
{
    child->parent = parent;
    if (parent->child) {
        child->next = parent->child;
        child->prev = parent->child->prev;
        parent->child->prev->next = child;
        parent->child->prev = child;
    }
    parent->child = child;
}

/* @ 0x44f7f0  proc for every child; 0 stops */
int objForAll(R3DOBJ *o, int (*proc)(R3DOBJ *, void *), void *param)
{
    R3DOBJ *first, *c, *n;
    if (!o || !(first = o->child))
        return 1;
    if (first->next == first)
        return proc(first, param);
    c = first;
    do {
        n = c->next;
        if (!proc(c, param))
            return 0;
        c = n;
    } while (c != first);
    return 1;
}

/* @ 0x44f780  proc for the children (those flagged 0x41 skipped); 0 stops */
int objForAllChild(R3DOBJ *o, int (*proc)(R3DOBJ *, void *), void *param)
{
    R3DOBJ *first, *c, *n;
    if (!o || !(first = o->child))
        return 1;
    if (first->next == first)
        return (first->flags & 0x41) ? 1 : proc(first, param);
    c = first;
    do {
        n = c->next;
        if (!(c->flags & 0x41) && !proc(c, param))
            return 0;
        c = n;
    } while (c != first);
    return 1;
}

/* ---- bounds ---- */

/* @ 0x411620 */
static void boxGrow(float *b, float d)
{
    b[0] -= d;
    b[1] -= d;
    b[2] -= d;
    b[3] = d + b[3];
    b[4] = d + b[4];
    b[5] = d + b[5];
}

static int normalize2(float *x, float *y, float len2)
{
    float l;
    if (fabsf(len2 - 1.0f) >= 1e-6f) {
        l = sqrtf(len2);
        if (fabsf(l) < 1e-6f)
            return 0;
        l = 1.0f / l;
        *x = l * *x;
        *y = *y * l;
    }
    return 1;
}

/* @ 0x411c20  a convex rectangle (opposite sides equal, right angles) with y1 above y0 */
int prismIsValid(R3DPRISM *p)
{
    float (*q)[2] = p->poly.pt;
    float ax, ay, bx, by, cx, cy, dx, dy, la, lb, lc, ld;
    if (!polyIsConvex(&p->poly))
        return 0;
    if (p->y1 - 1e-6f < p->y0)
        return 0;
    ax = q[1][0] - q[0][0], ay = q[1][1] - q[0][1];
    bx = q[2][0] - q[1][0], by = q[2][1] - q[1][1];
    cx = q[3][0] - q[2][0], cy = q[3][1] - q[2][1];
    dx = q[0][0] - q[3][0], dy = q[0][1] - q[3][1];
    la = ax * ax + ay * ay;
    lc = cx * cx + cy * cy;
    if (fabsf(sqrtf(la) - sqrtf(lc)) >= 0.005f)
        return 0;
    lb = bx * bx + by * by;
    ld = dx * dx + dy * dy;
    if (fabsf(sqrtf(lb) - sqrtf(ld)) >= 0.005f)
        return 0;
    if (!normalize2(&ax, &ay, la) || !normalize2(&bx, &by, lb) || !normalize2(&cx, &cy, lc) ||
        !normalize2(&dx, &dy, ld))
        return 0;
    if (fabsf(bx * ax + by * ay) >= 0.01f || fabsf(cx * bx + cy * by) >= 0.01f)
        return 0;
    if (fabsf(dx * cx + dy * cy) >= 0.01f)
        return 0;
    return fabsf(dx * ax + dy * ay) < 0.01f;
}

/* @ 0x4123d0  the rectangle moved out by grow1 (+x side, +y, +z side) and grow2 (-x side, -y, -z side) */
int prismGrow(R3DPRISM *p, const float *g1, const float *g2)
{
    float (*q)[2] = p->poly.pt;
    float ux = q[1][0] - q[0][0], uy = q[1][1] - q[0][1], vx = q[3][0] - q[0][0], vy = q[3][1] - q[0][1];
    float lu = sqrtf(ux * ux + uy * uy), lv = sqrtf(vy * vy + vx * vx), u2, v2, k;
    static const float defU[2] = {1.0f, 0.0f}, defV[2] = {0.0f, 1.0f};    /* 0x55ea20 */
    if (lu >= 1e-5f || lv >= 1e-5f) {
        if (lu >= 0.0001f) {
            if (lv < 0.0001f)
                vx = -uy, vy = ux;
        } else {
            ux = vy, uy = -vx;
        }
    } else {
        ux = defU[0], uy = defU[1];
        vx = defV[0], vy = defV[1];
    }
    u2 = ux * ux + uy * uy;
    v2 = vy * vy + vx * vx;
    k = 1.0f / sqrtf(u2);
    ux = k * ux, uy = k * uy;
    k = 1.0f / sqrtf(v2);
    vx = k * vx, vy = k * vy;
    q[0][0] = -g2[0] * ux + q[0][0], q[0][1] = -g2[0] * uy + q[0][1];
    q[3][0] = -g2[0] * ux + q[3][0], q[3][1] = -g2[0] * uy + q[3][1];
    q[1][0] = g1[0] * ux + q[1][0], q[1][1] = g1[0] * uy + q[1][1];
    q[2][0] = g1[0] * ux + q[2][0], q[2][1] = g1[0] * uy + q[2][1];
    q[0][0] = -g2[2] * vx + q[0][0], q[0][1] = -g2[2] * vy + q[0][1];
    q[1][0] = -g2[2] * vx + q[1][0], q[1][1] = -g2[2] * vy + q[1][1];
    q[2][0] = g1[2] * vx + q[2][0], q[2][1] = g1[2] * vy + q[2][1];
    q[3][0] = g1[2] * vx + q[3][0], q[3][1] = g1[2] * vy + q[3][1];
    p->y0 = p->y0 - g2[1];
    p->y1 = g1[1] + p->y1;
    if (p->y1 - 1e-6f < p->y0)
        return 0;
    if (sqrtf(u2) < -g1[0] - g2[0])
        return 0;
    if (sqrtf(v2) < -g1[2] - g2[2])
        return 0;
    return 1;
}

/* ---- packets and shaders ---- */

/* @ 0x4518a0  0 when two faces draw alike (shader, layers, textures) */
static int faceCompare(const R3DFACE *a, const R3DFACE *b)
{
    int i;
    if (a->shader != b->shader)
        return b->shader - a->shader;
    if (a->nLayers != b->nLayers)
        return (int)b->nLayers - (int)a->nLayers;
    for (i = 0; i < a->nLayers; i++)
        if (a->tex[i] != b->tex[i])
            return b->tex[i] > a->tex[i] ? 1 : -1;
    return 0;
}

/* @ 0x451260  the first face of a packet */
static int packetFace(const R3DPACKET *p)
{
    if (p->type == 0 || p->type == 1)
        return p->start;
    logErr("objRenderPacketGetFace: ERROR: unknown packet type");
    return -1;
}

/* @ 0x451b60  the runs of faces; with fill, each run into the packets (0x451e30) */
static int facePackets(R3DOBJ *o, int fill)
{
    int runs = 1, n = 0, start = 0, i;
    for (i = 1; i < o->nFaces; i++)
        if (faceCompare(&o->faces[i - 1], &o->faces[i])) {
            if (fill) {
                o->packets[n].type = 0;
                o->packets[n].start = start;
                o->packets[n].count = i - start;
                o->packets[n].obj = o;
                n++;
            }
            runs++;
            start = i;
        }
    if (o->nFaces < 1)
        i = 1;
    if (fill && i - start > 0) {
        o->packets[n].type = 0;
        o->packets[n].start = start;
        o->packets[n].count = i - start;
        o->packets[n].obj = o;
    }
    return runs;
}

/* @ 0x451930  (the strip packets of 0x4519a0 come with the strip lists, which no model of the game uses) */
int objBuildPackets(R3DOBJ *o, int strips)
{
    (void)strips;
    memFree(o->packets);
    o->packets = NULL;
    o->nPackets = 0;
    if (o->nFaces && o->nVerts) {                       /* 0x451af0 */
        int n = facePackets(o, 0);
        if (n < 0)
            return 1;
        o->packets = (R3DPACKET *)memCalloc((size_t)n, sizeof(R3DPACKET));
        o->nPackets = n;
        facePackets(o, 1);
    }
    return 1;
}

/* @ 0x451ca0  the runs of packets with the same shader; with fill, into the list (0x451dc0) */
static int shaderRuns(R3DOBJ *o, int fill)
{
    const R3DFACE *prev = NULL, *f;
    int runs = 1, n = 0, start = 0, i, fi;
    for (i = 0; i < o->nPackets; i++) {
        fi = packetFace(&o->packets[i]);
        if (fi < 0) {
            logErr("objBuildShaderList: ERROR: can't find the face of packet %i", i);
            return 0;
        }
        f = &o->faces[fi];
        if (prev && (s_packetEach || faceCompare(prev, f) || prev->shader != f->shader)) {
            if (fill) {
                const R3DFACE *ff = &o->faces[packetFace(&o->packets[start])];
                o->shaders[n].shader = ff->shader;
                o->shaders[n].start = start;
                o->shaders[n].count = i - start;
                o->shaders[n].obj = o;
                n++;
            }
            runs++;
            start = i;
        }
        prev = f;
    }
    if (fill && i - start) {
        const R3DFACE *ff = &o->faces[packetFace(&o->packets[start])];
        o->shaders[n].shader = ff->shader;
        o->shaders[n].start = start;
        o->shaders[n].count = i - start;
        o->shaders[n].obj = o;
    }
    return runs;
}

/* @ 0x451c10 */
int objBuildShaderList(R3DOBJ *o)
{
    if (o->shaders && g_objShaderRelease)
        g_objShaderRelease(o);
    memFree(o->shaders);
    o->shaders = NULL;
    o->nShaders = 0;
    if (o->nFaces && o->nVerts) {
        o->nShaders = shaderRuns(o, 0);
        o->shaders = (R3DSHADER *)memCalloc((size_t)o->nShaders, sizeof(R3DSHADER));
        if (shaderRuns(o, 1) != o->nShaders) {
            logErr("objBuildShaderList: ERROR: wrong number of entries");
            return 0;
        }
    }
    return 1;
}

/* ---- conversion ---- */

/* @ 0x4360f0  the vertices (copied with flag 1, else taken from the mesh) */
static int convertVerts(MODMESH *m, R3DOBJ *o)
{
    o->nVerts = m->nVerts;
    if (!m->nVerts)
        return 1;
    if (g_mod2Flags & 1) {
        o->verts = (float (*)[3])memCalloc((size_t)o->nVerts, 12);
        if (o->verts)
            memcpy(o->verts, m->verts, (size_t)o->nVerts * 12);
        return 1;
    }
    o->verts = m->verts;
    m->verts = NULL;
    return 1;
}

/* @ 0x436180  the uvs (one dummy pair when there are none) */
static int convertUVs(MODMESH *m, R3DOBJ *o)
{
    if (!m->uvs) {
        if (m->nVerts > 0 && m->nFaces > 0)
            o->uvs = (float (*)[2])memCalloc(1, 8);
        return 1;
    }
    o->nUVs = m->nUVs;
    if (g_mod2Flags & 1) {
        o->uvs = (float (*)[2])memCalloc((size_t)m->nUVs, 8);
        if (o->uvs)
            memcpy(o->uvs, m->uvs, (size_t)m->nUVs * 8);
        return 1;
    }
    o->uvs = m->uvs;
    return 1;
}

/* @ 0x435ed0  a face: indices, normal, and the layers with a render slot (texture, uv indices) */
static int convertFace(MODMESH *m, int fi, R3DOBJ *o, TEXTURE **texTable, int *nIdx, int *nUV, int *nLay)
{
    const MODFACE *mf = &m->faces[fi];
    R3DFACE *f = &o->faces[fi];
    int i, k, used = 0;
    f->n = (unsigned char)mf->n;
    o->normals[fi][0] = mf->normal[0];
    o->normals[fi][1] = mf->normal[1];
    o->normals[fi][2] = mf->normal[2];
    if (mf->n >= 5) {
        logErr("mod2ConvertFace: ERROR: mesh %s face %i: more than 4 corners", o->name, fi);
        return 0;
    }
    f->idx = o->idxPool + *nIdx;
    *nIdx += f->n;
    for (i = 0; i < f->n; i++)
        f->idx[i] = (unsigned short)mf->idx[i];
    f->shader = mf->n30;
    f->nAll = (unsigned char)mf->nLayers;
    f->uv = o->uvPool + *nUV;
    *nUV += f->n * f->nAll;
    f->tex = o->texPool + *nLay;
    f->slot = o->slotPool + *nLay;
    *nLay += f->nAll;
    for (k = 0; k < mf->nLayers; k++) {
        const MODLAYER *l = &mf->layers[k];
        if (!l->uv)
            continue;
        if (l->tex != -1 && texTable)
            f->tex[used] = texTable[l->tex];
        if (!layerToRenderSlot(l->channel, &f->slot[used])) {
            logLevel(9, "mod2ConvertFace: ERROR: mesh %s obj %s face %i layer %i: unknown channel\n", m->h.name,
                     o->name, fi, k);
            continue;
        }
        for (i = 0; i < mf->n; i++)
            f->uv[f->nAll * i + used] = (unsigned short)l->uv[i];
        used++;
    }
    f->nLayers = (unsigned char)used;
    return 1;
}

/* Modern: the objects whose vertex colours came from the mesh (chunk 0x34f0: a converted level's baked light and
 * fade). Such an object, when blended, is drawn with its vertex colours instead of the object's colour, and takes
 * the realtime shadow (drv3d.c): the PS2 levels lay faded patches over the ground. */
static R3DOBJ **s_vlit;
static int s_capVlit;

static void vertexLitAdd(R3DOBJ *o)
{
    if (s_nVlit == s_capVlit) {
        int cap = s_capVlit ? s_capVlit * 2 : 256;
        R3DOBJ **t = (R3DOBJ **)memRealloc(s_vlit, (size_t)cap * sizeof(*t));
        if (!t)
            return;
        s_vlit = t, s_capVlit = cap;
    }
    s_vlit[s_nVlit++] = o;
}

static void vertexLitDrop(R3DOBJ *o)
{
    int i;
    for (i = 0; i < s_nVlit; i++)
        if (s_vlit[i] == o) {
            s_vlit[i] = s_vlit[--s_nVlit];
            return;
        }
}

int objVertexLit(const R3DOBJ *o)
{
    int i;
    for (i = 0; i < s_nVlit; i++)
        if (s_vlit[i] == o)
            return 1;
    return 0;
}

/* @ 0x435c70 */
static int convertFaces(MODMESH *m, R3DOBJ *o, TEXTURE **texTable)
{
    int nIdx = 0, nUV = 0, nLay = 0, totIdx = 0, totUV = 0, totLay = 0, i;
    if (!m->nFaces)
        return 1;
    o->faces = (R3DFACE *)memCalloc((size_t)(unsigned short)m->nFaces, sizeof(R3DFACE));
    o->normals = (float (*)[3])memCalloc(12, (size_t)m->nFaces);
    o->vcolor = (int *)memCalloc(4, (size_t)m->nVerts + 1);
    if (!o->faces || !o->normals || !o->vcolor) {
        logErr("mod2ConvertFaces: ERROR: mesh %s: not enough memory", m->h.name);
        return 0;
    }
    for (i = 0; i < m->nVerts; i++)
        o->vcolor[i] = -1;
    {   /* modern: the mesh's own vertex colours (a converted level's baked light; none in the game's files) */
        int n = 0;
        const unsigned *col = modMeshVertexColors(&m->h, &n);
        if (col && n == m->nVerts) {
            memcpy(o->vcolor, col, (size_t)n * 4);
            vertexLitAdd(o);
        }
    }
    o->nFaces = m->nFaces;
    for (i = 0; i < m->nFaces; i++) {
        totIdx += m->faces[i].n;
        totUV += m->faces[i].nLayers * m->faces[i].n;
        totLay += m->faces[i].nLayers;
    }
    o->nIdx = totIdx;
    o->nUVIdx = totUV;
    o->nLayers = totLay;
    if (totIdx)
        o->idxPool = (unsigned short *)memCalloc((size_t)totIdx, 2);
    if (totUV)
        o->uvPool = (unsigned short *)memCalloc((size_t)totUV, 2);
    if (totLay) {
        o->texPool = (TEXTURE **)memCalloc((size_t)totLay, sizeof(TEXTURE *));
        o->slotPool = (int *)memCalloc((size_t)totLay, 4);
    }
    for (i = 0; i < m->nFaces; i++) {
        if (!convertFace(m, i, o, texTable, &nIdx, &nUV, &nLay)) {
            logErr("mod2ConvertFaces: ERROR: mesh %s face %i", m->h.name, i);
            return 0;
        }
        if (totIdx < nIdx || totUV < nUV || totLay < nLay) {
            logErr("mod2ConvertFaces: ERROR: total arrays overflow (%s)", o->name);
            break;
        }
    }
    if (nIdx != totIdx || totUV < nUV || totLay < nLay)
        logErr("mod2ConvertFaces: ERROR: obj %s: wrong array sizes", o->name);
    return 1;
}

/* @ 0x436520  a MESH's matrix in its model at the bind pose: the meshes' 0x5438 transforms (position, rotation,
 * scale) from it up through its MESH parents */
static int meshBindWorld(MODOBJ *mesh, float *out)
{
    float l[16], t[16];
    if (!mesh || mesh->cls != MOD_MESH)
        return 0;
    memcpy(out, s_ident, sizeof(s_ident));
    while (mesh && mesh->cls == MOD_MESH) {
        MODMESH *m = (MODMESH *)mesh;
        mtxFromTRS(m->t248[0], m->t248[1], m->t248[2], m->t248[3], m->t248[4], m->t248[5], m->t248[6], m->t248[7],
                   m->t248[8], l);
        mesh = mesh->parent;
        mtxMul(out, l, t);
        memcpy(out, t, sizeof(t));
    }
    return 1;
}

/* @ 0x436230  the bone weights of a mesh (0x062a): per vertex (+0x1f4) its records (+0x1fc): the weight (percent *
 * 0.01; a sum off 100 by 0.01 or more is logged and made up on the last bone), the vertex in the bone's bind frame
 * and the bone's mesh id; the bone's object is found when the tree is instanced (0x4528b0) */
static int convertWeights(MODOBJ *mesh, R3DOBJ *o)
{
    MODMESH *m = (MODMESH *)mesh;
    MODWEIGHT *w = m->weights;
    float world[16], bone[16], inv[16];
    int i, k, j, total = 0, at = 0;
    if (!w)
        return 1;
    for (i = 0; i < o->nVerts; i++) {
        float sum = 0.0f;
        total += w[i].n;
        for (k = 0; k < w[i].n && w[i].weights; k++)
            sum = sum + w[i].weights[k];
        if (fabsf(sum - 100.0f) >= 0.01f) {
            logErr("Object %s vert %d has invalid weights sum", o->name, i);
            if (w[i].n && w[i].weights)
                w[i].weights[w[i].n - 1] = (100.0f - sum) + w[i].weights[w[i].n - 1];
        }
    }
    o->nWeights = total;
    o->weights = (R3DBONEW *)memCalloc((size_t)(total > 0 ? total : 1), sizeof(R3DBONEW));
    o->vertW = (R3DVERTW *)memCalloc((size_t)(o->nVerts > 0 ? o->nVerts : 1), sizeof(R3DVERTW));
    if (!o->weights || !o->vertW)
        return 0;
    meshBindWorld(mesh, world);
    for (i = 0; i < o->nVerts; i++) {
        const float *v = o->verts[i];
        float p[3];
        for (j = 0; j < 3; j++)
            p[j] = world[j] * v[0] + world[4 + j] * v[1] + world[8 + j] * v[2] + world[12 + j];
        o->vertW[i].n = w[i].n;
        o->vertW[i].w = o->weights + at;
        for (k = 0; k < w[i].n && w[i].bones && w[i].weights; k++) {
            R3DBONEW *r = &o->weights[at + k];
            /* (the original reads the bone's object unchecked; a bone that was not found keeps the model frame) */
            if (!w[i].objs || !meshBindWorld(w[i].objs[k], bone))
                memcpy(bone, s_ident, sizeof(s_ident));
            mtxInverse(bone, inv);
            for (j = 0; j < 3; j++)
                r->off[j] = inv[j] * p[0] + inv[4 + j] * p[1] + inv[8 + j] * p[2] + inv[12 + j];
            r->ref = w[i].bones[k];
            r->bone = NULL;
            r->weight = w[i].weights[k] * 0.01f;
        }
        at += w[i].n;
    }
    return 1;
}

/* @ 0x4358f0  the render object of a MESH (NULL when the conversion is off or fails) */
R3DOBJ *mod2ConvertObj(MODOBJ *mesh, TEXTURE **texTable)
{
    MODMESH *m = (MODMESH *)mesh;
    unsigned f10 = mesh->flags10;
    R3DOBJ *o;
    if (!g_mod2Flags || !g_mod2Hook)
        return NULL;
    if (!(o = objCreate())) {
        logErr("Not enough memory to create object");
        return NULL;
    }
    o->id = -1;
    o->meshId = (short)mesh->id;
    o->color = m->faces ? (m->faces[0].color | 0xffffff) : 0xffffffffu;
    o->unk304 = -1;
    strncpy(o->name, mesh->name, 0x3f);
    o->name[0x3f] = 0;
    if (!mtxFromTRS(m->trs.pos[0], m->trs.pos[1], m->trs.pos[2], m->trs.rot[0], m->trs.rot[1], m->trs.rot[2],
                    m->trs.scale[0], m->trs.scale[1], m->trs.scale[2], o->local) &&
        (f10 & 0x80))
        o->flags |= R3DF_HIDDEN;
    memcpy(o->bbox, m->bmin, sizeof(float) * 3);
    memcpy(o->bbox + 3, m->bmax, sizeof(float) * 3);
    if (o->bbox[4] - o->bbox[1] < 0.010001f)
        boxGrow(o->bbox, 0.01f);
    if (!(f10 & 0x80)) {
        static const float grow[3] = {0.01f, 0.01f, 0.01f};
        if (!(f10 & 0x20)) {
            logErr("mod2ConvertObj(): ERROR: mesh %s has no bounding box", mesh->name);
            objFree(o);
            return NULL;
        }
        if (!(f10 & 0x40)) {
            logErr("mod2ConvertObj(): ERROR: mesh %s has no bounding prism", mesh->name);
            objFree(o);
            return NULL;
        }
        o->prism.poly.count = m->nPrism;
        memcpy(o->prism.poly.pt, m->prism, sizeof(m->prism));
        o->prism.y0 = m->prismY[0];
        o->prism.y1 = m->prismY[1];
        memcpy(o->sphere, m->sphere, sizeof(o->sphere));
        o->flags |= R3DF_PRISM;
        if (!prismIsValid(&o->prism) || o->prism.y1 - o->prism.y0 < 0.01f)
            prismGrow(&o->prism, grow, grow);
    }
    if (f10 & 0x4000)
        o->flags |= 0x83;
    if (!(mesh->flags & 1))
        logErr("mod2ConvertObj(): WARNING: mesh %s is not visible", mesh->name);
    if (f10 & 0x20000)
        o->flags |= 0x200000;
    if (f10 & 0x200)
        o->flags |= 0x80000;
    if (!convertVerts(m, o)) {
        logErr("mod2ConvertObj(): ERROR: mesh %s: vertices", mesh->name);
        return NULL;
    }
    if (!convertUVs(m, o) || !convertFaces(m, o, texTable) || !objBuildPackets(o, 0) || !objBuildShaderList(o)) {
        logErr("mod2ConvertObj(): ERROR: mesh %s: faces", mesh->name);
        objFree(o);
        return NULL;
    }
    if (!(g_mod2Flags & 1))
        m->uvs = NULL;                  /* the object took them */
    {   /* modern: a converted level's plants sway and are trampled (src\modern\plants.c) */
        int np = 0, nv = 0;
        const float *pl = (const float *)modMeshExtra(mesh, 0x74f1, &np);
        const float *map = (const float *)modMeshExtra(mesh, 0x74f2, &nv);
        if (pl && map && nv == o->nVerts)
            plantsAttach(o, pl, np, map, nv);
        pl = (const float *)modMeshExtra(mesh, 0x74f4, &np);    /* (the bushes' drag spots) */
        if (pl)
            plantsAttachSpots(o, pl, np);
    }
    {   /* modern: vertex frames of a mod's model (src\modern\vanim.c): this object is the template */
        int nh = 0, nf = 0;
        const unsigned *hd = (const unsigned *)modMeshExtra(mesh, 0x34f4, &nh);
        const float *fr = (const float *)modMeshExtra(mesh, 0x74f3, &nf);
        if (hd && fr && nh >= 2 && !(nh & 1) && o->nVerts > 0 && hd[0] >= 2 && nf == (int)hd[0] * o->nVerts)
            vanimAttach(o, fr, (int)hd[0], (float)hd[1] * 0.001f, hd + 2, (nh - 2) / 2);   /* (+ clips) */
    }
    if (!(g_mod2Flags & 0x100000) && !convertWeights(mesh, o)) {
        logErr("mod2ConvertObj(): ERROR: mesh %s: weights", mesh->name);
        return NULL;
    }
    g_mod2Hook(o, mesh);
    return o;
}

/* ---- instances ---- */

static R3DOBJ *s_cloneRoot;         /* 0x7228b0 */
static unsigned s_cloneShare;       /* 0x713e38 */
static int s_cloneChildren;         /* 0x713e40 */

static void *dupArray(const void *src, int n, size_t size)
{
    void *d;
    if (!src || n < 1)
        return NULL;
    if ((d = memCalloc((size_t)n, size)) != NULL)
        memcpy(d, src, (size_t)n * size);
    return d;
}

/* @ 0x44f1a0  a copy of the object under parent (param): its own vertices, faces, texture and slot lists, face
 * normals, vertex normals, vertex refs and uvs; the index pools and strips shared with the source
 * (R3DS_POOLS | R3DS_STRIPS); new packets and shader list; then its children when asked */
static int cloneObj(R3DOBJ *src, void *param)
{
    R3DOBJ *parent = (R3DOBJ *)param, *o = objCreate();
    unsigned sh = s_cloneShare;
    int i;
    if (!o)
        return 0;
    memcpy(o, src, sizeof(R3DOBJ));
    o->hw = NULL;
    o->shaders = NULL;
    o->packets = NULL;
    /* (rebuild: the face frames are not carried over; only the environment has them and it is never cloned) */
    o->frames = NULL;
    o->invFrames = NULL;
    o->localPolys = NULL;
    o->share |= (sh & (R3DS_VERTDATA | R3DS_VERTS | R3DS_FACES)) | R3DS_STRIPS | R3DS_POOLS;
    if (!(sh & (R3DS_VERTDATA | R3DS_VERTS)))
        o->verts = (float (*)[3])dupArray(src->verts, o->nVerts, 12);
    if (!(sh & R3DS_FACES))
        o->faces = (R3DFACE *)dupArray(src->faces, o->nFaces, sizeof(R3DFACE));
    o->texPool = (TEXTURE **)dupArray(src->texPool, src->nLayers, sizeof(TEXTURE *));
    o->slotPool = (int *)dupArray(src->slotPool, src->nLayers, sizeof(int));
    for (i = 0; i < src->nFaces; i++) {
        o->faces[i].tex = o->texPool + (src->faces[i].tex - src->texPool);
        o->faces[i].slot = o->slotPool + (src->faces[i].slot - src->slotPool);
    }
    o->normals = (float (*)[3])dupArray(src->normals, o->nFaces, 12);
    if (!(sh & R3DS_VERTDATA)) {
        o->vnormals = (float (*)[3])dupArray(src->vnormals, o->nVerts, 12);
        o->vcolor = (int *)dupArray(src->vcolor, o->nVerts, 4);
        o->uvs = (float (*)[2])dupArray(src->uvs, o->nUVs, 8);
    }
    vanimClone(src, o);             /* (modern: a copy of a model with vertex frames plays them) */
    o->vertW = NULL;
    o->weights = NULL;
    if (src->vertW && o->nVerts > 0) {  /* the weights: own copies, the vertices' pointers into the new records */
        if (!(o->vertW = (R3DVERTW *)dupArray(src->vertW, o->nVerts, sizeof(R3DVERTW)))) {
            memFree(o);
            return 0;
        }
        if (src->weights && !(o->weights = (R3DBONEW *)dupArray(src->weights, src->nWeights, sizeof(R3DBONEW)))) {
            memFree(o->vertW);
            memFree(o);
            return 0;
        }
        for (i = 0; i < o->nVerts; i++)
            o->vertW[i].w = o->weights + (src->vertW[i].w - src->weights);
    }
    o->child = NULL;
    o->parent = NULL;
    o->next = o->prev = o;
    if (parent)
        objAttach(parent, o);
    if (!s_cloneRoot)
        s_cloneRoot = o;
    if (!objBuildPackets(o, 0))
        logErr("objCreateInstance(): ERROR: mesh %s: packets", o->name);
    if (!objBuildShaderList(o))
        logErr("objCreateInstance(): ERROR: mesh %s: shader list", o->name);
    if (s_cloneChildren && !objForAll(src, cloneObj, o)) {
        objFree(o);
        return 0;
    }
    return 1;
}

/* @ 0x44f160  a copy of the tree (with its children when asked); share: R3DS_VERTDATA / VERTS / FACES */
R3DOBJ *objClone(R3DOBJ *src, unsigned share, int children)
{
    s_cloneRoot = NULL;
    s_cloneShare = share;
    s_cloneChildren = children;
    cloneObj(src, NULL);
    return s_cloneRoot;
}

/* @ 0x44f850  world = local (* the parent's world); a scale below 0.001 hides the object and its children (0x40) */
int objUpdateWorld(R3DOBJ *o, void *param)
{
    float sx, sy, sz;
    (void)param;
    if (!o)
        return 1;
    if (!o->parent)
        memcpy(o->world, o->local, sizeof(o->world));
    else
        mtxMul(o->local, o->parent->world, o->world);
    /* 0x407200: the rows' lengths */
    sx = sqrtf(o->world[0] * o->world[0] + o->world[1] * o->world[1] + o->world[2] * o->world[2]);
    sy = sqrtf(o->world[4] * o->world[4] + o->world[5] * o->world[5] + o->world[6] * o->world[6]);
    sz = sqrtf(o->world[8] * o->world[8] + o->world[9] * o->world[9] + o->world[10] * o->world[10]);
    if (fabsf(sx) < 0.001f || fabsf(sy) < 0.001f || fabsf(sz) < 0.001f)
        o->flags |= 0x40;
    else
        o->flags &= ~0x40u;
    if (!(o->flags & 0x40))
        objForAll(o, objUpdateWorld, NULL);
    return 1;
}

/* @ 0x4507e0  the vertex normal arrays of the tree */
int objAllocVertNormals(R3DOBJ *o, void *param)
{
    (void)param;
    if (o->vnormals)
        return 0;
    if (o->nVerts > 0 && !(o->vnormals = (float (*)[3])memCalloc((size_t)o->nVerts, 12)))
        return 0;
    return objForAll(o, objAllocVertNormals, NULL);
}

/* @ 0x4510f0  the tree's vertex normals as the sums of the face normals at the faces' corners, normalised (a sum
 * shorter than 1e-6, or of length 1 within 1e-6, stays as it is). Rebuild's guard: an object without the array
 * (0x4507e0 makes it before) is left alone */
int objSumVertNormals(R3DOBJ *o, void *param)
{
    int f, c, i;
    (void)param;
    if (o->nVerts > 0 && o->vnormals) {
        memset(o->vnormals, 0, (size_t)o->nVerts * 12);
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            const float *fn = o->normals[f];
            for (c = 0; c < fc->n; c++) {
                float *n = o->vnormals[fc->idx[c]];
                n[0] = n[0] + fn[0];
                n[1] = fn[1] + n[1];
                n[2] = fn[2] + n[2];
            }
        }
        for (i = 0; i < o->nVerts; i++) {
            float *n = o->vnormals[i];
            float len = (float)sqrt((double)n[2] * n[2] + (double)n[1] * n[1] + (double)n[0] * n[0]);
            if (len >= 1e-06f && fabs((double)len - 1.0) >= (double)1e-06f) {
                double k = 1.0 / len;
                n[0] = (float)(k * n[0]);
                n[1] = (float)(k * n[1]);
                n[2] = (float)(k * n[2]);
            }
        }
    }
    objForAllChild(o, objSumVertNormals, NULL);
    return 1;
}

/* the corners of a face in strip order (0, 1, n-1, 2, n-2, ...), the order 0x450b80 walks; returns the count */
int objStripOrder(const R3DFACE *f, int *s)
{
    int n = f->n, last = n, k, cnt = 1;
    s[0] = f->idx[0];
    for (k = 1; k <= n / 2; k++) {
        last--;
        s[cnt++] = f->idx[k];
        if (last != k)
            s[cnt++] = f->idx[last];
    }
    return cnt;
}

static void normalizeV(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l >= 1e-6f && fabsf(l - 1.0f) >= 1e-6f) {
        l = 1.0f / l;
        v[0] *= l;
        v[1] *= l;
        v[2] *= l;
    }
}

/* @ 0x450b80  the vertex normals of the tree: the normals of every face's strip triangles (every other one
 * turned) summed at their corners, then normalized */
int objCalcVertNormals(R3DOBJ *o, void *param)
{
    int i, k, s[20];
    (void)param;
    if (o->nVerts > 0 && o->vnormals) {
        float (*vn)[3] = o->vnormals, (*v)[3] = o->verts;
        memset(vn, 0, (size_t)o->nVerts * 12);
        for (i = 0; i < o->nFaces; i++) {
            int cnt = objStripOrder(&o->faces[i], s);
            float e1[3], e2[3], n[3];
            e1[0] = v[s[1]][0] - v[s[0]][0];
            e1[1] = v[s[1]][1] - v[s[0]][1];
            e1[2] = v[s[1]][2] - v[s[0]][2];
            for (k = 0; k < cnt - 2; k++) {
                e2[0] = v[s[k + 2]][0] - v[s[k + 1]][0];
                e2[1] = v[s[k + 2]][1] - v[s[k + 1]][1];
                e2[2] = v[s[k + 2]][2] - v[s[k + 1]][2];
                n[0] = e2[2] * e1[1] - e2[1] * e1[2];
                n[1] = e1[2] * e2[0] - e2[2] * e1[0];
                n[2] = e2[1] * e1[0] - e1[1] * e2[0];
                normalizeV(n);
                if (!(k & 1))
                    n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
                vn[s[k]][0] += n[0], vn[s[k]][1] += n[1], vn[s[k]][2] += n[2];
                vn[s[k + 1]][0] += n[0], vn[s[k + 1]][1] += n[1], vn[s[k + 1]][2] += n[2];
                vn[s[k + 2]][0] += n[0], vn[s[k + 2]][1] += n[1], vn[s[k + 2]][2] += n[2];
                memcpy(e1, e2, sizeof(e1));
            }
        }
        for (i = 0; i < o->nVerts; i++)
            normalizeV(vn[i]);
    }
    objForAllChild(o, objCalcVertNormals, NULL);
    return 1;
}

static int worldFaceNormals(R3DOBJ *o, void *param)
{
    float (*t)[3] = (float (*)[3])param, *m = o->world;
    int i;
    for (i = 0; i < o->nVerts; i++) {
        const float *p = o->verts[i];
        t[i][0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        t[i][1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        t[i][2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
    }
    for (i = 0; i < o->nFaces; i++) {
        const unsigned short *x = o->faces[i].idx;
        triNormal(t[x[0]], t[x[1]], t[x[2]], o->normals[i]);
    }
    objForAllChild(o, worldFaceNormals, param);
    return 1;
}

/* @ 0x452720  the face normals of the tree in world space (through the scene's temporary vertex list) */
int objWorldFaceNormals(R3DOBJ *o, float (*tmp)[3])
{
    if (!o || !tmp)
        return 1;
    return worldFaceNormals(o, tmp);
}

/* @ 0x450830  the tree's per-face frame arrays (+0x2f0, +0x2f4: 0x40 bytes a face); 0 when the object has them
 * already or there is no memory */
int objAllocFaceFrames(R3DOBJ *o, void *param)
{
    (void)param;
    if (o->frames || o->invFrames)
        return 0;
    if (o->nFaces > 0) {
        o->frames = (float (*)[16])memCalloc((size_t)o->nFaces, 0x40);
        o->invFrames = (float (*)[16])memCalloc((size_t)o->nFaces, 0x40);
        if (!o->frames || !o->invFrames)
            return 0;
    }
    return objForAll(o, objAllocFaceFrames, NULL);
}

/* @ 0x4508a0  the frame of every face of the tree: x along the first edge (scaled by 1 / length unless shorter
 * than 1e-6 or of length 1), y the face normal (+0xf4), z = x cross normal, origin the first vertex (0x408540),
 * and its inverse (0x40b1f0). World vertices: copied with flag 0x10, else through the world matrix (+0x6c). */
int objCalcFaceFrames(R3DOBJ *o, void *param)
{
    int f, k, j;
    (void)param;
    if (o->nFaces > 0 && (!o->frames || !o->invFrames))
        return 0;
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        const float *N = o->normals[f];
        float v[2][3], X[3], Z[3], l;
        for (k = 0; k < 2; k++) {       /* (the original converts every corner; the first two are used) */
            const float *w = o->verts[fc->idx[k]];
            if (o->flags & 0x10)
                memcpy(v[k], w, 12);
            else
                for (j = 0; j < 3; j++) {
                    v[k][j] = o->world[j] * w[0];
                    v[k][j] = o->world[4 + j] * w[1] + v[k][j];
                    v[k][j] = o->world[8 + j] * w[2] + v[k][j];
                    v[k][j] = o->world[12 + j] + v[k][j];
                }
        }
        X[0] = v[1][0] - v[0][0], X[1] = v[1][1] - v[0][1], X[2] = v[1][2] - v[0][2];
        l = sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
        if (l >= 1e-6f && fabsf(l - 1.0f) >= 1e-6f) {
            l = 1.0f / l;
            X[0] = l * X[0], X[1] = X[1] * l, X[2] = X[2] * l;
        }
        Z[0] = X[1] * N[2] - X[2] * N[1];
        Z[1] = X[2] * N[0] - X[0] * N[2];
        Z[2] = X[0] * N[1] - X[1] * N[0];
        mtxViewFromAxes(v[0], X, N, Z, o->frames[f]);
        mtxInverse(o->frames[f], o->invFrames[f]);
    }
    return objForAll(o, objCalcFaceFrames, NULL);
}

static int setDirty(R3DOBJ *o, void *param)    /* 0x457980 / 0x457190 */
{
    if (!o)
        return 0;
    o->flags |= R3DF_DIRTY;
    o->dirty |= *(unsigned *)param;
    return objForAllChild(o, setDirty, param);
}

/* @ 0x457960  the driver's buffers of the tree to be updated (what: their update bits) */
void objSetDirty(R3DOBJ *o, unsigned what)
{
    setDirty(o, &what);
}

typedef struct MESHIDFIND {
    int id;                         /* 0x7228cc */
    R3DOBJ *found;
} MESHIDFIND;

static int findMeshId(R3DOBJ *o, void *param)   /* 0x451560 */
{
    MESHIDFIND *f = (MESHIDFIND *)param;
    if (o->meshId == (short)f->id) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findMeshId, param);
}

/* @ 0x451520  the object of a tree converted from the mesh with this id */
R3DOBJ *objFindMeshId(R3DOBJ *root, int id)
{
    MESHIDFIND f;
    f.id = id;
    f.found = NULL;
    if (!root)
        return NULL;
    findMeshId(root, &f);
    return f.found;
}

/* @ 0x4528b0  the weights' bones of a tree: the objects of root with the bones' mesh ids */
int objBindBones(R3DOBJ *o, void *root)
{
    int i, k;
    if (!o)
        return 1;
    for (i = 0; o->vertW && i < o->nVerts; i++)
        for (k = 0; k < o->vertW[i].n; k++)
            o->vertW[i].w[k].bone = objFindMeshId((R3DOBJ *)root, o->vertW[i].w[k].ref);
    objForAll(o, objBindBones, root);
    return 1;
}

/* @ 0x44bbe0  skinning: every weighted vertex = the sum of its bone-frame places through the bones' world
 * matrices by the weights, brought back into the mesh's frame; the driver's vertex buffer is marked (0x457190,
 * 0x11). The children follow. */
int objSkin(R3DOBJ *o, void *param)
{
    if (!o)
        return 1;
    if (o->vertW) {
        float inv[16];
        int i, k, j;
        mtxInverse(o->world, inv);
        for (i = 0; i < o->nVerts; i++) {
            const R3DVERTW *vw = &o->vertW[i];
            float sum[3] = {0.0f, 0.0f, 0.0f};          /* 0x70c998 */
            if (!vw->n)
                continue;
            for (k = 0; k < vw->n; k++) {
                const R3DBONEW *w = &vw->w[k];
                const float *bm;
                float p[3];
                if (!w->bone)
                    continue;
                bm = w->bone->world;
                for (j = 0; j < 3; j++)
                    p[j] = bm[j] * w->off[0] + bm[4 + j] * w->off[1] + bm[8 + j] * w->off[2] + bm[12 + j];
                sum[0] = p[0] * w->weight + sum[0];
                sum[1] = p[1] * w->weight + sum[1];
                sum[2] = p[2] * w->weight + sum[2];
            }
            for (j = 0; j < 3; j++)
                o->verts[i][j] = inv[j] * sum[0] + inv[4 + j] * sum[1] + inv[8 + j] * sum[2] + inv[12 + j];
        }
        o->flags |= R3DF_DIRTY;                         /* 0x457190(obj, 0x11) */
        o->dirty |= 0x11;
    }
    objForAllChild(o, objSkin, param);
    return 1;
}

static int setInst(R3DOBJ *o, void *param)
{
    o->inst = (struct R3DINST *)param;
    return objForAll(o, setInst, param);
}

/* @ 0x448c80 */
int objSetInst(R3DOBJ *o, struct R3DINST *inst)
{
    if (o)
        setInst(o, inst);
    return 1;
}

/* ---- the game's part ---- */

/* @ 0x451310 / 0x4512e0  blending (1 alpha, 2 additive, 3 modulate 2x) and alpha for the object and its children */
static int setTransp(R3DOBJ *o, void *param)
{
    unsigned d = o->draw & 0xfffffed8u;
    (void)param;
    if (s_transpMode == 1)
        o->draw = d | 0x103;
    else if (s_transpMode == 2)
        o->draw = d | 0x105;
    else if (s_transpMode == 3)
        o->draw = d | 0x121;
    else
        o->draw = 0;
    o->color = (o->color & 0xffffff) | s_transpAlpha;
    objForAllChild(o, setTransp, NULL);
    return 1;
}

void objSetTransparency(R3DOBJ *o, int mode, unsigned alpha)
{
    s_transpAlpha = alpha << 24;
    s_transpMode = mode;
    setTransp(o, NULL);
}

/* @ 0x4513b0  the object's colour (+0x2fc) and draw flag 0x100 (the passes take it as TEXTUREFACTOR), then its
 * children */
static int setColor(R3DOBJ *o, void *param)
{
    o->color = (unsigned)(UINT_PTR)param;
    o->draw |= 0x100;
    return objForAllChild(o, setColor, param);
}

/* @ 0x451390  the colour of every object under root (not of root itself) */
void objSetColor(R3DOBJ *root, unsigned color)
{
    objForAllChild(root, setColor, (void *)(UINT_PTR)color);
}

/* @ 0x4df920  the cars' chrome: names with GRE1 / GRE2 and the body ENVIR_CAR_BODY(_body) get the environment map */
static void carEnvironment(MODOBJ *mesh, R3DOBJ *o)
{
    if (strstr(mesh->name, "GRE1")) {
        o->env |= 2;
        o->flags |= R3DF_ENV;
        o->draw |= 0x4000;
    }
    if (strstr(mesh->name, "GRE2")) {
        o->flags |= R3DF_ENV;
        o->env |= 3;
        o->draw |= 0x4000;
    }
    if (!strcmp(mesh->name, "ENVIR_CAR_BODY_body") || !strcmp(mesh->name, "ENVIR_CAR_BODY"))
        o->env |= 1;
    /* (the strengths come from the car's creation 0x5072a0 and every view 0x507d10: src\game\carenv.c, called by
     * racers.c) */
}

/* @ 0x48e590  g_mod2Hook: the database flags of a converted mesh */
void gmObjConverted(R3DOBJ *o, MODOBJ *mesh)
{
    unsigned f = mesh->flags10;
    if (f & 0x40000)
        o->flags |= 0x800000;
    if (f & 0x8000000)
        o->flags |= 0x1000000;
    if (f & 0x800)
        o->flags |= 2;
    if (f & 0x20000)
        o->flags |= 0x200000;
    if (f & 2)
        o->flags |= 0x1000;
    if (f & 0x40003000)
        o->color |= 0xffffff;
    if (f & 0x1000)
        objSetTransparency(o, 1, o->color >> 24);
    if (f & 0x2000)
        objSetTransparency(o, 2, o->color >> 24);
    if (f & 0x40000000)
        objSetTransparency(o, 3, o->color >> 24);
    if (!(f & 0x3000))
        o->color |= 0xff000000u;
    if ((f & 0x1000) && objVertexLit(o))    /* (modern: blended by its own vertex colours, see objVertexLit) */
        o->draw &= ~0x100u;
    if (f & 0x20000000)
        o->draw |= 0x10000;
    if (mesh->flags14 & 8)
        o->flags |= 0x400000;
    if (strstr(mesh->name, "bump") || strstr(mesh->name, "BUMP"))
        o->flags |= 0x80000000u;
    if (!strncmp(mesh->name, "PHA_", 4))
        mesh->flags14 |= 0x200000;      /* modSetUsrStateYes(mesh, 0x200000, MESH) */
    if (mesh->flags14 & 0x200000)
        o->flags |= 0x100000;
    if (mesh->flags14 & 0x20000) {
        o->flags |= R3DF_ENV;
        o->draw |= 0x4000;
    }
    carEnvironment(mesh, o);
}
