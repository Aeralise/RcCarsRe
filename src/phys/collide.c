/* The level's collision (research\reimpl\contact_map.md): the COLL object's voxels (0x424e90 reads them, 0x436ec0
 * copies them to scene + 0x34 at CONVERT_ENV) and the queries against the static environment:
 *  - the candidates 0x453660: the voxels of the query's box (0x453740) or along a segment (0x453d00 with the walk
 *    0x4564b0) list their meshes once (a stamp per mesh, one counter 0x561898 for every query) and OR the entries'
 *    face bits into the mesh's set, which is only cleared when the mesh is listed with stamp 1; then the filter
 *    0x453580 drops the meshes with flag 0x200000 (`NC`) or 1 and those the query's flags exclude;
 *  - the sphere query 0x454970 -> 0x4549f0: per listed face the test 0x409760 with the face's frame (0x409330
 *    without one); pass 1 keeps the nearest contact that is at least 0.0001 inside the radius, pass 2 (flag 0x400)
 *    adds the others within `extra` whose point is not within `merge` of a stored one, up to max + 1 records;
 *  - the segment test 0x4557e0 -> 0x455890 -> 0x455af0: a ray without a radius against the front faces, the
 *    nearest crossing (0x4562f0 skips meshes whose bounding sphere / box the ray misses).
 * Interim: the instances' sphere pass 0x455270 (only reached without query flag 4; the rays' 0x455950 is
 * src\phys\collinst.c, used by the modern ShotsHitObjects only - every caller of the original passes flag 4), the capsule
 * mode (flag 0x40, 0x40ab50), the instance-owned meshes' own bounds and face trees (0x44b2b0, 0x448d50, 0x4530e0:
 * such a mesh is tested with its own sphere and all its listed faces) and the per-face stamp lists of grids
 * without face bits (+0x60) are not rebuilt. 0x409330 (meshes without frames) is from the decompile only.
 * Rebuild only: collEnvReady's log line and the guards marked so. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "snow.h"
#include "gm.h"
#include "mem.h"
#include "mod.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "geom.h"
#include "collmath.h"
#include "collide.h"
#include "volume.h"

static MODCOLL *findColl(MODOBJ *o)
{
    MODOBJ *c;
    if (!o)
        return NULL;
    if (o->cls == MOD_COLL)
        return (MODCOLL *)o;
    if ((c = o->child) != NULL) {
        MODOBJ *first = c;
        do {
            MODCOLL *k = findColl(c);
            if (k)
                return k;
            c = c->next;
        } while (c && c != first);
    }
    return NULL;
}

/* @ 0x436ec0  the grid from the level model's COLL object (scene + 0x34) */
int collBuildGrid(R3DSCENE *s, MODOBJ *model)
{
    MODCOLL *k = findColl(model);
    COLLGRID *g;
    unsigned cells, i, total;
    if (!s)
        return 0;
    collFreeGrid(s);
    if (!k || !k->count) {
        logErr("Can't find collision detection info");
        return 0;
    }
    g = (COLLGRID *)memCalloc(1, sizeof(COLLGRID));
    if (!g)
        return 0;
    g->n[0] = k->n[0], g->n[1] = k->n[1], g->n[2] = k->n[2];
    memcpy(g->min, k->min, sizeof(g->min));
    memcpy(g->max, k->max, sizeof(g->max));
    for (i = 0; i < 3; i++)                         /* 0x4563e0 */
        g->cell[i] = g->n[i] > 0 ? (g->max[i] - g->min[i]) / (float)g->n[i] : 1.0f;
    cells = (unsigned)(g->n[0] * g->n[1] * g->n[2]);
    g->count = (unsigned short *)memCalloc(cells, 2);
    g->start = (unsigned *)memCalloc(cells, 4);
    g->nMeshes = s->nMeshes;
    g->stamp = (unsigned short *)memCalloc((size_t)(g->nMeshes > 0 ? g->nMeshes : 1), 2);
    if (!g->count || !g->start || !g->stamp) {
        s->coll = g;
        collFreeGrid(s);
        return 0;
    }
    memcpy(g->count, k->count, cells * 2);
    memcpy(g->start, k->start, cells * 4);
    for (i = 0, total = 0; i < cells; i++)
        total += g->count[i];
    g->nEntries = total;
    g->mesh = (unsigned *)memCalloc(total ? total : 1, 4);
    if (g->mesh)
        for (i = 0; i < total; i++)
            g->mesh[i] = k->obj[i];
    /* the face bits (0x4373a0 attaches the per-face info; the sets per mesh hold its faces' bits) */
    if (k->faceBits && k->nFaces && k->nEntries == total) {
        unsigned bytes = 0;
        g->entryBits = (unsigned char **)memCalloc(total ? total : 1, sizeof(unsigned char *));
        g->meshBitsLen = (unsigned short *)memCalloc((size_t)(g->nMeshes > 0 ? g->nMeshes : 1), 2);
        g->meshBits = (unsigned char **)memCalloc((size_t)(g->nMeshes > 0 ? g->nMeshes : 1), sizeof(unsigned char *));
        for (i = 0; i < total; i++)
            bytes += ((k->nFaces[i] - 1) >> 3) + 1;
        g->bitBlock = (unsigned char *)memCalloc(bytes ? bytes : 1, 1);
        if (g->entryBits && g->meshBitsLen && g->meshBits && g->bitBlock) {
            unsigned char *p = g->bitBlock;
            for (i = 0; i < total; i++) {
                unsigned len = ((k->nFaces[i] - 1) >> 3) + 1;
                memcpy(p, k->faceBits[i], len);
                g->entryBits[i] = p;
                p += len;
                if ((int)g->mesh[i] < g->nMeshes && g->meshBitsLen[g->mesh[i]] < len)
                    g->meshBitsLen[g->mesh[i]] = (unsigned short)len;
            }
            for (i = 0; i < (unsigned)g->nMeshes; i++)
                if (g->meshBitsLen[i])
                    g->meshBits[i] = (unsigned char *)memCalloc(g->meshBitsLen[i], 1);
        }
    }
    s->coll = g;
    logMsg("Collision grid: %i x %i x %i voxels, %u entries, %i meshes%s", g->n[0], g->n[1], g->n[2], total,
           g->nMeshes, g->entryBits ? ", face bits" : "");
    return 1;
}

/* @ 0x48d990  the per-face collision info of a level from a file of its own (the map loader's step CONVERT_LOCALCDT,
 * when the level's database brought none, gmload.c): a level file <name>.sb takes <name>.cdtf beside it, a model of
 * the game database <model>.cdtf of CDTFPath (Config.gm: .\CDTF). The file: four dwords 'CDTF', '   1', '   0',
 * 'CDTF' (as a little-endian dword: 0x43445446, 0x31202020, 0x30202020, 0x43445446), the entries' count (it must be
 * the grid's), then per entry of the grid, in the grid's order, the bits of its mesh's faces that reach the voxel
 * ((faces - 1) / 8 + 1 bytes, the division of a signed int: a mesh of no faces takes 1), the file's place then
 * rounded up to 4. The grid gets the entries' bit sets (+0x68 / +0x6c / +0x70) and each mesh's set of the same size
 * (+0x74 / +0x80 / +0x84). 0x48dd90 ("Converting perface CDT info...") then turns the bits into the entries' face
 * number lists (+0x48 / +0x4c / +0x50) and per-mesh tables (+0x60 / +0x64 / +0x78 / +0x7c / +0x88) for the queries:
 * the rebuild's queries read the bit sets themselves (as with the database's own info, collBuildGrid), so that
 * conversion is only its log here. None of the shipped levels has such a file (the DVD install has no CDTF folder):
 * "Unable to find CDT Per Face collision info" and the load goes on. Returns 0 (the map's load fails, error code 35)
 * only for a damaged file: a wrong header or a count other than the grid's. */
int collLoadCdtf(R3DSCENE *s, const char *mapName)
{
    COLLGRID *g = s ? (COLLGRID *)s->coll : NULL;
    char name[MAX_PATH], path[MAX_PATH], *dot, *slash, *slash2;
    unsigned char *buf, *p, *end, *block;
    unsigned size = 0, i, count, bytes = 0, pos;
    int found, m, isSb;
    if (!g || !mapName)
        return 1;
    /* tfsGetExt / tfsAddExt: the name's extension (after its last slash) replaced by cdtf, or cdtf added; a level
     * file (.sb) takes the file beside it, a database model the one of CDTFPath */
    lstrcpynA(name, mapName, sizeof(name) - 6);
    dot = strrchr(name, '.');
    slash = strrchr(name, '\\');
    slash2 = strrchr(name, '/');
    if (slash2 > slash)
        slash = slash2;
    if (dot && slash && dot < slash)
        dot = NULL;
    isSb = dot && !_stricmp(dot + 1, "sb");
    if (dot)
        *dot = 0;
    strcat(name, ".cdtf");
    if (isSb) {
        lstrcpynA(path, name, sizeof(path));
        found = tioFileExists(path);
    } else {
        found = pathMake("CDTF", name, path);
    }
    if (!found || !(buf = (unsigned char *)tioLoadFile(path, &size))) {
        logLevel(2, "Unable to find CDT Per Face collision info (%s)\n", name);
        return 1;
    }
    logMsg("Loading CDTF: %s", path);
    logMsg("Loading CDT Per Face collision info...");
    end = buf + size;
    if (size < 20 || ((unsigned *)buf)[0] != 0x43445446u || ((unsigned *)buf)[1] != 0x31202020u ||
        ((unsigned *)buf)[2] != 0x30202020u || ((unsigned *)buf)[3] != 0x43445446u) {
        logErr("CDT Per Face collision info has invalid header");
        memFree(buf);
        return 0;
    }
    count = ((unsigned *)buf)[4];
    if (count != g->nEntries) {
        logErr("CDT Per Face info has wrong number of entries (%u, the grid has %u)", count, g->nEntries);
        memFree(buf);
        return 0;
    }
    for (i = 0; i < count; i++) {
        const R3DOBJ *o = (int)g->mesh[i] < s->nMeshes ? s->meshes[g->mesh[i]] : NULL;
        int f = (o ? o->nFaces : 0) - 1;
        bytes += (unsigned)(f / 8 + 1);
    }
    g->entryBits = (unsigned char **)memCalloc(count ? count : 1, sizeof(unsigned char *));
    g->meshBitsLen = (unsigned short *)memCalloc((size_t)(g->nMeshes > 0 ? g->nMeshes : 1), 2);
    g->meshBits = (unsigned char **)memCalloc((size_t)(g->nMeshes > 0 ? g->nMeshes : 1), sizeof(unsigned char *));
    g->bitBlock = block = (unsigned char *)memCalloc(bytes ? bytes : 1, 1);
    if (!g->entryBits || !g->meshBitsLen || !g->meshBits || !block) {
        memFree(buf);
        return 0;
    }
    p = buf + 20;
    for (i = 0; i < count; i++) {
        const R3DOBJ *o = (int)g->mesh[i] < s->nMeshes ? s->meshes[g->mesh[i]] : NULL;
        int f = (o ? o->nFaces : 0) - 1;
        unsigned len = (unsigned)(f / 8 + 1);
        g->entryBits[i] = block;
        if (p + len <= end)
            memcpy(block, p, len);
        block += len;
        p += len;
        pos = (unsigned)(p - buf);
        p = buf + ((pos + 3) & ~3u);
    }
    for (m = 0; m < g->nMeshes; m++) {
        const R3DOBJ *o = s->meshes[m];
        int f = (o ? o->nFaces : 0) - 1;
        g->meshBitsLen[m] = (unsigned short)(f / 8 + 1);
        g->meshBits[m] = (unsigned char *)memCalloc(g->meshBitsLen[m], 1);
    }
    memFree(buf);
    logMsg("Loaded OK...");
    logMsg("Converting perface CDT info...");
    logMsg("Converted OK...");
    logMsg("Collision grid: %u entries, face bits from %s", count, path);
    return 1;
}

void collFreeGrid(R3DSCENE *s)
{
    COLLGRID *g = s ? (COLLGRID *)s->coll : NULL;
    int i;
    if (!g)
        return;
    memFree(g->count);
    memFree(g->start);
    memFree(g->mesh);
    memFree(g->stamp);
    memFree(g->entryBits);
    if (g->meshBits)
        for (i = 0; i < g->nMeshes; i++)
            memFree(g->meshBits[i]);
    memFree(g->meshBits);
    memFree(g->meshBitsLen);
    memFree(g->bitBlock);
    memFree(g);
    s->coll = NULL;
}

/* ---- the candidates (0x453660) ---- */

#define COLL_CAP 200                /* the list's capacity (0x452f10(200, 5000)); 201 ids can be written */

typedef struct COLLLIST {
    int count;                      /* [0] */
    int ids[COLL_CAP + 1];          /* [1] the meshes; their face bit sets ([8]) are the grid's meshBits */
} COLLLIST;

static int s_stamp = 0x7fffffff;    /* 0x561898: the query counter of every level query */

/* @ 0x451830  the next stamp; 0 when it wrapped to 1 (the caller clears the meshes' stamps) */
static int nextStamp(void)
{
    if (s_stamp < 0xffff) {
        s_stamp++;
        return 1;
    }
    s_stamp = 1;
    return 0;
}

/* the entry's mesh into the list (once per query) and its face bits into the mesh's set, which is cleared only
 * when the mesh is listed with stamp 1 (0x453a93 .. 0x453ae3); 0 when the list is full */
static int listEntry(COLLGRID *g, COLLLIST *l, unsigned ent)
{
    unsigned m = g->mesh[ent];
    int bits;
    if ((int)m >= g->nMeshes)       /* (the rebuild's guard) */
        return 1;
    bits = g->entryBits && g->meshBits && g->meshBits[m];
    if (g->stamp[m] != (unsigned short)s_stamp) {
        if (COLL_CAP < l->count)
            return 0;
        l->ids[l->count] = (int)m;
        /* modern (2026-12-04, a player: 2 .. 10 fps in Zombies on the PS2 track Jungle Beat): cleared at every
         * query's first listing of the mesh, not only at stamp 1 as the original - there the set grew for 65535
         * queries to every face any query had touched, and a converted level's mesh of 28 000 faces had them all
         * tested by each car's spheres (the faces outside the query's voxels are too far to touch anyway) */
        if (bits)
            memset(g->meshBits[m], 0, g->meshBitsLen[m]);
        l->count++;
        g->stamp[m] = (unsigned short)s_stamp;
    }
    if (bits) {
        int b;
        for (b = 0; b < g->meshBitsLen[m]; b++)
            g->meshBits[m][b] |= g->entryBits[ent][b];
    }
    return 1;
}

/* @ 0x453740  the meshes of the voxels the box of a and b grown by r covers */
static void listBox(COLLGRID *g, const float *a, const float *b, float r, COLLLIST *l)
{
    int lo[3], hi[3], x, y, z, k;
    for (k = 0; k < 3; k++) {
        float mn = a[k] < b[k] ? a[k] : b[k], mx = a[k] < b[k] ? b[k] : a[k];
        mn = mn - r, mx = mx + r;
        lo[k] = (int)(((double)mn - g->min[k] - 1e-06f) / g->cell[k]);
        hi[k] = (int)(((double)mx - g->min[k] - 1e-06f) / g->cell[k]);
        if (lo[k] < 0) lo[k] = 0;
        if (lo[k] > g->n[k] - 1) lo[k] = g->n[k] - 1;
        if (hi[k] < 0) hi[k] = 0;
        if (hi[k] > g->n[k] - 1) hi[k] = g->n[k] - 1;
    }
    l->count = 0;
    for (x = lo[0]; x <= hi[0]; x++)
        for (y = lo[1]; y <= hi[1]; y++)
            for (z = lo[2]; z <= hi[2]; z++) {
                int cell = (g->n[1] * x + y) * g->n[2] + z, e;
                for (e = 0; e < g->count[cell]; e++)
                    if (!listEntry(g, l, g->start[cell] + (unsigned)e))
                        return;
            }
}

/* @ 0x453d00  the meshes of the voxels the segment passes (0x4564b0, up to 2000 voxels) */
static void listSegment(COLLGRID *g, const float *a, const float *b, COLLLIST *l)
{
    static int cells[2000];
    int n = 0, i, e;
    gridSegmentVoxels((const GRIDDIM *)&g->n[0], a, b, cells, &n, 2000);
    l->count = 0;
    for (i = 0; i < n; i++)
        for (e = 0; e < g->count[cells[i]]; e++)
            if (!listEntry(g, l, g->start[cells[i]] + (unsigned)e))
                return;
}

/* 0x453580's rule for one mesh: 1 when a query with these flags never tests it */
static int meshFiltered(const R3DOBJ *o, unsigned flags)
{
    unsigned f = o->flags;
    if ((f & 0x200000) || (f & 1))
        return 1;
    if (((flags & 0x2000) && (f & 0x100000)) || ((flags & 0x800) && (f & 2)) || ((flags & 0x1000) && (f & 4)) ||
        ((flags & 0x20) && (f & 0x400000)))
        return 1;
    if (!o->inst)
        return (flags & 1) != 0;
    if ((flags & 2) || (o->inst->flags & 0x70))
        return 1;
    return (flags & 0x20) && (o->inst->flags & 4);
}

/* @ 0x453580  the listed meshes the query does not want are taken out */
static void listFilter(R3DSCENE *s, unsigned flags, COLLLIST *l)
{
    int i, k = 0;
    for (i = 0; i < l->count; i++) {
        const R3DOBJ *o = s->meshes[l->ids[i]];
        if (!o || meshFiltered(o, flags))       /* (a missing object: the rebuild's guard) */
            continue;
        l->ids[k++] = l->ids[i];
    }
    l->count = k;
}

/* @ 0x453660  the candidate meshes of a query: around the segment a -> b within r, or along it when r < 1e-6 */
static void listCandidates(R3DSCENE *s, COLLGRID *g, const float *a, const float *b, float r, unsigned flags,
                           COLLLIST *l)
{
    l->count = 0;
    if (!nextStamp())
        memset(g->stamp, 0, (size_t)g->nMeshes * 2);
    if (g->flags & 2)
        return;
    if (r < 1e-06f)
        listSegment(g, a, b, l);
    else
        listBox(g, a, b, r, l);
    listFilter(s, flags, l);
}

/* 0x453660 for a caller outside this file (the shadows' mark 0x44c750, src\render\shd.c): the candidates' mesh
 * ids, valid until the next call; their number. (The original's callers each own a list, 0x452f10; here one.) */
int collCandidates(R3DSCENE *s, const float *a, const float *b, float r, unsigned flags, const int **ids)
{
    static COLLLIST list;
    COLLGRID *g = s ? (COLLGRID *)s->coll : NULL;
    *ids = list.ids;
    if (!g || !s->meshes)
        return 0;
    listCandidates(s, g, a, b, r, flags, &list);
    return list.count;
}

/* modern (2026-12-04, the Zombies slowdown on the converted PS2 levels): the next face from f on whose bit is set, n
 * when none - the same faces in the same order as testing every bit, the zero bytes / words passed at once */
static int nextFace(const unsigned char *bits, int f, int n)
{
    while (f < n) {
        if (!(f & 63) && f + 64 <= n) {
            unsigned long long w;
            memcpy(&w, bits + (f >> 3), 8);
            if (!w) {
                f += 64;
                continue;
            }
        }
        if (!(f & 7) && !bits[f >> 3]) {
            f += 8;
            continue;
        }
        if (bits[f >> 3] & (1 << (f & 7)))
            return f;
        f++;
    }
    return n;
}

static int meshFar(const float *c, const R3DOBJ *o, float r);
static int faceWorld(const R3DOBJ *o, int f, CPOLY *poly);

/* rebuild only (the developer command `collprobe`): every mesh the grid lists around the point within r, with what
 * keeps the car's sphere query (COLLQ_NO_INST) from testing it, and its faces the sphere touches */
void collProbe(R3DSCENE *s, const float *c, float r)
{
    COLLGRID *g = s ? (COLLGRID *)s->coll : NULL;
    COLLLIST list;
    int i;
    if (!g || !s->meshes) {
        logMsg("collprobe: no collision grid");
        return;
    }
    list.count = 0;
    if (!nextStamp())
        memset(g->stamp, 0, (size_t)g->nMeshes * 2);
    listBox(g, c, c, r, &list);
    logMsg("collprobe: %.2f %.2f %.2f r %.2f: %i mesh(es) listed", c[0], c[1], c[2], r, list.count);
    for (i = 0; i < list.count; i++) {
        const R3DOBJ *o = s->meshes[list.ids[i]];
        const unsigned char *bits = g->entryBits && g->meshBits ? g->meshBits[list.ids[i]] : NULL;
        int f, nb = 0, touch = 0;
        const char *why = NULL;
        if (!o)
            why = "no object";
        else if (meshFiltered(o, COLLQ_NO_INST))
            why = "filtered (flags 0x200001)";
        else if (!o->faces || !o->verts || !o->normals)
            why = !o->faces ? "no faces" : !o->verts ? "no vertices" : "no face normals";
        else if (meshFar(c, o, r + 1e-05f))
            why = "bounding sphere far";
        if (o && o->faces && o->verts && o->normals)
            for (f = 0; f < o->nFaces; f++) {
                CPOLY poly;
                float p[3], d;
                if (bits && !(bits[f >> 3] & (1 << (f & 7)))) {
                    f = nextFace(bits, f, o->nFaces) - 1;   /* (modern: the clear bits skipped a byte / 8 at a time) */
                    continue;
                }
                nb++;
                if (!faceWorld(o, f, &poly))
                    continue;
                if (o->frames ? spherePolygonFrame(c, &poly, o->normals[f], 0, p, &d, r, o->frames[f])
                              : spherePolygon(c, &poly, o->normals[f], 0, p, &d, r))
                    touch++;
            }
        logMsg("collprobe:  mesh %i %s: flags %#x draw %#x faces %i (%i in the voxels), frames %s, inst %s -> %s, "
               "%i face(s) touched", list.ids[i], o ? o->name : "?", o ? o->flags : 0, o ? o->draw : 0,
               o ? o->nFaces : 0, nb, o && o->frames ? "yes" : "no", o && o->inst ? "yes" : "no",
               why ? why : "tested", touch);
    }
}

/* rebuild only: once per level, what 0x453580 removes from every query (flag 0x200000 `NC` or 1) */
void collEnvReady(R3DSCENE *s)
{
    COLLGRID *g = s ? (COLLGRID *)s->coll : NULL;
    unsigned char *seen;
    char names[600];
    unsigned e;
    int nGrid = 0, nNC = 0, nHid = 0, cut = 0;
    size_t len = 0;
    if (!g || !s->meshes || !(seen = (unsigned char *)memCalloc((size_t)(g->nMeshes > 0 ? g->nMeshes : 1), 1)))
        return;
    names[0] = 0;
    for (e = 0; e < g->nEntries; e++) {
        unsigned m = g->mesh[e];
        const R3DOBJ *o;
        if ((int)m >= g->nMeshes || seen[m])
            continue;
        seen[m] = 1;
        nGrid++;
        if (!(o = s->meshes[m]) || !(o->flags & 0x200001))
            continue;
        if (o->flags & 0x200000)
            nNC++;
        else
            nHid++;
        if (!cut && len + strlen(o->name) + 3 < sizeof(names) - 8)
            len += (size_t)sprintf(names + len, "%s%s", len ? ", " : "", o->name);
        else if (!cut) {
            strcpy(names + len, " ...");
            cut = 1;
        }
    }
    memFree(seen);
    logMsg("Collision filter (0x453580): %i of the grid's %i meshes are never tested (%i NC, %i hidden)%s%s",
           nNC + nHid, nGrid, nNC, nHid, len ? ": " : "", names);
}

/* ---- the sphere query (0x4549f0) ---- */

/* the face's polygon in the world: copied with mesh flag 0x10, else through the world matrix (+0x6c) with every
 * partial sum stored (0x454d65 .. 0x454da8) */
static int faceWorld(const R3DOBJ *o, int f, CPOLY *poly)
{
    const R3DFACE *fc = &o->faces[f];
    int k;
    if (fc->n < 1 || fc->n > 20)    /* (the rebuild's guard: the record holds 20 corners) */
        return 0;
    poly->n = fc->n;
    for (k = 0; k < fc->n; k++) {
        const float *w = o->verts[fc->idx[k]];
        if (o->flags & 0x10)
            memcpy(poly->v[k], w, 12);
        else
            vecXform(w, poly->v[k], o->world);
    }
    return 1;
}

/* @ 0x455420  1 when the mesh's bounding sphere (+0x2d4) is farther than r from the point.
 * Interim: an instance-owned mesh has the instance volume's sphere here (0x44b2b0). */
static int meshFar(const float *c, const R3DOBJ *o, float r)
{
    double dx = (double)o->sphere[0] - c[0], dy = (double)o->sphere[1] - c[1], dz = (double)o->sphere[2] - c[2];
    return (double)o->sphere[3] + r < sqrt((dz * dz + dy * dy) + dx * dx);
}

/* @ 0x409330  as 0x409760 for a polygon without a precomputed frame: the frame (x along the first edge) is built
 * here (0x408540) and the point goes back through 0x408460. (From the decompile; not in the harness. Only meshes
 * without +0x2f0 frames get here: none of the environment's.) */
int spherePolygon(const float *c, const CPOLY *poly, const float *nrm, int back, float *point, float *dist,
                  float radius)
{
    CPOLY lp;
    float d, X[3], Z[3], l, F[16], B[16], pl[3], e[3], t[3], best, dd;
    const float *v0 = poly->v[0];
    double q;
    int i;
    if (poly->n < 2)                /* (the rebuild's guard) */
        return 0;
    d = (float)((((double)c[0] - v0[0]) * nrm[0] + ((double)c[2] - v0[2]) * nrm[2]) + ((double)c[1] - v0[1]) * nrm[1]);
    if (d > radius || -radius > d || (!back && d < -1e-06f))
        return 0;
    X[0] = poly->v[1][0] - v0[0], X[1] = poly->v[1][1] - v0[1], X[2] = poly->v[1][2] - v0[2];
    l = sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
    if (l >= 1e-06f && fabsf(l - 1.0f) >= 1e-06f) {
        l = 1.0f / l;
        X[0] *= l, X[1] *= l, X[2] *= l;
    }
    Z[0] = X[1] * nrm[2] - X[2] * nrm[1];               /* X x N */
    Z[1] = X[2] * nrm[0] - X[0] * nrm[2];
    Z[2] = X[0] * nrm[1] - X[1] * nrm[0];
    mtxViewFromAxes(v0, X, nrm, Z, F);
    vecXform(c, pl, F);
    lp.n = poly->n;
    for (i = 0; i < poly->n; i++)
        vecXform(poly->v[i], lp.v[i], F);
    if (pointInPolygonXZ(&lp, pl)) {
        if (dist)
            *dist = fabsf(pl[1]);
        if (point) {
            pl[1] = 0.0f;
            mtxFromAxes(v0, X, nrm, Z, B);
            vecXform(pl, point, B);
        }
        return 1;
    }
    best = (float)pointSegmentXZ(pl, lp.v[poly->n - 1], lp.v[0], e);
    for (i = 0; i < poly->n - 1; i++) {
        q = pointSegmentXZ(pl, lp.v[i], lp.v[i + 1], t);
        if (q < best) {
            memcpy(e, t, 12);
            best = (float)q;
        }
    }
    if (best > (double)radius * radius)
        return 0;
    dd = (pl[2] - e[2]) * (pl[2] - e[2]) + (pl[1] - e[1]) * (pl[1] - e[1]) + (pl[0] - e[0]) * (pl[0] - e[0]);
    if ((double)radius * radius + 0.0001f < dd)
        return 0;
    if (dist)
        *dist = sqrtf(dd);
    if (point) {
        mtxFromAxes(v0, X, nrm, Z, B);
        vecXform(e, point, B);
    }
    return 1;
}

/* @ 0x412970  a point against a prism of 4 corners: 2 when the point is inside (0x411f40; the distance 0 and the
 * point itself are given back), else 1 with the distance to the nearest of the prism's six faces (0x412000; each
 * face's normal 0x40d8b0, the face test 0x409330 without a back side and with the radius 2e6), the nearest point
 * on it and the face's index. As in the original, when no face answers (the point is behind all of them without
 * being inside, by the tolerances) the distance is 2e6 and point / face are not written. (From the decompile;
 * not in the harness, like 0x409330.) */
int prismNearest(const float *p, const PRISM *prism, float *point, float *dist, int *face)
{
    CPOLY faces[6];
    float n[3], pt[3], d, best = 2e6f, bestPt[3];
    int i, bestFace = 0, found = 0;
    if (prismHasPoint(p, prism)) {
        if (dist)
            *dist = 0.0f;
        if (point)
            memcpy(point, p, 12);
        return 2;
    }
    prismFaces(prism, faces);
    for (i = 0; i < 6; i++) {
        triNormal(faces[i].v[0], faces[i].v[1], faces[i].v[2], n);
        if (spherePolygon(p, &faces[i], n, 0, pt, &d, 2e6f) && d < best) {
            best = d;
            memcpy(bestPt, pt, 12);
            bestFace = i;
            found = 1;
        }
    }
    if (dist)
        *dist = best;
    if (found) {                    /* (the original copies its uninitialised locals otherwise) */
        if (point)
            memcpy(point, bestPt, 12);
        if (face)
            *face = bestFace;
    }
    return 1;
}

static void hitSet(COLLHIT *h, R3DOBJ *o, int meshId, int face, const float *p, float d)
{
    h->obj = o;
    h->inst = o->inst;
    h->meshId = o->inst ? o->unk20c : meshId;       /* the instance's sub index (+0x20c) */
    h->face = face;
    memcpy(h->point, p, 12);
    h->dist = d;
    h->flags |= 4;
}

/* @ 0x454970 -> 0x4549a0 -> 0x4549f0  a sphere against the environment's faces. Flags (the query record's +0):
 * 1 no environment meshes, 2 no instance-owned ones, 0x20 / 0x800 / 0x1000 / 0x2000 the mesh filters, 0x400 all
 * contacts. Without 0x400 the nearest face that is at least 0.0001 inside `radius` goes to hits[0] (extra, merge
 * and max are not read). With 0x400 the faces are tested within radius + extra; hits[0] is the nearest and a
 * second pass adds every other face whose distance is below min(nearest, radius) + extra and whose point is not
 * within `merge` of a stored one; it stops at the first face hit seen once more than `max` are stored, so hits
 * needs max + 1 records, and those records have face 0. The voxel box and the meshes' bounding test use `radius`
 * only. Returns the number of records (the query's +4).
 * Interim: flag 0x40 (capsule) finds nothing; the instance pass 0x455270 (flag 4 off) is not rebuilt. */
static int collSphereEnv(R3DSCENE *s, const float *centre, float radius, unsigned flags, float extra, float merge,
                         int max, COLLHIT *hits)
{
    COLLGRID *g = s ? (COLLGRID *)s->coll : NULL;
    COLLLIST list;
    float cur, first = 0.0f, bestP[3] = {0.0f, 0.0f, 0.0f};
    int second = 0, any = 0, found = 0, bestCand, bestFace, i, f, j;
    if (hits)
        memset(&hits[0], 0, sizeof(hits[0]));           /* 0x454970 */
    if (!g || !s->meshes || (flags & 0x40))
        return 0;
    listCandidates(s, g, centre, centre, radius, flags, &list);
pass:
    cur = radius;
    if (flags & 0x400)
        cur = radius + extra;
    bestCand = bestFace = -1;
    for (i = 0; i < list.count; i++) {
        R3DOBJ *o = s->meshes[list.ids[i]];
        const unsigned char *bits = g->entryBits && g->meshBits ? g->meshBits[list.ids[i]] : NULL;
        if (!o->faces || !o->verts || !o->normals)      /* (the rebuild's guard) */
            continue;
        if (!o->inst) {
            if (flags & 1)
                continue;
        } else if ((flags & 2) || (o->inst->flags & 0x70))
            continue;
        if (meshFar(centre, o, radius + 1e-05f))
            continue;
        for (f = 0; f < o->nFaces; f++) {
            CPOLY poly;
            float p[3], d;
            int hit;
            if (bits && !(bits[f >> 3] & (1 << (f & 7)))) {
                f = nextFace(bits, f, o->nFaces) - 1;   /* (modern: the clear bits skipped a byte / 8 at a time) */
                continue;
            }
            if (!faceWorld(o, f, &poly))
                continue;
            if (o->frames)
                hit = spherePolygonFrame(centre, &poly, o->normals[f], 0, p, &d, cur, o->frames[f]);
            else
                hit = spherePolygon(centre, &poly, o->normals[f], 0, p, &d, cur);
            if (!hit)
                continue;
            if (!second) {                              /* pass 1: the nearest */
                if ((double)d + 0.0001f < cur) {
                    cur = d;
                    bestCand = i, bestFace = f;
                    memcpy(bestP, p, 12);
                    any = 1;
                }
            } else {                                    /* pass 2: the others */
                float lim;
                int keep = 1;
                if (found > max)
                    return found;
                lim = first < radius ? first + extra : extra + radius;
                if (!(d < lim))
                    continue;
                for (j = 0; j < found; j++) {
                    float dx = p[0] - hits[j].point[0], dy = p[1] - hits[j].point[1], dz = p[2] - hits[j].point[2];
                    if (sqrtf(dx * dx + dy * dy + dz * dz) < merge) {
                        keep = 0;
                        break;
                    }
                }
                if (keep) {
                    memset(&hits[found], 0, sizeof(hits[found]));
                    hitSet(&hits[found], o, list.ids[i], 0, p, d);
                    found++;
                }
            }
        }
    }
    if (second)
        return found < 1 ? 1 : found;
    if (!any)
        return 0;
    first = cur;
    if (hits)
        hitSet(&hits[0], s->meshes[list.ids[bestCand]], list.ids[bestCand], bestFace, bestP, cur);
    found = 1;
    if (!(flags & 0x400) || !hits)
        return 1;
    second = 1;
    goto pass;
}

/* the sphere query with the modern Snow's ice (src\modern\snow.c): the frozen water's nearest contact
 * joins the environment's - the nearest one without 0x400, one more record with it */
int collSphere(R3DSCENE *s, const float *centre, float radius, unsigned flags, float extra, float merge, int max,
               COLLHIT *hits)
{
    COLLHIT ice;
    int n = collSphereEnv(s, centre, radius, flags, extra, merge, max, hits);
    if (!snowFrozen() || (flags & 0x41) || !s)
        return n;
    memset(&ice, 0, sizeof(ice));
    if (!snowIceSphere(centre, (flags & 0x400) ? radius + extra : radius, &ice))
        return n;
    if (!hits)
        return n > 0 ? n : 1;
    if (n <= 0) {
        hits[0] = ice;
        return 1;
    }
    if (!(flags & 0x400)) {
        if (ice.dist < hits[0].dist)
            hits[0] = ice;
        return n;
    }
    if (n <= max)
        hits[n++] = ice;
    return n;
}

/* ---- the segment test (0x4557e0) ---- */

/* @ 0x4562f0  0 when the ray cannot reach the mesh within `best`: its bounding sphere (0x408f50), then its box
 * +0x210 (0x4112e0). Meshes with fewer than 8 faces always pass.
 * Interim: an instance-owned mesh has the instance volume's sphere and, with instance flag 0x10000, an updated
 * box here (0x44b2b0, 0x448d50); the mesh's own are used. */
static int rayMeshNear(const float *o, const float *dir, float best, const R3DOBJ *m)
{
    float t;
    if (m->nFaces < 8)
        return 1;
    if (!raySphere(o, dir, m->sphere, m->sphere[3], NULL, &t))
        return 0;
    if (best < t)
        return 0;
    if (m->inst && !(m->inst->flags & 0x10000))
        return 1;
    return rayBox(o, dir, m->bbox, best, NULL, NULL, NULL) != 0;
}

/* @ 0x456230 -> 0x455af0 (without a callback)  a ray (unit dir, length len) against the front faces of the
 * environment: the nearest crossing; a later face at the same distance replaces the earlier one */
static int rayEnv(R3DSCENE *s, const float *o, const float *dir, float len, unsigned flags, COLLHIT *hit)
{
    COLLGRID *g = (COLLGRID *)s->coll;
    COLLLIST list;
    float end[3], best = len, bestP[3] = {0.0f, 0.0f, 0.0f};
    int found = 0, bestCand = -1, bestFace = -1, i, f;
    end[0] = len * dir[0] + o[0], end[1] = len * dir[1] + o[1], end[2] = len * dir[2] + o[2];
    listCandidates(s, g, o, end, 0.0f, flags, &list);
    for (i = 0; i < list.count; i++) {
        const R3DOBJ *m = s->meshes[list.ids[i]];
        const unsigned char *bits = g->entryBits && g->meshBits ? g->meshBits[list.ids[i]] : NULL;
        if (!m->faces || !m->verts || !m->normals)      /* (the rebuild's guard) */
            continue;
        if (!rayMeshNear(o, dir, best, m))
            continue;
        for (f = 0; f < m->nFaces; f++) {
            const float *N = m->normals[f];
            CPOLY poly;
            double dn;
            float t, p[3];
            if (bits && !(bits[f >> 3] & (1 << (f & 7)))) {
                f = nextFace(bits, f, m->nFaces) - 1;   /* (modern: the clear bits skipped a byte / 8 at a time) */
                continue;
            }
            dn =((double)N[2] * dir[2] + (double)N[1] * dir[1]) + (double)N[0] * dir[0];
            if (dn > -1e-06f)                           /* front faces only */
                continue;
            if (!faceWorld(m, f, &poly))
                continue;
            t = (float)-(((((double)N[2] * o[2] + (double)N[1] * o[1]) + (double)N[0] * o[0]) +
                          -(((double)poly.v[0][2] * N[2] + (double)poly.v[0][1] * N[1]) + (double)poly.v[0][0] * N[0])) /
                         dn);
            if (t < 0.0f || t > best)
                continue;
            p[0] = t * dir[0] + o[0], p[1] = t * dir[1] + o[1], p[2] = t * dir[2] + o[2];
            if (!pointInPolygon3(&poly, p, N, 1e-06f))
                continue;
            found = 1;
            best = t;
            bestCand = i, bestFace = f;
            memcpy(bestP, p, 12);
        }
    }
    if (found && hit)
        hitSet(hit, s->meshes[list.ids[bestCand]], list.ids[bestCand], bestFace, bestP, best);
    return found;
}

/* @ 0x455890  a ray from o along the unit dir, len long. hit (may be NULL): the point, the distance along the
 * ray (+0x18), mesh and face; no normal. The environment first (a hit shortens the ray), then - without query
 * flag 4 - the instances (0x455950, src\phys\collinst.c; every caller of the original passes flag 4). */
int collRay(R3DSCENE *s, const float *o, const float *dir, float len, unsigned flags, COLLHIT *hit)
{
    COLLHIT tmp;
    int found;
    if (!hit)
        hit = &tmp;
    memset(hit, 0, sizeof(*hit));   /* (the original clears +0x1c only; its callers zero or ignore the rest) */
    if (fabsf(len) < 1e-06f || !s)
        return 0;
    found = s->coll && s->meshes && rayEnv(s, o, dir, len, flags, hit);
    if (found)
        len = hit->dist;
    if (snowFrozen() && !(flags & 1)) {     /* (modern Snow: the ice, snow.c) */
        COLLHIT ice;
        memset(&ice, 0, sizeof(ice));
        if (snowIceRay(o, dir, len, &ice)) {
            *hit = ice;
            len = hit->dist;
            found = 1;
        }
    }
    if (!(flags & COLLQ_NO_INST) && collRayInstances(s, o, dir, len, flags, hit))
        found = 1;
    if (!found)
        return 0;
    hit->flags |= 4;
    return 1;
}

/* @ 0x4557e0  the segment a -> b (0 when shorter than 0.001) */
int collSegment(R3DSCENE *s, const float *a, const float *b, unsigned flags, COLLHIT *hit)
{
    float d[3], len, k;
    d[0] = b[0] - a[0], d[1] = b[1] - a[1], d[2] = b[2] - a[2];
    len = (float)sqrt(((double)d[2] * d[2] + (double)d[1] * d[1]) + (double)d[0] * d[0]);
    if (fabsf(len) < 0.001f)
        return 0;
    k = 1.0f / len;
    d[0] *= k, d[1] *= k, d[2] *= k;
    return collRay(s, a, d, len, flags, hit);
}

/* @ 0x456260  1 when nothing is hit nearer than the segment's length (the race camera's line of sight) */
int collSegmentClear(R3DSCENE *s, const float *a, const float *b, unsigned flags, COLLHIT *hit)
{
    COLLHIT tmp;
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    if (!hit)
        hit = &tmp;
    if (collSegment(s, a, b, flags, hit) && hit->dist < sqrtf(dx * dx + dy * dy + dz * dz))
        return 0;
    return 1;
}
