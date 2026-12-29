/* The leaf geometry of the level queries (src\math\collmath.c) against the mapped original: 0x409760 (sphere /
 * polygon with a frame), 0x413e10 / 0x413e50 / 0x413ea0 (areas), 0x409dd0 / 0x409f00 / 0x40a040 (point / segment),
 * 0x413d40 / 0x414210 (point in polygon), 0x408f50 (ray / sphere), 0x410a80, 0x413680, 0x4112e0 (ray / box),
 * 0x4116e0 (segment clipped to a box), 0x4564b0 (voxels of a segment). Every result must match bit for bit. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "geom.h"
#include "collmath.h"

void quatNormalize(float *q);
void quatToMatrix(const float *q, float *m);

static unsigned s_seed = 90210;
static float fr(float lo, float hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_seed >> 8) & 0xffffff) / 16777216.0f;
}
static int ir(int lo, int hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (int)((s_seed >> 8) % (unsigned)(hi - lo + 1));
}

typedef struct { const char *name; long calls, exact, bad, hits; } CS;

static void cmpb(CS *s, const void *a, const void *b, size_t n)
{
    s->calls++;
    if (memcmp(a, b, n)) s->bad++; else s->exact++;
}

typedef double (__cdecl *f_area)(const float *, const float *, const float *);
typedef double (__cdecl *f_pseg)(const float *, const float *, const float *, float *);
typedef int (__cdecl *f_pipxz)(const CPOLY *, const float *);
typedef int (__cdecl *f_pip3)(const CPOLY *, const float *, const float *, float);
typedef int (__cdecl *f_sphpoly)(const float *, const CPOLY *, const float *, int, float *, float *, float,
                                 const float *);
typedef int (__cdecl *f_raysph)(const float *, const float *, const float *, float, float *, float *);
typedef int (__cdecl *f_boxpt)(const float *, const float *);
typedef int (__cdecl *f_rayplane)(const float *, const float *, const float *, const float *, float *, float *);
typedef int (__cdecl *f_raybox)(const float *, const float *, const float *, float, float *, float *, int *);
typedef int (__cdecl *f_clip)(const float *, const float *, const float *, float *, float *);
typedef void (__cdecl *f_vox)(const GRIDDIM *, const float *, const float *, int *, int *, int);
typedef void (__cdecl *f_xform)(const float *, float *, const float *);
typedef int (__cdecl *f_volout)(const float *, float, const void *);
typedef void (__cdecl *f_volsph)(void *, void *);
typedef void (__cdecl *f_boxless)(const float *, const float *, float *);

static void rv(float *v, float s)
{
    v[0] = fr(-s, s), v[1] = fr(-s, s), v[2] = fr(-s, s);
}

static void unit(float *v)
{
    float l;
    do {
        rv(v, 1.0f);
        l = (float)sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    } while (l < 0.05f);
    v[0] /= l, v[1] /= l, v[2] /= l;
}

int test_coll(int iters)
{
    CS s_ar = {"triAreaXZ/YZ/XY"}, s_ps = {"pointSegmentXZ/YZ/XY"}, s_pi = {"pointInPolygonXZ"},
       s_p3 = {"pointInPolygon3"}, s_sp = {"spherePolygonFrame"}, s_rs = {"raySphere"}, s_bp = {"boxHasPoint"},
       s_rp = {"rayPlane"}, s_rb = {"rayBox"}, s_cl = {"segClipBox"}, s_vx = {"gridSegmentVoxels"},
       s_xf = {"vecXform"}, s_vo = {"volOutside"}, s_vs = {"volBoxSphere"}, s_bl = {"boxLessPoint"};
    CS *all[] = {&s_xf, &s_ar, &s_ps, &s_pi, &s_p3, &s_sp, &s_rs, &s_bp, &s_rp, &s_rb, &s_cl, &s_vx, &s_vo, &s_vs,
                 &s_bl};
    static int va[2000], vb[2000];
    int i, k, fails = 0;
    for (i = 0; i < iters; i++) {
        float a[3], b[3], p[3], o1[4], o2[4], m[16];
        double d1, d2;
        CPOLY poly;
        int r1, r2, n;

        /* vecXform */
        for (k = 0; k < 16; k++) m[k] = fr(-3.0f, 3.0f);
        rv(p, 20.0f);
        ORIG_FN(f_xform, 0x40a920)(p, o1, m);
        vecXform(p, o2, m);
        cmpb(&s_xf, o1, o2, 12);

        /* areas */
        rv(a, 10.0f), rv(b, 10.0f), rv(p, 10.0f);
        if ((i & 7) == 0) p[0] = a[0], p[2] = a[2];
        d1 = ORIG_FN(f_area, 0x413e10)(a, b, p), d2 = triAreaXZ(a, b, p);
        cmpb(&s_ar, &d1, &d2, 8);
        d1 = ORIG_FN(f_area, 0x413e50)(a, b, p), d2 = triAreaYZ(a, b, p);
        cmpb(&s_ar, &d1, &d2, 8);
        d1 = ORIG_FN(f_area, 0x413ea0)(a, b, p), d2 = triAreaXY(a, b, p);
        cmpb(&s_ar, &d1, &d2, 8);

        /* point / segment */
        rv(a, 5.0f), rv(b, 5.0f), rv(p, 6.0f);
        if ((i & 15) == 0) b[0] = a[0] + fr(-0.0005f, 0.0005f), b[1] = a[1] + fr(-0.0005f, 0.0005f),
                           b[2] = a[2] + fr(-0.0005f, 0.0005f);
        for (k = 0; k < 3; k++) {
            static const uint32_t addr[3] = {0x409dd0, 0x409f00, 0x40a040};
            float q1[3] = {7, 7, 7}, q2[3] = {7, 7, 7};
            struct { double d; float q[3]; } x1, x2;
            x1.d = ORIG_FN(f_pseg, addr[k])(p, a, b, q1);
            x2.d = k == 0 ? pointSegmentXZ(p, a, b, q2) : k == 1 ? pointSegmentYZ(p, a, b, q2)
                                                               : pointSegmentXY(p, a, b, q2);
            memcpy(x1.q, q1, 12), memcpy(x2.q, q2, 12);
            cmpb(&s_ps, &x1, &x2, 20);
        }

        /* point in polygon */
        memset(&poly, 0, sizeof(poly));
        poly.n = ir(3, 8);
        for (k = 0; k < poly.n; k++) rv(poly.v[k], 4.0f);
        rv(p, 4.0f);
        if ((i & 3) == 0) p[2] = poly.v[ir(0, poly.n - 1)][2];
        if ((i & 31) == 0) memcpy(p, poly.v[0], 12);
        r1 = ORIG_FN(f_pipxz, 0x413d40)(&poly, p) & 0xff, r2 = pointInPolygonXZ(&poly, p);
        cmpb(&s_pi, &r1, &r2, 4);
        s_pi.hits += r2;
        {
            float nrm[3], eps = (i & 1) ? 1e-06f : 0.05f;
            unit(nrm);
            r1 = ORIG_FN(f_pip3, 0x414210)(&poly, p, nrm, eps) & 0xff, r2 = pointInPolygon3(&poly, p, nrm, eps);
            cmpb(&s_p3, &r1, &r2, 4);
            s_p3.hits += r2;
        }

        /* sphere / polygon with its frame: a convex polygon in a random plane, the frame as 0x4508a0 builds it */
        {
            float q[4], rot[16], ang[8], X[3], N[3], Z[3], F[16], c[3], lc[3], l, rad;
            float pt1[3] = {9, 9, 9}, pt2[3] = {9, 9, 9}, ds1 = -1.0f, ds2 = -1.0f;
            int back = (i & 3) == 0;
            for (k = 0; k < 4; k++) q[k] = fr(-1.0f, 1.0f);
            quatNormalize(q);
            quatToMatrix(q, rot);
            rot[12] = fr(-30.0f, 30.0f), rot[13] = fr(-5.0f, 5.0f), rot[14] = fr(-30.0f, 30.0f);
            n = ir(3, 6);
            for (k = 0; k < n; k++) ang[k] = (6.2831853f * (float)k + fr(0.0f, 5.0f)) / (float)n;
            memset(&poly, 0, sizeof(poly));
            poly.n = n;
            for (k = 0; k < n; k++) {
                float lp[3] = {(float)cos(ang[k]) * fr(0.5f, 2.5f), 0.0f, (float)sin(ang[k]) * fr(0.5f, 2.5f)};
                vecXform(lp, poly.v[k], rot);
            }
            N[0] = rot[4], N[1] = rot[5], N[2] = rot[6];
            X[0] = poly.v[1][0] - poly.v[0][0], X[1] = poly.v[1][1] - poly.v[0][1], X[2] = poly.v[1][2] - poly.v[0][2];
            l = (float)sqrt(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
            X[0] *= 1.0f / l, X[1] *= 1.0f / l, X[2] *= 1.0f / l;
            Z[0] = X[1] * N[2] - X[2] * N[1], Z[1] = X[2] * N[0] - X[0] * N[2], Z[2] = X[0] * N[1] - X[1] * N[0];
            mtxViewFromAxes(poly.v[0], X, N, Z, F);
            lc[0] = fr(-3.5f, 3.5f), lc[1] = fr(-0.6f, 1.2f), lc[2] = fr(-3.5f, 3.5f);
            vecXform(lc, c, rot);
            rad = fr(0.03f, 1.3f);
            r1 = ORIG_FN(f_sphpoly, 0x409760)(c, &poly, N, back, pt1, &ds1, rad, F);
            r2 = spherePolygonFrame(c, &poly, N, back, pt2, &ds2, rad, F);
            {
                struct { int r; float p[3], d; } x1, x2;
                x1.r = r1, x2.r = r2;
                memcpy(x1.p, pt1, 12), memcpy(x2.p, pt2, 12);
                x1.d = ds1, x2.d = ds2;
                cmpb(&s_sp, &x1, &x2, sizeof(x1));
            }
            s_sp.hits += r2;
        }

        /* ray / sphere */
        {
            float o[3], dir[3], c[3], pt1[3] = {9, 9, 9}, pt2[3] = {9, 9, 9}, ds1 = -1.0f, ds2 = -1.0f, rad;
            struct { int r; float p[3], d; } x1, x2;
            rv(o, 5.0f), rv(c, 5.0f);
            unit(dir);
            if ((i & 15) == 1) dir[0] *= 1e-7f, dir[1] *= 1e-7f, dir[2] *= 1e-7f;
            if ((i & 15) == 2) dir[0] *= 3.0f, dir[1] *= 3.0f, dir[2] *= 3.0f;
            rad = fr(0.1f, 6.0f);
            x1.r = ORIG_FN(f_raysph, 0x408f50)(o, dir, c, rad, pt1, &ds1);
            x2.r = raySphere(o, dir, c, rad, pt2, &ds2);
            memcpy(x1.p, pt1, 12), memcpy(x2.p, pt2, 12);
            x1.d = ds1, x2.d = ds2;
            cmpb(&s_rs, &x1, &x2, sizeof(x1));
            s_rs.hits += x2.r != 0;
        }

        /* boxes */
        {
            float box[6], o[3], dir[3], v0[3], nrm[3], len = fr(0.5f, 20.0f);
            struct { int r; float p[3], d; int f; } x1, x2;
            for (k = 0; k < 3; k++) {
                box[k] = fr(-5.0f, 3.0f);
                box[3 + k] = box[k] + fr(0.1f, 6.0f);
            }
            rv(o, 9.0f);
            unit(dir);
            if ((i & 7) == 3) dir[ir(0, 2)] = 0.0f;
            r1 = ORIG_FN(f_boxpt, 0x410a80)(o, box), r2 = boxHasPoint(o, box);
            cmpb(&s_bp, &r1, &r2, 4);
            memset(&x1, 0x55, sizeof(x1)), memset(&x2, 0x55, sizeof(x2));
            x1.r = ORIG_FN(f_raybox, 0x4112e0)(o, dir, box, len, x1.p, &x1.d, &x1.f);
            x2.r = rayBox(o, dir, box, len, x2.p, &x2.d, &x2.f);
            cmpb(&s_rb, &x1, &x2, sizeof(x1));
            s_rb.hits += x2.r != 0;
            {   /* the instances' volumes (0x44a8c0, 0x449500 type 1, 0x413180) on a 0xf8-byte volume record */
                unsigned char vol[0xf8];
                float c[3], rad, lb1[6], lb2[6], vlen = fr(0.0f, 30.0f);
                memset(vol, 0, sizeof(vol));
                *(int *)(vol + 0x18) = 1;
                memcpy(vol + 0x1c, box, 24);
                ORIG_FN(f_volsph, 0x449500)(NULL, vol);
                volBoxSphere(box, c, &rad);
                cmpb(&s_vs, vol + 8, c, 12);
                cmpb(&s_vs, vol + 0x14, &rad, 4);
                r1 = ORIG_FN(f_volout, 0x44a8c0)(o, vlen, vol);
                r2 = volOutside(o, vlen, (const float *)(vol + 8), *(const float *)(vol + 0x14));
                cmpb(&s_vo, &r1, &r2, 4);
                s_vo.hits += r2;
                ORIG_FN(f_boxless, 0x413180)(o, box, lb1);
                boxLessPoint(o, box, lb2);
                cmpb(&s_bl, lb1, lb2, 24);
            }
            rv(v0, 5.0f);
            unit(nrm);
            memset(&x1, 0x55, sizeof(x1)), memset(&x2, 0x55, sizeof(x2));
            x1.r = ORIG_FN(f_rayplane, 0x413680)(o, dir, v0, nrm, x1.p, &x1.d);
            x2.r = rayPlane(o, dir, v0, nrm, x2.p, &x2.d);
            cmpb(&s_rp, &x1, &x2, sizeof(x1));
            s_rp.hits += x2.r;
            {
                float e[3];
                struct { int r; float a[3], b[3]; } y1, y2;
                rv(e, 9.0f);
                if ((i & 7) == 5) memcpy(box + 3, box, 4);          /* a flat box */
                memset(&y1, 0x55, sizeof(y1)), memset(&y2, 0x55, sizeof(y2));
                y1.r = ORIG_FN(f_clip, 0x4116e0)(o, e, box, y1.a, y1.b);
                y2.r = segClipBox(o, e, box, y2.a, y2.b);
                cmpb(&s_cl, &y1, &y2, sizeof(y1));
                s_cl.hits += y2.r;
            }
        }

        /* the voxels of a segment */
        {
            GRIDDIM g;
            float e[3];
            int n1 = -1, n2 = -1;
            for (k = 0; k < 3; k++) {
                g.n[k] = ir(1, 40);
                g.min[k] = fr(-60.0f, 10.0f);
                g.cell[k] = fr(0.5f, 4.0f);
                g.max[k] = g.min[k] + g.cell[k] * (float)g.n[k];
            }
            for (k = 0; k < 3; k++) {
                a[k] = fr(g.min[k] - 5.0f, g.max[k] + 5.0f);
                e[k] = (i & 3) == 0 ? a[k] + fr(-1.5f, 1.5f) : fr(g.min[k] - 5.0f, g.max[k] + 5.0f);
            }
            if ((i & 7) == 6) e[ir(0, 2)] = a[0];
            if ((i & 15) == 9) e[0] = a[0], e[2] = a[2];
            memset(va, 0x77, sizeof(va)), memset(vb, 0x77, sizeof(vb));
            ORIG_FN(f_vox, 0x4564b0)(&g, a, e, va, &n1, 2000);
            gridSegmentVoxels(&g, a, e, vb, &n2, 2000);
            s_vx.calls++;
            if (n1 != n2 || n1 < 0 || n1 > 2000 || memcmp(va, vb, (size_t)n1 * 4)) s_vx.bad++; else s_vx.exact++;
            s_vx.hits += n2 > 0;
        }
    }
    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  (%ld hits)  %s\n", all[i]->name, all[i]->calls,
               all[i]->exact, all[i]->bad, all[i]->hits, all[i]->bad ? "FAIL" : "ok");
        if (all[i]->bad) fails++;
    }
    return fails;
}
