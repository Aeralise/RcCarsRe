/* The scene's prototypes and instances (0x436780 - 0x437c80, 0x448aa0 - 0x44c8a0, 0x451ed0 - 0x452880,
 * 0x48e260 - 0x48e8c0): every MODL of the database with header flag 1 (the cars) is loaded at _GM_INIT_LOAD_MOD:
 * its external model (gmfLoadModel), its textures (created like the database's, loaded at _GM_INIT_TEX_ALL), and
 * its MESH tree converted into a tree of render objects (the first mesh the root, a "Dummy-scale" node under it
 * holding the rest). An instance (0x452300) is a copy of a prototype's tree with its own matrix, update bits and
 * bounding volumes.
 * The sequences (ASEQ / ANIM / SPLN) become the prototype's sequence table here (0x436780, 0x437bb0, 0x436600); an
 * instance plays them through src\r3d\seq.c, called by instUpdate before the world matrices and the skinning.
 * The sound channels: 0x483830 (src\sound\sound.c); a level's SCRI objects: the map loader's step SCRIPTS
 * (src\core\gmscript.c). Not rebuilt yet: the constraints (CNST: only marked, p->hasConstr), and the instances'
 * bounding / collision volumes (0x4490c0 beyond the default one, the per-sequence ones 0x44ab80 /
 * 0x44b030), which come with the culling of the draw path.
 * Interim in the start values of an instance (0x436b10 / 0x448860): the INST's script (0x437910, scrpConvert) is
 * not converted (NULL).
 * Modern (RcCarsRe.ini [Fixes] HideConstr, default 1): an untextured environment mesh named CONSTR* without the
 * CONSTR flag is hidden like the flagged ones (convertEnvChild); 0 = the original's code. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "mod.h"
#include "r3dobj.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nfootik.h"
#endif
#include "r3dscene.h"
#include "collmath.h"
#include "collide.h"

static void instVolsWorld(R3DINST *i);     /* (below: 0x449e30) */

/* rebuild only (the modern ShotsHitObjects): the instance's volumes moved to its place now (0x449e30's steps) */
void instVolsUpdate(R3DINST *i)
{
    instVolsWorld(i);
}
#include "modern.h"
#include "placeholder.h"

int gmDbTexture(MODOBJ *o, int msg, void *param);       /* 0x48e430 (gmdb.c) */
void mtxTranslate(float *m, float x, float y, float z, int mode);  /* 0x40c880 */
void mtxApply(float *m, const float *op, int mode);                 /* 0x40c940 */
void mtxRotY(float *m, float deg, int mode);                       /* 0x40cab0 */
void mtxScale(float *m, float x, float y, float z, int mode);      /* 0x40c9a0 */
void mtxMul(const float *a, const float *b, float *out);           /* 0x40c7f0 */
void mtxFromPosDirXZ(const float *pos, const float *dir, float *out);  /* 0x408690 */
int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz,
               float *out);                                        /* 0x4089b0 */

R3DSCENE *g_scene;                  /* 0x148fc48 */
int (*g_sceneSoundHook)(void *obj, int what);   /* 0x710f24 */

int soundLoadProtoChannels(R3DPROTO *proto, MODOBJ *model);     /* 0x483830 (src\sound\sound.c) */
static TEXTURE **s_texTable;        /* 0x70f0a4 the model's GLTX textures by id */
static int s_nTex;                  /* 0x70f098 */
static int s_maxVerts;              /* 0x7228d8 */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};    /* 0x55e940 */

/* @ 0x451ed0  (_GM_INIT_GMSCENE) */
R3DSCENE *sceneCreate(void)
{
    R3DSCENE *s = (R3DSCENE *)memCalloc(1, sizeof(R3DSCENE));
    if (!s)
        return NULL;
    if (!(s->protos = (R3DPROTO *)memCalloc(R3D_PROTOS, sizeof(R3DPROTO)))) {
        memFree(s);
        return NULL;
    }
    if (!(s->instances = (R3DINST *)memCalloc(R3D_INSTANCES, sizeof(R3DINST)))) {
        memFree(s->protos);
        memFree(s);
        return NULL;
    }
    s->nInstances = 0;
    return s;
}

/* @ 0x448aa0  a prototype's tree and data (the sequences, constraints and script come with their kinds) */
static void protoFree(R3DPROTO *p)
{
    int i, k, c;
    objFree(p->root);
    p->root = NULL;
    for (i = 0; p->seq && i < p->nSeq; i++) {       /* the sequences' node tracks and their spline copies */
        R3DSEQ *q = &p->seq[i];
        for (k = 0; q->nodes && k < q->nNodes; k++) {
            for (c = 0; c < 9; c++)
                splFree(q->nodes[k].channel[c]);
            splFree(q->nodes[k].visibility);
        }
        memFree(q->nodes);
    }
    memFree(p->seq);
    p->seq = NULL;
    p->nSeq = 0;
    memFree(p->vol);                    /* 0x4490a0 */
    p->vol = NULL;
    memFree(p->seqVol);
    p->seqVol = NULL;
}

/* @ 0x451f50 */
void sceneDestroy(R3DSCENE *s)
{
    int i;
    if (!s)
        return;
    for (i = 0; i < R3D_INSTANCES; i++)
        if (s->instances[i].magic)
            instDestroy(s, &s->instances[i]);
    for (i = 0; i < R3D_PROTOS; i++)
        if (s->protos[i].magic) {       /* 0x4521b0 */
            if (g_sceneSoundHook)
                g_sceneSoundHook(&s->protos[i], 1);
            protoFree(&s->protos[i]);
            s->protos[i].magic = 0;
        }
    memFree(s->instances);
    memFree(s->protos);
    memFree(s->tmp);
    memFree(s);
}

static void sceneFreeEnv(R3DSCENE *s);

/* @ 0x451fe0  the map's part of the scene when a map is unloaded: every instance without the keep flag
 * (0x4520b0; 0x1000000) and the static environment (+0, +8: 0x44ee20; the grids +0x2c .. +0x34, 0x452c80, come
 * with the collision); the prototypes stay. */
void sceneClear(R3DSCENE *s)
{
    int i;
    if (!s)
        return;
    for (i = 0; i < R3D_INSTANCES; i++)
        if (s->instances[i].magic && !(s->instances[i].flags & 0x1000000))
            instDestroy(s, &s->instances[i]);
    sceneFreeEnv(s);
}

#ifdef RC_NATIVE_RENDER
/* native renderer (rebuild only): the static environment alone, as sceneClear lets it go (the 3D menu's level world) */
void sceneClearEnv(R3DSCENE *s)
{
    if (s)
        sceneFreeEnv(s);
}

#endif
/* @ 0x4520f0 */
R3DPROTO *sceneFindProto(R3DSCENE *s, const char *name)
{
    int i;
    if (!s || !name)
        return NULL;
    for (i = 0; i < R3D_PROTOS; i++)
        if (s->protos[i].magic && !_stricmp(s->protos[i].name, name))
            return &s->protos[i];
    return NULL;
}

/* @ 0x452180 / 0x452140  a free prototype entry */
static R3DPROTO *protoCreate(R3DSCENE *s)
{
    int i;
    for (i = 0; i < R3D_PROTOS; i++)
        if (!s->protos[i].magic) {
            memset(&s->protos[i], 0, sizeof(R3DPROTO));
            s->protos[i].magic = MOD_FOURCC('A', 'P', 'R', 'O');
            if (g_sceneSoundHook)
                g_sceneSoundHook(&s->protos[i], 0);
            return &s->protos[i];
        }
    return NULL;
}

/* @ 0x4379e0 modLoadLevelTextures  the textures of the model's GLTX objects by id */
static int loadLevelTextures(MODOBJ *model)
{
    int i;
    s_nTex = modGetNObjects(model, MOD_GLTX);
    if (!s_nTex) {
        s_texTable = NULL;
        return 1;
    }
    if (!(s_texTable = (TEXTURE **)memCalloc(sizeof(TEXTURE *) + 4, (size_t)s_nTex))) {
        logErr("Not enough mermory to create temporary texture list");
        return 0;
    }
    for (i = 0; i < s_nTex; i++) {
        MODOBJ *g = modFindID(model, i, MOD_GLTX | 0xc0000000u);
        TEXTURE *t;
        if (!g) {
            logErr("FATAL: texture ID list error");
            memFree(s_texTable);
            s_texTable = NULL;
            return 0;
        }
        t = s_texTable[i] = texFind(g->name);
        if (!t) {
            logLevel(5, "Warning: Can't add texture to list: %s\n", g->name);
            continue;
        }
        ((MODGLTX *)g)->tex = t;
        if (g->flags10 & 4)
            t->state |= 1;
        if (g->flags10 & 8)
            t->state |= 2;
        if (g->flags10 & 0x1000)
            t->state |= 0x10;
        if (g->flags10 & 0x80000)
            t->state |= 0x400;
    }
    return 1;
}

typedef struct CONVCTX {            /* the context of 0x437bb0 */
    R3DOBJ *parent;
    MODOBJ *mesh;
    MODOBJ *model;
    R3DPROTO *proto;
    int nSeq;
    int seq;
} CONVCTX;

static MODASEQ *s_convAseq;         /* 0x70f094 the ASEQ of the ANIM being converted */

/* @ 0x436600 mod2MakeSpline  a SPLN of an ANIM into the node's track: a copy of the spline with every key's time
 * moved back by one frame (1 / fps of the sequence), in the slot of its channel */
static int makeSpline(MODSPLN *spln, MODASEQ *aseq, SEQNODE *rec)
{
    SPLINE *s;
    int slot, k;
    switch ((unsigned)spln->n88) {
    case 0x54524e58: slot = 0; break;       /* 'TRNX' */
    case 0x54524e59: slot = 1; break;
    case 0x54524e5a: slot = 2; break;
    case 0x524f5458: slot = 3; break;       /* 'ROTX' */
    case 0x524f5459: slot = 4; break;
    case 0x524f545a: slot = 5; break;
    case 0x53434c58: slot = 6; break;       /* 'SCLX' */
    case 0x53434c59: slot = 7; break;
    case 0x53434c5a: slot = 8; break;
    case 0x4e4f4456:                        /* 'VDON' */
    case 0x54524556:                        /* 'VERT' */
        if (spln->spline->type != 0x111)
            logMsg("Visibility spline: type error");
        slot = 9;
        break;
    default:
        logErr("mod2MakeSpline(): unknown spline");
        return 0;
    }
    if (!(s = splCopy(spln->spline))) {
        logErr("mod2MakeSpline(): not enough memory");
        return 0;
    }
    for (k = 0; k < s->count; k++) {
        float *t = (float *)((char *)s->keys + (size_t)s->keySize * k + 4);
        *t = (float)(*t - 1.0 / (double)(float)aseq->fps);
    }
    if (slot < 9) {
        splFree(rec->channel[slot]);        /* (rebuild only: a second spline of a channel would leak) */
        rec->channel[slot] = s;
        rec->flags &= ~2u;
    } else {
        splFree(rec->visibility);
        rec->visibility = s;
    }
    return 1;
}

/* the track of a mesh id in a sequence of the prototype being converted (NULL: outside the tables; the original
 * indexes unchecked) */
static SEQNODE *convTrack(R3DPROTO *p, int seq, int node)
{
    if (seq < 0 || seq >= p->nSeq || !p->seq[seq].nodes || node < 0 || node >= p->seq[seq].nNodes)
        return NULL;
    return &p->seq[seq].nodes[node];
}

/* @ 0x437bb0  a MESH becomes a render object under the current one (the first: the root with "Dummy-scale") and
 * its transform the rest of its track in every sequence; an ANIM under it is the track's rest in the sequence of
 * its id, the ANIM's SPLN children the track's channels */
static int convertChild(MODOBJ *o, int msg, void *param)
{
    CONVCTX *ctx = (CONVCTX *)param, sub = *ctx;
    (void)msg;
    sub.parent = NULL;
    sub.mesh = NULL;
    if (o->cls == MOD_ANIM) {
        if (!(g_mod2Flags & 0x20000)) {
            MODANIM *a = (MODANIM *)o;
            SEQNODE *rec = convTrack(ctx->proto, o->id, o->parent ? o->parent->id : -1);
            if (!rec) {
                logErr("FATAL: MOD_SEQUENCE ID error");
                return 0;
            }
            memcpy(rec->rest, a->trs, sizeof(rec->rest));
            mtxFromTRS(a->trs[0], a->trs[1], a->trs[2], a->trs[3], a->trs[4], a->trs[5], a->trs[6], a->trs[7],
                       a->trs[8], rec->matrix);
            s_convAseq = (MODASEQ *)modFindID(ctx->model, o->id, MOD_ASEQ | 0xc0000000u);
            if (!s_convAseq) {
                logErr("FATAL: MOD_SEQUENCE ID error");
                return 0;
            }
            if ((o->flags10 & 1) || (s_convAseq->h.flags10 & 1))
                rec->flags |= 1;
            sub.seq = o->id;
            rec->flags |= 2;
            return modForAllChild(o, convertChild, &sub) != 0;
        }
    } else if (o->cls == MOD_SPLN) {
        if (!(g_mod2Flags & 0x20000)) {
            MODOBJ *anim = o->parent;
            SEQNODE *rec = convTrack(ctx->proto, ctx->seq, anim && anim->parent ? anim->parent->id : -1);
            if (!rec || !s_convAseq || !makeSpline((MODSPLN *)o, s_convAseq, rec)) {
                logErr("Can't create spline");
                return 0;
            }
            return 1;
        }
    }
    if (o->cls == MOD_MESH) {
        MODMESH *mm = (MODMESH *)o;
        R3DOBJ *obj, *node;
        int q;
        sub.mesh = o;
        if (!(obj = mod2ConvertObj(o, s_texTable)))
            return 0;
        if (!ctx->parent) {
            ctx->proto->root = obj;
            if (!(node = objCreate()))
                return 0;
            node->id = -1;
            node->meshId = -1;
            strcpy(node->name, "Dummy-scale");
            node->flags |= 0x20;
            objAttach(obj, node);
        } else {
            objAttach(ctx->parent, obj);
            node = obj;
        }
        sub.parent = node;
        for (q = 0; q < ctx->nSeq; q++) {
            SEQNODE *rec = convTrack(ctx->proto, q, o->id);
            if (!rec)
                continue;
            rec->rest[0] = mm->trs.pos[0], rec->rest[1] = mm->trs.pos[1], rec->rest[2] = mm->trs.pos[2];
            rec->rest[3] = mm->trs.rot[0], rec->rest[4] = mm->trs.rot[1], rec->rest[5] = mm->trs.rot[2];
            rec->rest[6] = mm->trs.scale[0], rec->rest[7] = mm->trs.scale[1], rec->rest[8] = mm->trs.scale[2];
            memcpy(rec->matrix, mm->trs.ltm, sizeof(rec->matrix));
        }
    }
    return modForAllChild(o, convertChild, &sub);
}

/* the sequence table's part of 0x436780: a record per ASEQ (by id), each with a track per MESH of the model */
static int convertSequences(MODOBJ *model, R3DPROTO *p)
{
    int n = modGetNObjects(model, MOD_ASEQ), id;
    p->nSeq = 0;
    p->seq = NULL;
    if (n <= 0)
        return 1;
    if (!(p->seq = (R3DSEQ *)memCalloc((size_t)n, sizeof(R3DSEQ)))) {
        logErr("Not enough memory to create sequences list");
        return 0;
    }
    p->nSeq = (short)n;
    for (id = 0; id < n; id++) {
        MODASEQ *a = (MODASEQ *)modFindID(model, id, MOD_ASEQ | 0xc0000000u);
        R3DSEQ *q = &p->seq[id];
        if (!a) {
            logErr("FATAL: sequence ID synchronization");
            return 0;
        }
        strncpy(q->name, a->h.name, 0x1f);
        q->speed = a->speed;
        q->type = 0;
        q->rangeStart = 0.0f;
        q->length = (float)a->frames / (float)a->fps;
        q->rangeEnd = q->length;
        if (a->h.flags10 & 2)
            q->type = 1;
        else if (a->h.flags10 & 4)
            q->type = 2;
        if (q->type) {
            q->rangeStart = (float)(a->rangeStart - 1) / (float)a->fps;
            q->rangeEnd = (float)a->rangeEnd / (float)a->fps;
        }
        q->nNodes = (short)modGetNObjects(model, MOD_MESH);
        if (!(q->nodes = (SEQNODE *)memCalloc((size_t)(q->nNodes > 0 ? q->nNodes : 1), sizeof(SEQNODE)))) {
            logErr("Not enough memory to create sequence nodes");
            return 0;
        }
        logLevel(5, "mod2ConvertProto: %s: sequence %i \"%s\" %.3f s, speed %.3f, type %i, %i nodes\n", model->name,
                 id, q->name, q->length, q->speed, q->type, q->nNodes);
    }
    return 1;
}

static int maxVerts(R3DOBJ *o, void *param)     /* 0x4517f0 */
{
    (void)param;
    if (s_maxVerts < o->nVerts)
        s_maxVerts = o->nVerts;
    return objForAll(o, maxVerts, NULL);
}

/* @ 0x449e70  one volume around the whole tree */
static void defaultVolume(R3DPROTO *p)
{
    p->nVol = 1;
    p->vol = (R3DVOL *)memCalloc(1, sizeof(R3DVOL));
    if (p->vol) {
        p->volScale = 1.0f;
        p->vol->obj = p->root;
        p->vol->type = 1;
        p->vol->size = -1.0f;
    }
}

/* @ 0x436780  the model's prototype in the scene (an existing one of the same name is returned) */
R3DPROTO *mod2ConvertProto(MODOBJ *model, R3DSCENE *s, unsigned flags)
{
    MODMODL *m = (MODMODL *)model;
    R3DPROTO *p;
    CONVCTX ctx;
    int n;
    if (!(model->flags10 & 2)) {
        logErr("Prototype %s has no MOD_MOD_STX flag", model->name);
        return NULL;
    }
    if ((p = sceneFindProto(s, model->name)) != NULL)
        return p;
    if (!(p = protoCreate(s))) {
        logErr("Not enough memory to create prototype");
        return NULL;
    }
    p->model = model;
    p->flags |= flags;
    p->n54 = (short)m->n148;
    p->f58 = m->f14c;
    p->nSeq = 0;
    p->seq = NULL;
    if (!(g_mod2Flags & 0x20000) && !convertSequences(model, p))
        return NULL;
    if (!loadLevelTextures(model))
        return NULL;
    strncpy(p->name, model->name, 0x1f);
    p->name[0x1f] = 0;
    strncpy(p->name2, m->db[0] ? m->db : model->name, 0x1f);
    p->name2[0x1f] = 0;
    memset(&ctx, 0, sizeof(ctx));
    ctx.model = model;
    ctx.proto = p;
    ctx.nSeq = p->nSeq;
    ctx.seq = -1;
    s_convAseq = NULL;
    modForAllChild(model, convertChild, &ctx);
    memFree(s_texTable);
    s_texTable = NULL;
    s_maxVerts = 0;                     /* 0x4512c0: the scene's temporary vertex list */
    if (p->root)
        maxVerts(p->root, NULL);
    if (s->tmpCount < s_maxVerts) {
        s->tmpCount = s_maxVerts;
        if (!(s->tmp = (float (*)[3])memRealloc(s->tmp, (size_t)s_maxVerts * 12))) {
            logErr("Can't allocate temporary vertex list");
            return NULL;
        }
    }
    if (!modFindID(model, 0, MOD_CNST | 0xc0000000u)) {    /* 0x436c00 */
        p->flags |= 0x40;
        p->nVol = 0;
        p->radius = -1.0f;
    } else {
        logLevel(2, "mod2ConvertProto: %s: the constraints come with their kind\n", model->name);
        p->hasConstr = 1;               /* (rebuild: the instance pass of ShotsHitObjects takes these, collinst.c) */
        p->flags |= 0x40;
        p->nVol = 0;
        p->radius = -1.0f;
    }
    n = modGetNObjects(model, MOD_ASEQ);
    if (!(p->seqVol = memCalloc(n ? (size_t)n : 1, sizeof(R3DVOL)))) {
        logErr("Not enough memory");
        return NULL;
    }
    p->volDone = 0;
    if (!p->nVol)                       /* 0x449060 */
        defaultVolume(p);
    if (!p->vol) {
        logErr("FATAL: can't initialize BVol");
        return NULL;
    }
    p->script = NULL;                   /* 0x437910: the model's script needs the text parser */
    return p;
}

/* ---- the level's static environment ---- */

static R3DSCENE *s_envScene;        /* 0x70f0a0 */

/* (rebuild only, for HideConstr) no face of the MESH has a texture layer */
static int meshHasNoLayers(MODOBJ *o)
{
    MODMESH *m = (MODMESH *)o;
    int f;
    if (m->nFaces < 1)
        return 0;
    for (f = 0; f < m->nFaces; f++)
        if (m->faces[f].nLayers)
            return 0;
    return 1;
}

/* @ 0x437b20  a MESH (not under a DYNM folder) becomes a render object: the first top-level one the scene's
 * environment root, the others under their parent; every one in the scene's table by its mesh id */
static int convertEnvChild(MODOBJ *o, int msg, void *param)
{
    R3DOBJ *parent = (R3DOBJ *)param, *obj = NULL;
    (void)msg;
    if (o->cls == MOD_DYNM)
        return 1;
    if (o->cls == MOD_MESH) {
        if (!(obj = mod2ConvertObj(o, s_texTable)))
            return 0;
        if (g_modern.hideConstr && !(obj->flags & 2) && !strncmp(o->name, "CONSTR", 6) && meshHasNoLayers(o)) {
            /* modern, not in the original: a data slip of the level (beach_1 `CONSTR_1224`, flags 0x120060: NC
             * instead of CONSTR) would be drawn as a white box; hidden like the meshes with the CONSTR flag (0x800
             * -> flag 2 in 0x48e590). Its flag 0x200000 stays, so it does not collide either way. */
            obj->flags |= 2;
            logLevel(5, "mod2ConvertEnv: %s: untextured CONSTR mesh without the CONSTR flag hidden (HideConstr)\n",
                     o->name);
        }
        if (obj->meshId >= 0 && obj->meshId < s_envScene->nMeshes)
            s_envScene->meshes[obj->meshId] = obj;
        if (parent) {
            objAttach(parent, obj);
            return modForAllChild(o, convertEnvChild, obj);
        }
        s_envScene->env = obj;
    }
    return modForAllChild(o, convertEnvChild, obj);
}

static int orFlags(R3DOBJ *o, void *param)     /* 0x4516d0 */
{
    o->flags |= *(unsigned *)param;
    objForAllChild(o, orFlags, param);
    return 1;
}

/* @ 0x4516b0  flags set on an object and its whole tree */
void objOrFlags(R3DOBJ *o, unsigned flags)
{
    if (o)
        orFlags(o, &flags);
}

static int clearFlags(R3DOBJ *o, void *param)  /* 0x451720 */
{
    o->flags &= ~*(unsigned *)param;
    objForAllChild(o, clearFlags, param);
    return 1;
}

/* @ 0x451700  flags cleared on an object and its whole tree */
void objClearFlags(R3DOBJ *o, unsigned flags)
{
    if (o)
        clearFlags(o, &flags);
}

/* @ 0x437160  the level model's static environment into the scene: its MESH objects (frozen into world
 * coordinates) become the environment tree (+0) and the mesh table (+8), the temporary vertex list grows to the
 * largest object, the tree gets flag 0x10 and (game flag 0x800000) its world face normals and the collision's
 * per-face frames (0x450830 / 0x4508a0). Interim: the per-face collision info (0x4373a0 / 0x4375a0) is only read
 * as the grid's face bits (collBuildGrid); the visibility grid (0x436db0) is skipped by the game's
 * flag 0x100 anyway. */
int mod2ConvertEnv(MODOBJ *model, R3DSCENE *s)
{
    static const unsigned flag10 = 0x10;
    MODOBJ *meshes;
    if (!(model->flags10 & 1)) {
        logErr("Environment %s has no MOD_MOD_STX flag", model->name);
        return 0;
    }
    meshes = modFindID(model, 0, MOD_MESH | 0x80000000u);
    s->nMeshes = (short)modGetNObjects(model, MOD_MESH);
    s->nMeshes2 = (short)modGetNObjects(meshes, MOD_MESH);
    strncpy(s->name, model->name, sizeof(s->name) - 1);
    s->name[sizeof(s->name) - 1] = 0;
    if (!(s->meshes = (R3DOBJ **)memCalloc((size_t)(s->nMeshes > 0 ? s->nMeshes : 1), sizeof(R3DOBJ *)))) {
        logErr("Not enough memory to create static objects list");
        return 0;
    }
    if (!(g_mod2Flags & 0x10) && !collBuildGrid(s, model))   /* 0x436ec0 */
        return 0;
    if (!loadLevelTextures(model))
        return 0;
    modpTRSCalcLTM(model);
    modpMeshFreezeLTM(meshes);
    s_envScene = s;
    if (!modForAllChild(model, convertEnvChild, NULL)) {
        logErr("Can't generate static objects tree");
        memFree(s_texTable);
        s_texTable = NULL;
        return 0;
    }
    memFree(s_texTable);
    s_texTable = NULL;
    if (s->env) {
        s_maxVerts = 0;                 /* 0x4512c0 */
        maxVerts(s->env, NULL);
        if (s->tmpCount < s_maxVerts) {
            s->tmpCount = s_maxVerts;
            if (!(s->tmp = (float (*)[3])memRealloc(s->tmp, (size_t)s_maxVerts * 12))) {
                logErr("Can't allocate temporary vertex list");
                return 0;
            }
        }
        orFlags(s->env, (void *)&flag10);
        if (g_mod2Flags & 0x800000) {
            objWorldFaceNormals(s->env, s->tmp);
            objAllocFaceFrames(s->env, NULL);       /* 0x450830 */
            objCalcFaceFrames(s->env, NULL);        /* 0x4508a0 */
        }
    }
    collEnvReady(s);                    /* (rebuild only: what the collision's mesh filter 0x453580 removes) */
    logLevel(5, "mod2ConvertEnv: %s: %i meshes\n", model->name, s->nMeshes);
    return 1;
}

/* GLOA PREPARE_ENV (0x48cfbd): the environment's world matrices (0x44f850); its face planes (0x4504b0) are the
 * collision's */
void scenePrepareEnv(R3DSCENE *s)
{
    if (s && s->env)
        objUpdateWorld(s->env, NULL);
}

/* the environment's part of 0x451fe0: the tree (0x44ee20) and the mesh table */
static void sceneFreeEnv(R3DSCENE *s)
{
#ifdef RC_NATIVE_RENDER
    {   /* (native renderer, [Nature] Grass / Foliage: what they made for these meshes, src/native/nveg.c) */
        extern void nvegLevelGone(const struct R3DOBJ *env);
        extern void nrainLevelGone(const struct R3DOBJ *env);
        extern void nwinLevelGone(const struct R3DOBJ *env);
        extern void ngbLevelGone(void);
        extern void natmoLevelGone(void);
        nvegLevelGone(s->env);
        natmoLevelGone();           /* ([Nature] Sky: the dome's directions, src/native/natmo.c) */
        ngbLevelGone();             /* ([Surfaces] GroundBlend, src/native/ngndblend.c) */
        nwinLevelGone(s->env);     /* ([Lighting] LampLights: the lit windows, src/native/nwin.c) */
        nrainLevelGone(s->env);     /* ([Weather] Rain3D / CarWater, src/native/nrain.c) */
    }
#endif
    objFree(s->env);
    s->env = NULL;
    collFreeGrid(s);
    memFree(s->meshes);
    s->meshes = NULL;
    s->nMeshes = s->nMeshes2 = 0;
}

/* @ 0x48e260 gmfLoadModel  the MODL of the database (or the first startup model), unfolded, its external model */
MODOBJ *gmLoadModel(MODOBJ *root, const char *name)
{
    MODOBJ *m = name ? modFindName(root, name, MOD_MODL | 0x800000u, 0) : modpModFind1stModel(root, 0x800001);
    TIOHANDLE *prev;
    if (!m)                             /* (rebuild only, modern added cars: a model of a mod's own database) */
        return name ? modLoadExtraModel(name) : NULL;
    if (m->flags & MODF_FOLDED) {
        prev = tioGetHandle();
        tioSetHandle(m->tio);
        if (!modbUnfoldImage(m)) {
            tioSetHandle(prev);
            return NULL;
        }
        tioSetHandle(prev);
    }
    return modLoadExtModel(m);
}

static int s_protoMissing;          /* rebuild only: the last gmLoadProto failed because the model is nowhere */

/* @ 0x48e710  a prototype by name (gmfFindProtoName) */
R3DPROTO *gmLoadProto(MODOBJ *root, R3DSCENE *s, const char *name)
{
    unsigned base[2] = {0, 0}, f, flags = 0;
    MODOBJ *m;
    R3DPROTO *p;
    s_protoMissing = 0;
    logLevel(8, "gmfFindProtoName(): protoName %s\n", name);
    if ((p = sceneFindProto(s, name)) != NULL) {
        logLevel(8, "gmfFindProtoName(): found entry\n");
        return p;
    }
    if (phTestMissing(name) || !(m = gmLoadModel(root, name))) {    /* (rebuild only: the test aid RCCARSRE_MISSING) */
        logLevel(8, "gmfFindProtoName(): gmfLoadModel failed\n");
        s_protoMissing = 1;
        return NULL;
    }
    modpMeshSetTexPtr(m, 3);
    modpMeshSetWeightRef(m);            /* 0x432910 */
    modpTRSCalcLTM(m);
    modForAllChild(m, gmDbTexture, base);
    logLevel(8, "gmfFindProtoName(): mod2ConvertProto\n");
    f = m->flags14;
    if (f & 8)
        flags = 0x40;
    if (f & 0x10)
        flags |= 0x20000;
    if (f & 4)
        flags |= 0x200;
    if (f & 0x20)
        flags |= 0x400000;
    if (f & 0x40)
        flags |= 0x400;
    if (f & 0x100)
        flags |= 0x2000;
    if (!(p = mod2ConvertProto(m, s, flags | 4)))
        return NULL;
    /* 0x457170 / 0x457180 bracket it with the driver's lock procedure (0x7dcefc) */
    objSetDirty(p->root, 0xffffffffu);
    logLevel(8, "gmfFindProtoName(): gmsnLoadSndChannels\n");
    if (!soundLoadProtoChannels(p, m))  /* 0x483830 (the original ignores the result; rebuild only: the log) */
        logLevel(5, "gmfFindProtoName(): %s: a sound channel template is used twice or can't be copied\n", name);
    logLevel(8, "gmfFindProtoName(): success\n");
    return p;
}

/* rebuild only: the widest horizontal extent of a prototype's tree (its objects' boxes through their local
 * matrices); 0 without objects */
static void treeWidth(const R3DOBJ *o, const float *parent, float *box, int *any)
{
    const R3DOBJ *c;
    float m[16];
    int k;
    if (!o)
        return;
    if (parent)
        mtxMul(o->local, parent, m);
    else
        memcpy(m, o->local, sizeof(m));
    if (o->nFaces > 0)
        for (k = 0; k < 8; k++) {
            float x = o->bbox[k & 1 ? 3 : 0], y = o->bbox[k & 2 ? 4 : 1], z = o->bbox[k & 4 ? 5 : 2];
            float p[3];
            int j;
            for (j = 0; j < 3; j++)
                p[j] = x * m[j] + y * m[4 + j] + z * m[8 + j] + m[12 + j];
            if (!*any) {
                memcpy(box, p, 12);
                memcpy(box + 3, p, 12);
                *any = 1;
            }
            for (j = 0; j < 3; j++) {
                if (p[j] < box[j])
                    box[j] = p[j];
                if (p[j] > box[3 + j])
                    box[3 + j] = p[j];
            }
        }
    if ((c = o->child) != NULL)     /* (the children are a ring) */
        do {
            treeWidth(c, m, box, any);
            c = c->next;
        } while (c && c != o->child);
}

/* rebuild only (src\modern\placeholder.c): the prototype of a model that exists nowhere: a root named like the
 * model, its "Dummy-scale" node (the instance's scale, the cockpit arrow's scale) and under it the red "ERROR"
 * object, as wide as the reference prototype when there is one (else 1). Marked as a placeholder. */
static R3DPROTO *placeholderProto(MODOBJ *dbRoot, R3DSCENE *s, const char *name, const R3DPROTO *ref)
{
    float box[6], width = 1.0f;
    int any = 0;
    R3DOBJ *root, *node, *mesh;
    R3DPROTO *p;
    /* the database's MODL of that name when only its model is missing (its external file): its class name (+0x88,
     * mod2ConvertProto's name2), so LOAD_INST still leaves a car's INST to the race */
    MODMODL *modl = (MODMODL *)modFindName(dbRoot, name, MOD_MODL | 0x800000u, 0);
    if (modl && (modl->h.flags & MODF_FOLDED)) {    /* (unfolded from the database's image, as gmLoadModel does) */
        TIOHANDLE *prev = tioGetHandle();
        tioSetHandle(modl->h.tio);
        if (!modbUnfoldImage(&modl->h))
            modl = NULL;
        tioSetHandle(prev);
    }
    if (ref && ref->root) {
        treeWidth(ref->root, NULL, box, &any);
        if (any && box[3] - box[0] > 0.01f)
            width = box[3] - box[0];
        if (any && box[5] - box[2] > width)
            width = box[5] - box[2];
    }
    if (!(mesh = phModelObject(width)))
        return NULL;
    root = objCreate();
    node = objCreate();
    if (!root || !node || !(p = protoCreate(s))) {
        objFree(mesh);
        objFree(node);
        objFree(root);
        return NULL;
    }
    strncpy(root->name, name, 0x3f);
    root->name[0x3f] = 0;
    root->meshId = -1;
    memcpy(root->bbox, mesh->bbox, sizeof(root->bbox));
    node->id = -1;
    node->meshId = -1;
    strcpy(node->name, "Dummy-scale");
    node->flags |= 0x20;
    objAttach(root, node);
    objAttach(node, mesh);
    p->root = root;
    p->flags = 0x44;                /* (mod2ConvertProto's 4 and "no constraints") */
    strncpy(p->name, name, 0x1f);
    p->name[0x1f] = 0;
    strncpy(p->name2, modl && modl->db[0] ? modl->db : name, 0x1f);
    p->name2[0x1f] = 0;
    p->radius = -1.0f;
    p->seqVol = memCalloc(1, sizeof(R3DVOL));
    defaultVolume(p);
    if (s->tmpCount < mesh->nVerts) {
        s->tmpCount = mesh->nVerts;
        if (!(s->tmp = (float (*)[3])memRealloc(s->tmp, (size_t)mesh->nVerts * 12)))
            s->tmpCount = 0;
    }
    objSetDirty(p->root, 0xffffffffu);
    phMarkProto(p);
    logMsg("model %s not found, placeholder used (%.2f wide)", name, (double)width);
    logLevel(5, "placeholder %s: database MODL %s, class name %s\n", name, modl ? "found" : "not found", p->name2);
    return p;
}

/* rebuild only (src\modern\placeholder.c): gmLoadProto, and when the model exists nowhere (in neither the mods nor
 * the game's data, or the test aid RCCARSRE_MISSING names it) the placeholder prototype of that name; ref (may be
 * NULL) gives its width. A model that is there but fails to convert fails as in the original. */
R3DPROTO *gmLoadProtoPh(MODOBJ *root, R3DSCENE *s, const char *name, const R3DPROTO *ref)
{
    R3DPROTO *p = gmLoadProto(root, s, name);
    if (p || !s_protoMissing || !phOn() || !s || !name || !*name)
        return p;
    return placeholderProto(root, s, name, ref);
}

static int loadModels(MODOBJ *o, int msg, void *param)  /* 0x48e550 */
{
    (void)msg;
    if (o->cls == MOD_MODL && (o->flags14 & 1))
        gmLoadProto(NULL, g_scene, o->name);
    return modForAllChild(o, loadModels, param);
}

/* _GM_INIT_LOAD_MOD: the startup models of the database */
int gmLoadModels(void)
{
    return modForAllChild(modGetDBRoot(), loadModels, NULL);
}

/* ---- instances ---- */

/* @ 0x452270  a free entry (the used count grows to it) */
static R3DINST *instFind(R3DSCENE *s)
{
    int i;
    for (i = 0; i < R3D_INSTANCES; i++)
        if (!s->instances[i].magic) {
            if (s->nInstances < i + 1)
                s->nInstances = i + 1;
            return &s->instances[i];
        }
    return NULL;
}

/* @ 0x4522c0  the newest of the scene's list */
static void instLink(R3DSCENE *s, R3DINST *i)
{
    i->newer = NULL;
    i->older = s->list;
    if (s->list)
        s->list->newer = i;
    s->list = i;
}

/* @ 0x4524b0 */
static void instUnlink(R3DSCENE *s, R3DINST *i)
{
    if (!i->newer) {
        s->list = i->older;
        if (i->older)
            i->older->newer = NULL;
    } else {
        i->newer->older = i->older;
        if (i->older)
            i->older->newer = i->newer;
    }
}

/* @ 0x452540  the first instance of the scene's list (newest first, 0x452520) with the name (+0x14, any case) */
R3DINST *instFindName(R3DSCENE *s, const char *name)
{
    R3DINST *i;
    if (!s)                             /* (rebuild: the original reads the scene without a check) */
        return NULL;
    for (i = s->list; i; i = i->older)
        if (!_stricmp(i->name, name))
            return i;
    return NULL;
}

/* @ 0x452200 */
static R3DINST *instAlloc(R3DSCENE *s)
{
    R3DINST *i = instFind(s);
    if (!i)
        return NULL;
    memset(i, 0, sizeof(R3DINST));
    i->magic = MOD_FOURCC('S', 'N', 'I', 'A');
    memcpy(i->matrix, s_ident, sizeof(s_ident));
    i->scene = s;
    i->range = 2000000.0f;
    instMark(i, 0x104);
    instLink(s, i);
    return i;
}

/* @ 0x448cb0  the update bits for a change: 1 / 2 the volumes' objects, 4 the matrices, 8 / 0x10 the bounds, 0x20
 * / 0x80 the volumes, 0x40, 0x100 the instance matrix, 0x200 (bits 0x40000 / 0x80000 of the flags: the volumes
 * are the tree's own) */
void instMark(R3DINST *i, unsigned what)
{
    unsigned u = 0, f = i->flags;
    if (what & 1)
        u = (f & 0x40000) ? 0x21 : 1;
    if (what & 2)
        u |= (f & 0x40000) ? 0xa2 : 2;
    if (what & 4) {
        u |= 7;
        if (!(f & 0x80000))
            u = 0xa7;
    }
    if (what & 8) {
        u |= 0xf;
        if (!(f & 0x80000))
            u = 0xaf;
    }
    if (what & 0x10)
        u |= (f & 0x80000) ? 0x10 : 0xb0;
    if (what & 0x100)
        u |= 0x3e7;
    if (what & 0x20)
        u |= 0xa0;
    if (what & 0x80)
        u |= 0x80;
    if (what & 0x40)
        u |= 0x40;
    if (what & 0x200)
        u |= 0x200;
    i->update |= u;
}

/* @ 0x44bbb0  the world matrices when asked for, then the weighted meshes' vertices from their bones (0x44bbe0) */
void instBounds(R3DINST *i)
{
    if (!i->root)
        return;
    if (i->update & 4) {
        objUpdateWorld(i->root, NULL);
        i->update &= ~4u;
#ifdef RC_NATIVE_RENDER
        nfootIk(i);         /* (native renderer, [Nature] FootIk: the feet on the ground) */
#endif
    }
    objSkin(i->root, i);
}

/* @ 0x4487d0 */
void instSetBoundsCB(R3DINST *i, int (*cb)(R3DINST *, void *), void *data)
{
    i->boundsCB = cb;
    i->boundsData = data;
}

/* @ 0x44c8e0  the instance's matrix set (mode 0) or multiplied (0x40c940), also into the root's local one */
void instSetMatrix(R3DINST *i, const float *m, int mode)
{
    mtxApply(i->matrix, m, mode);
    if (i->root)
        memcpy(i->root->local, i->matrix, sizeof(i->matrix));
    instMark(i, 0x144);
}

/* @ 0x448d50  what the update bits ask for, of what is wanted: 0x100 the matrix into the root's local one, 4 the
 * world matrices, 1 the world face normals (the volumes' parts come with them) */
void instUpdate(R3DINST *i, unsigned what)
{
    unsigned want = 0;
    int vols = 0, world = 0, faces = 0, wn = 0, bnd = 0;
    if (what & 1)
        want = 0x1d, faces = 1;
    if (what & 2)
        want |= 0x1e, wn = 1;
    if (what & 4)
        want |= 0x1c;
    world = (what & 7) != 0;
    if (what & 8)
        want |= 0x18;
    if (what & 0x10)
        want |= 0x10;
    if (what & 0x20) {
        if (i->flags & 0x40000) {
            want |= 0x3e;
            world = 1;
            wn = 1;
        }
        vols = 1;
        if (!(i->flags & 0x80000)) {
            want |= 0x1c;
            world = 1;
        }
    }
    if (what & 0x80) {
        if (i->flags & 0x40000) {
            want |= 0x9e;
            wn = 1;
            world = 1;
        }
        bnd = 1;
        if (!(i->flags & 0x80000)) {
            want |= 0x1c;
            world = 1;
        }
    }
    if (i->update & 0x100) {
        if (i->root)
            memcpy(i->root->local, i->matrix, sizeof(i->matrix));
        i->update &= ~0x100u;
    }
    if ((want & 0x18) && (i->update & 0x18)) {
        if (i->boundsCB)
            i->boundsCB(i, i->boundsData);
        else {
            instEvalSeq(i);                             /* 0x44b9a0: the sequence's pose into the local matrices */
            instBounds(i);
        }
        i->update &= ~0x18u;
    }
    if (world && (i->update & 4)) {
        objUpdateWorld(i->root, NULL);
        i->update &= ~4u;
#ifdef RC_NATIVE_RENDER
        if (nfootIk(i))
            objSkin(i->root, i);
#endif
    }
    if (wn && (i->update & 2))
        i->update &= ~2u;               /* 0x452860 / 0x44f920 come with the volumes */
    if (faces && (i->update & 1)) {
        objWorldFaceNormals(i->root, i->scene ? i->scene->tmp : NULL);
        i->update &= ~1u;
    }
    if (vols && (i->update & 0x20)) {
        instVolsWorld(i);               /* 0x449e30 */
        i->update &= ~0xa0u;
    }
    if (bnd && (i->update & 0x80)) {
        instVolsWorld(i);               /* 0x449c50 (type 1: the same steps as 0x449e30) */
        i->update &= ~0x80u;
    }
    if ((what & 0x40) && (i->update & 0x40))
        i->update &= ~0x40u;            /* 0x448f20 */
    if ((what & 0x200) && (i->update & 0x200))
        i->update &= ~0x200u;           /* 0x44b290 */
}

/* @ 0x452880  how far it is drawn */
static void instSetRange(R3DINST *i)
{
    i->range = i->radius > 0.0f ? 5000.0f : 2000000.0f;
}

/* ---- the instances' bounding volumes (0x449500 .. 0x44a250; the shots' instance pass, src\phys\collinst.c) ---- */

/* (rebuild only, interim for 0x44f920 / 0x452860: the rebuild's objects keep the mesh file's box) the world box of
 * an object and its children: its own vertices by its world matrix (already world with flag 0x10), an axis of no
 * extent 0.01, the non-empty children's boxes (flags 0x41 skipped) merged in; 1 when not empty */
static int objTreeWorldBox(const R3DOBJ *o, float *box)
{
    float cb[6];
    int empty = 1, i, k, n = o->nVerts;
    const R3DOBJ *ch;
    memcpy(box, o->bbox, sizeof(cb));
    if (o->nVerts && o->nFaces && o->verts && n > 0) {
        for (i = 0; i < n; i++) {
            const float *v = o->verts[i];
            float p[3];
            if (o->flags & 0x10)
                p[0] = v[0], p[1] = v[1], p[2] = v[2];
            else
                for (k = 0; k < 3; k++)
                    p[k] = o->world[k] * v[0] + o->world[4 + k] * v[1] + o->world[8 + k] * v[2] + o->world[12 + k];
            for (k = 0; k < 3; k++) {
                if (i == 0 || p[k] < box[k])
                    box[k] = p[k];
                if (i == 0 || p[k] > box[3 + k])
                    box[3 + k] = p[k];
            }
        }
        empty = 0;
    }
    for (k = 0; k < 3; k++)
        if (fabsf(box[3 + k] - box[k]) < 1e-06f)
            box[3 + k] = box[k] + 0.01f;
    for (ch = o->child; ch; ch = ch->next == o->child ? NULL : ch->next) {
        if ((ch->flags & 0x41) || !objTreeWorldBox(ch, cb))
            continue;
        if (empty) {
            memcpy(box, cb, sizeof(cb));
            empty = 0;
            continue;
        }
        for (k = 0; k < 3; k++) {
            if (cb[k] < box[k])
                box[k] = cb[k];
            if (cb[3 + k] > box[3 + k])
                box[3 + k] = cb[3 + k];
        }
    }
    return !empty;
}

/* @ 0x451600  the object of the tree with that name (+0x18), NULL none */
static R3DOBJ *objFindName(R3DOBJ *o, const char *name)
{
    R3DOBJ *ch, *r;
    if (!o)
        return NULL;
    if (!strcmp(o->name, name))
        return o;
    for (ch = o->child; ch; ch = ch->next == o->child ? NULL : ch->next)
        if ((r = objFindName(ch, name)) != NULL)
            return r;
    return NULL;
}

/* @ 0x449c90 (type 1: 0x44a0b0, then 0x449500)  a volume set up: the object's world box (+0x210) scaled about its
 * centre (min = c + (min - c) s, max = c - (min - c) s), kept less the object's place (0x44e610, 0x413180), its
 * sphere. Interim: the other types (2 0x44a210, 3, 4 0x449ec0, 5) are not set up; they get only 0x449500's part. */
void instVolSetup(R3DINST *i, R3DVOL *v, float scale)
{
    float box[6], c[3], d[3], p[3];
    (void)i;
    if (v->type == 1 && v->obj) {
        objTreeWorldBox(v->obj, box);
        c[0] = (box[0] + box[3]) * 0.5f;
        c[1] = (box[4] + box[1]) * 0.5f;
        c[2] = (box[5] + box[2]) * 0.5f;
        d[0] = (box[0] - c[0]) * scale;
        d[1] = (box[1] - c[1]) * scale;
        d[2] = (box[2] - c[2]) * scale;
        v->box[0] = c[0] + d[0];
        v->box[1] = d[1] + c[1];
        v->box[2] = d[2] + c[2];
        v->box[3] = c[0] - d[0];
        v->box[4] = c[1] - d[1];
        v->box[5] = c[2] - d[2];
        mtxGetPos(v->obj->world, p);
        boxLessPoint(p, v->box, v->local);
    }
    if (v->type == 1)                   /* 0x449500 */
        volBoxSphere(v->box, v->centre, &v->size);
}

/* @ 0x449e30 -> 0x449d60 (type 1: 0x44a1a0, then 0x449700)  the volumes in the world: a box at the object's place
 * (0x449fc0: the instance's place without an object) plus its kept box; the sphere's centre. Volumes of a hidden
 * object (flag 1) are left. Interim: the other types as in instVolSetup. */
static void instVolsWorld(R3DINST *i)
{
    int k;
    for (k = 0; k < i->nVol; k++) {
        R3DVOL *v = &i->vol[k];
        float p[3];
        if (v->obj && (v->obj->flags & 1))
            continue;
        if (v->type != 1)
            continue;
        if (!v->obj)
            mtxGetPos(i->matrix, p);
        else {                          /* (0x44a030's offset of a child's frame is not rebuilt: an object other
                                         * than the root only comes with the constraints' volumes) */
            mtxGetPos(v->obj->world, p);
        }
        v->box[0] = p[0] + v->local[0];
        v->box[1] = p[1] + v->local[1];
        v->box[2] = p[2] + v->local[2];
        v->box[3] = p[0] + v->local[3];
        v->box[4] = p[1] + v->local[4];
        v->box[5] = p[2] + v->local[5];
        v->centre[0] = (float)(((double)v->box[0] + v->box[3]) * 0.5);  /* 0x449700 */
        v->centre[1] = (float)(((double)v->box[4] + v->box[1]) * 0.5);
        v->centre[2] = (float)(((double)v->box[5] + v->box[2]) * 0.5);
    }
}

/* @ 0x4490c0  the instance's volumes; without its own tree a small default one (the rest comes with the culling) */
static int instInitVolumes(R3DINST *i, R3DPROTO *p)
{
    if (!i->root) {
        if (!(i->flags & 0x40)) {
            i->nVol = 1;
            if (!(i->vol = (R3DVOL *)memCalloc(1, sizeof(R3DVOL))))
                return 0;
            i->volScale = 1.0f;
            i->vol->type = 4;
            i->vol->size = 0.1f;
        }
        return 1;
    }
    instUpdate(i, 6);
    i->nVol = p->nVol;
    if (!(i->vol = (R3DVOL *)memCalloc((size_t)(p->nVol > 0 ? p->nVol : 1), sizeof(R3DVOL))))
        return 1;
    i->volScale = p->volScale;
    {   /* each volume: the prototype's type, the instance's object of the same name (0x451600), set up (0x449c90);
         * a radius of the prototype's (> 0) scaled; then the sphere unless it encloses the volume (0x449950).
         * Interim: the prototypes have only the default volume (0x449e70: a box around the tree; the constraints'
         * volumes CNST are not converted), so only type 1 is set up; 0x449950 is left out (the default's radius is
         * never > 0, so the original's test always fails and 0x449500 runs) */
        int k;
        for (k = 0; k < i->nVol; k++) {
            R3DVOL *v = &i->vol[k];
            v->type = p->vol[k].type;
            v->obj = p->vol[k].obj ? objFindName(i->root, p->vol[k].obj->name) : NULL;
            instVolSetup(i, v, i->volScale);
            if (0.0f < p->vol[k].size)
                v->size = p->vol[k].size * i->scale;
        }
        if (i->nVol == 1 && i->vol->obj == i->root && i->vol->type != 5) {
            i->vol->obj = NULL;
            i->flags |= 0x80000;
        }
    }
    if (i->radius < 0.0f) {
        float dx = i->root->bbox[3] - i->root->bbox[0], dy = i->root->bbox[4] - i->root->bbox[1],
              dz = i->root->bbox[5] - i->root->bbox[2];
        instUpdate(i, 2);
        i->radius = sqrtf(dx * dx + dy * dy + dz * dz) * 0.5f;
    }
    i->radius *= i->volScale;
    return 1;
}

/* @ 0x436b10  the start values of an INST object: without TRS flag 1 (+0x8c; every INST has it, 0x4284c0) the
 * matrix of its position and angles, else its position, direction and the up axis; its uniform scale, its script and
 * its name. Interim: the script (0x437910: the INST's SCRI child through scrpConvert) is NULL. The original copies
 * the name (up to 0x40 bytes) unbounded into the 0x24-byte field; here it is cut at 0x23 characters. */
int modInstToStart(MODOBJ *inst, INSTSTART *out)
{
    MODINST *in = (MODINST *)inst;
    memset(out, 0, sizeof(*out));
    out->seq = -1;
    if (!(in->trs.unk8c & 1)) {
        out->flags |= 2;
        mtxFromTRS(in->trs.pos[0], in->trs.pos[1], in->trs.pos[2], in->trs.rot[0], in->trs.rot[1], in->trs.rot[2],
                   1.0f, 1.0f, 1.0f, out->matrix);
    } else {
        modpTRSGetPosDir(inst, out->pos, out->dir);
        out->up[2] = 0.0f;
        out->up[0] = 0.0f;
        out->up[1] = 1.0f;
    }
    out->scale = in->trs.scale[0];
    out->script = NULL;                 /* 0x437910(inst, inst + 0x134) */
    strncpy(out->name, inst->name, sizeof(out->name) - 1);
    out->inst = inst;
    return 1;
}

/* @ 0x448860  the start values into a new instance: its matrix (0x44c8e0, or 0x44c960 from position, direction
 * and up), its scale (into the "Dummy-scale" node under the root, or that node's whole matrix with flag 1), its
 * script and its name; the start sequence (-1 for the level's INST objects, 0x436b10): 0x44b370(inst, seq, arg0),
 * or with flag 4 0x44b570(inst, seq, arg1, arg2, arg0 - arg1). */
static void instApplyStart(R3DINST *i, const INSTSTART *d)
{
    R3DOBJ *node;
    if (!d)
        return;
    if (!(d->flags & 2)) {              /* 0x44c960 */
        mtxFromAxes(d->pos, NULL, d->up, d->dir, i->matrix);
        instMark(i, 0x144);
    } else {
        instSetMatrix(i, d->matrix, 0);
    }
    if (!(d->flags & 4))
        instSetSeq(i, d->seq, d->seqArg[0]);
    else
        instSetSeqRange(i, d->seq, d->seqArg[1], d->seqArg[2], d->seqArg[0] - d->seqArg[1]);
    i->scale = d->scale;
    i->script = d->script;
    node = i->root ? i->root->child : NULL;
    if (!(d->flags & 1)) {
        if (node && (node->flags & 0x20))
            mtxScale(node->local, i->scale, i->scale, i->scale, 2);
    } else if (node) {
        memcpy(node->local, d->scaleLocal, sizeof(node->local));
    }
    instMark(i, 0x100);
    if (d->name[0]) {
        strncpy(i->name, d->name, 0x1f);
        i->name[0x1f] = 0;
    }
}

/* @ 0x452300  an instance of the prototype (init: the start values of 0x448860, NULL for none) */
R3DINST *instCreate(R3DSCENE *s, R3DPROTO *p, const void *init)
{
    R3DINST *i;
    if (!s || !p || !(i = instAlloc(s)))
        return NULL;
    if (p->root) {
        if (!(i->root = objClone(p->root, 0, 1))) {
            instDestroy(s, i);
            return NULL;
        }
        objBindBones(i->root, i->root); /* 0x4528b0: the copy's bones are its own objects */
    }
    i->flags = p->flags;
    strncpy(i->name, p->name, 0x1f);
    i->name[0x1f] = 0;
    strncpy(i->name2, p->name2, 0x1f);
    i->name2[0x1f] = 0;
    i->nSeq = p->nSeq;
    i->seq = p->seq;
    i->proto = p;
    if (i->root)
        i->root->flags |= 0x20;
    instApplyStart(i, (const INSTSTART *)init);     /* 0x448860 */
    instMark(i, 4);
    i->radius = p->radius;
    if (!instInitVolumes(i, p)) {
        instDestroy(s, i);
        return NULL;
    }
    instSetRange(i);
    objSetInst(i->root, i);
    if (g_sceneSoundHook)               /* 0x4523f6 */
        g_sceneSoundHook(i, 2);
    return i;
}

/* @ 0x452430 */
void instDestroy(R3DSCENE *s, R3DINST *i)
{
    if (!i)
        return;
    if (g_sceneSoundHook)               /* 0x45243a */
        g_sceneSoundHook(i, 3);
    objFree(i->root);                   /* 0x448b80 */
    i->root = NULL;
    memFree(i->vol);                    /* 0x4494a0 */
    i->vol = NULL;
    memFree(i->seqState);
    i->seqState = NULL;
    instUnlink(s, i);
    i->magic = 0;
    while (s->nInstances > 0 && !s->instances[s->nInstances - 1].magic)
        s->nInstances--;
}

/* @ 0x44c8a0 */
void instTranslate(R3DINST *i, float x, float y, float z, int mode)
{
    mtxTranslate(i->matrix, x, y, z, mode);
    instMark(i, 0x144);
}

/* @ 0x44c870 */
void instRotY(R3DINST *i, float deg, int mode)
{
    mtxRotY(i->matrix, deg, mode);
    instMark(i, 0x144);
}

/* @ 0x44c930  the instance's matrix from a position and a direction (0x408690: upright, the z axis along the
 * direction's x / z part) */
void instSetPosDir(R3DINST *i, const float *pos, const float *dir)
{
    mtxFromPosDirXZ(pos, dir, i->matrix);
    instMark(i, 0x144);
}
