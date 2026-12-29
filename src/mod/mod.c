/* The scene database library (0x424480 - 0x43c720), see mod.h: the kind registry, objects and their trees, user
 * keys, searching, loading .sb files through tio (header, entries, folded images, external files) and the kinds
 * rebuilt so far (DESC, FOLD, GLTX, MODL, SPLN, ASEQ, ANIM ...). The other kinds read their chunks with the interim procedure
 * skipChunks, which steps over them, until their own procedures are rebuilt. */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tio.h"
#include "mod.h"
#include "geom.h"
#include "volume.h"

int boxHasPoint(const float *p, const float *box);                  /* 0x410a80 (src\math\collmath.c) */
int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz, float *out);
void mtxMul(const float *a, const float *b, float *out);

#define MOD_KINDS 40

static MODKIND s_kinds[MOD_KINDS];  /* 0x70fbf8 */
static int s_nKinds;                /* 0x70fbec */
static int s_initCount;             /* 0x70fbf0 */
static MODOBJ *s_root;              /* 0x70fbe8 */
static MODHOOK *s_hook;             /* 0x710c38 */
static char s_buf[0x400];           /* 0x57d8c0 */
static unsigned s_findFlags;        /* 0x70fbdc */
static unsigned s_findCls;          /* 0x70fbe0 */
static int s_findDepth;             /* 0x70fbe4 */
static char s_descScene[0x40];      /* 0x70f00c */
static char s_extPaths[10][0x100];  /* 0x70f0ac */
static char s_extFound[0x104];      /* 0x70fab4 */
static int s_imageMode;             /* 0x70faac load external files as images (folded) */
static int (*s_progress)(MODOBJ *obj, int msg, int pos);   /* 0x57dd38 */

typedef struct EXTFILE {            /* 0x20c bytes, 0x70fab0 */
    char name[0x100];
    char path[0x100];
    MODOBJ *root;                   /* +0x200 */
    TIOHANDLE *tio;                 /* +0x204 kept open for an image */
    int unk208;
} EXTFILE;
static EXTFILE *s_ext;              /* 0x70fab0 */
static int s_nExt;                  /* 0x70f0a8 */

static int unregistered(MODOBJ *o, int msg, void *param)    /* 0x43c2b0 the procedure of a removed kind */
{
    (void)o;
    (void)msg;
    (void)param;
    return 0;
}

/* ---- kinds ---- */

/* @ 0x43be70 */
int modRegisterType(unsigned cls, unsigned flags, int size, MODPROC proc, const char *name)
{
    int i;
    for (i = 0; i < s_nKinds; i++)
        if (s_kinds[i].cls == cls) {
            if (s_kinds[i].proc != unregistered)
                return 0;
            break;
        }
    if (i == MOD_KINDS)
        return 0;
    memset(&s_kinds[i], 0, sizeof(s_kinds[i]));
    s_kinds[i].cls = cls;
    s_kinds[i].flags = flags;
    s_kinds[i].size = size;
    s_kinds[i].proc = proc;
    lstrcpynA(s_kinds[i].name, name, sizeof(s_kinds[i].name));
    if (i == s_nKinds)
        s_nKinds++;
    if (!proc(NULL, MODM_REGISTER, &s_kinds[i])) {
        s_nKinds--;
        return 0;
    }
    return 1;
}

/* @ 0x43bf60 */
void modUnRegisterType(unsigned cls)
{
    MODKIND *k = modFindKind(cls);
    if (k) {
        k->proc(NULL, MODM_UNREGISTER, k);
        k->proc = unregistered;
    }
}

/* @ 0x43bfe0 / 0x43c030 */
MODKIND *modFindKind(unsigned cls)
{
    int i;
    for (i = 0; i < s_nKinds; i++)
        if (s_kinds[i].cls == cls)
            return s_kinds[i].proc == unregistered ? NULL : &s_kinds[i];
    return NULL;
}

/* @ 0x43c080  the i-th registered kind */
MODKIND *modGetKind(int i)
{
    int k;
    for (k = 0; k < s_nKinds; k++)
        if (s_kinds[k].proc != unregistered && i-- == 0)
            return &s_kinds[k];
    return NULL;
}

/* @ 0x43c0c0  a procedure called instead of the kind's (it calls the kind's itself); '0000': every kind */
void modLinkUserFunc(unsigned cls, MODPROC proc)
{
    int i;
    MODKIND *k;
    if (cls == MOD_ANY) {
        for (i = 0; i < s_nKinds; i++)
            s_kinds[i].userProc = proc;
    } else if ((k = modFindKind(cls)) != NULL) {
        k->userProc = proc;
    }
}

/* @ 0x43c180  the object's hook, the kind's hook, the global hook, then the kind's (or the user's) procedure */
int modCallCBFunc(MODKIND *kind, MODOBJ *obj, int msg, void *param)
{
    if (!kind) {
        if (!obj || !(kind = obj->kind))
            return 0;
    }
    if (obj && obj->hook)
        obj->hook->proc(obj, msg, param, obj->hook);
    if (kind->hook)
        kind->hook->proc(obj, msg, param, kind->hook);
    if (s_hook)
        s_hook->proc(obj, msg, param, s_hook);
    if (kind->userProc)
        return kind->userProc(obj, msg, param);
    return kind->proc(obj, msg, param);
}

/* ---- objects ---- */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

/* @ 0x439520 */
MODOBJ *modCreate(unsigned cls)
{
    MODKIND *k = modFindKind(cls);
    MODOBJ *o;
    if (!k)
        return NULL;
    o = (MODOBJ *)memCalloc((size_t)(k->size + k->appSize), 1);
    if (!o)
        return NULL;
    o->cls = cls;
    o->flags = 1;
    o->next = o->prev = o;
    o->kind = k;
    o->appSize = k->appSize;
    if (k->flags & MODK_HIERARCHY)
        o->flags = 9;
    if (k->flags & MODK_TRS) {
        MODTRS *t = (MODTRS *)(o + 1);
        t->magic = MOD_TRSKINDS;
        t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
        memcpy(t->world, s_ident, sizeof(s_ident));
        memcpy(t->ltm, s_ident, sizeof(s_ident));
    }
    if (!modCallCBFunc(k, o, MODM_CREATE, NULL)) {
        memFree(o);
        return NULL;
    }
    return o;
}

/* @ 0x439cd0  the children (first theirs), then the object's own data and keys */
static int destroyTree(MODOBJ *o, int msg, void *param)
{
    MODOBJ *c, *n;
    MODHOOK *h, *hn;
    int i;
    (void)msg;
    (void)param;
    modForAllChild(o, destroyTree, NULL);
    if ((c = o->child) != NULL)
        do {
            n = c->next;
            memFree(c);
            c = n;
        } while (c != o->child);
    o->child = NULL;
    modCallCBFunc(NULL, o, MODM_DESTROY, NULL);
    if (o->keys) {
        for (i = 0; i < o->nKeys; i++)
            memFree(o->keys[i].value);
        memFree(o->keys);
    }
    for (h = o->hook; h; h = hn) {
        hn = h->next;
        memFree(h);
    }
    return 1;
}

/* @ 0x439600 */
void modDestroy(MODOBJ *o)
{
    if (!o)
        return;
    if (o->parent)
        modDetach(o);
    destroyTree(o, MODM_CHILD, NULL);
    memFree(o);
}

/* @ 0x439630 */
void modEmpty(MODOBJ *o)
{
    if (o)
        modCallCBFunc(NULL, o, MODM_EMPTY, NULL);
}

/* @ 0x4399d0  the kind may take the name (MODM_SETNAME), else it is copied */
void modSetName(MODOBJ *o, const char *name)
{
    if (o && !modCallCBFunc(NULL, o, MODM_SETNAME, (void *)name)) {
        strncpy(o->name, name, 0x3f);
        o->name[0x3f] = 0;
    }
}

/* @ 0x439650  the header, the transform, the keys and (through the kind) the data of src */
int modCopy(MODOBJ *dst, const MODOBJ *src)
{
    int i;
    if (!dst || !src || dst->cls != src->cls)
        return 0;
    modCallCBFunc(NULL, dst, MODM_EMPTY, NULL);
    dst->id = src->id;
    dst->unk08 = src->unk08;
    dst->flags = src->flags;
    dst->flags10 = src->flags10;
    dst->flags14 = src->flags14;
    if (!(src->flags & MODF_NAMED)) {
        modSetName(dst, src->name);
    } else {
        strcpy(dst->name, src->name);
        modCallCBFunc(NULL, dst, MODM_NAMED, NULL);
    }
    dst->filePos = src->filePos;
    dst->id80 = src->id80;
    if (src->kind->flags & MODK_TRS)
        memcpy(dst + 1, src + 1, sizeof(MODTRS));
    if (dst->keys) {
        memFree(dst->keys);
        dst->keys = NULL;
    }
    dst->nKeys = src->nKeys;
    if (src->nKeys) {
        dst->keys = (MODKEY *)memCalloc((size_t)src->nKeys, sizeof(MODKEY));
        if (!dst->keys)
            return 0;
        for (i = 0; i < src->nKeys; i++) {
            strcpy(dst->keys[i].key, src->keys[i].key);
            if (src->keys[i].value && !(dst->keys[i].value = memStrdup(src->keys[i].value)))
                return 0;
        }
    }
    return modCallCBFunc(NULL, dst, MODM_COPY, (void *)src) != 0;
}

/* @ 0x439800  a copy of the object alone: the header as it is (no parent, no children, no hook), the kind's
 * MODM_CREATE, the transform, the keys and the kind's MODM_COPY */
MODOBJ *modDuplicate(const MODOBJ *src)
{
    MODOBJ *o;
    int i;
    if (!src)
        return NULL;
    o = (MODOBJ *)memCalloc((size_t)(src->kind->size + src->kind->appSize), 1);
    if (!o)
        return NULL;
    memcpy(o, src, sizeof(MODOBJ));
    o->child = NULL;
    o->parent = NULL;
    o->next = o->prev = o;
    o->hook = NULL;
    o->keys = NULL;
    if (!modCallCBFunc(o->kind, o, MODM_CREATE, NULL)) {
        memFree(o);
        return NULL;
    }
    if (src->kind->flags & MODK_TRS)
        memcpy(o + 1, src + 1, sizeof(MODTRS));
    o->nKeys = src->nKeys;
    if (src->nKeys) {
        o->keys = (MODKEY *)memCalloc((size_t)src->nKeys, sizeof(MODKEY));
        if (!o->keys)
            return NULL;
        for (i = 0; i < src->nKeys; i++) {
            strcpy(o->keys[i].key, src->keys[i].key);
            if (src->keys[i].value && !(o->keys[i].value = memStrdup(src->keys[i].value)))
                return NULL;
        }
    }
    if (!modCallCBFunc(o->kind, o, MODM_COPY, (void *)src)) {
        modDestroy(o);
        return NULL;
    }
    return o;
}

static int duplicateInto(MODOBJ *o, int msg, void *param)   /* 0x439da0 */
{
    MODOBJ **top = (MODOBJ **)param, *copy = modDuplicate(o);
    (void)msg;
    if (!copy)
        return 0;
    if (!*top)
        *top = copy;
    else
        modAttach(copy, *top);
    return modForAllChild(o, duplicateInto, &copy);
}

/* @ 0x439990  a copy of the object with its whole tree (0x439da0); it has no parent */
MODOBJ *modDuplicateTree(MODOBJ *src)
{
    MODOBJ *top = NULL;
    if (!src)
        return NULL;
    if (!duplicateInto(src, 5, &top)) {
        modDestroy(top);
        return NULL;
    }
    return top;
}

static int setParent(MODOBJ *o, int msg, void *param)   /* 0x439d80 */
{
    (void)msg;
    o->parent = (MODOBJ *)param;
    return 1;
}

/* @ 0x439a10  as the last child */
void modAttach(MODOBJ *o, MODOBJ *parent)
{
    MODOBJ *first, *last, *olast;
    if (!o || !parent)
        return;
    first = parent->child;
    if (!first) {
        parent->child = o;
    } else {
        last = first->prev;
        olast = o->prev;
        first->prev = olast;
        olast->next = first;
        o->prev = last;
        last->next = o;
    }
    modForAllChild(parent, setParent, parent);
}

/* @ 0x439b20 */
void modDetach(MODOBJ *o)
{
    MODOBJ *p;
    if (!o || !(p = o->parent))
        return;
    if (o->next == o) {
        p->child = NULL;
    } else {
        o->next->prev = o->prev;
        o->prev->next = o->next;
        if (p->child == o)
            p->child = o->next;
    }
    o->parent = NULL;
    o->prev = o->next = o;
}

/* @ 0x439ad0  the children of from move to to (those with flag 4 are destroyed) */
void modReattach(MODOBJ *from, MODOBJ *to)
{
    MODOBJ *c;
    if (!from || !to)
        return;
    while ((c = from->child) != NULL) {
        modDetach(c);
        if (c->flags & 4)
            modDestroy(c);
        else
            modAttach(c, to);
    }
}

/* ---- keys ---- */

static int keyIndex(const char *key, int n, const MODKEY *keys)    /* 0x43b950 */
{
    int i;
    if (!key)
        return -1;
    for (i = 0; i < n; i++)
        if (!_stricmp(keys[i].key, key))
            return i;
    return -1;
}

/* @ 0x43b470 */
int modAddKey(MODOBJ *o, const char *key, const char *value)
{
    MODKEY *k;
    int i;
    if (!o || !key)
        return 0;
    i = keyIndex(key, o->nKeys, o->keys);
    if (i == -1) {
        MODKEY *ks = (MODKEY *)memRealloc(o->keys, (size_t)(o->nKeys + 1) * sizeof(MODKEY));
        if (!ks)
            return 0;
        o->keys = ks;
        k = &ks[o->nKeys++];
        memset(k, 0, sizeof(*k));
        lstrcpynA(k->key, key, sizeof(k->key));
    } else {
        k = &o->keys[i];
        if (k->value) {
            memFree(k->value);
            k->value = NULL;
        }
    }
    if (value)
        return (k->value = memStrdup(value)) != NULL;
    return 1;
}

/* @ 0x43b600 */
const char *modFindKey(const MODOBJ *o, const char *key, int *found)
{
    int i;
    if (found)
        *found = 0;
    if (!o || !key || (i = keyIndex(key, o->nKeys, o->keys)) == -1)
        return NULL;
    if (found)
        *found = 1;
    return o->keys[i].value;
}

/* @ 0x43b300  chunk 0x0604: nKeys entries 0x0a05 {0x4806 key, 0x4807 value} */
static int readKeys(MODOBJ *o, const TIOCHUNK *list)
{
    TIOHANDLE *h = tioGetHandle();
    TIOCHUNK e, c;
    int n = 0;
    while (tiohbTell(h) < (int)list->end) {
        tiohbReadChunk(h, &e);
        if (e.tag == 0x0a05) {
            n++;
            if (n > o->nKeys)
                tioError("Too many 0x%08X entries (expected %i)", 0xa05, o->nKeys);
            while (tiohbTell(h) < (int)e.end) {
                tiohbReadChunk(h, &c);
                if (c.tag == 0x4806) {
                    tiohbReadString(h, o->keys[n - 1].key, 0x40);
                } else if (c.tag == 0x4807) {
                    int len = (int)c.end - tiohbTell(h) + 1;
                    o->keys[n - 1].value = (char *)memCalloc(1, (size_t)len);
                    if (o->keys[n - 1].value)
                        tiohbReadString(h, o->keys[n - 1].value, len);
                    else
                        tioError(NULL);
                } else {
                    modWrongChunk(o, &e, 0);
                }
            }
        } else {
            modWrongChunk(o, &e, 0);
        }
        if (tiohbTell(h) >= (int)list->end)
            break;
    }
    return 1;
}

/* ---- searching ---- */

/* @ 0x439b80  the class to look for (bytes with bit 7: flags); returns the previous setting */
unsigned modFindObjStart(unsigned cls)
{
    unsigned prev = s_findFlags | s_findCls;
    s_findFlags = cls & 0x80808080u;
    s_findCls = cls & 0x7f7f7f7fu;
    s_findDepth = 0;
    return prev;
}

typedef struct FINDARG {            /* the param of modFindObj: a procedure and its data */
    MODPROC proc;
    void *data;
} FINDARG;

/* @ 0x439bc0  proc for the objects of the class in the tree (flag 0x80000000: one level, 0x80: no descent into
 * other classes, 0x8000: only kinds with flag 4) */
int modFindObj(MODOBJ *o, int msg, void *param)
{
    FINDARG *a = (FINDARG *)param;
    int r, match;
    (void)msg;
    if (!o)
        return 0;
    if ((s_findFlags & 0x80000000u) && s_findDepth > 1)
        return 1;
    if (s_findCls == MOD_TRSKINDS)
        match = (o->kind->flags & MODK_TRS) != 0;
    else
        match = s_findCls == MOD_ANY || s_findCls == o->cls;
    if (match && (s_findFlags & 0x8000) && !(o->kind->flags & MODK_4))
        match = 0;
    if (!match) {
        if (s_findFlags & 0x80)
            return 1;
        s_findDepth++;
        r = modForAllChild(o, modFindObj, param);
        s_findDepth--;
        return r;
    }
    s_findDepth++;
    r = a->proc(o, MODM_CHILD, a);
    s_findDepth--;
    return r != 0;
}

typedef struct NAMEFIND {           /* FINDARG and the search */
    MODPROC proc;
    struct NAMEFIND *self;
    MODOBJ *found;                  /* +0x08 */
    const char *name;               /* +0x0c */
    unsigned mode;                  /* +0x10 1 case, 2 prefix, 4 contains, 8 none, 0x10 the same pointer */
    int id;
} NAMEFIND;

static int matchName(MODOBJ *o, int msg, void *param)  /* 0x439120 */
{
    NAMEFIND *f = ((FINDARG *)param)->data;
    char a[0x40], b[0x40];
    int hit;
    (void)msg;
    if ((f->mode & 0x10) && f->name == o->name)
        hit = 1;
    else if (f->mode & 4) {
        if (f->mode & 1) {
            hit = strstr(o->name, f->name) != NULL;
        } else {
            strcpy(a, o->name);
            lstrcpynA(b, f->name, sizeof(b));
            _strupr(a);
            _strupr(b);
            hit = strstr(a, b) != NULL;
        }
    } else if (f->mode & 8) {
        return 0;
    } else if (f->mode & 2) {
        size_t n = strlen(f->name);
        hit = (f->mode & 1) ? !strncmp(o->name, f->name, n) : !_strnicmp(o->name, f->name, n);
    } else {
        hit = (f->mode & 1) ? !strcmp(o->name, f->name) : !_stricmp(o->name, f->name);
    }
    if (hit) {
        f->found = o;
        return 0;
    }
    return modForAllChild(o, modFindObj, param);
}

/* @ 0x438840  the first object of the class (bit 0x800000 of cls: then the database too) with the name */
MODOBJ *modFindName(MODOBJ *root, const char *name, unsigned cls, unsigned mode)
{
    unsigned prev = modFindObjStart(cls);
    NAMEFIND f;
    FINDARG a;
    memset(&f, 0, sizeof(f));
    f.name = name;
    f.mode = mode;
    a.proc = matchName;
    a.data = &f;
    modFindObj(root, MODM_CHILD, &a);
    if (!f.found && (cls & 0x800000))
        modFindObj(modGetDBRoot(), MODM_CHILD, &a);
    modFindObjStart(prev);
    return f.found;
}

static int matchID(MODOBJ *o, int msg, void *param)    /* 0x4390b0 (mode 1: the id) */
{
    NAMEFIND *f = ((FINDARG *)param)->data;
    (void)msg;
    if (o->id == f->id) {
        f->found = o;
        return 0;
    }
    return modForAllChild(o, modFindObj, param);
}

/* @ 0x438720 */
MODOBJ *modFindID(MODOBJ *root, int id, unsigned cls)
{
    unsigned prev = modFindObjStart(cls);
    NAMEFIND f;
    FINDARG a;
    memset(&f, 0, sizeof(f));
    f.id = id;
    a.proc = matchID;
    a.data = &f;
    modFindObj(root, MODM_CHILD, &a);
    if (!f.found && (cls & 0x800000))
        modFindObj(modGetDBRoot(), MODM_CHILD, &a);
    modFindObjStart(prev);
    return f.found;
}

static int countObj(MODOBJ *o, int msg, void *param)   /* 0x439350 */
{
    NAMEFIND *f = ((FINDARG *)param)->data;
    (void)msg;
    f->id++;
    return modForAllChild(o, modFindObj, param);
}

/* @ 0x438b10 */
int modGetNObjects(MODOBJ *root, unsigned cls)
{
    unsigned prev = modFindObjStart(cls);
    NAMEFIND f;
    FINDARG a;
    memset(&f, 0, sizeof(f));
    a.proc = countObj;
    a.data = &f;
    modFindObj(root, MODM_CHILD, &a);
    if (!f.found && (cls & 0x800000))
        modFindObj(modGetDBRoot(), MODM_CHILD, &a);
    modFindObjStart(prev);
    return f.id;
}

/* @ 0x43c2c0  proc(child, 5, param) for every child (NULL: the kind's procedure); 0 stops, -1 starts again */
int modForAllChild(MODOBJ *o, MODPROC proc, void *param)
{
    MODOBJ *first, *c;
    int r;
    if (!o)
        return 1;
    if (!proc && !(proc = o->kind->userProc))
        proc = o->kind->proc;
    while ((first = o->child) != NULL) {
        c = first;
        r = proc(c, MODM_CHILD, param);
        while (r != -1) {
            if (!r)
                return 0;
            c = c->next;
            if (c == first)
                return 1;
            r = proc(c, MODM_CHILD, param);
        }
    }
    return 1;
}

/* @ 0x4340f0 / 0x434210  the only MODL (under DESC / FOLD objects) whose +0x10 has the flags; none if two */
static unsigned s_modelFlags;       /* 0x70f064 */

static int firstModel(MODOBJ *o, int msg, void *param)
{
    MODOBJ **out = (MODOBJ **)param;
    (void)msg;
    if (o->cls != MOD_DESC && o->cls != MOD_FOLD) {
        if (o->cls != MOD_MODL)
            return 1;
        if (o->flags10 & s_modelFlags) {
            if (*out) {
                *out = NULL;
                return 0;
            }
            *out = o;
        }
    }
    return modForAllChild(o, firstModel, param);
}

MODOBJ *modpModFind1stModel(MODOBJ *root, unsigned flags)
{
    MODOBJ *found = NULL;
    if (!root)
        return NULL;
    s_modelFlags = flags;
    firstModel(root, MODM_CHILD, &found);
    return found;
}

/* ---- messages about chunks ---- */

/* @ 0x43a460  a chunk the object does not know: skipped (an error when the file is past it) */
void modWrongChunk(MODOBJ *o, const TIOCHUNK *c, unsigned cls)
{
    const char *name = o ? o->name : "";
    if (!cls)
        cls = o ? o->cls : 0;
    if (!c) {
        tioWarning("Wrong ChunkID: Unknown chunk (object 0x%08X entry)", cls);
        return;
    }
    tioWarning((c->tag & 0x800) ? "Wrong ChunkID: 0x%04X (object %s 0x%08X header entry)"
                                : "Wrong ChunkID: 0x%04X (object %s 0x%08X entry)",
               c->tag, name, cls);
    if ((int)c->end < tiohbTell(tioGetHandle())) {
        tioError("Wrong chunk 0x%04X offset %i (file seek error in object %s 0x%08X)", c->tag, c->end, name, cls);
        return;
    }
    tiohbSeek(tioGetHandle(), (int)c->end, SEEK_SET);
}

/* @ 0x43a530 */
void modWrongChunkLen(MODOBJ *o, const TIOCHUNK *c, int expected)
{
    if (!c)
        return;
    tioWarning((c->tag & 0x800) ? "Wrong chunk length %i (expected %i); ChunkID: 0x%04X (object 0x%08X header)"
                                : "Wrong chunk length %i (expected %i); ChunkID: 0x%04X (object 0x%08X)",
               c->extra, expected, c->tag, o ? o->cls : 0);
    tiohbSeek(tioGetHandle(), (int)c->end, SEEK_SET);
}

/* ---- loading ---- */

/* @ 0x43ad00  an object entry (its chunk already read) and its children; image: only the folder kinds' children,
 * the others stay folded */
static MODOBJ *readEntry(MODOBJ *parent, const TIOCHUNK *ec, int image, int progress)
{
    TIOHANDLE *h = tioGetHandle();
    MODKIND *k;
    MODOBJ *o;
    TIOCHUNK c;
    unsigned cls;
    if (tiohGetErrorState(h))
        return NULL;
    cls = ec->extra;
    if (cls == MOD_FOURCC('N', 'O', 'T', 'E') || cls == MOD_FOURCC('O', 'P', 'T', 'N'))
        cls = MOD_EMPT;
    if (!(k = modFindKind(cls))) {
        tioWarning("Unregistered kind: 0x%08X, skip this branch", ec->extra);
        tiohbSeek(h, (int)ec->end, SEEK_SET);
        return NULL;
    }
    if (!(o = modCreate(cls))) {
        tioError(NULL);
        return NULL;
    }
    if (parent)
        modAttach(o, parent);
    o->filePos = tiohbTell(h) - 10;
    o->tio = h;
    if (image)
        o->flags |= MODF_FOLDED;
    if (ec->extra == MOD_FOURCC('N', 'O', 'T', 'E'))
        modAddKey(o, "PrevClass", "MOD_NOTE");
    else if (ec->extra == MOD_FOURCC('O', 'P', 'T', 'N'))
        modAddKey(o, "PrevClass", "MOD_OPTIONS");
    while (tiohbTell(h) < (int)ec->end) {
        if (tiohGetErrorState(h))
            break;
        tiohbReadChunk(h, &c);
        switch (c.tag) {
        case 0x3004:
            o->id = (int)tiohbReadDWord(h);
            break;
        case 0x3005:
            o->flags = (o->flags & ~1u) | tiohbReadDWord(h);
            break;
        case 0x3006:
            o->flags10 |= tiohbReadDWord(h);
            break;
        case 0x3007:
            o->unk08 = tiohbReadDWord(h);
            break;
        case 0x300a:
            if (!(k->flags & MODK_TRS)) {
                tioWarning("Unexpected TRS chunk 0x%04X (object entry %s)", 0x300a, k->name);
                tiohbSeek(h, (int)c.end, SEEK_SET);
            } else {
                /* 0x43af74 / 0x43af7c: mov [esi + 0x8c], eax - the TRS flags, replacing the kind's default (an
                 * INST's 3, set at its create). Bit 0 clear: the start matrix comes from position + rotation
                 * (0x436b10 -> 0x4089b0), as the props placed with a pitch / roll need. */
                ((MODTRS *)(o + 1))->unk8c = tiohbReadDWord(h);
            }
            break;
        case 0x0604:
            o->nKeys = (int)c.extra;
            o->keys = (MODKEY *)memCalloc(c.extra, sizeof(MODKEY));
            if (!o->keys) {
                tioError(NULL);
                return NULL;
            }
            if (!readKeys(o, &c))
                return NULL;
            break;
        case 0x4003:
            tiohbReadString(h, o->name, 0x3f);
            break;
        case 0x4009:
            tiohbReadString(h, s_buf, 0x3ff);
            modAddKey(o, "Condition", s_buf);
            break;
        case 0x3408: {
            unsigned d[5];
            if (c.extra < 5) {
                tioError("Object %s: wrong DWORD_LIST length %i", o->name, c.extra);
                return NULL;
            }
            tiohbRead(h, d, 4, 5);
            if (c.extra >= 6) {
                tioWarning("Object %s: wrong DWORD_LIST length %i", o->name, c.extra);
                tiohbSeek(h, (int)c.end, SEEK_SET);
            }
            o->id = (int)d[0];
            o->unk08 = d[1];
            o->flags = (o->flags & ~1u) | d[2];
            o->flags10 |= d[3];
            o->flags14 |= d[4];
            break;
        }
        case 0x540b:
            if (!(k->flags & MODK_TRS)) {
                tioWarning("Unexpected TRS chunk 0x%04X (object entry %s)", 0x540b, k->name);
                tiohbSeek(h, (int)c.end, SEEK_SET);
            } else if (c.extra == 9) {
                MODTRS *t = (MODTRS *)(o + 1);
                tiohbRead(h, t->pos, 4, 3);
                tiohbRead(h, t->scale, 4, 3);
                tiohbRead(h, t->rot, 4, 3);
            } else {
                modWrongChunkLen(o, &c, 9);
            }
            break;
        case 0x9200:
            if (!image) {
                readEntry(o, &c, 0, progress);
            } else {
                MODKIND *ck = modFindKind(c.extra);
                if (!ck || !(ck->flags & 0x10))
                    tiohbSeek(h, (int)c.end, SEEK_SET);
                else
                    readEntry(o, &c, image, progress);
            }
            break;
        default:
            if (!modCallCBFunc(k, o, MODM_READ, &c)) {
                modDestroy(o);
                return NULL;
            }
        }
        if ((int)c.end != tiohbTell(h)) {
            tioWarning("Chunk 0x%08X was not succesfully read", c.end);
            tiohbSeek(h, (int)c.end, SEEK_SET);
        }
    }
    if (progress && s_progress && !s_progress(o, MODM_CHILD, tiohbTell(h))) {
        tioError("Process was canceled by user");
        modDestroy(o);
        return NULL;
    }
    if (!tiohGetErrorState(h))
        return o;
    modDestroy(o);
    return NULL;
}

/* @ 0x43a5a0  the header: signature and version, the name, the module declarations ('MOD_*' kinds; the user's
 * kind '0000' carries states as keys); a DESC object with them when wanted */
static int readHeader(char *name, int size, unsigned *ver, unsigned *ver2, MODOBJ **header)
{
    TIOHANDLE *h = tioGetHandle();
    MODOBJ *hdr = modCreate(MOD_DESC), *e;
    TIOCHUNK c, f;
    unsigned v1, v2;
    char key[0x80], val[0x80], sub[0x40];
    MODKIND *k;
    int pos;
    if (!hdr) {
        tioError(NULL);
        return 0;
    }
    modAddKey(hdr, "App", "SB Header information");
    tiohbReadChunk(h, &c);
    if (c.tag == 0x5801) {
        float fv = tiohbReadFloat(h);
        v1 = (unsigned)(int)fv;
        v2 = (unsigned)(int)((fv - (float)(int)fv) * 100.0f);
    } else if (c.tag == 0x3801) {
        unsigned d = tiohbReadDWord(h);
        v1 = d >> 16;
        v2 = d & 0xffff;
    } else {
        tioError("Wrong file signature 0x%04X: file is corrupted or not .SB format", c.tag);
        return 0;
    }
    tiohbChReadString(h, 0x4802, s_buf, 0x400);
    if (name) {
        strncpy(name, s_buf, (size_t)size);
        name[size] = 0;
    }
    if (ver)
        *ver = v1;
    if (ver2)
        *ver2 = v2;
    if (tiohGetErrorState(h))
        return 0;
    for (;;) {
        pos = tiohbTell(h);
        tiohbReadChunk(h, &c);
        if (!(c.tag & 0x800)) {             /* the entry: back to it */
            if (header)
                *header = hdr;
            else
                modDestroy(hdr);
            tiohbSeek(h, pos, SEEK_SET);
            return 1;
        }
        if (c.tag == 0x9a00) {
            k = NULL;
            if (c.extra != MOD_ANY) {
                if (c.extra == MOD_FOURCC('N', 'O', 'T', 'E') || c.extra == MOD_FOURCC('O', 'P', 'T', 'N') ||
                    !(k = modFindKind(c.extra))) {
                    if (!k && c.extra != MOD_FOURCC('N', 'O', 'T', 'E') && c.extra != MOD_FOURCC('O', 'P', 'T', 'N'))
                        tioWarning("Unregistered kind in header entry: 0x%08X", c.extra);
                    tiohbSeek(h, (int)c.end, SEEK_SET);
                    continue;
                }
            }
            if (!(e = modCreate(MOD_EMPT)))
                break;
            e->id = (int)c.extra;
            modAttach(e, hdr);
            sub[0] = 0;
            while (tiohbTell(h) < (int)c.end) {
                tiohbReadChunk(h, &f);
                switch (f.tag) {
                case 0x3815:
                case 0x3816:
                case 0x3817:
                    sprintf(val, "%08X", tiohbReadDWord(h));
                    sprintf(key, f.tag == 0x3815 ? "State %s" : f.tag == 0x3816 ? "ExState %s" : "UsrState %s", sub);
                    modAddKey(e, key, val);
                    break;
                case 0x4803:
                    tiohbReadString(h, e->name, 0x40);
                    break;
                case 0x4814:
                    tiohbReadString(h, sub, 0x40);
                    break;
                default:
                    if (!k) {
                        modWrongChunk(NULL, &f, MOD_ANY);
                    } else {
                        TIOCHUNK fc = f;
                        if (!modCallCBFunc(k, NULL, MODM_WRONGCHUNK, &fc))
                            return 0;
                        sub[0] = 0;
                    }
                }
            }
        } else {
            modWrongChunk(NULL, &c, 0);
        }
        if (tiohGetErrorState(h))
            return 0;
    }
    tioError(NULL);
    return 0;
}

/* @ 0x439ed0  a whole file from the current handle: the kinds hear MODM_LOADSTART, the header, the entry */
MODOBJ *modbLoadFile(char *name, int size, unsigned *ver, unsigned *ver2, MODOBJ **header)
{
    TIOCHUNK c;
    MODKIND *k;
    MODOBJ *o;
    int i;
    for (i = 0; (k = modGetKind(i)) != NULL; i++)
        if (!modCallCBFunc(k, NULL, MODM_LOADSTART, k))
            return NULL;
    if (!readHeader(name, size, ver, ver2, header))
        return NULL;
    tiohbReadChunk(tioGetHandle(), &c);
    if (c.tag != 0x9200) {
        tioError("Wrong entry chunk definition");
        return NULL;
    }
    if (s_progress)
        s_progress(NULL, 1, tiohGetFileSize(tioGetHandle()));
    o = readEntry(NULL, &c, 0, 1);
    if (s_progress)
        s_progress(NULL, 4, 0);
    return o;
}

/* @ 0x43a2e0 */
MODOBJ *modbLoadEntry(void)
{
    TIOCHUNK c;
    tiohbReadChunk(tioGetHandle(), &c);
    if (c.tag != 0x9200) {
        tioError("Wrong entry chunk definition");
        return NULL;
    }
    return readEntry(NULL, &c, 0, 0);
}

/* @ 0x43a330  the folders only; the other objects stay folded (read later by modbUnfoldImage) */
MODOBJ *modbLoadImage(char *name, int size, unsigned *ver, unsigned *ver2, MODOBJ **header)
{
    TIOCHUNK c;
    if (!readHeader(name, size, ver, ver2, header))
        return NULL;
    tiohbReadChunk(tioGetHandle(), &c);
    if (c.tag != 0x9200) {
        tioError("Wrong entry chunk definition");
        return NULL;
    }
    return readEntry(NULL, &c, 1, 0);
}

/* @ 0x43a3d0  a folded object read from its file and copied into place */
int modbUnfoldImage(MODOBJ *o)
{
    TIOHANDLE *prev;
    MODOBJ *full;
    if (!o || !o->tio)
        return 0;
    prev = tioGetHandle();
    tioSetHandle(o->tio);
    tiohSetErrorState(NULL, 0);
    tiohbSeek(o->tio, o->filePos, SEEK_SET);
    full = modbLoadEntry();
    tioSetHandle(prev);
    if (!full)
        return 0;
    modCopy(o, full);
    modReattach(full, o);
    modDestroy(full);
    return 1;
}

/* @ 0x43b990  a .bspl file: its SPLN object's spline */
SPLINE *modbLoadSpl(const char *path)
{
    MODOBJ *o;
    SPLINE *s = NULL;
    if (!path || !tioInitFile(path, 5))
        return NULL;
    o = modbLoadFile(NULL, 0, NULL, NULL, NULL);
    tiohTermHandle(tioGetHandle());
    if (o && o->cls == MOD_SPLN && !o->parent) {
        s = ((MODSPLN *)o)->spline;
        ((MODSPLN *)o)->spline = NULL;
    }
    modDestroy(o);
    return s;
}

/* ---- the database and external files ---- */

/* @ 0x43c700 / 0x43c710 */
MODOBJ *modGetDBRoot(void)
{
    return s_root;
}

void modSetDBRoot(MODOBJ *root)
{
    if (s_root)
        modDestroy(s_root);
    s_root = root;
}

/* @ 0x437fc0  a folder to look for external files in (up to 10) */
void modAddExtPath(const char *dir)
{
    int i;
    if (!dir)
        return;
    for (i = 0; i < 10; i++)
        if (!_stricmp(s_extPaths[i], dir))
            return;
    for (i = 0; i < 10 && s_extPaths[i][0]; i++)
        ;
    if (i < 10)
        lstrcpynA(s_extPaths[i], dir, sizeof(s_extPaths[i]));
}

/* @ 0x439df0  5 cannot open, 0 3DS, 1 .sb with a float version, 2 / 3 .sb before / from version 6, 4 unknown */
int modCheckFile(const char *path)
{
    TIOHANDLE *prev = tioGetHandle(), *h = tioInitFile(path, 5);
    unsigned d, v;
    int r;
    if (!h)
        return 5;
    d = tiohbReadDWord(h);
    if (d == MOD_FOURCC('T', 'S', 'D', '3'))
        r = 0;
    else if ((d & 0xffff) == 0x5801)
        r = 1;
    else if ((d & 0xffff) == 0x3801) {
        v = tiohbReadDWord(h);
        r = 3 - ((v & 0xffff0000u) < 0x60000);
    } else
        r = 4;
    tiohTermHandle(h);
    tioSetHandle(prev);
    return r;
}

/* @ 0x438080  the first folder holding the .sb file */
const char *modFindExtFile_Path(const char *name)
{
    int i, r;
    for (i = 0; i < 10; i++) {
        if (!s_extPaths[i][0])
            continue;
        _snprintf(s_extFound, sizeof(s_extFound), "%s%s%s", s_extPaths[i],
                  s_extPaths[i][strlen(s_extPaths[i]) - 1] == '\\' ? "" : "\\", name);
        s_extFound[sizeof(s_extFound) - 1] = 0;
        if (!strchr(strrchr(s_extFound, '\\') ? strrchr(s_extFound, '\\') : s_extFound, '.'))
            lstrcatA(s_extFound, ".sb");
        r = modCheckFile(s_extFound);
        if (r == 3 || r == 2)
            return s_extFound;
    }
    return NULL;
}

static int extIndex(const char *name)   /* 0x438100 modFindExtFile_Nmb */
{
    int i;
    for (i = 0; i < s_nExt; i++)
        if (!_stricmp(s_ext[i].name, name) || !_stricmp(s_ext[i].path, name))
            return i;
    return -1;
}

/* @ 0x4383c0  an external database, loaded once (whole, or as an image kept open) */
int modLoadExtFile(const char *name)
{
    const char *path;
    TIOHANDLE *prev, *keep = NULL;
    MODOBJ *root;
    EXTFILE *e;
    int i;
    if (!name || !(path = modFindExtFile_Path(name)))
        return -1;
    if ((i = extIndex(name)) != -1)
        return i;
    prev = tioGetHandle();
    if (!tioInitFile(path, 5))
        return -1;
    if (!s_imageMode) {
        root = modbLoadFile(NULL, 0, NULL, NULL, NULL);
        tiohTermHandle(tioGetHandle());
    } else {
        keep = tioGetHandle();
        root = modbLoadImage(NULL, 0, NULL, NULL, NULL);
    }
    tioSetHandle(prev);
    if (!root)
        return -1;
    e = (EXTFILE *)memRealloc(s_ext, (size_t)(s_nExt + 1) * sizeof(EXTFILE));
    if (!e) {
        s_nExt = 0;
        s_ext = NULL;
        return -1;
    }
    s_ext = e;
    e = &s_ext[s_nExt];
    memset(e, 0, sizeof(*e));
    lstrcpynA(e->name, name, sizeof(e->name));
    lstrcpynA(e->path, path, sizeof(e->path));
    e->root = root;
    e->tio = keep;
    return s_nExt++;
}

/* @ 0x4382b0  a MODL pointing at an external file: that file's model of the same name (unfolded and moved in
 * place of the folded one when the file is an image) */
MODOBJ *modLoadExtModel(MODOBJ *model)
{
    MODMODL *m = (MODMODL *)model;
    MODOBJ *found, *full;
    TIOHANDLE *prev;
    int i;
    if (!model || !m->file || m->file[0] == ' ' || !m->file[0])
        return model;
    if (model->flags & 0x80000000u)
        return NULL;
    if ((i = modLoadExtFile(m->file)) == -1)
        return NULL;
    found = modFindName(s_ext[i].root, model->name, MOD_MODL, 0);
    if (!found)
        return NULL;
    if (!(found->flags & MODF_FOLDED))
        return found;
    prev = tioGetHandle();
    tioSetHandle(s_ext[i].tio);
    tiohSetErrorState(NULL, 0);
    tiohbSeek(s_ext[i].tio, found->filePos, SEEK_SET);
    full = modbLoadEntry();
    if (full) {
        modAttach(full, found->parent);
        modDestroy(found);
    }
    tioSetHandle(prev);
    return full;
}

/* rebuild only (modern added cars; not in the original): the models that a mod's own database file holds under
 * names the game's database does not list. modLoadExtraModel is modLoadExtModel for such a name: the file loaded
 * once, the model found by its name and unfolded. */
static struct {
    char name[64];
    char file[128];
} s_extra[256];                     /* (96 until 2026-11-20: the extension mod's cars, 10 tracks and 39 props
                                     * went over it and the last ones were dropped without a word) */
static int s_nExtra;

void modExtraModel(const char *name, const char *file)
{
    int i;
    for (i = 0; i < s_nExtra && _stricmp(s_extra[i].name, name); i++)
        ;
    if (i == s_nExtra) {
        if (s_nExtra >= (int)(sizeof(s_extra) / sizeof(s_extra[0]))) {
            logErr("modExtraModel(): the table is full, the model %s of %s is not taken", name, file);
            return;
        }
        s_nExtra++;
    }
    lstrcpynA(s_extra[i].name, name, sizeof(s_extra[i].name));
    lstrcpynA(s_extra[i].file, file, sizeof(s_extra[i].file));
}

MODOBJ *modLoadExtraModel(const char *name)
{
    MODOBJ *found, *full;
    TIOHANDLE *prev;
    int i, k;
    for (k = 0; name && k < s_nExtra && _stricmp(s_extra[k].name, name); k++)
        ;
    if (!name || k >= s_nExtra)
        return NULL;
    if ((i = modLoadExtFile(s_extra[k].file)) == -1) {
        logErr("modLoadExtraModel(): the file %s of the model %s can't be loaded", s_extra[k].file, name);
        return NULL;
    }
    found = modFindName(s_ext[i].root, name, MOD_MODL, 0);
    if (!found) {
        logErr("modLoadExtraModel(): no model %s in %s", name, s_extra[k].file);
        return NULL;
    }
    if (!(found->flags & MODF_FOLDED))
        return found;
    prev = tioGetHandle();
    tioSetHandle(s_ext[i].tio);
    tiohSetErrorState(NULL, 0);
    tiohbSeek(s_ext[i].tio, found->filePos, SEEK_SET);
    full = modbLoadEntry();
    if (full) {
        modAttach(full, found->parent);
        modDestroy(found);
    }
    tioSetHandle(prev);
    return full;
}

/* the game folder's file (the interim helper of the menu's car preview) */
int modFindExtFile(const char *name, char *path)
{
    _snprintf(path, MAX_PATH, "%s%s", g_sysDir, name);
    path[MAX_PATH - 1] = 0;
    return platFileAttr(path) != PLAT_ATTR_NONE || tioFileExists(path);
}

/* ---- kinds rebuilt so far ---- */

/* the procedure of the kinds not rebuilt yet: their chunks are stepped over (interim) */
static int skipChunks(MODOBJ *o, int msg, void *param)
{
    (void)o;
    switch (msg) {
    case MODM_READ:
        tiohbSeek(tioGetHandle(), (int)((TIOCHUNK *)param)->end, SEEK_SET);
        return 1;
    case MODM_WRITE:
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
    case 5:
    case 0xd:
    case 0xe:
        return msg == 0xd || msg == 0xe ? 0 : 1;
    }
    return 1;
}

/* @ 0x426400  DESC: the database's description (version, scene name, texture / database folders) */
static int descProc(MODOBJ *o, int msg, void *param)
{
    MODDESC *d = (MODDESC *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    char buf[0x100];
    const char *s;
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_DESTROY:
    case MODM_EMPTY:
    case MODM_14:
        return 1;
    case MODM_CREATE:
        d->version = 0x10000;
        if (s_descScene[0]) {
            strcpy(d->scene, s_descScene);
            s_descScene[0] = 0;
        }
        return 1;
    case MODM_READ:
        switch (c->tag) {
        case 0x3050:
        case 0x3051:
        case 0x3069:
        case 0x306a:
        case 0x306b:
            tiohbReadDWord(h);
            return 1;
        case 0x3052:                /* 0x426890 / 0x426920: the scene's units (with the levels) */
        case 0x3053:
            tiohbReadDWord(h);
            return 1;
        case 0x3054:
            d->version = tiohbReadDWord(h);
            return 1;
        case 0x4068:
            tiohbReadString(h, s_buf, 0x400);
            return 1;
        case 0x406f:
            tiohbReadString(h, buf, 0x100);
            if (buf[0])
                modAddKey(o, "TexPath", buf);
            return 1;
        case 0x4070:
            tiohbReadString(h, buf, 0x100);
            if (buf[0])
                modAddKey(o, "DBPath", buf);
            return 1;
        case 0x4100:
            tiohbReadString(h, d->scene, 0x40);
            return 1;
        case 0x506e:
            tiohbReadFloat(h);
            return 1;
        }
        modWrongChunk(o, c, MOD_DESC);
        return 1;
    case MODM_SAVESTART:
    case MODM_LOADSTART:
        s_descScene[0] = 0;
        return 1;
    case MODM_WRONGCHUNK:
        if (c->tag == 0x4900) {
            tiohbReadString(h, s_descScene, 0x40);
            return 1;
        }
        modWrongChunk(o, c, MOD_DESC);
        return 1;
    case MODM_NAMED:
        if (!(s = modFindKey(o, "App", NULL))) {
            sprintf(o->name, "Unknown scene type");
            return 1;
        }
        strncpy(o->name, s, 0x3f);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY:
        d->version = ((const MODDESC *)param)->version;
        strcpy(d->scene, ((const MODDESC *)param)->scene);
        return 1;
    case MODM_WRITE:
        return 1;
    }
    return 0;
}

/* @ 0x427350  FOLD */
static int foldProc(MODOBJ *o, int msg, void *param)
{
    MODFOLD *f = (MODFOLD *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_14:
    case MODM_WRITE:
        return 1;
    case MODM_CREATE:
        f->kind = MOD_ANY;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        memFree(f->text);
        f->text = NULL;
        return 1;
    case MODM_READ:
        if (c->tag == 0x307b) {
            f->kind = tiohbReadDWord(tioGetHandle());
            return 1;
        }
        if (c->tag != 0x407c) {
            modWrongChunk(o, c, MOD_FOLD);
            return 1;
        }
        tiohbReadString(tioGetHandle(), s_buf, 0x400);
        if (!(f->text = memStrdup(s_buf))) {
            tioError(NULL);
            return 0;
        }
        return 1;
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_FOLD);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY:
        f->kind = ((const MODFOLD *)param)->kind;
        if (((const MODFOLD *)param)->text && !(f->text = memStrdup(((const MODFOLD *)param)->text)))
            return 0;
        return 1;
    }
    return 0;
}

static void collFree(MODCOLL *k)
{
    memFree(k->count);
    memFree(k->start);
    memFree(k->obj);
    if (k->faceBits) {
        memFree(k->faceBits[0]);
        memFree(k->faceBits);
    }
    memFree(k->nFaces);
    k->count = NULL, k->start = NULL, k->obj = NULL, k->faceBits = NULL, k->nFaces = NULL;
    k->nEntries = 0;
}

/* @ 0x424e90  COLL: the collision voxels of a level (read only; writing and copying come when needed) */
static int collProc(MODOBJ *o, int msg, void *param)
{
    MODCOLL *k = (MODCOLL *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    unsigned cells, i, sum;
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_14:
        return 1;
    case MODM_CREATE:
        o->id = 0;
        o->flags |= 8;
        k->count = NULL, k->start = NULL, k->obj = NULL, k->faceBits = NULL, k->nFaces = NULL;
        k->nEntries = 0;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        collFree(k);
        return 1;
    case MODM_READ:
        switch (c->tag & 0xffff) {
        case 0x3498:
            k->n[0] = (int)tiohbReadDWord(h);
            k->n[1] = (int)tiohbReadDWord(h);
            k->n[2] = (int)tiohbReadDWord(h);
            return 1;
        case 0x7099:
            tiohbReadPoint3D(h, k->min);
            return 1;
        case 0x709a:
            tiohbReadPoint3D(h, k->max);
            return 1;
        case 0x309e:
            k->nEntries = tiohbReadDWord(h);
            return 1;
        case 0x809b:                /* the counts as bytes */
        case 0x809d:
            cells = (unsigned)(k->n[2] * k->n[1] * k->n[0]);
            k->count = (unsigned short *)memCalloc(cells, 2);
            k->start = (unsigned *)memCalloc(cells, 4);
            if (!k->count || !k->start) {
                tioError("Not enough memory");
                return 0;
            }
            if ((c->tag & 0xffff) == 0x809b) {
                tiohbRead(h, k->count, 1, (int)cells);
                for (i = cells; i-- > 0;)
                    k->count[i] = ((unsigned char *)k->count)[i];
            } else
                tiohbRead(h, k->count, 2, (int)cells);
            for (i = 0, sum = 0; i < cells; i++) {
                k->start[i] = sum;
                sum += k->count[i];
            }
            k->obj = (unsigned short *)memCalloc(sum ? sum : 1, 2);
            if (!k->obj) {
                tioError("Not enough memory");
                return 0;
            }
            if (k->nEntries && sum != k->nEntries) {
                tioError("Wrong chunk MODB_COLL_STARTVOX length (%i expected, %i read)", k->nEntries, sum);
                return 0;
            }
            return 1;
        case 0x809c:
            if (!k->obj) {
                tioError("Unexpected chunk MODB_COLL_VOXNMB (MODB_COLL_STARTVOX chunk expected)");
                return 0;
            }
            tiohbRead(h, k->obj, 2, (int)k->nEntries);
            return 1;
        case 0x349f:
            if (c->extra != k->nEntries) {
                tioError("Wrong chunk MODB_COLL_NFACE_PEROBJ size (%i expected, %i read)", k->nEntries, c->extra);
                return 0;
            }
            if (!(k->nFaces = (unsigned *)memCalloc(k->nEntries ? k->nEntries : 1, 4)))
                return 1;
            tiohbRead(h, k->nFaces, 4, (int)k->nEntries);
            return 1;
        case 0x1500: {
            unsigned off = 0;
            if (!k->nEntries) {
                tioError("Wrong chunk MODB_COLL_PERFACE_INFO nObj info");
                return 0;
            }
            if (!k->nFaces) {
                tioError("Wrong chunk MODB_COLL_PERFACE_INFO: MODB_COLL_NFACE_PEROBJ expected");
                return 0;
            }
            k->faceBits = (unsigned char **)memCalloc(k->nEntries, sizeof(unsigned char *));
            if (!k->faceBits || !(k->faceBits[0] = (unsigned char *)memCalloc(1, c->extra ? c->extra : 1)))
                return 0;
            tiohbRead(h, k->faceBits[0], 1, (int)c->extra);
            for (i = 0; i < k->nEntries; i++) {     /* (the original adds the block's address to each offset) */
                k->faceBits[i] = k->faceBits[0] + off;
                off += ((k->nFaces[i] - 1) >> 3) + 1;
            }
            if (off != c->extra) {
                tioError("Wrong chunk MODB_COLL_PERFACE_INFO length (%i expected, %i read)", c->extra, off);
                return 0;
            }
            return 1;
        }
        }
        modWrongChunk(o, c, MOD_COLL);
        return 1;
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_COLL);
        return 1;
    }
    return 0;
}

/* @ 0x427580  GLTX: a texture of the database (by name) or an embedded picture */
static int gltxProc(MODOBJ *o, int msg, void *param)
{
    MODGLTX *g = (MODGLTX *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_14:
    case MODM_WRITE:
        return 1;
    case MODM_CREATE:
        g->pic = NULL;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        if (g->pic)
            csiDestroyImage(g->pic);
        g->pic = NULL;
        memFree(g->source);
        g->source = NULL;
        return 1;
    case MODM_READ:
        switch (c->tag) {
        case 0x4034:
            tiohbReadString(h, s_buf, 0x400);
            if ((g->source = memStrdup(s_buf)) != NULL)
                return 1;
            break;
        case 0x2431:
            g->size[0] = tiohbReadDWord(h);
            g->size[1] = tiohbReadDWord(h);
            return 1;
        case 0x1433:                /* the palette of the picture */
            if (g->pic && (g->pic->palette = (unsigned char *)memCalloc(1, c->extra)) != NULL) {
                g->pic->paletteSize = c->extra;
                tiohbRead(h, g->pic->palette, (int)g->pic->paletteSize, 1);
                return 1;
            }
            break;
        case 0x8232: {
            csiHEADER hd;
            unsigned n, i;
            tiohbRead(h, &hd, sizeof(hd), 1);
            if ((g->pic = csiCreateImage(&hd)) != NULL) {
                n = g->pic->h.width * g->pic->h.height;
                for (i = 0; i < g->pic->h.mips; i++, n >>= 2)
                    tiohbRead(h, g->pic->mip[i], (int)g->pic->h.bpp, (int)n);
                return 1;
            }
            break;
        }
        default:
            modWrongChunk(o, c, MOD_GLTX);
            return 1;
        }
        tioError(NULL);
        return 0;
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_GLTX);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY: {
        const MODGLTX *s = (const MODGLTX *)param;
        g->size[0] = s->size[0];
        g->size[1] = s->size[1];
        if (s->pic && !(g->pic = csiDuplicateImage(s->pic)))
            return 0;
        if (s->source && !(g->source = memStrdup(s->source)))
            return 0;
        return 1;
    }
    }
    return 0;
}

/* @ 0x42c520  MODL: a model (its meshes below it, or in an external file) */
static int modlProc(MODOBJ *o, int msg, void *param)
{
    MODMODL *m = (MODMODL *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_14:
    case MODM_WRITE:
        return 1;
    case MODM_CREATE:
        m->db[0] = 0;
        m->s40[0] = 0;
        m->file = NULL;
        m->n148 = -1;
        m->f14c = 0.0f;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        memFree(m->file);
        m->file = NULL;
        return 1;
    case MODM_READ:
        switch (c->tag) {
        case 0x404c:
            tiohbReadString(h, m->s40b, 0x40);
            return 1;
        case 0x3049:
            m->n148 = (int)tiohbReadDWord(h);
            return 1;
        case 0x4048:
            tiohbReadString(h, s_buf, 0x100);
            m->file = memStrdup(s_buf);
            return 1;
        case 0x404b:
            tiohbReadString(h, m->s40, 0x40);
            return 1;
        case 0x404d:
            tiohbReadString(h, m->db, 0x40);
            return 1;
        case 0x504a:
            m->f14c = tiohbReadFloat(h);
            return 1;
        }
        /* fall through */
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_MODL);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY: {
        const MODMODL *s = (const MODMODL *)param;
        strcpy(m->db, s->db);
        strcpy(m->s40, s->s40);
        strcpy(m->s40b, s->s40b);
        if (s->file && !(m->file = memStrdup(s->file)))
            return 0;
        m->n148 = s->n148;
        m->f14c = s->f14c;
        return 1;
    }
    }
    return 0;
}

/* @ 0x424a70  CAMR: a camera (position 0x7080, direction 0x7081, roll, near, ?, far, field of view, aspect) */
static int camrProc(MODOBJ *o, int msg, void *param)
{
    MODCAMR *c = (MODCAMR *)o;
    TIOCHUNK *ch = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_CREATE:
        c->pos[0] = c->pos[1] = 0.0f;
        c->pos[2] = -1.0f;
        c->dir[0] = c->dir[1] = c->dir[2] = 0.0f;
        c->roll = 0.0f;
        c->nearZ = 0.7f;
        c->f_a8 = 1.0f;
        c->farZ = 50000.0f;
        c->fov = 65.0f;
        c->aspect = 1.3333334f;
        return 1;
    case MODM_READ:
        switch (ch->tag) {
        case 0x7080:
            tiohbReadPoint3D(h, c->pos);
            return 1;
        case 0x7081:
            tiohbReadPoint3D(h, c->dir);
            return 1;
        case 0x5082:
            c->roll = tiohbReadFloat(h);
            return 1;
        case 0x5083:
            c->nearZ = tiohbReadFloat(h);
            return 1;
        case 0x5084:
            c->f_a8 = tiohbReadFloat(h);
            return 1;
        case 0x5085:
            c->farZ = tiohbReadFloat(h);
            return 1;
        case 0x5086:
            c->fov = tiohbReadFloat(h);
            return 1;
        case 0x5087:
            c->aspect = tiohbReadFloat(h);
            return 1;
        }
        /* fall through */
    case MODM_WRONGCHUNK:
        modWrongChunk(o, ch, MOD_CAMR);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
    case MODM_COPY:
        memcpy(&c->pos, &((const MODCAMR *)param)->pos, sizeof(MODCAMR) - offsetof(MODCAMR, pos));
        return 1;
    }
    return 1;
}

/* @ 0x4284c0  INST: the prototype's name, the position, a direction (its yaw) and a uniform scale */
static int instProc(MODOBJ *o, int msg, void *param)
{
    static const float s_fwd[3] = {0.0f, 0.0f, 1.0f};      /* 0x55e9b0 */
    MODINST *m = (MODINST *)o;
    TIOCHUNK *ch = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    float v[3], s;
    switch (msg) {
    case MODM_CREATE:
        m->trs.unk8c |= 3;
        return 1;
    case MODM_READ:
        switch (ch->tag) {
        case 0x4072:
            tiohbReadString(h, m->model, 0x40);
            return 1;
        case 0x4074:
            tiohbReadString(h, m->s174, 0x40);
            return 1;
        case 0x5073:
            s = tiohbReadFloat(h);
            m->trs.scale[0] = m->trs.scale[1] = m->trs.scale[2] = s;
            return 1;
        case 0x7070:
            tiohbReadPoint3D(h, m->trs.pos);
            return 1;
        case 0x7071:
            tiohbReadPoint3D(h, v);
            m->trs.rot[1] = -(float)vecYawAngle(v, s_fwd);
            return 1;
        }
        /* fall through */
    case MODM_WRONGCHUNK:
        modWrongChunk(o, ch, MOD_INST);
        return 1;
    case MODM_WRITE:                    /* 0x418190 x 2: the two names (the writer comes with the editor side) */
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
    case MODM_COPY:
        strcpy(m->model, ((const MODINST *)param)->model);
        strcpy(m->s174, ((const MODINST *)param)->s174);
        return 1;
    case MODM_CHILD:
    case MODM_SETNAME:
    case MODM_NAMED:
        return 0;
    }
    return msg <= 0x14 && msg != 0x11 && msg != 0x12 && msg != 0x13;
}

typedef struct STATECTX {
    unsigned state;
    unsigned cls;
    int set;
    MODOBJ *found;
} STATECTX;

static int stateWalk(MODOBJ *o, int msg, void *param)
{
    STATECTX *c = (STATECTX *)param;
    (void)msg;
    if ((c->cls & 0xff7fffffu) == MOD_ANY || o->cls == (c->cls & 0xff7fffffu)) {
        if (c->set)
            o->flags |= c->state;
        else if (o->flags & c->state) {
            c->found = o;
            return 0;
        }
    }
    return modForAllChild(o, stateWalk, c);
}

/* @ 0x438cb0  the state bits on every object of the class ('0000' every kind) below root */
void modSetStateYes(MODOBJ *root, unsigned state, unsigned cls)
{
    STATECTX c = {state, cls, 1, NULL};
    if (root)
        modForAllChild(root, stateWalk, &c);
    if ((cls & 0x800000) && modGetDBRoot())
        modForAllChild(modGetDBRoot(), stateWalk, &c);
}

/* @ 0x4388d0  the first object of the class below root with one of the state bits */
MODOBJ *modFindState(MODOBJ *root, unsigned state, unsigned cls)
{
    STATECTX c = {state, cls, 0, NULL};
    if (root)
        modForAllChild(root, stateWalk, &c);
    if (!c.found && (cls & 0x800000) && modGetDBRoot())
        modForAllChild(modGetDBRoot(), stateWalk, &c);
    return c.found;
}

static int s_splType, s_splKeySize, s_spl305c;     /* 0x70f058, 0x70f060, 0x70f05c */

/* ---- MESH ---- */

/* @ 0x438580  the object or its nearest parent of the class */
MODOBJ *modFindRoot(MODOBJ *o, unsigned cls)
{
    for (; o; o = o->parent)
        if (o->cls == cls)
            return o;
    return NULL;
}

typedef struct TEXPTRCTX {          /* 0x24 bytes in the original */
    unsigned mode;                  /* +0x00 1 the layers' GLTX, 2 clear the faces' +0x34 */
    unsigned pad[7];
    MODOBJ *model;                  /* +0x20 */
} TEXPTRCTX;

/* @ 0x4327e0 */
static int meshSetTexPtr(MODOBJ *o, int msg, void *param)
{
    TEXPTRCTX *c = (TEXPTRCTX *)param;
    (void)msg;
    if (o->cls == MOD_MESH) {
        MODMESH *m = (MODMESH *)o;
        int i, k;
        if (!c->model)
            c->model = modFindRoot(o, MOD_MODL);
        for (i = 0; i < m->nFaces; i++) {
            MODFACE *f = &m->faces[i];
            if (c->mode & 1)
                for (k = 0; k < f->nLayers; k++)
                    f->layers[k].gltx = f->layers[k].tex == -1 ? NULL
                                                               : modFindID(c->model, f->layers[k].tex,
                                                                           MOD_GLTX | 0xc0000000u);
            if (c->mode & 2)
                f->n34 = 0;
        }
    } else if (o->cls == MOD_MODL) {
        c->model = o;
        return modForAllChild(o, meshSetTexPtr, c);
    }
    return modForAllChild(o, meshSetTexPtr, c);
}

/* @ 0x432400  mode 1: every layer's GLTX object, 2: the faces' +0x34 cleared */
int modpMeshSetTexPtr(MODOBJ *o, unsigned mode)
{
    TEXPTRCTX c;
    if (!o || !mode)
        return 0;
    memset(&c, 0, sizeof(c));
    c.mode = mode;
    meshSetTexPtr(o, 5, &c);
    return 1;
}

/* @ 0x432980  the bones' MESH objects of every weighted mesh under o: each bone id looked up in the model
 * (modFindID); below a MODL the model is that MODL */
static int meshSetWeightRef(MODOBJ *o, int msg, void *param)
{
    MODOBJ *model = (MODOBJ *)param;
    if (o->cls == MOD_MODL)
        return modForAllChild(o, meshSetWeightRef, o);
    if (o->cls == MOD_MESH) {
        MODMESH *m = (MODMESH *)o;
        int i, k;
        for (i = 0; m->weights && i < m->nVerts; i++) {
            MODWEIGHT *w = &m->weights[i];
            if (!w->bones || !w->objs)
                continue;
            for (k = 0; k < w->n; k++)
                w->objs[k] = modFindID(model, w->bones[k], MOD_MESH);
        }
    }
    (void)msg;
    return modForAllChild(o, meshSetWeightRef, model);
}

/* @ 0x432910 */
void modpMeshSetWeightRef(MODOBJ *o)
{
    if (o)
        meshSetWeightRef(o, 5, modFindRoot(o, MOD_MODL));
}

/* @ 0x434730  local = S * Rx * Ry * Rz * T; world = local * the parent's world when the parent has a TRS */
int modpTRSCalcLTMObj(MODOBJ *o)
{
    MODTRS *t, *pt;
    if (!o || !(o->kind->flags & MODK_TRS))
        return 0;
    t = (MODTRS *)(o + 1);
    mtxFromTRS(t->pos[0], t->pos[1], t->pos[2], t->rot[0], t->rot[1], t->rot[2], t->scale[0], t->scale[1],
               t->scale[2], t->ltm);
    if (o->parent && (o->parent->kind->flags & MODK_TRS)) {
        pt = (MODTRS *)(o->parent + 1);
        mtxMul(t->ltm, pt->world, t->world);
        return 1;
    }
    memcpy(t->world, t->ltm, sizeof(t->world));
    return 1;
}

static int calcLTM(MODOBJ *o, int msg, void *param)  /* 0x434960 */
{
    (void)msg;
    if (o->kind->flags & MODK_TRS)
        modpTRSCalcLTMObj(o);
    return modForAllChild(o, calcLTM, param);
}

/* @ 0x42cd80  SCRI: a script's text (chunk 0x807e: its size, then the bytes). Interim: a scrambled script (header
 * flag 8, 0x42d150) is dropped; the writer (0x42cea8) and the copy cases are left out. */
static int scriProc(MODOBJ *o, int msg, void *param)
{
    MODSCRI *s = (MODSCRI *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_CREATE:
        s->size = 0;
        s->text = NULL;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        memFree(s->text);
        s->text = NULL;
        s->size = 0;
        return 1;
    case MODM_READ:
        if (c->tag != 0x807e) {
            modWrongChunk(o, c, MOD_SCRI);
            return 1;
        }
        s->size = (int)tiohbReadDWord(h);
        if (s->size <= 0)
            return 1;
        if (!(s->text = (char *)memCalloc(1, (size_t)s->size + 1))) {   /* (+ 1: always terminated here) */
            tioError(NULL);
            return 0;
        }
        tiohbRead(h, s->text, 1, s->size);
        if (o->flags10 & 8) {           /* interim: 0x42d150 */
            memFree(s->text);
            s->text = NULL;
            s->size = 0;
        }
        return 1;
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_SCRI);
        return 1;
    }
    return 1;
}

/* @ 0x434710  the transforms of the object's tree */
void modpTRSCalcLTM(MODOBJ *o)
{
    if (o)
        calcLTM(o, 5, NULL);
}

/* @ 0x434880 modpTRSGetPosDir  a TRS object's position and direction: the local +Z axis (0x55e9b0) through the
 * rotation of its angles (float sums stored at each step like the original) */
int modpTRSGetPosDir(MODOBJ *o, float *pos, float *dir)
{
    static const float fwd[3] = {0.0f, 0.0f, 1.0f};         /* 0x55e9b0 */
    MODTRS *t;
    float m[16];
    int i;
    if (!o || !(o->kind->flags & MODK_TRS))
        return 0;
    t = (MODTRS *)(o + 1);
    if (pos) {
        pos[0] = t->pos[0];
        pos[1] = t->pos[1];
        pos[2] = t->pos[2];
    }
    if (dir) {
        mtxFromTRS(0.0f, 0.0f, 0.0f, t->rot[0], t->rot[1], t->rot[2], 1.0f, 1.0f, 1.0f, m);
        for (i = 0; i < 3; i++) {
            dir[i] = m[i] * fwd[0];
            dir[i] = m[4 + i] * fwd[1] + dir[i];
            dir[i] = m[8 + i] * fwd[2] + dir[i];
        }
    }
    return 1;
}

/* @ 0x431b10  a MESH's vertices into its world matrix (float sums like the original); its TRS becomes position 0,
 * scale 1, rotation 0 and both matrices the identity; then the children */
static int freezeLTM(MODOBJ *o, int msg, void *param)
{
    static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};    /* 0x55e940 */
    if (o->cls == MOD_MESH) {
        MODMESH *m = (MODMESH *)o;
        const float *w = m->trs.world;
        int i, k;
        for (i = 0; i < m->nVerts; i++) {
            float *v = m->verts[i], out[3];
            for (k = 0; k < 3; k++) {
                float s = w[k] * v[0];
                s = w[4 + k] * v[1] + s;
                s = w[8 + k] * v[2] + s;
                out[k] = w[12 + k] + s;
            }
            v[0] = out[0];
            v[1] = out[1];
            v[2] = out[2];
        }
        for (k = 0; k < 3; k++) {
            m->trs.pos[k] = 0.0f;
            m->trs.rot[k] = 0.0f;
            m->trs.scale[k] = 1.0f;
        }
        memcpy(m->trs.ltm, ident, sizeof(ident));
        memcpy(m->trs.world, ident, sizeof(ident));
    }
    return modForAllChild(o, freezeLTM, param);
}

/* @ 0x431af0 */
void modpMeshFreezeLTM(MODOBJ *o)
{
    if (o)
        freezeLTM(o, 5, NULL);
}


/* @ 0x432450 */
MODLAYER *modpMeshFaceFindInfoType(MODOBJ *mesh, int face, unsigned channel)
{
    MODMESH *m = (MODMESH *)mesh;
    MODFACE *f;
    int i;
    if (!mesh || mesh->cls != MOD_MESH || face < 0 || face >= m->nFaces)
        return NULL;
    f = &m->faces[face];
    for (i = 0; i < f->nLayers; i++)
        if (f->layers[i].channel == channel)
            return &f->layers[i];
    return NULL;
}

/* @ 0x4324c0 */
MODLAYER *modpMeshFaceAddInfoType(MODOBJ *mesh, int face, unsigned channel)
{
    MODMESH *m = (MODMESH *)mesh;
    MODFACE *f;
    MODLAYER *l;
    if (!mesh || mesh->cls != MOD_MESH || face < 0 || face >= m->nFaces)
        return NULL;
    f = &m->faces[face];
    if ((l = modpMeshFaceFindInfoType(mesh, face, channel)) != NULL)
        return l;
    l = (MODLAYER *)memRealloc(f->layers, (size_t)(f->nLayers + 1) * sizeof(MODLAYER));
    if (!l)
        return NULL;
    f->layers = l;
    l = &l[f->nLayers++];
    memset(l, 0, sizeof(*l));
    l->channel = channel;
    l->tex = -1;
    return l;
}

/* @ 0x42b990  a new lightmap layer takes the uv of the face's BAS1 layer */
static void layerUVFromBase(MODFACE *f, MODLAYER *l)
{
    int i;
    if (l->uv)
        return;
    for (i = 0; i < f->nLayers; i++)
        if (f->layers[i].channel == MOD_FOURCC('B', 'A', 'S', '1'))
            break;
    if (i == f->nLayers || !f->layers[i].uv)
        return;
    if (!(l->uv = (int *)memCalloc(4, (size_t)f->n))) {
        tioError(NULL);
        return;
    }
    memcpy(l->uv, f->layers[i].uv, (size_t)f->n * 4);
}

/* @ 0x42ba20  the corners' own uv pairs appended to the mesh's list, the layer pointing at them */
static void layerOwnUV(MODMESH *m, MODFACE *f, MODLAYER *l, const float *uv)
{
    float (*all)[2];
    int i;
    memFree(l->uv);
    l->uv = NULL;
    if (!(l->uv = (int *)memCalloc(4, (size_t)f->n))) {
        tioError(NULL);
        return;
    }
    if (!(all = (float (*)[2])memRealloc(m->uvs, (size_t)(m->nUVs + f->n) * 8))) {
        tioError(NULL);
        return;
    }
    m->uvs = all;
    memcpy(all[m->nUVs], uv, (size_t)f->n * 8);
    for (i = 0; i < f->n; i++)
        l->uv[i] = m->nUVs + i;
    m->nUVs += f->n;
}

/* @ 0x42ac30  a layer (0x023b) */
static void readLayer(MODOBJ *o, MODFACE *f, int i, const TIOCHUNK *lc)
{
    TIOHANDLE *h = tioGetHandle();
    TIOCHUNK c;
    while (tiohbTell(h) < (int)lc->end) {
        tiohbReadChunk(h, &c);
        switch (c.tag) {
        case 0x303e:
            f->layers[i].n0c = tiohbReadDWord(h);
            break;
        case 0x303c:
            f->layers[i].tex = (int)tiohbReadDWord(h);
            break;
        case 0x303d:
            f->layers[i].channel = tiohbReadDWord(h);
            break;
        case 0x343f:
            if ((int)c.extra != f->n) {
                tioError("Wrong number of vertices in MODB_FACE_TEXINFO (%i, expected %i)", f->n, c.extra);
            } else if (!(f->layers[i].uv = (int *)memCalloc(4, (size_t)f->n))) {
                tioError(NULL);
            } else {
                tiohbRead(h, f->layers[i].uv, 4, f->n);
            }
            break;
        default:
            modWrongChunk(o, &c, MOD_MESH);
        }
    }
}

static int *readWordsAsInts(TIOHANDLE *h, int n)
{
    int *p = (int *)memCalloc(4, (size_t)n), k;
    if (!p)
        return NULL;
    tiohbRead(h, p, 2, n);
    for (k = n - 1; k >= 0; k--)
        p[k] = ((unsigned short *)p)[k];
    return p;
}

/* @ 0x42a610  a face (0x8218: the corner count, then its chunks) */
static int readFace(MODOBJ *o, int face, const TIOCHUNK *fc)
{
    static const unsigned lmNames[7] = {MOD_FOURCC('L', 'M', '_', '3'), MOD_FOURCC('L', 'M', '_', '4'),
                                        MOD_FOURCC('L', 'M', '_', '5'), MOD_FOURCC('L', 'M', '_', '6'),
                                        MOD_FOURCC('L', 'M', '_', '7'), MOD_FOURCC('L', 'M', '_', '8'),
                                        MOD_FOURCC('L', 'M', '_', '9')};
    MODMESH *m = (MODMESH *)o;
    MODFACE *f = &m->faces[face];
    TIOHANDLE *h = tioGetHandle();
    TIOCHUNK c, lc;
    MODLAYER *l;
    float *tmp;
    int v, i;
    f->n = (int)tiohbReadDWord(h);
    while (tiohbTell(h) < (int)fc->end) {
        tiohbReadChunk(h, &c);
        switch (c.tag) {
        case 0x3024:                /* a lightmap index (LM_2) */
        case 0x301f:                /* (LM_1) */
            v = (int)tiohbReadDWord(h);
            if (v != -1) {
                unsigned ch = c.tag == 0x3024 ? MOD_FOURCC('L', 'M', '_', '2') : MOD_FOURCC('L', 'M', '_', '1');
                if (!(l = modpMeshFaceAddInfoType(o, face, ch)))
                    goto nomem;
                l->tex = v;
                layerUVFromBase(f, l);
            }
            break;
        case 0x301e:                /* the BAS1 texture */
            if (!(l = modpMeshFaceAddInfoType(o, face, MOD_FOURCC('B', 'A', 'S', '1'))))
                goto nomem;
            l->tex = (int)tiohbReadDWord(h);
            break;
        case 0x2419:
            if (!(f->idx = readWordsAsInts(h, f->n)))
                goto noface;
            break;
        case 0x063a:
            if (f->nLayers > 0) {
                tioError("MODB_FACE_TEX_LIST chunk error: more than one list");
                return 0;
            }
            f->nLayers = (int)c.extra;
            if (!(f->layers = (MODLAYER *)memCalloc(c.extra, sizeof(MODLAYER))))
                goto nomem;
            for (i = 0; i < f->nLayers; i++) {
                tiohbReadChunk(h, &lc);
                if (lc.tag == 0x023b)
                    readLayer(o, f, i, &lc);
                else
                    modWrongChunk(o, &lc, MOD_MESH);
            }
            break;
        case 0x1428:
            if (!(f->b0c = (unsigned char *)memCalloc((size_t)f->n, 1)))
                goto nomem;
            tiohbRead(h, f->b0c, 1, f->n);
            break;
        case 0x2424:                /* BAS1 uv indices as words */
            if (!(l = modpMeshFaceAddInfoType(o, face, MOD_FOURCC('B', 'A', 'S', '1'))) ||
                !(l->uv = readWordsAsInts(h, f->n)))
                goto nomem;
            break;
        case 0x3020:
            f->color = tiohbReadDWord(h);
            break;
        case 0x3021:
            tiohbReadDWord(h);
            break;
        case 0x3022:
            f->n30 = (int)tiohbReadDWord(h);
            break;
        case 0x641b:                /* BAS1 / LM_1 uv pairs of the corners */
        case 0x641c:
            if (!(l = modpMeshFaceAddInfoType(o, face, c.tag == 0x641b ? MOD_FOURCC('B', 'A', 'S', '1')
                                                                         : MOD_FOURCC('L', 'M', '_', '1'))) ||
                !(tmp = (float *)memCalloc((size_t)f->n, 8)))
                goto nomem;
            tiohbRead(h, tmp, c.tag == 0x641b ? 4 : 8, c.tag == 0x641b ? f->n * 2 : f->n);
            layerOwnUV(m, f, l, tmp);
            memFree(tmp);
            break;
        case 0x3423:
            if (!(f->d14 = (int *)memCalloc((size_t)f->n, 4)))
                goto noface;
            tiohbRead(h, f->d14, 4, f->n);
            break;
        case 0x3025:
            f->n24 = (int)tiohbReadDWord(h);
            break;
        case 0x3419:
            if (!(f->idx = (int *)memCalloc((size_t)f->n, 4)))
                goto noface;
            tiohbRead(h, f->idx, 4, f->n);
            break;
        case 0x3426:                /* further lightmaps LM_3 .. */
            for (i = 0; i < (int)c.extra; i++) {
                v = (int)tiohbReadDWord(h);
                if (i < 7) {
                    if (!(l = modpMeshFaceAddInfoType(o, face, lmNames[i])))
                        goto nomem;
                    l->tex = v;
                    layerUVFromBase(f, l);
                }
            }
            break;
        case 0x7027:
            tiohbReadPoint3D(h, f->normal);
            break;
        case 0x741a:
            if (!(f->normals = (float (*)[3])memCalloc((size_t)f->n, 12)))
                goto noface;
            tiohbRead(h, f->normals, 4, f->n * 3);
            break;
        default:
            modWrongChunk(o, &c, MOD_MESH);
        }
    }
    return 1;
noface:
    tioError("Not enough memory to load face list");
    return 0;
nomem:
    tioError(NULL);
    return 0;
}

/* Modern (not in the original game): a mesh's vertex colours, chunk 0x34f0 (D3DCOLOR a vertex, after 0x7411).
 * The converted PS2 levels carry their baked light so (the PC levels have light maps instead). Kept beside the
 * mesh, whose 0x290 bytes are the original's: a small table by the mesh's address; mod2ConvertObj copies them
 * into the render object's colours. */
/* The same table holds the other modern mesh chunks, by their tag: 0x74f1 the plants of a mesh (8 floats each)
 * and 0x74f2 the vertices' plant and weight (2 floats a vertex), see src\modern\plants.c. */
static struct VCOL {
    MODMESH *m;
    unsigned tag;
    unsigned *col;
    int n;
} *s_vcol;
static int s_nVcol, s_capVcol;

static void vcolDrop(MODMESH *m)
{
    int i;
    for (i = 0; i < s_nVcol;)
        if (s_vcol[i].m == m) {
            memFree(s_vcol[i].col);
            s_vcol[i] = s_vcol[--s_nVcol];
        } else
            i++;
}

/* n elements of `words` dwords each */
static int extraAdd(MODMESH *m, unsigned tag, TIOHANDLE *h, int n, int words)
{
    unsigned *col;
    if (n < 0 || n > 0x400000)
        return 0;
    if (s_nVcol == s_capVcol) {
        int cap = s_capVcol ? s_capVcol * 2 : 256;
        struct VCOL *t = (struct VCOL *)memRealloc(s_vcol, (size_t)cap * sizeof(*t));
        if (!t)
            return 0;
        s_vcol = t, s_capVcol = cap;
    }
    if (!(col = (unsigned *)memCalloc((size_t)n * (size_t)words + 1, 4)))
        return 0;
    tiohbRead(h, col, 4, n * words);
    s_vcol[s_nVcol].m = m, s_vcol[s_nVcol].tag = tag, s_vcol[s_nVcol].col = col, s_vcol[s_nVcol].n = n;
    s_nVcol++;
    return 1;
}

static int vcolAdd(MODMESH *m, TIOHANDLE *h, int n)
{
    return extraAdd(m, 0x34f0, h, n, 1);
}

const void *modMeshExtra(const MODOBJ *mesh, unsigned tag, int *n)
{
    int i;
    for (i = 0; i < s_nVcol; i++)
        if ((const MODOBJ *)s_vcol[i].m == mesh && s_vcol[i].tag == tag) {
            *n = s_vcol[i].n;
            return s_vcol[i].col;
        }
    return NULL;
}

const unsigned *modMeshVertexColors(const MODOBJ *mesh, int *n)
{
    return (const unsigned *)modMeshExtra(mesh, 0x34f0, n);
}

/* @ 0x429840  the mesh's chunks */
static int meshRead(MODOBJ *o, const TIOCHUNK *c)
{
    MODMESH *m = (MODMESH *)o;
    TIOHANDLE *h = tioGetHandle();
    TIOCHUNK e, d;
    float t[9];
    int i, k;
    switch (c->tag) {
    case 0x5438:
        if (c->extra == 9) {
            tiohbRead(h, &m->t248[0], 4, 3);
            tiohbRead(h, &m->t248[3], 4, 3);
            tiohbRead(h, &m->t248[6], 4, 3);
        } else {
            tioError("Chunk 0x%08X: wrong length (9 expected, %i)", 0x5438, c->extra);
        }
        return 1;
    case 0x3422:
        m->n230 = (int)c->extra;
        if (!(m->d234 = (unsigned (*)[2])memCalloc(c->extra, 8)))
            goto nomem;
        tiohbRead(h, m->d234, 4, m->n230 * 2);
        return 1;
    case 0x302f:
        m->n270 = (int)tiohbReadDWord(h);
        return 1;
    case 0x3031:
        m->n23c = (int)tiohbReadDWord(h);
        return 1;
    case 0x5410:                    /* the older transform: position, rotation, scale */
        tiohbRead(h, t, 4, 9);
        m->trs.pos[0] = t[0], m->trs.pos[1] = t[1], m->trs.pos[2] = t[2];
        m->trs.rot[0] = t[3], m->trs.rot[1] = t[4], m->trs.rot[2] = t[5];
        m->trs.scale[0] = t[6], m->trs.scale[1] = t[7], m->trs.scale[2] = t[8];
        return 1;
    case 0x302e:
        m->n26c = (int)tiohbReadDWord(h);
        return 1;
    case 0x0632:
        m->nEnv = (int)c->extra;
        if (!(m->env = (MODENV *)memCalloc(sizeof(MODENV), c->extra)))
            goto nomem;
        for (i = 0; i < m->nEnv; i++) {
            MODENV *v = &m->env[i];
            tiohbReadChunk(h, &e);
            if (e.tag != 0x3233) {
                tioError("Wrong SB file: MODB_ENV_ENTRY chunk %04X", e.tag);
                return 0;
            }
            v->n = (int)e.extra;
            while (tiohbTell(h) < (int)e.end) {
                void **dst;
                tiohbReadChunk(h, &d);
                if (d.tag == 0x3437)
                    dst = (void **)&v->d04;
                else if (d.tag == 0x5434)
                    dst = (void **)&v->f08;
                else if (d.tag == 0x5435)
                    dst = (void **)&v->f0c;
                else if (d.tag == 0x5436)
                    dst = (void **)&v->f10;
                else {
                    modWrongChunk(o, c, MOD_MESH);
                    continue;
                }
                if (d.tag != 0x3437 && v->n != (int)d.extra) {
                    tioError("Wrong nVertex number (%i, expected %i) in chunk %04X", d.extra, v->n, d.tag);
                    return 0;
                }
                if (!(*dst = memCalloc(4, (size_t)v->n)))
                    goto nomem;
                tiohbRead(h, *dst, 4, v->n);
            }
        }
        return 1;
    case 0x0617:
        m->nFaces = (int)c->extra;
        if (!(m->faces = (MODFACE *)memCalloc(c->extra, sizeof(MODFACE))))
            goto nomem;
        for (i = 0; i < m->nFaces; i++) {
            tiohbReadChunk(h, &e);
            if (e.tag != 0x8218) {
                tioError("Wrong SB file: MODB_FACE_ENTRY chunk %04X", e.tag);
                return 0;
            }
            m->faces[i].n30 = -1;
            if (!readFace(o, i, &e))
                return 0;
        }
        return 1;
    case 0x062a: {                  /* the vertices' bone weights, then gathered into three arrays */
        int total = 0, at;
        MODWEIGHT *w;
        if (!(m->weights = (MODWEIGHT *)memCalloc((size_t)m->nVerts, sizeof(MODWEIGHT))))
            goto nomem;
        for (i = 0; i < m->nVerts; i++) {
            w = &m->weights[i];
            tiohbReadChunk(h, &e);
            if (e.tag != 0x322b) {
                tioError("Wrong SB file: MODB_WEIGHT_ENTRY chunk %04X", e.tag);
                return 0;
            }
            w->n = (int)tiohbReadDWord(h);
            while (tiohbTell(h) < (int)e.end) {
                tiohbReadChunk(h, &d);
                if (d.tag == 0x342c || d.tag == 0x542d) {
                    if (w->n && w->n != (int)d.extra) {
                        tioError("Wrong nBones number (%i, expected %i) in chunk %04X", d.extra, w->n, d.tag);
                        return 0;
                    }
                    w->n = (int)d.extra;
                    if (d.tag == 0x342c) {
                        if (!(w->bones = (int *)memCalloc(4, (size_t)w->n)))
                            goto nomem;
                        tiohbRead(h, w->bones, 4, w->n);
                    } else {
                        if (!(w->weights = (float *)memCalloc(4, (size_t)w->n)))
                            goto nomem;
                        tiohbRead(h, w->weights, 4, w->n);
                    }
                } else {
                    modWrongChunk(o, c, MOD_MESH);
                }
            }
        }
        if (m->nVerts <= 0)
            return 1;
        for (i = 0; i < m->nVerts; i++)
            total += m->weights[i].n;
        w = m->weights;
        w[0].bones = (int *)memRealloc(w[0].bones, (size_t)total * 4 + 4);
        w[0].weights = (float *)memRealloc(w[0].weights, (size_t)total * 4 + 4);
        w[0].objs = (MODOBJ **)memCalloc((size_t)(total > 0 ? total : 1), sizeof(MODOBJ *));
        if (!w[0].bones || !w[0].weights || !w[0].objs) {
            tioError(NULL);
            memFree(m->weights);
            m->weights = NULL;
            return 0;
        }
        at = w[0].n;
        for (i = 1; i < m->nVerts; i++) {
            if (w[i].bones) {
                memcpy(w[0].bones + at, w[i].bones, (size_t)w[i].n * 4);
                memFree(w[i].bones);
                w[i].bones = w[0].bones + at;
            }
            if (w[i].weights) {
                memcpy(w[0].weights + at, w[i].weights, (size_t)w[i].n * 4);
                memFree(w[i].weights);
                w[i].weights = w[0].weights + at;
            }
            w[i].objs = w[0].objs + at;
            at += w[i].n;
        }
        return 1;
    }
    case 0x0640:
        m->nStripes = (int)c->extra;
        if (!(m->stripes = (MODSTRIPE *)memCalloc(sizeof(MODSTRIPE), c->extra)))
            goto nomem;
        for (i = 0; i < m->nStripes; i++) {
            tiohbReadChunk(h, &e);
            if (e.tag != 0x0241) {
                tioError("Wrong SB file: MODB_FACE_STRIPE chunk %04X", e.tag);
                return 0;
            }
            tiohbReadChunk(h, &e);
            if (e.tag != 0x3442 || e.extra != 5) {
                tioError("Wrong SB file: MODB_FACE_STRIPE entry %04X (%i)", e.tag, e.extra);
                return 0;
            }
            tiohbRead(h, m->stripes[i].d, 4, 5);
        }
        return 1;
    case 0x2022:
        k = (int)(tiohbReadWord(h) & 0xff);
        for (i = 0; i < m->nFaces; i++)
            m->faces[i].color = (unsigned)k << 24 | 0xffffff;
        return 1;
    case 0x34f0:                    /* (modern, not the original's: a colour a vertex, see modMeshVertexColors) */
        if (m->nVerts != (int)c->extra || !vcolAdd(m, h, m->nVerts)) {
            tioError("Wrong vertex colour list");
            return 0;
        }
        return 1;
    case 0x34f4:                    /* (modern: vertex frames: {frame count, frames a second x 1000}, then
                                       {first frame, frame count} a clip) */
        if (c->extra < 2 || (c->extra & 1) || c->extra > 2 + 2 * 8 || !extraAdd(m, 0x34f4, h, (int)c->extra, 1)) {
            tioError("Wrong vertex frame header");
            return 0;
        }
        return 1;
    case 0x74f3:                    /* (modern: the vertices' places of every frame, src\modern\vanim.c) */
        if (m->nVerts < 1 || c->extra % (unsigned)m->nVerts || !extraAdd(m, 0x74f3, h, (int)c->extra, 3)) {
            tioError("Wrong vertex frame list");
            return 0;
        }
        return 1;
    case 0x74f1:                    /* (modern: the mesh's plants, 8 floats each) */
        if (!extraAdd(m, 0x74f1, h, (int)c->extra, 8)) {
            tioError("Wrong plant list");
            return 0;
        }
        return 1;
    case 0x74f4:                    /* (modern: the bushes' drag spots, 6 floats each) */
        if (!extraAdd(m, 0x74f4, h, (int)c->extra, 6)) {
            tioError("Wrong drag spot list");
            return 0;
        }
        return 1;
    case 0x74f2:                    /* (modern: the plant and the weight of every vertex) */
        if (m->nVerts != (int)c->extra || !extraAdd(m, 0x74f2, h, m->nVerts, 2)) {
            tioError("Wrong plant vertex list");
            return 0;
        }
        return 1;
    case 0x7413:
        m->nUVs = (int)c->extra;
        if (!(m->uvs = (float (*)[2])memCalloc(c->extra, 8)))
            goto nomem;
        tiohbRead(h, m->uvs, 4, m->nUVs * 2);
        return 1;
    case 0x7412:
        if (m->nVerts != (int)c->extra) {
            tioError("Wrong normList definition");
            return 0;
        }
        if (!(m->normals = (float (*)[3])memCalloc((size_t)m->nVerts, 12)))
            goto nomem;
        tiohbRead(h, m->normals, 4, m->nVerts * 3);
        return 1;
    case 0x7411:
        m->nVerts = (int)c->extra;
        if (!(m->verts = (float (*)[3])memCalloc(c->extra, 12)))
            goto nomem;
        tiohbRead(h, m->verts, 4, m->nVerts * 3);
        return 1;
    case 0x7029:
        tiohbReadPoint3D(h, m->p208);
        return 1;
    case 0x7030:
        tiohbReadPoint3D(h, m->p274);
        return 1;
    case 0x8215:
        m->prismY[0] = tiohbReadFloat(h);
        m->prismY[1] = tiohbReadFloat(h);
        m->nPrism = 4;
        for (i = 0; i < 4; i++) {
            m->prism[i][0] = tiohbReadFloat(h);
            m->prism[i][1] = tiohbReadFloat(h);
        }
        return 1;
    case 0x7414:
        tiohbReadPoint3D(h, m->bmin);
        tiohbReadPoint3D(h, m->bmax);
        return 1;
    case 0x7439:
        if (!m->nVerts) {
            tioError("Unexpected shape vertex entry: no vertices");
            return 1;
        }
        if (c->extra % (unsigned)m->nVerts)
            tioWarning("Shape vertex entry has wrong length %i (vertices %i)", c->extra, m->nVerts);
        if (!(m->shapes = (float (*)[3])memCalloc(12, c->extra))) {
            tioError(NULL);
            return 1;
        }
        tiohbRead(h, m->shapes, 4, (int)c->extra * 3);
        m->nShapes = (int)(c->extra / (unsigned)m->nVerts);
        return 1;
    case 0x8216:
        m->sphere[3] = tiohbReadFloat(h);
        tiohbReadPoint3D(h, m->sphere);
        return 1;
    }
    modWrongChunk(o, c, MOD_MESH);
    return 1;
nomem:
    tioError(NULL);
    return 0;
}

/* @ 0x4294f0 (the destroy part) */
static void meshFree(MODMESH *m)
{
    int i, k;
    vcolDrop(m);
    for (i = 0; m->faces && i < m->nFaces; i++) {
        MODFACE *f = &m->faces[i];
        for (k = 0; f->layers && k < f->nLayers; k++)
            memFree(f->layers[k].uv);
        memFree(f->layers);
        memFree(f->idx);
        memFree(f->normals);
        memFree(f->b0c);
        memFree(f->d14);
    }
    memFree(m->faces);
    memFree(m->verts);
    memFree(m->normals);
    memFree(m->uvs);
    memFree(m->d234);
    memFree(m->shapes);
    m->faces = NULL;
    m->verts = NULL;
    m->normals = NULL;
    m->uvs = NULL;
    m->d234 = NULL;
    m->shapes = NULL;
    m->nShapes = 0;
    if (m->weights) {
        if (m->nVerts > 0) {
            memFree(m->weights[0].bones);
            memFree(m->weights[0].objs);
            memFree(m->weights[0].weights);
        }
        memFree(m->weights);
        m->weights = NULL;
    }
    for (i = 0; m->env && i < m->nEnv; i++) {
        memFree(m->env[i].d04);
        memFree(m->env[i].f08);
        memFree(m->env[i].f10);
        memFree(m->env[i].f0c);
    }
    memFree(m->env);
    m->env = NULL;
    m->nEnv = 0;
    memFree(m->stripes);
    m->stripes = NULL;
    m->nStripes = 0;
    m->nUVs = m->n230 = m->nVerts = m->nFaces = 0;
}

/* @ 0x4294f0  MESH (copying and writing come with the tools that need them) */
static int meshProc(MODOBJ *o, int msg, void *param)
{
    MODMESH *m = (MODMESH *)o;
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_14:
        return 1;
    case MODM_CREATE:
        m->t248[6] = m->t248[7] = m->t248[8] = 1.0f;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        meshFree(m);
        return 1;
    case MODM_READ:
        return meshRead(o, (const TIOCHUNK *)param);
    case MODM_WRONGCHUNK:
        modWrongChunk(o, (const TIOCHUNK *)param, MOD_MESH);
        return 1;
    }
    return 0;
}

/* @ 0x42dd00  SPLN (the key reading of 0x865d; the 0x065a form and writing come with the editors' files) */
static int splnProc(MODOBJ *o, int msg, void *param)
{
    MODSPLN *s = (MODSPLN *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    SPLINE *old;
    int i;
    switch (msg) {
    case MODM_CREATE:
        s->spline = splCreate(0, 0, 0);
        o->flags |= MODF_NAMED;
        s->n88 = 0;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        if (s->spline)
            splFree(s->spline);
        s->spline = NULL;
        s->n88 = 0;
        return 1;
    case MODM_READ:
        switch (c->tag) {
        case 0x305c:
            s_spl305c = (int)tiohbReadDWord(h);
            return 1;
        case 0x3057:
            s->n88 = (int)tiohbReadDWord(h);
            return 1;
        case 0x3058:
            s->spline->a = (int)tiohbReadDWord(h);
            return 1;
        case 0x3059:
            s->spline->b = (int)tiohbReadDWord(h);
            return 1;
        case 0x305d:
            s_splKeySize = (int)tiohbReadDWord(h);
            return 1;
        case 0x305e:
            s_splType = (int)tiohbReadDWord(h);
            return 1;
        case 0x865d:
            old = s->spline;
            if (!s_splType)
                tioWarning("Unknown R3D spline type, use default");
            s->spline = splCreate(s_splType, old->a, old->b);
            splFree(old);
            if (!s->spline) {
                tioError("Not enough memory");
                return 0;
            }
            if (s->spline->keySize < 1 || (s->spline->keySize & 3)) {
                tioError("Wrong spline keypoint size: %i", s->spline->keySize);
                return 0;
            }
            if (s_splKeySize != s->spline->keySize) {
                tioError("Wrong spline keypoint size: %i (wanted %i)", s->spline->keySize, s_splKeySize);
                return 0;
            }
            if (!splAllocKeys(s->spline, (int)c->extra)) {
                tioError("Not enough memory");
                return 0;
            }
            for (i = 0; i < (int)c->extra; i++) {
                TIOCHUNK k;
                tiohbReadChunk(h, &k);
                if (k.tag != 0x805b) {
                    tioError("Wrong MODB_SPL_KEYENTRY chunk definition");
                    return 0;
                }
                tiohbRead(h, (char *)s->spline->keys + i * s->spline->keySize, 4, s->spline->keySize / 4);
            }
            return 1;
        }
        /* fall through */
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_SPLN);
        return 1;
    }
    return 1;
}

/* @ 0x42d530  SNCH: a sound channel (max / min distance, the bone's name; 0x50e3 is read and dropped) */
static int snchProc(MODOBJ *o, int msg, void *param)
{
    MODSNCH *s = (MODSNCH *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_READ:
        switch (c->tag) {
        case 0x50e0:
            s->maxDist = tiohbReadFloat(h);
            return 1;
        case 0x50e1:
            s->minDist = tiohbReadFloat(h);
            return 1;
        case 0x40e2:
            tiohbReadString(h, s->bone, sizeof(s->bone));
            return 1;
        case 0x50e3:
            tiohbReadFloat(h);
            return 1;
        }
        tioWarning("Wrong ChunkID (0x%04X)", c->tag);
        tiohbSeek(h, (int)c->end, SEEK_SET);
        return 1;
    case MODM_WRONGCHUNK:
        tiohbSeek(h, (int)c->end, SEEK_SET);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY:
        s->maxDist = ((const MODSNCH *)param)->maxDist;
        s->minDist = ((const MODSNCH *)param)->minDist;
        memcpy(s->bone, ((const MODSNCH *)param)->bone, sizeof(s->bone));
        return 1;
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_CREATE:
    case MODM_DESTROY:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_EMPTY:
    case MODM_14:
        return 1;
    }
    return msg == MODM_CHILD || msg == MODM_WRITE ? 1 : 0;
}

/* @ 0x42d770  SOND: a sound (loop count, pause, fades, the following sound's name).
 * Interim: the string list 0x44e8 (+0x88 / +0x8c), the string 0x40e9 (+0x90) and the writing are left out (no
 * function of the sound layer examined reads them); 0x30eb and 0x50ee are read and dropped as in the original. */
static int sondProc(MODOBJ *o, int msg, void *param)
{
    MODSOND *s = (MODSOND *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_READ:
        switch (c->tag) {
        case 0x30e6:
            s->fadeOut = (int)tiohbReadDWord(h);
            return 1;
        case 0x30e7:
            s->fadeIn = (int)tiohbReadDWord(h);
            return 1;
        case 0x30ea:
            s->loops = (int)tiohbReadDWord(h);
            return 1;
        case 0x30eb:
            tiohbReadDWord(h);
            return 1;
        case 0x30ec:
            s->pause = (int)tiohbReadDWord(h);
            return 1;
        case 0x40ed:
            tiohbReadString(h, s->next, sizeof(s->next));
            return 1;
        case 0x50ee:
            tiohbReadFloat(h);
            return 1;
        case 0x40e9:                            /* interim: not kept */
        case 0x44e8:
            tiohbSeek(h, (int)c->end, SEEK_SET);
            return 1;
        }
        tioWarning("Wrong ChunkID (0x%04X)", c->tag);
        tiohbSeek(h, (int)c->end, SEEK_SET);
        return 1;
    case MODM_WRONGCHUNK:
        tiohbSeek(h, (int)c->end, SEEK_SET);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY:
        s->loops = ((const MODSOND *)param)->loops;
        s->pause = ((const MODSOND *)param)->pause;
        memcpy(s->next, ((const MODSOND *)param)->next, sizeof(s->next));
        s->fadeIn = ((const MODSOND *)param)->fadeIn;
        s->fadeOut = ((const MODSOND *)param)->fadeOut;
        return 1;
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_CREATE:
    case MODM_DESTROY:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_EMPTY:
    case MODM_14:
        return 1;
    }
    return msg == MODM_CHILD || msg == MODM_WRITE ? 1 : 0;
}

/* @ 0x42d1b0  ASEQ: a sequence's frame rate, length, speed and sub-range (the name comes with the object's own
 * chunk 0x4003). Interim: MODM_SETNAME (modpSeqSetName) is not rebuilt, the name is copied by modSetName; writing
 * comes with the tools. */
static int aseqProc(MODOBJ *o, int msg, void *param)
{
    MODASEQ *a = (MODASEQ *)o;
    const MODASEQ *src = (const MODASEQ *)param;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    float f;
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_DESTROY:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_EMPTY:
    case MODM_14:
        return 1;
    case MODM_CREATE:
        a->speed = 1.0f;
        return 1;
    case MODM_READ:
        switch (c->tag & 0xffff) {
        case 0x3050:
            a->fps = (int)tiohbReadDWord(h);
            return 1;
        case 0x3051:
            a->frames = (int)tiohbReadDWord(h);
            return 1;
        case 0x3055:
            a->rangeStart = (int)tiohbReadDWord(h);
            return 1;
        case 0x3056:
            a->rangeEnd = (int)tiohbReadDWord(h);
            return 1;
        case 0x5052:
            a->speed = tiohbReadFloat(h);
            return 1;
        case 0x5053:                    /* the older end, a float (0: the whole length) */
            f = tiohbReadFloat(h);
            a->rangeEnd = 1e-6f <= (float)fabs(f) ? (int)f : a->frames;
            return 1;
        case 0x5054:                    /* the older length of the range */
            f = tiohbReadFloat(h);
            a->rangeEnd = (int)f - a->rangeStart;
            return 1;
        }
        /* fall through */
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_ASEQ);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY:
        a->fps = src->fps;
        a->frames = src->frames;
        a->speed = src->speed;
        a->rangeStart = src->rangeStart;
        a->rangeEnd = src->rangeEnd;
        return 1;
    case MODM_CHILD:
    case MODM_WRITE:
        return 1;
    }
    return 0;
}

/* @ 0x424480  ANIM: a MESH's rest transform in the sequence of its id (0x5410: nine floats). Interim: the 0x8611
 * list (0x4c-byte entries {0x3012, 0x4012 string, 0x3012}; in none of the game's files) is stepped over with a
 * warning; MODM_NAMED (the ASEQ's name, else "ANI_%03i"), copying and writing come with the tools. */
static int animProc(MODOBJ *o, int msg, void *param)
{
    MODANIM *a = (MODANIM *)o;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_14:
        return 1;
    case MODM_CREATE:
        a->trs[0] = a->trs[1] = a->trs[2] = 0.0f;
        a->trs[3] = a->trs[4] = a->trs[5] = 0.0f;
        a->trs[6] = a->trs[7] = a->trs[8] = 1.0f;
        o->flags |= MODF_NAMED;
        return 1;
    case MODM_DESTROY:
    case MODM_EMPTY:
        a->nList = 0;
        memFree(a->list);
        a->list = NULL;
        return 1;
    case MODM_READ:
        if ((c->tag & 0xffff) == 0x5410) {
            tiohbRead(h, a->trs, 4, 9);
            return 1;
        }
        if ((c->tag & 0xffff) == 0x8611) {
            tioWarning("ANIM %s: the 0x8611 list (%i entries) is not read", o->name, (int)c->extra);
            tiohbSeek(h, (int)c->end, SEEK_SET);
            return 1;
        }
        /* fall through */
    case MODM_WRONGCHUNK:
        modWrongChunk(o, c, MOD_ANIM);
        return 1;
    case MODM_CHILD:
    case MODM_WRITE:
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        return 1;
    }
    return 0;
}

/* @ 0x42f160  EVOL: a volume: its type (0x30d0), the shape by the type (0x80d3 box tiohbChReadBBox 0x418710, 0x80d4
 * prism tiohbChReadBPrizm 0x418790, 0x80d5 cylinder tiohbChReadBCyl 0x4188c0, 0x80d6 sphere tiohbChReadBSPhere
 * 0x418840, 0x80d7 oriented box: four points), a float (0x50df) and a string (0x40d2). Interim: MODM_NAMED (the
 * names "Active" / "Deactive" by flags10) and writing come with the tools. */
static int evolProc(MODOBJ *o, int msg, void *param)
{
    MODEVOL *v = (MODEVOL *)o;
    const MODEVOL *src = (const MODEVOL *)param;
    TIOCHUNK *c = (TIOCHUNK *)param;
    TIOHANDLE *h = tioGetHandle();
    unsigned tag;
    int i;
    switch (msg) {
    case MODM_REGISTER:
    case MODM_UNREGISTER:
    case MODM_DESTROY:
    case MODM_SAVESTART:
    case MODM_LOADSTART:
    case MODM_EMPTY:
    case MODM_14:
        return 1;
    case MODM_CREATE:
        v->f138 = -1.0f;
        return 1;
    case MODM_READ:
        tag = c->tag & 0xffff;
        switch (tag) {
        case 0x30d0:
            v->type = (int)tiohbReadDWord(h);
            return 1;
        case 0x50df:
            v->f138 = tiohbReadFloat(h);
            return 1;
        case 0x40d2:
            tiohbReadString(h, v->s13c, 0x40);
            return 1;
        case 0x80d3:
            if (v->type != 1)
                tioWarning("MOD_VOLUME: unexpected bbox entry (%i)", v->type);
            tiohbReadPoint3D(h, &v->shape[0]);
            tiohbReadPoint3D(h, &v->shape[3]);
            return 1;
        case 0x80d4:                    /* bottom y, top y, then the four corners (x, z) */
            if (v->type != 2)
                tioWarning("MOD_VOLUME: unexpected bprizm entry (%i)", v->type);
            v->shape[0x29] = tiohbReadFloat(h);
            v->shape[0x2a] = tiohbReadFloat(h);
            *(int *)&v->shape[0] = 4;
            for (i = 0; i < 4; i++) {
                v->shape[1 + i * 2] = tiohbReadFloat(h);
                v->shape[2 + i * 2] = tiohbReadFloat(h);
            }
            return 1;
        case 0x80d5:
            if (v->type != 3)
                tioWarning("MOD_VOLUME: unexpected bcyl entry (%i)", v->type);
            tiohbReadPoint3D(h, &v->shape[0]);
            v->shape[3] = tiohbReadFloat(h);
            v->shape[4] = tiohbReadFloat(h);
            return 1;
        case 0x80d6:
            if (v->type != 4)
                tioWarning("MOD_VOLUME: unexpected bsph entry (%i)", v->type);
            tiohbReadPoint3D(h, &v->shape[0]);
            v->shape[3] = tiohbReadFloat(h);
            return 1;
        case 0x80d7:
            if (v->type != 5)
                tioWarning("MOD_VOLUME: unexpected obb entry (%i)", v->type);
            tiohbReadPoint3D(h, &v->shape[0]);
            tiohbReadPoint3D(h, &v->shape[3]);
            tiohbReadPoint3D(h, &v->shape[6]);
            tiohbReadPoint3D(h, &v->shape[9]);
            return 1;
        case 0x80dd:
        case 0x80de:
            tioWarning("MOD_VOLUME: old style volume chunk 0x%04X - skip", tag);
            tiohbSeek(h, (int)c->end, SEEK_SET);
            return 1;
        }
        modWrongChunk(o, c, MOD_EVOL);
        return 1;
    case MODM_WRONGCHUNK:
        tiohbSeek(h, (int)c->end, SEEK_SET);
        return 1;
    case MODM_DUPLICATE:
    case MODM_DUPLICATE2:
        modEmpty(o);
        /* fall through */
    case MODM_COPY:
        v->type = src->type;
        memcpy(v->shape, src->shape, sizeof(v->shape));
        v->f138 = src->f138;
        strcpy(v->s13c, src->s13c);
        return 1;
    case MODM_WRITE:                    /* (interim) */
        return 1;
    }
    return 0;
}

/* @ 0x434fd0  modpVolIsBelongPoint: 1 when the point is in the EVOL: box (0x410a80), prism (0x411f40), sphere
 * (radius + 0.001), oriented box (0x40cf40); a cylinder answers 0 */
int modpVolIsBelongPoint(const MODOBJ *evol, const float *p)
{
    const MODEVOL *v = (const MODEVOL *)evol;
    if (!evol || evol->cls != MOD_EVOL || !p || !v->type)
        return 0;
    switch (v->type) {
    case 1:
        return boxHasPoint(p, v->shape);
    case 2:
        return prismHasPoint(p, (const PRISM *)v->shape);
    case 4: {
        const float *c = v->shape;
        double dx = (double)c[0] - (double)p[0], dy = (double)c[1] - (double)p[1], dz = (double)c[2] - (double)p[2];
        return sqrt(dx * dx + dy * dy + dz * dz) <= (double)c[3] + 0.001f;
    }
    case 5:
        return boxContainsPoint(p, v->shape);
    }
    return 0;
}

/* @ 0x42f7d0  the EVOL's shape as a generic volume (volume.h): box 1, prism 2, cylinder 3, sphere 4, an
 * oriented box (EVOL type 5) as type 6; NULL for anything else */
void *modVolGet(const MODOBJ *evol, void *volume)
{
    const MODEVOL *v = (const MODEVOL *)evol;
    VOLUME *out = (VOLUME *)volume;
    static const int n[6] = {0, 6, 0x2b, 5, 4, 0xc};
    if (!evol || evol->cls != MOD_EVOL || !out || v->type < 1 || v->type > 5)
        return NULL;
    out->type = v->type == 5 ? VOL_OBB : v->type;
    memcpy(out->u.f, v->shape, (size_t)n[v->type] * 4);
    return out;
}

/* @ 0x43baa0 */
int modInit(void)
{
    static const struct {
        unsigned cls, flags;
        int size;
        MODPROC proc;
        const char *name;
    } kinds[25] = {
        {MOD_DESC, 0x12, 0xcc, descProc, "MOD_DESCR"}, {MOD_MESH, 1, 0x290, meshProc, "MOD_MESH"},
        {MOD_LITD, 9, 0x188, NULL, "MOD_LIGHT"}, {MOD_CAMR, 8, 0xb8, camrProc, "MOD_CAMERA"},
        {MOD_TEXR, 0, 0x110, NULL, "MOD_TEXTURE"}, {MOD_MATR, 8, 0xcc, NULL, "MOD_MATERIAL"},
        {MOD_GLTX, 0, 0x9c, gltxProc, "MOD_GLBTEXTURE"}, {MOD_HHID, 2, 200, NULL, "MOD_HIDING"},
        {MOD_COLL, 2, 0xd0, collProc, "MOD_COLLISION"}, {MOD_EMPT, 8, 0x88, NULL, "MOD_EMPTY"},
        {MOD_INST, 9, 0x1b8, instProc, "MOD_INSTANCE"}, {MOD_MARK, 9, 0x134, NULL, "MOD_MARKER"},
        {MOD_ASEQ, 8, 0xa8, aseqProc, "MOD_SEQUENCE"}, {MOD_ANIM, 2, 0xb4, animProc, "MOD_ANIMATION"},
        {MOD_SPLN, 0, 0x90, splnProc, "MOD_SPLINE"}, {MOD_DYNM, 9, 0x194, NULL, "MOD_DYNAMIC"},
        {MOD_CNST, 0, 0xa4, NULL, "MOD_CONSTRAINT"}, {MOD_CVOL, 0, 0x90, NULL, "MOD_CHARVOL"},
        {MOD_EVOL, 0, 0x17c, evolProc, "MOD_VOLUME"}, {MOD_SCRI, 0, 0x90, scriProc, "MOD_SCRIPT"},
        {MOD_MODL, 0x10, 0x154, modlProc, "MOD_MODEL"}, {MOD_MSHD, 0, 0x94, NULL, "MOD_MAT_SHADER"},
        {MOD_FOLD, 0x18, 0x90, foldProc, "MOD_FOLDER"}, {MOD_SOND, 0, 0xec, sondProc, "MOD_SOUND"},
        {MOD_SNCH, 0, 0xd4, snchProc, "MOD_SNDCHANNEL"}};
    int i, ok = 1;
    if (s_initCount > 0) {
        s_initCount++;
        return 1;
    }
    s_initCount++;
    s_nKinds = 0;
    for (i = 0; i < 25; i++) {
        /* the 64-bit objects are larger than the original's (pointers): the kind's data at most doubles */
        int size = kinds[i].size * 2 + (int)sizeof(MODOBJ);
        ok &= modRegisterType(kinds[i].cls, kinds[i].flags, size, kinds[i].proc ? kinds[i].proc : skipChunks,
                              kinds[i].name);
    }
    return ok;
}

/* @ 0x43bdc0 */
void modTerm(void)
{
    MODHOOK *h, *n;
    int i;
    if (s_initCount > 1) {
        s_initCount--;
        return;
    }
    s_initCount--;
    for (i = 0; i < s_nExt; i++)            /* the external files (modTermExtFiles 0x437f50) while the kinds live */
        modDestroy(s_ext[i].root);
    memFree(s_ext);
    s_ext = NULL;
    s_nExt = 0;
    modSetDBRoot(NULL);
    for (i = 0; i < s_nKinds; i++)
        modUnRegisterType(s_kinds[i].cls);
    s_nKinds = 0;
    memset(s_kinds, 0, sizeof(s_kinds));
    for (h = s_hook; h; h = n) {
        n = h->next;
        memFree(h);
    }
    s_hook = NULL;
}
