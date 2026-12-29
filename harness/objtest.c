/* Level object tests against the mapped original (src\game\lvlmath.c):
 *  - the tyre marks' vertex colours 0x52b6b0 on random meshes (strips of quads / triangles with one or two uv
 *    layers, and random face soups, so that vertices used by exactly one corner appear in every position): the
 *    colours, the draw flags and the dirty marks are compared;
 *  - the draw distance rule 0x4487f0 on a fake instance (matrix at + 0xf8) and camera matrix, with distances on
 *    both sides of and exactly at the range;
 *  - the People class's ranges 0x510230 for the qualities 0 .. 3 (not -1: that reads the settings);
 *  - the coast strips' frame 0x51c800 (the vertex alpha from the sea's wave, the base layer's scroll);
 *  - the C runtime's qsort 0x54645f (src\core\crtsort.c) with the blend queue's comparator 0x45c390.
 * rendObjMark (0x457190, src\render\rend.c is not linked here) is provided below with the same two statements. */
#include <windows.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "r3dobj.h"
#include "lvlobj.h"
#include "stone.h"
#include "water.h"
#include "crtsort.h"

static unsigned s_seed = 777;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}
static float fr(float lo, float hi)
{
    return lo + (hi - lo) * (float)rnd() / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

int rendObjMark(R3DOBJ *o, unsigned what)       /* 0x457190 */
{
    o->flags |= R3DF_DIRTY;
    o->dirty |= what;
    return 1;
}

#define MAXV 64
#define MAXF 48

static R3DFACE s_faces[MAXF];
static unsigned short s_idx[MAXF * 4], s_uvIdx[MAXF * 4 * 2];
static float s_uvs[MAXV * 2][2];
static int s_colA[MAXV], s_colB[MAXV];

/* a random mesh into the shared arrays; returns the vertex count */
static int makeMesh(R3DOBJ *o, int kind)
{
    int nAll = 1 + (int)(rnd() % 2), nv, nf = 0, f, c, ni = 0, nu = 0;
    if (kind == 0) {                    /* a strip of quads: vertices 2k (u 0), 2k + 1 (u 1) */
        int segs = 1 + (int)(rnd() % 12);
        nv = (segs + 1) * 2;
        for (f = 0; f < segs; f++) {
            static const int q[4] = {0, 1, 3, 2};
            s_faces[nf].n = 4;
            s_faces[nf].idx = &s_idx[ni];
            s_faces[nf].uv = &s_uvIdx[nu];
            for (c = 0; c < 4; c++) {
                s_idx[ni++] = (unsigned short)(f * 2 + q[c]);
                s_uvIdx[nu++] = (unsigned short)(f * 2 + q[c]);
                if (nAll == 2)
                    s_uvIdx[nu++] = (unsigned short)(rnd() % (unsigned)nv);
            }
            nf++;
        }
        for (c = 0; c < nv; c++) {
            s_uvs[c][0] = (c & 1) ? 1.0f : 0.0f;
            if (rnd() % 16 == 0)
                s_uvs[c][0] += fr(-2e-6f, 2e-6f);       /* around the 1e-6 limit */
            s_uvs[c][1] = fr(0.0f, 8.0f);
        }
    } else {                            /* a soup of triangles / quads over a few vertices */
        nv = 3 + (int)(rnd() % (MAXV - 3));
        nf = 1 + (int)(rnd() % (kind == 1 ? 6 : MAXF));
        for (f = 0; f < nf; f++) {
            s_faces[f].n = (unsigned char)(3 + rnd() % 2);
            s_faces[f].idx = &s_idx[ni];
            s_faces[f].uv = &s_uvIdx[nu];
            for (c = 0; c < s_faces[f].n; c++) {
                int k;
                s_idx[ni++] = (unsigned short)(rnd() % (unsigned)nv);
                for (k = 0; k < nAll; k++)
                    s_uvIdx[nu++] = (unsigned short)(rnd() % (unsigned)(nv * 2));
            }
        }
        for (c = 0; c < nv * 2; c++) {
            s_uvs[c][0] = rnd() % 3 ? (float)(rnd() % 3) * 0.5f : fr(0.0f, 1.0f);
            if (rnd() % 8 == 0)
                s_uvs[c][0] += fr(-2e-6f, 2e-6f);
            s_uvs[c][1] = fr(0.0f, 1.0f);
        }
    }
    for (f = 0; f < nf; f++) {
        s_faces[f].nAll = (unsigned char)nAll;
        s_faces[f].nLayers = (unsigned char)nAll;
    }
    memset(o, 0, sizeof(*o));
    o->nVerts = nv;
    o->nFaces = nf;
    o->faces = s_faces;
    o->uvs = s_uvs;
    o->nUVs = nv * 2;
    o->draw = rnd() % 2 ? 0x121 : (rnd() & 0xfff);
    o->flags = rnd() & 0xff;
    o->dirty = rnd() % 2 ? 0 : 0x20;
    return nv;
}

int test_obj(int iters)
{
    typedef int (__cdecl *f_trace)(R3DOBJ *, void *);
    typedef int (__cdecl *f_beyond)(void *, const float *, float, float);
    typedef void (__cdecl *f_ranges)(int, float *, float *, float *, float *);
    static R3DOBJ a, b;
    static unsigned char inst[0x2a0];
    long calls, bad;
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;

    if (sizeof(R3DOBJ) != 0x330 || offsetof(R3DOBJ, vcolor) != 0x108 || offsetof(R3DOBJ, faces) != 0xf0 ||
        offsetof(R3DOBJ, uvs) != 0x110 || offsetof(R3DOBJ, nVerts) != 0xfc || sizeof(R3DFACE) != 0x18) {
        printf("%-20s R3DOBJ layout differs from the original's (size 0x%x)  FAIL\n", "traceColors",
               (unsigned)sizeof(R3DOBJ));
        return 1;
    }
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        int nv = makeMesh(&a, i % 3), ra, rb;
        b = a;
        for (k = 0; k < nv; k++)
            s_colA[k] = s_colB[k] = (int)(rnd() | 0xff000000u);
        a.vcolor = s_colA;
        b.vcolor = s_colB;
        ra = ORIG_FN(f_trace, 0x52b6b0)(&a, NULL);
        rb = traceColors(&b, NULL);
        calls++;
        if (ra != rb || memcmp(s_colA, s_colB, (size_t)nv * 4) || a.draw != b.draw || a.flags != b.flags ||
            a.dirty != b.dirty)
            bad++;
    }
    fails += line("traceColors", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float cam[16], *m = (float *)(inst + 0xf8), range = fr(0.5f, 60.0f), d;
        int ra, rb;
        for (k = 0; k < 16; k++) {
            cam[k] = fr(-100.0f, 100.0f);
            m[k] = fr(-100.0f, 100.0f);
        }
        switch (i % 4) {
        case 0:                         /* anywhere */
            break;
        case 1:                         /* near the range */
            d = range * fr(0.999f, 1.001f);
            m[12] = cam[12] + d * 0.6f;
            m[14] = cam[14] - d * 0.8f;
            break;
        case 2:                         /* exactly the range along x */
            m[12] = cam[12] = 0.0f;
            m[14] = 0.0f;
            cam[14] = range;
            break;
        default:                        /* the height does not count */
            m[12] = cam[12];
            m[14] = cam[14];
            break;
        }
        ra = ORIG_FN(f_beyond, 0x4487f0)(inst, cam, range, 120.0f);
        rb = instXZBeyond(m, cam, range);
        calls++;
        if (ra != rb)
            bad++;
    }
    fails += line("instXZBeyond", calls, bad);

    calls = bad = 0;
    for (i = 0; i < 64; i++) {
        float va[4], vb[4];
        int qual = i % 4, nul = i / 4;
        for (k = 0; k < 4; k++)
            va[k] = vb[k] = -1.0f - (float)k;
        ORIG_FN(f_ranges, 0x510230)(qual, nul & 1 ? NULL : &va[0], nul & 2 ? NULL : &va[1],
                                    nul & 4 ? NULL : &va[2], nul & 8 ? NULL : &va[3]);
        peopleRanges(qual, nul & 1 ? NULL : &vb[0], nul & 2 ? NULL : &vb[1], nul & 4 ? NULL : &vb[2],
                     nul & 8 ? NULL : &vb[3]);
        calls++;
        if (memcmp(va, vb, sizeof(va)))
            bad++;
    }
    fails += line("peopleRanges", calls, bad);
    /* the coast strips' frame 0x51c800: a fake record (0x2c bytes), a fake water record (the settings' pointer at
     * + 0x40, the clock at + 0x90) and the sliders at 0x14efd14; the colours, the texture coordinates, the marks
     * and the result are compared. The wave's scale is sometimes off 1 (s beyond -1 .. 1), HeightOn sometimes at
     * -1 (the zero span), the record sometimes inactive / out of sight, the scrolled range sometimes empty. */
    {
        typedef int (__cdecl *f_coast)(COAST *, float);
        static float verts[MAXV][3], uvA[MAXV * 2][2], uvB[MAXV * 2][2], set[0x4b];
        static int edge[MAXV];
        static unsigned char water[0xac];
        COASTSET *cs = (COASTSET *)(uintptr_t)0x14efd14;
        COAST ca, cb;
        if (sizeof(COAST) != 0x2c || offsetof(COAST, culled) != 0x28 || sizeof(COASTSET) != 0x18) {
            printf("%-20s COAST layout differs from the original's  FAIL\n", "coastUpdate");
            return fails + 1;
        }
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            int nv = 1 + (int)(rnd() % (MAXV - 1)), ra, rb;
            float time = fr(0.0f, 600.0f), dt = i % 9 ? fr(0.0f, 0.2f) : fr(-0.1f, 0.0f);
            memset(&a, 0, sizeof(a));
            a.nVerts = nv;
            a.verts = verts;
            a.nUVs = nv * 2;
            a.flags = rnd() & 0xff;
            a.dirty = rnd() % 2 ? 0 : 0x20;
            for (k = 0; k < nv; k++) {
                verts[k][0] = fr(-300.0f, 300.0f);
                verts[k][1] = fr(-1.0f, 1.0f);
                verts[k][2] = fr(-300.0f, 300.0f);
                edge[k] = rnd() % 3 == 0;
                s_colA[k] = s_colB[k] = (int)rnd();
            }
            for (k = 0; k < nv * 2; k++) {
                uvA[k][0] = uvB[k][0] = fr(0.0f, 1.0f);
                uvA[k][1] = uvB[k][1] = i % 4 ? fr(-6.0f, 6.0f) : fr(0.0f, 1.0f) + (float)(int)(rnd() % 5);
            }
            for (k = 0; k < 0x4b; k++)
                set[k] = fr(-1.0f, 1.0f);
            set[0] = fr(-500.0f, 500.0f);
            set[2] = fr(-500.0f, 500.0f);
            set[9] = fr(0.05f, 1.0f);
            set[0xa] = 1.0f / set[9];
            if (i % 5 == 0)
                set[0xa] *= fr(0.5f, 1.5f);
            set[0x10] = fr(0.0f, 10.0f);
            set[0x12] = 1.0f / fr(0.05f, 10.0f);
            *(float **)(water + 0x40) = set;
            *(float *)(water + 0x90) = time;
            cs->heightOn = i % 7 == 0 ? -1.0f : i % 7 == 1 ? -1.0f + fr(-2e-6f, 2e-6f) : fr(-1.0f, 1.0f);
            cs->heightOff = fr(-1.0f, 1.0f);
            cs->scrollVel = fr(0.0f, 2.0f);
            cs->alphaMin = fr(0.0f, 1.0f);
            cs->alphaMax = fr(0.0f, 1.0f);
            cs->activeRad = 100.0f;
            b = a;
            a.vcolor = s_colA;
            b.vcolor = s_colB;
            a.uvs = uvA;
            b.uvs = uvB;
            memset(&ca, 0, sizeof(ca));
            ca.active = i % 50 != 7;
            ca.culled = i % 50 == 9;
            ca.obj = &a;
            ca.water = water;
            ca.edge = edge;
            ca.baseFirst = (int)(rnd() % (unsigned)nv);
            ca.baseCount = i % 11 ? 1 + (int)(rnd() % (unsigned)nv) : 0;
            cb = ca;
            cb.obj = &b;
            ra = ORIG_FN(f_coast, 0x51c800)(&ca, dt);
            rb = coastUpdate(&cb, set, time, cs, dt);
            calls++;
            if (ra != rb || memcmp(s_colA, s_colB, (size_t)nv * 4) || memcmp(uvA, uvB, (size_t)nv * 2 * 8) ||
                a.flags != b.flags || a.dirty != b.dirty)
                bad++;
        }
        fails += line("coastUpdate", calls, bad);
    }
    /* the mesh outline 0x525ea0 (the streams' transparent edge): strips, soups and grids of quads / triangles with
     * faces left out (holes, several loops, vertices where loops touch); the count and the vertices are compared */
    {
        typedef int (__cdecl *f_outline)(R3DOBJ *, int *);
        static int oa[MAXV + 2], ob[MAXV + 2];
        long loops = 0;
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            int ra, rb;
            if (i % 3 == 2) {                   /* a grid */
                int w = 1 + (int)(rnd() % 6), h = 1 + (int)(rnd() % 4), x, y, nf = 0, ni = 0;
                int holes = i % 2 ? (int)(rnd() % 4) : 0;
                memset(&a, 0, sizeof(a));
                for (y = 0; y < h; y++)
                    for (x = 0; x < w; x++) {
                        int v0 = y * (w + 1) + x, v1 = v0 + 1, v2 = v1 + w + 1, v3 = v0 + w + 1;
                        if (holes && rnd() % 8 < (unsigned)holes)
                            continue;
                        if (rnd() % 3 == 0) {   /* two triangles */
                            s_faces[nf].n = 3;
                            s_faces[nf].idx = &s_idx[ni];
                            s_idx[ni++] = (unsigned short)v0, s_idx[ni++] = (unsigned short)v1;
                            s_idx[ni++] = (unsigned short)v2;
                            nf++;
                            s_faces[nf].n = 3;
                            s_faces[nf].idx = &s_idx[ni];
                            s_idx[ni++] = (unsigned short)v0, s_idx[ni++] = (unsigned short)v2;
                            s_idx[ni++] = (unsigned short)v3;
                            nf++;
                        } else {
                            int r0 = (int)(rnd() % 4);
                            int q[4];
                            q[0] = v0, q[1] = v1, q[2] = v2, q[3] = v3;
                            s_faces[nf].n = 4;
                            s_faces[nf].idx = &s_idx[ni];
                            for (k = 0; k < 4; k++)
                                s_idx[ni++] = (unsigned short)q[(k + r0) & 3];
                            nf++;
                        }
                    }
                a.nVerts = (w + 1) * (h + 1);
                a.nFaces = nf;
                a.faces = s_faces;
            } else {
                makeMesh(&a, i % 3);
            }
            for (k = 0; k < MAXV + 2; k++)
                oa[k] = ob[k] = -7;
            ra = ORIG_FN(f_outline, 0x525ea0)(&a, oa);
            rb = objOutline(&a, ob);
            calls++;
            if (ra > 0)
                loops++;
            if (ra != rb || memcmp(oa, ob, sizeof(oa)))
                bad++;
        }
        fails += line("objOutline", calls, bad);
        if (!loops)
            fails += line("objOutline (loops)", calls, calls);
    }
    /* the streams' frame 0x5235f0 for the three kinds of the table 0x575a68 (stream, wtr_fall: the v scroll; pool:
     * the circle): one view (0x1486818 / 0x148681c) with a fake camera whose layer (+ 0x23c) is -1; the mesh counts
     * as seen through a non-null instance pointer (0x457650), as unseen with flag 2; no sound channel. The clock,
     * the texture coordinates, the marks and the result are compared. */
    {
        typedef int (__cdecl *f_stream)(STREAM *, float);
        static float uvA[MAXV * 2][2], uvB[MAXV * 2][2], orig[MAXV * 2][2];
        static unsigned char cam[0x400];
        STREAMSET *ss = (STREAMSET *)(uintptr_t)0x165b43c;
        STREAM sa, sb;
        long seenN = 0;
        if (sizeof(STREAM) != 0x24 || sizeof(STREAMKIND) != 0x3c || sizeof(STREAMSET) != 0x10 ||
            memcmp(g_streamKind, (void *)(uintptr_t)0x575a68, sizeof(g_streamKind)) ||
            *(int *)(uintptr_t)0x575a60 != STREAM_KINDS) {
            printf("%-20s STREAM layout / kinds table differ from the original's  FAIL\n", "streamUpdate");
            return fails + 1;
        }
        memset(cam, 0, sizeof(cam));
        for (k = 0; k < 4; k++) {
            ((float *)cam)[k * 5] = 1.0f;               /* world */
            ((float *)(cam + 0x40))[k * 5] = 1.0f;      /* view */
        }
        *(int *)(cam + 0x23c) = -1;
        *(int *)(uintptr_t)0x1486818 = 1;
        *(void **)(uintptr_t)0x148681c = cam;
        *(void **)(uintptr_t)0x7dd174 = NULL;
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            int nu = i % 13 ? 1 + (int)(rnd() % (MAXV * 2 - 1)) : 0, ra, rb, seen = i % 6 != 5;
            float dt = fr(0.0001f, 0.2f);
            memset(&a, 0, sizeof(a));
            a.nUVs = nu;
            a.flags = (rnd() & 0xf0) | 4 | (seen ? 0 : 2);
            a.dirty = rnd() % 2 ? 0 : 4;
            a.id = -1;
            a.inst = (struct R3DINST *)(uintptr_t)1;
            for (k = 0; k < nu; k++) {
                uvA[k][0] = uvB[k][0] = fr(-2.0f, 2.0f);
                uvA[k][1] = uvB[k][1] = i % 4 ? fr(-6.0f, 6.0f) : fr(0.0f, 1.0f) + (float)(int)(rnd() % 5);
                orig[k][0] = fr(-2.0f, 2.0f);
                orig[k][1] = fr(-2.0f, 2.0f);
            }
            ss->scrollVel = fr(0.0f, 2.0f);
            ss->noise = fr(0.0f, 2.0f);
            ss->poolLen = fr(0.0f, 2.0f);
            ss->poolFreq = fr(0.0f, 10.0f);
            b = a;
            a.uvs = uvA;
            b.uvs = uvB;
            memset(&sa, 0, sizeof(sa));
            sa.kind = i % STREAM_KINDS;
            sa.obj = &a;
            sa.time = fr(0.0f, 600.0f);
            sa.nOrig = nu;
            sa.orig = orig;
            sb = sa;
            sb.obj = &b;
            ra = ORIG_FN(f_stream, 0x5235f0)(&sa, dt);
            rb = streamUpdate(&sb, ss, dt, seen);
            calls++;
            if (ra)
                seenN++;
            if (ra != rb || memcmp(&sa.time, &sb.time, 4) || memcmp(uvA, uvB, sizeof(uvA)) || a.flags != b.flags ||
                a.dirty != b.dirty)
                bad++;
        }
        *(int *)(uintptr_t)0x1486818 = 0;
        fails += line("streamUpdate", calls, bad);
        if (!seenN)
            fails += line("streamUpdate (seen)", calls, calls);
    }
    /* the C runtime's qsort 0x54645f (src\core\crtsort.c) with the blend queue's comparator 0x45c390 on 0xc byte
     * entries like the queue's (the distance at + 8): few distinct distances, so most comparisons are ties and the
     * order among equals (the tag at + 0) shows the algorithm; 0 .. 300 elements (the short sort up to 8) */
    {
        typedef int (__cdecl *f_cmp)(const void *, const void *);
        typedef void (__cdecl *f_qsort)(void *, unsigned, unsigned, f_cmp);
        typedef struct ENT { int tag; int pad; float dist; } ENT;
        static ENT ea[300], eb[300];
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            int cnt = i % 3 == 0 ? (int)(rnd() % 12) : (int)(rnd() % 301);
            float span = i % 4 == 0 ? 3.0f : i % 4 == 1 ? 40.0f : 400.0f;
            for (k = 0; k < cnt; k++) {
                ea[k].tag = k;
                ea[k].pad = (int)rnd();
                ea[k].dist = i % 5 == 0 ? (float)(int)(rnd() % 4) * 0.5f : fr(0.0f, span);
                eb[k] = ea[k];
            }
            ORIG_FN(f_qsort, 0x54645f)(ea, (unsigned)cnt, sizeof(ENT), ORIG_FN(f_cmp, 0x45c390));
            crtQsort(eb, (size_t)cnt, sizeof(ENT), ORIG_FN(f_cmp, 0x45c390));
            calls++;
            if (memcmp(ea, eb, (size_t)cnt * sizeof(ENT)))
                bad++;
        }
        fails += line("crtQsort", calls, bad);
    }
    /* the Stone class's leaf math: the fake instance's data (+0xe8) is a STONE */
    {
        typedef void (__cdecl *f_sph)(void *, int *, float *);
        typedef void (__cdecl *f_timers)(void *, float);
        typedef int (__cdecl *f_inst)(void *);
        static const uint32_t tab[SHAPE_COUNT] = {0x14c4e68, 0x14c4f48, 0x14c50f8, 0x14c52e0, 0x14c5388, 0x14c54f0};
        static STONE sa, sb;
        long badType[9] = {0}, bad2 = 0, bad3 = 0;
        float *m = (float *)(inst + 0xf8);
        *(void **)(inst + 0xe8) = &sa;
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            float oa[20][4], ob[20][4];
            int na = -1, nb = -1, t, j;
            if (i % 200 == 0)
                for (t = 0; t < SHAPE_COUNT; t++) {
                    for (j = 0; j < 10; j++) {
                        g_stoneShape[t].r[j] = fr(0.01f, 0.1f);
                        g_stoneShape[t].pos[j][0] = fr(-0.3f, 0.3f);
                        g_stoneShape[t].pos[j][1] = fr(-0.3f, 0.4f);
                        g_stoneShape[t].pos[j][2] = fr(-0.3f, 0.3f);
                    }
                    memcpy((void *)(uintptr_t)tab[t], &g_stoneShape[t], sizeof(STONESHAPE));
                }
            for (k = 0; k < 16; k++)
                m[k] = i % 3 ? fr(-1.0f, 1.0f) : fr(-50.0f, 50.0f);
            memset(&sa, 0, sizeof(sa));
            sa.type = 1 + i % 8;
            sa.radius = fr(0.02f, 0.3f);
            memset(oa, 0, sizeof(oa));
            memset(ob, 0, sizeof(ob));
            ORIG_FN(f_sph, 0x50ddc0)(inst, &na, &oa[0][0]);
            stoneSpheres(sa.type, sa.radius, m, &nb, ob);
            calls++;
            if (na != nb || memcmp(oa, ob, sizeof(oa))) {
                bad++;
                badType[sa.type]++;
            }
        }
        fails += line("stoneSpheres", calls, bad);
        for (k = 1; k <= 8; k++)
            if (badType[k])
                printf("  stoneSpheres: type %d: %ld bad\n", k, badType[k]);

        calls = bad = 0;
        for (i = 0; i < n; i++) {
            float dt = i % 7 ? fr(0.0001f, 0.2f) : 0.095f, lim = fr(5.0f, 30.0f), ang = fr(0.2f, 3.0f);
            int ra, rb;
            memset(&sa, 0, sizeof(sa));
            sa.rb.mass = fr(0.05f, 1.5f);
            for (k = 0; k < 3; k++) {
                float sc = i % 5 == 0 ? 0.3f : i % 5 == 1 ? 40.0f : 2.0f;
                sa.rb.vel[k] = fr(-sc, sc);
                sa.rb.omega[k] = fr(-sc, sc);
                sa.rb.P[k] = fr(-sc, sc);
                sa.rb.L[k] = fr(-sc, sc);
            }
            sa.slowTime = fr(0.0f, 3.0f);
            sa.slowSpinTime = fr(0.0f, 3.0f);
            sa.contactTime = fr(0.0f, 0.2f);
            sa.restTime = fr(0.0f, 2.0f);
            sb = sa;
            *(float *)(uintptr_t)0x572084 = lim;
            *(float *)(uintptr_t)0x572080 = ang;
            *(void **)(inst + 0xe8) = &sa;
            ORIG_FN(f_inst, 0x50eee0)(inst);
            stoneLimitMomentum(&sb, lim, ang);
            calls++;
            if (memcmp(&sa, &sb, sizeof(sa)))
                bad++;
            sb = sa;
            ORIG_FN(f_timers, 0x50f110)(inst, dt);
            stoneRestTimers(&sb, dt);
            if (memcmp(&sa, &sb, sizeof(sa)))
                bad2++;
            sb = sa;
            ra = ORIG_FN(f_inst, 0x50f4c0)(inst);
            rb = stoneAsleep(&sb);
            if (ra != rb || memcmp(&sa, &sb, sizeof(sa)))
                bad3++;
        }
        fails += line("stoneLimitMomentum", calls, bad);
        fails += line("stoneRestTimers", calls, bad2);
        fails += line("stoneAsleep", calls, bad3);
    }
    return fails;
}
