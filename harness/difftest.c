/* Differential tests: every reconstructed function against the original code of RCCARS.exe, mapped
 * into this process by pe_map(). Floats are compared bit for bit; mismatches report the largest
 * difference in units in the last place (ULP).
 *     difftest.exe [path\to\RCCARS.exe] [iterations]
 */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "rc_base.h"
#include "r3d_camera.h"
#include "geom.h"
#include "frustum.h"
#include "mem.h"
#include "spline.h"

/* reconstructed functions */
void mtxMul(const float *a, const float *b, float *out);
void mtxApply(float *m, const float *op, int mode);
void mtxTranslate(float *m, float x, float y, float z, int mode);
void mtxScale(float *m, float x, float y, float z, int mode);
void mtxRotX(float *m, float deg, int mode);
void mtxRotY(float *m, float deg, int mode);
void mtxRotZ(float *m, float deg, int mode);
int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz, float *out);
void quatFromAxisAngle(float deg, const float *axis, float *q);
int mtxRotOnto(const float *a, const float *b, float *out);
float setSliderFloat(int min, int max, int value, float fmin, float fmax);
void mtxGetPos(const float *m, float *out);
void mtxGetAxisY(const float *m, float *out);
void mtxGetAxisZ(const float *m, float *out);
void mtxSetRotX(float *m, float deg);
void mtxSetRotY(float *m, float deg);
void mtxSetRotZ(float *m, float deg);
int vecNormalize(float *v);
float quatLength(const float *q);
void quatScale(float *q, float s);
void quatNormalize(float *q);
void quatAdd(const float *a, const float *b, float *out);
void quatSub(const float *a, const float *b, float *out);
void quatScaleTo(const float *q, float s, float *out);
void quatMul(const float *a, const float *b, float *out);
void quatToMatrix(const float *q, float *m);
void quatSlerpRaw(const float *a, const float *b, float t, float *out);
void quatSlerp(const float *a, const float *b, float t, float *out);
double angleWrap360(float a);
double angleWrap180(float a);
double angleApproach(float cur, float target, float step);
void angleWrap180InPlace(float *a);
double rangeWrap(float x, float lo, float hi);
int solve2x2(float a, float b, float c, float d, float e, float f, float *x, float *y);
void mtxSub(const float *a, const float *b, float *out);
int gmGetLapCount(void);
int surfFromTexBits(uint32_t bits);
int layerToRenderSlot(uint32_t fourcc, int *slot);
int test_gmp(int iters);
int test_tio(int iters);
int test_rbody(int iters);
int test_coll(int iters);
int test_antenna(int iters);
int test_camera(int iters);
int test_sun(int iters);
int test_wspl(int iters);           /* harness\wspltest.c: the ambient water splashes and the hatch smoke */
int test_noise(int iters);          /* harness\noisetest.c: the noise generator and the stone wind */
int test_pose(int iters);
int test_obj(int iters);
int test_carcoll(int iters);
int test_snd(int iters);
int test_frict(int iters);
int test_race(int iters);
int test_npc(int iters);
int test_shd(int iters);
int test_lm(int iters);
int test_hud(int iters);
int test_env(int iters);
int test_sfx(int iters);
int test_burst(int iters);          /* harness\bursttest.c */
int test_sld(int iters);            /* harness\sldtest.c */
int test_mods(int iters);           /* harness\modtest.c: the mod support's zip inflate and DDS decoders */
int test_inp(int iters);            /* harness\inptest.c: the input layer's arithmetic, the gamepad reports */
int test_discord(int iters);        /* harness\discordtest.c: the Discord presence's frames and JSON */
int test_plrfile(int iters);        /* harness\plrtest.c: the player profile's writer 0x4e7fe0 and reader 0x4e78b0 */
int test_crs(int iters);            /* harness\crstest.c: RCCars.crs read and written again (0x403f40) */
int test_garage(int iters);         /* harness\garagetest.c: the garage's prices (0x49fce0 .. 0x4d64f0) */
int test_champ(int iters);          /* harness\champtest.c: the profile's records (0x4c57c0, 0x4c5660) */
int test_champbonus(int iters);     /* harness\champtest.c: the results page's championship bonus (0x4c48e0) */
int test_ghost(int iters);          /* harness\ghosttest.c: the ghost car's paths (0x501f20 .. 0x502d00, 0x502180) */
int test_net(int iters);            /* harness\nettest.c: the network game's wire format, play-out and TLVs */
int test_vsb(int iters);            /* harness\vsbtest.c: the tables' scroll bar geometry (0x4bdb00, 0x4bde60) */

typedef void (__cdecl *fn_mtxMul)(const float *, const float *, float *);
typedef void (__cdecl *fn_mtx3)(float *, float, float, float, int);
typedef void (__cdecl *fn_mtxRot)(float *, float, int);
typedef void (__cdecl *fn_mtxApply)(float *, const float *, int);
typedef int (__cdecl *fn_trs)(float, float, float, float, float, float, float, float, float, float *);
typedef void (__cdecl *fn_quat)(float, const float *, float *);
typedef int (__cdecl *fn_onto)(const float *, const float *, float *);
typedef int (__cdecl *fn_int_void)(void);
typedef int (__cdecl *fn_int_u32)(uint32_t);
typedef int (__cdecl *fn_slot)(uint32_t, int *);
typedef void (__cdecl *fn_get3)(const float *, float *);
typedef void (__cdecl *fn_setrot)(float *, float);
typedef int (__cdecl *fn_norm)(float *);
typedef float (__cdecl *fn_qlen)(const float *);
typedef void (__cdecl *fn_qnorm)(float *);
typedef void (__cdecl *fn_qscale)(float *, float);
typedef void (__cdecl *fn_qbin)(const float *, const float *, float *);
typedef void (__cdecl *fn_qscaleto)(const float *, float, float *);
typedef void (__cdecl *fn_q2m)(const float *, float *);
typedef void (__cdecl *fn_slerp)(const float *, const float *, float, float *);
typedef void (__cdecl *fn_cam_vp)(R3D_CAMERA *, float, float, float, float);
typedef void (__cdecl *fn_cam_4f)(R3D_CAMERA *, float, float, float, float);
typedef void (__cdecl *fn_cam_i)(R3D_CAMERA *, int32_t);
typedef void (__cdecl *fn_cam_f)(R3D_CAMERA *, float);
typedef void (__cdecl *fn_cam_2f)(R3D_CAMERA *, float, float);
typedef void (__cdecl *fn_cam_3f)(R3D_CAMERA *, float, float, float);
typedef void (__cdecl *fn_cam)(R3D_CAMERA *);
typedef void (__cdecl *fn_m)(float *);
typedef double (__cdecl *fn_d_f)(float);
typedef double (__cdecl *fn_d_fff)(float, float, float);
typedef int (__cdecl *fn_solve)(float, float, float, float, float, float, float *, float *);
typedef void (__cdecl *fn_cam_v)(R3D_CAMERA *, const float *);
typedef void (__cdecl *fn_cam_vv)(const R3D_CAMERA *, const float *, float *);
typedef void (__cdecl *fn_cam_get)(const R3D_CAMERA *, float *);
typedef void (__cdecl *fn_basis)(R3D_CAMERA *, const float *, const float *, const float *, const float *);
typedef void (__cdecl *fn_camworld)(R3D_CAMERA *, const float *, int32_t);
typedef void (__cdecl *fn_cambasis)(const R3D_CAMERA *, float *, float *, float *, float *);
typedef void (__cdecl *fn_camframe)(R3D_CAMERA *, const float *, const float *, const float *);
typedef void (__cdecl *fn_caminterp)(const float *, const float *, float, float, float *);


static unsigned int g_seed = 12345;
static float frand(float lo, float hi)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((g_seed >> 8) & 0xffffff) / 16777216.0f;
}
static uint32_t urand(void)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return g_seed >> 4;
}

typedef struct { const char *name; long calls, exact, bad; uint32_t max_ulp; } Stat;

static uint32_t ulp_diff(float a, float b)
{
    int32_t ia, ib;
    memcpy(&ia, &a, 4);
    memcpy(&ib, &b, 4);
    if (ia < 0) ia = (int32_t)0x80000000 - ia;
    if (ib < 0) ib = (int32_t)0x80000000 - ib;
    return (uint32_t)(ia > ib ? ia - ib : ib - ia);
}

static void cmp_floats(Stat *s, const float *a, const float *b, int n)
{
    uint32_t worst = 0;
    int i;
    for (i = 0; i < n; i++) {
        uint32_t u = ulp_diff(a[i], b[i]);
        if (u == 0 && memcmp(&a[i], &b[i], 4)) u = 1;   /* +0 / -0 */
        if (u > worst) worst = u;
    }
    s->calls++;
    if (worst == 0) s->exact++;
    if (worst > 4) s->bad++;
    if (worst > s->max_ulp) s->max_ulp = worst;
}

/* values the original returns unrounded in ST0, compared at full double width */
static void cmp_doubles(Stat *s, const double *a, const double *b, int n)
{
    uint32_t worst = 0;
    int i;
    for (i = 0; i < n; i++) {
        int64_t ia, ib;
        uint64_t d;
        memcpy(&ia, &a[i], 8);
        memcpy(&ib, &b[i], 8);
        if (ia < 0) ia = INT64_MIN - ia;
        if (ib < 0) ib = INT64_MIN - ib;
        d = ia > ib ? (uint64_t)ia - (uint64_t)ib : (uint64_t)ib - (uint64_t)ia;
        if (d == 0 && memcmp(&a[i], &b[i], 8)) d = 1;
        if (d > worst) worst = d > 0xffffffffu ? 0xffffffffu : (uint32_t)d;
    }
    s->calls++;
    if (worst == 0) s->exact++;
    if (worst > 4) s->bad++;
    if (worst > s->max_ulp) s->max_ulp = worst;
}

static void cmp_int(Stat *s, int a, int b)
{
    s->calls++;
    if (a == b) s->exact++; else s->bad++;
}

static void rand_mtx(float *m)
{
    int i;
    for (i = 0; i < 16; i++) m[i] = frand(-4.0f, 4.0f);
}

static void rand_camera(R3D_CAMERA *c)
{
    float *f = (float *)c;
    int i;
    for (i = 0; i < (int)(sizeof(*c) / 4); i++) f[i] = frand(-3.0f, 3.0f);
    c->fovX = frand(0.3f, 2.0f);
    c->fovY = frand(0.3f, 2.0f);
    c->winW = frand(0.1f, 3.0f);
    c->winH = frand(0.1f, 3.0f);
}

static void cmp_camera(Stat *s, const R3D_CAMERA *a, const R3D_CAMERA *b)
{
    cmp_floats(s, (const float *)a, (const float *)b, (int)(sizeof(*a) / 4));
}

static void report(Stat *s)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  max %u ulp  %s\n", s->name, s->calls, s->exact, s->bad,
           s->max_ulp, s->bad ? "FAIL" : "ok");
}

typedef int (__cdecl *fn_boxin)(const float *, const float *);
typedef int (__cdecl *fn_quant)(float, int, float, float);
typedef double (__cdecl *fn_dequant)(int, int, float, float);
typedef void (__cdecl *fn_v2a)(const float *, float *, float *);
typedef void (__cdecl *fn_a2v)(float, float, float *);
typedef int (__cdecl *fn_packdir)(const float *, int);
typedef void (__cdecl *fn_unpackdir)(int, int, float *);
typedef int (__cdecl *fn_packvec)(const float *, int, float, float);
typedef void (__cdecl *fn_unpackvec)(int, int, float, float, float *);
typedef void (__cdecl *fn_packq)(const float *, QUATPACK *);
typedef void (__cdecl *fn_unpackq)(const QUATPACK *, float *);
typedef int (__cdecl *fn_degen)(const POLY3 *, float);
typedef void (__cdecl *fn_polyn)(const POLY3 *, float *);
typedef void (__cdecl *fn_trin)(const float *, const float *, const float *, float *);
typedef double (__cdecl *fn_tria)(const float *, const float *, const float *);
typedef void (__cdecl *fn_poly2)(POLY2 *);
typedef int (__cdecl *fn_poly2i)(const POLY2 *);
typedef double (__cdecl *fn_vv_d)(const float *, const float *);
typedef int (__cdecl *fn_side)(const float *, const float *, const float *, float);
typedef int (__cdecl *fn_pip)(const POLY2 *, const float *, float);
typedef void (__cdecl *fn_basis5)(const float *, const float *, const float *, const float *, float *);

static void rand_vec(float *v, int n, float s)
{
    int i;
    for (i = 0; i < n; i++) v[i] = frand(-s, s);
}

/* convex polygon around (cx, cy), either winding; noisy = random points instead */
static void rand_poly2(POLY2 *p, int noisy)
{
    int i, n = 3 + (int)(urand() % 18), cw = (int)(urand() % 2);
    float cx = frand(-50, 50), cy = frand(-50, 50), r = frand(0.5f, 20.0f);
    memset(p, 0, sizeof(*p));
    p->count = n;
    for (i = 0; i < 20; i++) {
        float a = (6.2831853f * (float)(i % n) + frand(-1.0f, 1.0f) * 2.0f) / (float)n;
        if (cw) a = -a;
        p->pt[i][0] = noisy ? frand(-50, 50) : cx + r * cosf(a);
        p->pt[i][1] = noisy ? frand(-50, 50) : cy + r * sinf(a);
    }
}

static void cmp_poly2(Stat *s, const POLY2 *a, const POLY2 *b)
{
    if (a->count != b->count) { s->calls++; s->bad++; return; }
    cmp_floats(s, &a->pt[0][0], &b->pt[0][0], 2 * a->count);
}

/* geometry helpers 0x40cd80 - 0x40dc20, vector angles 0x410080 - 0x410150, 2D tests 0x413c00 - 0x413c60,
 * basis matrices 0x4075b0 / 0x408460 / 0x408540 */
static int test_geom(int iters)
{
    Stat st_box = {"boxCorners"}, st_boxin = {"boxContainsPoint"}, st_quant = {"quantize/dequantize"},
         st_ang = {"vecToAngles/anglesToVec"}, st_pdir = {"packDir/unpackDir"}, st_pvec = {"packVec/unpackVec"},
         st_pq = {"packQuat/unpackQuat"}, st_tri = {"triNormal/polyNormal"}, st_deg = {"polyIsDegenerate"},
         st_area = {"triAreaSq"}, st_prev = {"polyReverse/FixWinding"}, st_conv = {"polyIsConvex"},
         st_side = {"side2d/pointInPoly2"}, st_vcos = {"vecCosAngle"}, st_vang = {"vecAngle"},
         st_vyaw = {"vecYawAngle"}, st_vpit = {"vecPitchAngle"}, st_basis = {"mtxFromBasis/Axes"},
         st_vperp = {"vecPerpTo"};
    Stat *all[] = {&st_box, &st_boxin, &st_quant, &st_ang, &st_pdir, &st_pvec, &st_pq, &st_tri, &st_deg,
                   &st_area, &st_prev, &st_conv, &st_side, &st_vcos, &st_vang, &st_vyaw, &st_vpit, &st_basis,
                   &st_vperp};
    static const int bits_tab[] = {2, 8, 12, 16, 20, 24, 30};
    int i, k, fails = 0;

    for (i = 0; i < iters; i++) {
        float box[12], o1[24], o2[24], p[3], v[3], f1[4], f2[4];
        double d1, d2;
        int bits = bits_tab[urand() % 7], kind = (int)(urand() % 8);
        float lo = frand(-50.0f, 50.0f), hi = lo + (kind == 0 ? 0.0f : frand(0.0f, 100.0f));

        rand_vec(box, 12, 10.0f);
        ORIG_FN(fn_get3, 0x40cd80)(box, o1); boxCorners(box, o2); cmp_floats(&st_box, o1, o2, 24);
        for (k = 0; k < 3; k++) {
            float ca = frand(-0.2f, 1.2f), cb = frand(-0.2f, 1.2f), cc = frand(-0.2f, 1.2f);
            p[k] = box[k] + ca * box[3 + k] + cb * box[6 + k] + cc * box[9 + k];
        }
        cmp_int(&st_boxin, ORIG_FN(fn_boxin, 0x40cf40)(p, box), boxContainsPoint(p, box));

        {
            float x = frand(lo - 20.0f, hi + 20.0f);
            int nb = 1 + (int)(urand() % 24), code = (int)urand();
            if (kind == 1) x = lo + (hi - lo) * (float)(urand() % 5) * 0.25f;
            cmp_int(&st_quant, ORIG_FN(fn_quant, 0x40d190)(x, nb, lo, hi), quantize(x, nb, lo, hi));
            d1 = ORIG_FN(fn_dequant, 0x40d270)(code, nb, lo, hi); d2 = dequantize(code, nb, lo, hi);
            cmp_doubles(&st_quant, &d1, &d2, 1);
        }

        rand_vec(v, 3, 2.0f);
        if (kind == 2) v[0] = v[2] = 0.0f;
        if (kind == 3) { v[0] *= 1e-7f; v[2] *= 1e-7f; }
        if (kind == 4) { float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); v[0] /= l; v[1] /= l; v[2] /= l; }
        f1[0] = f1[1] = f2[0] = f2[1] = -7.0f;
        ORIG_FN(fn_v2a, 0x40d310)(v, &f1[0], &f1[1]); vecToAngles(v, &f2[0], &f2[1]); cmp_floats(&st_ang, f1, f2, 2);
        {
            float yaw = frand(-360.0f, 360.0f), pitch = frand(-90.0f, 90.0f);
            if (kind == 5) { yaw = (float)((int)(urand() % 9) - 4) * 90.0f; pitch = (float)((int)(urand() % 5) - 2) * 45.0f; }
            ORIG_FN(fn_a2v, 0x40d430)(yaw, pitch, o1); anglesToVec(yaw, pitch, o2); cmp_floats(&st_ang, o1, o2, 3);
        }

        cmp_int(&st_pdir, ORIG_FN(fn_packdir, 0x40d560)(v, bits), packDir(v, bits));
        {
            int code = (int)urand();
            ORIG_FN(fn_unpackdir, 0x40d5c0)(code, bits, o1); unpackDir(code, bits, o2); cmp_floats(&st_pdir, o1, o2, 3);
            cmp_int(&st_pvec, ORIG_FN(fn_packvec, 0x40d620)(v, bits, 0.0f, hi - lo + 1.0f), packVec(v, bits, 0.0f, hi - lo + 1.0f));
            ORIG_FN(fn_unpackvec, 0x40d720)(code, bits, lo, hi, o1); unpackVec(code, bits, lo, hi, o2); cmp_floats(&st_pvec, o1, o2, 3);
        }

        {
            QUATPACK q1, q2;
            rand_vec(f1, 4, 1.0f);
            memset(&q1, 0, sizeof(q1)); memset(&q2, 0, sizeof(q2));
            ORIG_FN(fn_packq, 0x40d770)(f1, &q1); packQuat(f1, &q2);
            cmp_int(&st_pq, q1.xyz, q2.xyz); cmp_int(&st_pq, q1.w, q2.w);
            q1.xyz = (int)urand(); q1.w = (unsigned short)urand();
            ORIG_FN(fn_unpackq, 0x40d7b0)(&q1, o1); unpackQuat(&q1, o2); cmp_floats(&st_pq, o1, o2, 4);
        }

        {
            POLY3 t;
            float eps = kind == 6 ? 1e-6f : frand(1e-4f, 0.5f);
            t.count = 3;
            rand_vec(&t.pt[0][0], 9, 20.0f);
            if (kind < 3)   /* collinear (or nearly) */
                for (k = 0; k < 3; k++) t.pt[2][k] = t.pt[0][k] + 2.5f * (t.pt[1][k] - t.pt[0][k]) + (kind == 0 ? 0.0f : frand(-1e-3f, 1e-3f));
            if (kind == 7) memcpy(t.pt[1], t.pt[0], sizeof(t.pt[0]));
            cmp_int(&st_deg, ORIG_FN(fn_degen, 0x40d800)(&t, eps), polyIsDegenerate(&t, eps));
            for (k = 0; k < 3; k++) o1[k] = o2[k] = -7.0f;
            ORIG_FN(fn_polyn, 0x40d8b0)(&t, o1); polyNormal(&t, o2); cmp_floats(&st_tri, o1, o2, 3);
            ORIG_FN(fn_trin, 0x40d9b0)(t.pt[0], t.pt[1], t.pt[2], o1); triNormal(t.pt[0], t.pt[1], t.pt[2], o2);
            cmp_floats(&st_tri, o1, o2, 3);
            d1 = ORIG_FN(fn_tria, 0x40dab0)(t.pt[0], t.pt[1], t.pt[2]); d2 = triAreaSq(t.pt[0], t.pt[1], t.pt[2]);
            cmp_doubles(&st_area, &d1, &d2, 1);
        }

        {
            POLY2 a, b;
            float pt[2], eps = kind == 6 ? 0.0f : frand(1e-6f, 1.0f);
            rand_poly2(&a, kind == 7);
            b = a;
            ORIG_FN(fn_poly2, 0x40db40)(&a); polyReverse(&b); cmp_poly2(&st_prev, &a, &b);
            rand_poly2(&a, kind == 7);
            b = a;
            ORIG_FN(fn_poly2, 0x40dbf0)(&a); polyFixWinding(&b); cmp_poly2(&st_prev, &a, &b);
            cmp_int(&st_conv, ORIG_FN(fn_poly2i, 0x40dc20)(&a), polyIsConvex(&a));
            pt[0] = frand(-60, 60); pt[1] = frand(-60, 60);
            if (kind == 5) { pt[0] = a.pt[0][0]; pt[1] = a.pt[0][1]; }
            cmp_int(&st_side, ORIG_FN(fn_pip, 0x413c60)(&a, pt, eps), pointInPoly2(&a, pt, eps));
            if (kind == 4) { pt[0] = (a.pt[0][0] + a.pt[1][0]) * 0.5f; pt[1] = (a.pt[0][1] + a.pt[1][1]) * 0.5f; }
            cmp_int(&st_side, ORIG_FN(fn_side, 0x413c00)(pt, a.pt[0], a.pt[1], eps), side2d(pt, a.pt[0], a.pt[1], eps));
        }

        {
            float a3[3], b3[3];
            rand_vec(a3, 3, 5.0f); rand_vec(b3, 3, 5.0f);
            if (kind == 1) memcpy(b3, a3, sizeof(a3));
            if (kind == 2) { b3[0] = -a3[0] * 2.0f; b3[1] = -a3[1] * 2.0f; b3[2] = -a3[2] * 2.0f; }
            if (kind == 3) a3[0] = a3[1] = a3[2] = 0.0f;
            if (kind == 4) { a3[0] = a3[2] = 0.0f; }
            d1 = ORIG_FN(fn_vv_d, 0x410080)(a3, b3); d2 = vecCosAngle(a3, b3); cmp_doubles(&st_vcos, &d1, &d2, 1);
            d1 = ORIG_FN(fn_vv_d, 0x410130)(a3, b3); d2 = vecAngle(a3, b3); cmp_doubles(&st_vang, &d1, &d2, 1);
            d1 = ORIG_FN(fn_vv_d, 0x410150)(a3, b3); d2 = vecYawAngle(a3, b3); cmp_doubles(&st_vyaw, &d1, &d2, 1);
            d1 = ORIG_FN(fn_vv_d, 0x410380)(a3, b3); d2 = vecPitchAngle(a3, b3); cmp_doubles(&st_vpit, &d1, &d2, 1);
            {   /* 0x4159b0; kind 5: b the world up, 6: a of length 1 (the car's axes), 7: a tiny */
                float pa[3], pb[3], po1[3], po2[3];
                memcpy(pa, a3, sizeof(pa)); memcpy(pb, b3, sizeof(pb));
                if (kind == 5) { pb[0] = 0.0f; pb[1] = 1.0f; pb[2] = 0.0f; }
                if (kind == 6) { vecNormalize(pa); pb[0] = 0.0f; pb[1] = 1.0f; pb[2] = 0.0f; }
                if (kind == 7) { pa[0] *= 1e-4f; pa[1] *= 1e-4f; pa[2] *= 1e-4f; }
                ORIG_FN(fn_qbin, 0x4159b0)(pa, pb, po1); vecPerpTo(pa, pb, po2); cmp_floats(&st_vperp, po1, po2, 3);
            }
        }

        {
            float pos[3], ax[3][3];
            const float *x, *y, *z;
            rand_vec(pos, 3, 50.0f); rand_vec(&ax[0][0], 9, 1.5f);
            x = kind == 0 ? NULL : ax[0];
            y = kind == 1 ? NULL : ax[1];
            z = kind == 2 ? NULL : ax[2];
            ORIG_FN(fn_basis5, 0x4075b0)(pos, ax[0], ax[1], ax[2], o1); mtxFromBasis(pos, ax[0], ax[1], ax[2], o2);
            cmp_floats(&st_basis, o1, o2, 16);
            ORIG_FN(fn_basis5, 0x408460)(pos, x, y, z, o1); mtxFromAxes(pos, x, y, z, o2); cmp_floats(&st_basis, o1, o2, 16);
            ORIG_FN(fn_basis5, 0x408540)(pos, x, y, z, o1); mtxViewFromAxes(pos, x, y, z, o2); cmp_floats(&st_basis, o1, o2, 16);
        }
    }

    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        report(all[i]);
        if (all[i]->bad) fails++;
    }
    return fails;
}

typedef void (__cdecl *fn_frustum)(const R3D_CAMERA *, FRUSTUM *);
typedef int (__cdecl *fn_faxis)(const float *, const float *, const float *, const float *, const float *, float);
typedef int (__cdecl *fn_fplane)(const FRUSTUM *, int, const float *, const float *);
typedef int (__cdecl *fn_fvs)(void *, const FRUSTUM *, const void *);
typedef void (__cdecl *fn_prism)(const PRISM *, float *);
typedef SPLINE *(__cdecl *fn_splc)(int, int, int);
typedef void *(__cdecl *fn_alloc)(size_t);
typedef void *(__cdecl *fn_calloc)(size_t, size_t);
typedef void (__cdecl *fn_free)(void *);
typedef void *(__cdecl *fn_realloc)(void *, size_t);
typedef char *(__cdecl *fn_strdup)(const char *);

static void make_camera(R3D_CAMERA *c, int deep)
{
    rand_camera(c);
    c->fovX = frand(0.5f, 1.6f);
    c->fovY = frand(0.4f, 1.2f);
    /* deep: near = -20 .. -80, so that small boxes up to ~15 units ahead are inside all five planes */
    camSetNear(c, deep ? -frand(20.0f, 80.0f) : frand(0.05f, 2.0f) * (urand() % 2 ? 1.0f : -1.0f));
    mtxFromTRS(frand(-100, 100), frand(-20, 20), frand(-100, 100), frand(-180, 180), frand(-180, 180),
               frand(-180, 180), 1.0f, 1.0f, 1.0f, c->world);
}

/* point at distance t along the average corner ray, plus a lateral offset */
static void frustum_point(const FRUSTUM *f, float t, float lat, float *p)
{
    int k;
    for (k = 0; k < 3; k++) {
        float d = (f->dir[0][k] + f->dir[1][k] + f->dir[2][k] + f->dir[3][k]) * 0.25f;
        p[k] = f->pos[k] + d * t + frand(-lat, lat);
    }
}

/* frustum 0x40dc90 - 0x40ed10, prism 0x412300, spline 0x40ef60, memory wrappers 0x402aa0 - 0x402b00 */
static int test_frustum(int iters)
{
    Stat st_fr = {"frustumFromCamera"}, st_fax = {"frustumAxisAABB/OBB"}, st_fpl = {"frustumPlaneAABB/OBB"},
         st_fvs = {"frustumVsAABB/OBB/Prism"}, st_pc = {"prismCorners"}, st_spl = {"splCreate"},
         st_mem = {"memAlloc/Calloc/Free/.."};
    Stat *all[] = {&st_fr, &st_fax, &st_fpl, &st_fvs, &st_pc, &st_spl, &st_mem};
    static const int spl_types[] = {0, 0x111, 0x211, 0x221, 0x231, 0x311, 0x421, 0x431, 0x511, 0x121, 0x999, -1};
    long hist[3][3] = {{0}};
    int i, k, fails = 0;

    for (i = 0; i < iters; i++) {
        R3D_CAMERA cam;
        FRUSTUM f1, f2;
        float c[3], ext[9], n[3], box[12], o1[24], o2[24];
        int kind = (int)(urand() % 8), r1, r2, j;

        make_camera(&cam, kind == 4);
        memset(&f1, 0x55, sizeof(f1)); memset(&f2, 0x55, sizeof(f2));
        ORIG_FN(fn_frustum, 0x40dc90)(&cam, &f1); frustumFromCamera(&cam, &f2);
        cmp_floats(&st_fr, (const float *)&f1, (const float *)&f2, (int)(sizeof(f1) / 4));

        frustum_point(&f1, kind == 4 ? frand(1.0f, 15.0f) : kind == 3 ? frand(2.0f, 60.0f) : frand(-5.0f, 60.0f),
                      kind == 3 || kind == 4 ? 0.0f : 20.0f, c);
        rand_vec(ext, 9, 4.0f);
        rand_vec(n, 3, 1.0f);
        if (kind == 0) n[0] = n[1] = n[2] = 0.0f;
        if (kind == 1) memcpy(n, f1.plane[urand() % 5], sizeof(n));
        if (kind == 2) { n[0] *= 1e-7f; n[1] *= 1e-7f; n[2] *= 1e-7f; }
        {
            float len = frand(1.0f, 80.0f);
            cmp_int(&st_fax, ORIG_FN(fn_faxis, 0x40dff0)(n, c, ext, f1.pos, f1.dir[0], len),
                    frustumAxisAABB(n, c, ext, f1.pos, f1.dir[0], len));
            cmp_int(&st_fax, ORIG_FN(fn_faxis, 0x40e370)(n, c, ext, f1.pos, f1.dir[0], len),
                    frustumAxisOBB(n, c, ext, f1.pos, f1.dir[0], len));
        }
        j = (int)(urand() % 5);
        cmp_int(&st_fpl, ORIG_FN(fn_fplane, 0x40e750)(&f1, j, c, ext), frustumPlaneAABB(&f1, j, c, ext));
        cmp_int(&st_fpl, ORIG_FN(fn_fplane, 0x40e820)(&f1, j, c, ext), frustumPlaneOBB(&f1, j, c, ext));

        {   /* axis-aligned box min/max */
            float h[3], s = kind < 5 ? frand(0.05f, 3.0f) : frand(1.0f, 40.0f);
            for (k = 0; k < 3; k++) {
                h[k] = s * frand(0.2f, 1.0f);
                box[k] = c[k] - h[k];
                box[3 + k] = c[k] + h[k];
            }
            r1 = ORIG_FN(fn_fvs, 0x40e930)(NULL, &f1, box); r2 = frustumVsAABB(NULL, &f1, box);
            cmp_int(&st_fvs, r1, r2); hist[0][r1 + 1]++;
        }
        {   /* oriented box: origin + 3 edges */
            float s = kind < 5 ? frand(0.05f, 3.0f) : frand(1.0f, 40.0f);
            rand_vec(box + 3, 9, s);
            for (k = 0; k < 3; k++) box[k] = c[k] - 0.5f * (box[3 + k] + box[6 + k] + box[9 + k]);
            r1 = ORIG_FN(fn_fvs, 0x40eaf0)(NULL, &f1, box); r2 = frustumVsOBB(NULL, &f1, box);
            cmp_int(&st_fvs, r1, r2); hist[1][r1 + 1]++;
        }
        {   /* prism */
            PRISM p;
            float s = kind < 5 ? frand(0.05f, 3.0f) : frand(1.0f, 40.0f), a = frand(0.0f, 6.2831853f);
            memset(&p, 0, sizeof(p));
            p.base.count = 4;
            for (k = 0; k < 4; k++) {
                float ang = a + 1.5707963f * (float)k + (kind == 7 ? frand(-0.3f, 0.3f) : 0.0f);
                p.base.pt[k][0] = c[0] + s * cosf(ang);
                p.base.pt[k][1] = c[2] + s * sinf(ang);
            }
            p.y0 = c[1] - frand(0.1f, s);
            p.y1 = c[1] + frand(0.1f, s);
            ORIG_FN(fn_prism, 0x412300)(&p, o1); prismCorners(&p, o2); cmp_floats(&st_pc, o1, o2, 24);
            r1 = ORIG_FN(fn_fvs, 0x40ed10)(NULL, &f1, &p); r2 = frustumVsPrism(NULL, &f1, &p);
            cmp_int(&st_fvs, r1, r2); hist[2][r1 + 1]++;
        }

        if (i < 2000) {   /* allocation wrappers on the original CRT heap (set up in main) */
            int t = spl_types[urand() % 12], a = (int)urand(), b = (int)urand();
            SPLINE *s1 = ORIG_FN(fn_splc, 0x40ef60)(t, a, b), *s2 = splCreate(t, a, b);
            if ((s1 == NULL) != (s2 == NULL)) cmp_int(&st_spl, 0, 1);
            else cmp_int(&st_spl, 0, s1 ? memcmp(s1, s2, sizeof(SPLINE)) != 0 : 0);
            if (s1) ORIG_FN(fn_free, 0x402ad0)(s1);
            if (s2) memFree(s2);
            {
                static const char *strs[] = {"", "a", "MODB SPL", "levels\\beach_1\\beach_1.sb"};
                const char *src = strs[urand() % 4];
                size_t sz = 1 + urand() % 300;
                unsigned char *p1 = ORIG_FN(fn_calloc, 0x402ab0)(1, sz), *p2 = memCalloc(1, sz);
                char *d1, *d2;
                int same = p1 && p2;
                for (k = 0; same && k < (int)sz; k++) same = p1[k] == 0 && p2[k] == 0;
                p1 = ORIG_FN(fn_realloc, 0x402ae0)(p1, sz * 2); p2 = memRealloc(p2, sz * 2);
                same = same && p1 && p2;
                ORIG_FN(fn_free, 0x402ad0)(p1); memFree(p2);
                p1 = ORIG_FN(fn_alloc, 0x402aa0)(sz); p2 = memAlloc(sz);
                same = same && p1 && p2;
                ORIG_FN(fn_free, 0x402ad0)(p1); memFree(p2);
                d1 = ORIG_FN(fn_strdup, 0x402b00)(src); d2 = memStrdup(src);
                same = same && d1 && d2 && !strcmp(d1, src) && !strcmp(d2, src);
                ORIG_FN(fn_free, 0x402ad0)(d1); memFree(d2);
                cmp_int(&st_mem, 1, same);
            }
        }
    }

    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        report(all[i]);
        if (all[i]->bad) fails++;
    }
    printf("  frustum results (inside / intersect / outside): AABB %ld/%ld/%ld  OBB %ld/%ld/%ld  prism %ld/%ld/%ld\n",
           hist[0][0], hist[0][1], hist[0][2], hist[1][0], hist[1][1], hist[1][2], hist[2][0], hist[2][1], hist[2][2]);
    return fails;
}

int main(int argc, char **argv)
{
    const char *exe = argc > 1 ? argv[1] : "..\\..\\RCCARS.exe";
    int iters = argc > 2 ? atoi(argv[2]) : 20000, i, k, fails = 0;
    Stat st_mul = {"mtxMul"}, st_apply = {"mtxApply"}, st_tr = {"mtxTranslate"}, st_sc = {"mtxScale"},
         st_rot = {"mtxRotX/Y/Z"}, st_trs = {"mtxFromTRS"}, st_q = {"quatFromAxisAngle"},
         st_laps = {"gmGetLapCount"}, st_surf = {"surfFromTexBits"}, st_slot = {"layerToRenderSlot"},
         st_get = {"mtxGetPos/AxisY/Z"}, st_setrot = {"mtxSetRotX/Y/Z"}, st_norm = {"vecNormalize"},
         st_qlen = {"quatLength"}, st_qnorm = {"quatNormalize"}, st_qops = {"quatAdd/Sub/Scale"},
         st_qmul = {"quatMul"}, st_q2m = {"quatToMatrix"}, st_slr = {"quatSlerpRaw"}, st_sl = {"quatSlerp"},
         st_cam = {"camera setters"}, st_camupd = {"camUpdate & moves"}, st_rows = {"mtxNormalizeRows3"},
         st_inv = {"mtxInvertOrtho"}, st_look = {"camLookDir/At/Level"}, st_view = {"camPointToView etc."},
         st_ang = {"angleWrap360/180"}, st_appr = {"angleApproach"}, st_rw = {"rangeWrap"}, st_s22 = {"solve2x2"},
         st_msub = {"mtxSub"}, st_onto = {"mtxRotOnto"}, st_fly = {"camSetWorld/GetBasis"}, st_fly2 = {"camSetFrame"},
         st_fly3 = {"camInterpolate"};
    Stat *all[] = {&st_mul, &st_apply, &st_tr, &st_sc, &st_rot, &st_trs, &st_q, &st_laps, &st_surf, &st_slot,
                   &st_get, &st_setrot, &st_norm, &st_qlen, &st_qnorm, &st_qops, &st_qmul, &st_q2m, &st_slr, &st_sl,
                   &st_cam, &st_camupd, &st_rows, &st_inv, &st_look, &st_view, &st_ang, &st_appr, &st_rw, &st_s22,
                   &st_msub, &st_onto, &st_fly, &st_fly2, &st_fly3};

    {
        int code = pe_relaunch_reserved(RCCARS_BASE, RCCARS_SIZE);
        if (code >= 0)
            return code;
    }
    if (!pe_map(exe, 1))
        return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("mapped %s at 0x400000\n", exe);
    /* the CRT entry point is not run: give the original CRT the process heap in "system heap" mode
     * (_crtheap 0x165eec8, __active_heap 0x165eecc = 1) so its malloc / calloc / free work */
    ORIG(HANDLE, 0x165eec8) = GetProcessHeap();
    ORIG(int, 0x165eecc) = 1;

    if (argc > 3 && !strcmp(argv[3], "gmp"))    /* only the gmp behaviour test */
        return test_gmp(iters) ? 1 : 0;
    if (argc > 3 && !strcmp(argv[3], "plr"))    /* only the player profile file */
        return test_plrfile(iters) ? 1 : 0;
    if (argc > 3 && !strcmp(argv[3], "bonus"))  /* only the results page's championship bonus */
        return test_champbonus(iters) ? 1 : 0;
    if (argc > 3 && !strcmp(argv[3], "ghost"))  /* only the ghost car's paths */
        return test_ghost(iters) ? 1 : 0;
    if (argc > 3 && !strcmp(argv[3], "net"))    /* only the network game's functions */
        return test_net(iters) ? 1 : 0;
    if (argc > 3 && !strcmp(argv[3], "garage")) /* only the garage's prices, decisions and purchases */
        return test_garage(iters) ? 1 : 0;

    for (i = 0; i < iters; i++) {
        float a[16], b[16], o1[16], o2[16], m1[16], m2[16], v[9], q1[4], q2[4], axis[3];
        int mode = (int)(urand() % 3), r1, r2;

        rand_mtx(a); rand_mtx(b);
        ORIG_FN(fn_mtxMul, 0x40c7f0)(a, b, o1);
        mtxMul(a, b, o2);
        cmp_floats(&st_mul, o1, o2, 16);

        memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
        ORIG_FN(fn_mtxApply, 0x40c940)(m1, b, mode);
        mtxApply(m2, b, mode);
        cmp_floats(&st_apply, m1, m2, 16);

        for (k = 0; k < 3; k++) v[k] = frand(-50.0f, 50.0f);
        memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
        ORIG_FN(fn_mtx3, 0x40c880)(m1, v[0], v[1], v[2], mode);
        mtxTranslate(m2, v[0], v[1], v[2], mode);
        cmp_floats(&st_tr, m1, m2, 16);

        memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
        ORIG_FN(fn_mtx3, 0x40c9a0)(m1, v[0], v[1], v[2], mode);
        mtxScale(m2, v[0], v[1], v[2], mode);
        cmp_floats(&st_sc, m1, m2, 16);

        {
            static const uint32_t rot_addr[3] = {0x40ca30, 0x40cab0, 0x40cb30};
            void (*rot_new[3])(float *, float, int) = {mtxRotX, mtxRotY, mtxRotZ};
            int axis_i = (int)(urand() % 3);
            float deg = frand(-720.0f, 720.0f);
            memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
            ORIG_FN(fn_mtxRot, rot_addr[axis_i])(m1, deg, mode);
            rot_new[axis_i](m2, deg, mode);
            cmp_floats(&st_rot, m1, m2, 16);
        }

        for (k = 0; k < 9; k++) v[k] = k < 3 ? frand(-100.0f, 100.0f) : k < 6 ? frand(-360.0f, 360.0f) : frand(0.0f, 3.0f);
        if (urand() % 4 == 0) v[3 + urand() % 3] = 0.0f;
        r1 = ORIG_FN(fn_trs, 0x4089b0)(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], o1);
        r2 = mtxFromTRS(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], o2);
        cmp_floats(&st_trs, o1, o2, 16);
        if (r1 != r2) st_trs.bad++;

        {
            static const uint32_t get_addr[3] = {0x40cbb0, 0x40cbd0, 0x40cbf0};
            static const uint32_t set_addr[3] = {0x40cc10, 0x40cc60, 0x40ccb0};
            void (*get_new[3])(const float *, float *) = {mtxGetPos, mtxGetAxisY, mtxGetAxisZ};
            void (*set_new[3])(float *, float) = {mtxSetRotX, mtxSetRotY, mtxSetRotZ};
            int j = (int)(urand() % 3);
            float g1[3], g2[3], deg = frand(-720.0f, 720.0f), v1[3], v2[3], qa[4], qb[4], s = frand(-3.0f, 3.0f);
            ORIG_FN(fn_get3, get_addr[j])(a, g1);
            get_new[j](a, g2);
            cmp_floats(&st_get, g1, g2, 3);
            memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
            ORIG_FN(fn_setrot, set_addr[j])(m1, deg);
            set_new[j](m2, deg);
            cmp_floats(&st_setrot, m1, m2, 16);

            for (k = 0; k < 3; k++) v1[k] = v2[k] = frand(-10.0f, 10.0f) * (urand() % 8 == 0 ? 1e-7f : 1.0f);
            if (urand() % 16 == 0) { vecNormalize(v1); memcpy(v2, v1, sizeof(v1)); }
            r1 = ORIG_FN(fn_norm, 0x40cd00)(v1);
            r2 = vecNormalize(v2);
            cmp_floats(&st_norm, v1, v2, 3);
            if (r1 != r2) st_norm.bad++;

            for (k = 0; k < 4; k++) qa[k] = frand(-2.0f, 2.0f) * (urand() % 16 == 0 ? 1e-7f : 1.0f);
            {
                float l1 = ORIG_FN(fn_qlen, 0x407890)(qa), l2 = quatLength(qa);
                cmp_floats(&st_qlen, &l1, &l2, 1);
            }
            memcpy(q1, qa, sizeof(qa)); memcpy(q2, qa, sizeof(qa));
            ORIG_FN(fn_qnorm, 0x4078d0)(q1);
            quatNormalize(q2);
            cmp_floats(&st_qnorm, q1, q2, 4);
            for (k = 0; k < 4; k++) qb[k] = frand(-2.0f, 2.0f);
            ORIG_FN(fn_qbin, 0x407930)(qa, qb, q1); quatAdd(qa, qb, q2); cmp_floats(&st_qops, q1, q2, 4);
            ORIG_FN(fn_qbin, 0x407960)(qa, qb, q1); quatSub(qa, qb, q2); cmp_floats(&st_qops, q1, q2, 4);
            ORIG_FN(fn_qscaleto, 0x4079c0)(qa, s, q1); quatScaleTo(qa, s, q2); cmp_floats(&st_qops, q1, q2, 4);
            memcpy(q1, qa, sizeof(qa)); memcpy(q2, qa, sizeof(qa));
            ORIG_FN(fn_qscale, 0x407990)(q1, s); quatScale(q2, s); cmp_floats(&st_qops, q1, q2, 4);

            ORIG_FN(fn_qbin, 0x4079f0)(qa, qb, q1); quatMul(qa, qb, q2); cmp_floats(&st_qmul, q1, q2, 4);
            ORIG_FN(fn_q2m, 0x407d40)(qa, m1); quatToMatrix(qa, m2); cmp_floats(&st_q2m, m1, m2, 16);

            {   /* unit quaternions; every 3rd pair nearly equal, every 5th nearly opposite */
                float ua[4], ub[4], t = frand(0.0f, 1.0f);
                int kind = (int)(urand() % 15);
                for (k = 0; k < 4; k++) ua[k] = frand(-1.0f, 1.0f);
                quatNormalize(ua);
                for (k = 0; k < 4; k++)
                    ub[k] = kind % 3 == 0 ? ua[k] + frand(-1e-5f, 1e-5f) : kind % 5 == 0 ? -ua[k] + frand(-1e-5f, 1e-5f) : frand(-1.0f, 1.0f);
                quatNormalize(ub);
                ORIG_FN(fn_slerp, 0x407b70)(ua, ub, t, q1); quatSlerpRaw(ua, ub, t, q2); cmp_floats(&st_slr, q1, q2, 4);
                ORIG_FN(fn_slerp, 0x407aa0)(ua, ub, t, q1); quatSlerp(ua, ub, t, q2); cmp_floats(&st_sl, q1, q2, 4);
            }
        }

        {
            R3D_CAMERA c0, c1, c2;
            float f0 = frand(-5.0f, 5.0f), f1 = frand(-5.0f, 5.0f), f2 = frand(0.1f, 5.0f), f3 = frand(0.1f, 5.0f);
            rand_camera(&c0);
#define CAMTEST(st, call_orig, call_new) \
            c1 = c0; c2 = c0; call_orig; call_new; cmp_camera(&st, &c1, &c2);
            CAMTEST(st_cam, ORIG_FN(fn_cam_vp, 0x406050)(&c1, f0, f1, f2, f3), camSetViewport(&c2, f0, f1, f2, f3))
            CAMTEST(st_cam, ORIG_FN(fn_cam_4f, 0x4060a0)(&c1, f0, f1, f2, f3), camSetWindow(&c2, f0, f1, f2, f3))
            CAMTEST(st_cam, ORIG_FN(fn_cam_f, 0x406140)(&c1, f2), camSetZn(&c2, f2))
            CAMTEST(st_cam, ORIG_FN(fn_cam_f, 0x406150)(&c1, f3 * 1000.0f), camSetZf(&c2, f3 * 1000.0f))
            CAMTEST(st_cam, ORIG_FN(fn_cam_f, 0x406160)(&c1, f2), camSetNear(&c2, f2))
            CAMTEST(st_cam, ORIG_FN(fn_cam_2f, 0x405dc0)(&c1, f0, f2), camSetWinX(&c2, f0, f2))
            CAMTEST(st_cam, ORIG_FN(fn_cam_2f, 0x405e20)(&c1, f1, f3), camSetWinY(&c2, f1, f3))
            {
                float fov = frand(5.0f, 175.0f), asp = frand(0.3f, 2.5f);
                CAMTEST(st_cam, ORIG_FN(fn_cam_2f, 0x405e80)(&c1, fov, asp), camSetFovY(&c2, fov, asp))
                CAMTEST(st_cam, ORIG_FN(fn_cam_2f, 0x405f70)(&c1, fov, asp), camSetFovX(&c2, fov, asp))
            }
            CAMTEST(st_cam, ORIG_FN(fn_cam, 0x405d40)(&c1), camInit(&c2))
            CAMTEST(st_camupd, ORIG_FN(fn_cam_3f, 0x4061e0)(&c1, f0, f1, f2), camSetPos(&c2, f0, f1, f2))
            CAMTEST(st_camupd, ORIG_FN(fn_cam_f, 0x406210)(&c1, f0), camMoveForward(&c2, f0))
            CAMTEST(st_camupd, ORIG_FN(fn_cam_f, 0x406240)(&c1, f0), camMoveRight(&c2, f0))
            CAMTEST(st_camupd, ORIG_FN(fn_cam_f, 0x406270)(&c1, f0), camMoveUp(&c2, f0))
            CAMTEST(st_camupd, ORIG_FN(fn_cam_f, 0x4062a0)(&c1, f0 * 50.0f), camPitch(&c2, f0 * 50.0f))
            CAMTEST(st_camupd, ORIG_FN(fn_cam_f, 0x4062c0)(&c1, f0 * 50.0f), camYaw(&c2, f0 * 50.0f))
            CAMTEST(st_camupd, ORIG_FN(fn_cam, 0x406b00)(&c1), camUpdate(&c2))
            {
                float p[3], q[3], o1v[3], o2v[3], up[3], rt[3];
                int kind = (int)(urand() % 6);
                for (k = 0; k < 3; k++) { p[k] = frand(-20.0f, 20.0f); up[k] = frand(-1, 1); rt[k] = frand(-1, 1); }
                if (kind == 0) { p[0] = 0; p[2] = 0; }                     /* parallel to world up */
                if (kind == 1) { p[0] = p[1] = p[2] = 0; }                 /* zero direction */
                CAMTEST(st_look, ORIG_FN(fn_cam_v, 0x406430)(&c1, p), camLookDir(&c2, p))
                CAMTEST(st_look, ORIG_FN(fn_cam_v, 0x4063e0)(&c1, p), camLookAt(&c2, p))
                if (kind == 2) { c0.world[8] = 0; c0.world[10] = 0; }
                CAMTEST(st_look, ORIG_FN(fn_cam, 0x406320)(&c1), camLevel(&c2))
                CAMTEST(st_look, ORIG_FN(fn_basis, 0x4067f0)(&c1, p, up, rt, q), camSetBasis(&c2, p, up, rt, q))
                ORIG_FN(fn_cam_vv, 0x406680)(&c0, p, o1v); camPointToView(&c0, p, o2v); cmp_floats(&st_view, o1v, o2v, 3);
                ORIG_FN(fn_cam_vv, 0x4066e0)(&c0, p, o1v); camDirToView(&c0, p, o2v); cmp_floats(&st_view, o1v, o2v, 3);
                ORIG_FN(fn_cam_get, 0x406660)(&c0, o1v); camGetDir(&c0, o2v); cmp_floats(&st_view, o1v, o2v, 3);
                ORIG_FN(fn_get3, 0x406640)(p, o1v); vecCopy(p, o2v); cmp_floats(&st_view, o1v, o2v, 3);
            }
            {   /* the scripts' camera flight (glex.c): 0x406730, 0x4067a0, 0x406870, 0x406c30 on random and on
                 * orthonormal camera matrices (every other one aimed by camLookDir), times outside 0 .. total too */
                R3D_CAMERA ca, cb;
                float ma[16], mb[16], o1m[16], o2m[16], g1[12], g2[12], pos[3], dir[3], upv[3];
                float tot = urand() % 12 == 0 ? 0.0f : frand(0.1f, 4.0f), cur = frand(-0.5f, 5.0f);
                int mode = (int)(urand() % 3);
                rand_camera(&ca);
                rand_camera(&cb);
                for (k = 0; k < 3; k++) { pos[k] = frand(-50.0f, 50.0f); dir[k] = frand(-1, 1); upv[k] = frand(-1, 1); }
                if (urand() % 2) { camLookDir(&ca, dir); camLookDir(&cb, upv); }
                if (urand() % 8 == 0) cur = tot;
                memcpy(ma, ca.world, sizeof(ma));
                memcpy(mb, cb.world, sizeof(mb));
                CAMTEST(st_fly, ORIG_FN(fn_camworld, 0x406730)(&c1, ma, mode), camSetWorld(&c2, ma, mode))
                memset(g1, 0, sizeof(g1)); memset(g2, 0, sizeof(g2));
                ORIG_FN(fn_cambasis, 0x4067a0)(&ca, g1, g1 + 3, g1 + 6, g1 + 9); camGetBasis(&ca, g2, g2 + 3, g2 + 6, g2 + 9);
                cmp_floats(&st_fly, g1, g2, 12);
                ORIG_FN(fn_cambasis, 0x4067a0)(&ca, NULL, g1 + 3, NULL, g1 + 9); camGetBasis(&ca, NULL, g2 + 3, NULL, g2 + 9);
                cmp_floats(&st_fly, g1, g2, 12);
                camLookDir(&cb, dir);           /* (a unit direction; the up vector stays random) */
                camGetDir(&cb, dir);
                CAMTEST(st_fly2, ORIG_FN(fn_camframe, 0x406870)(&c1, pos, dir, upv), camSetFrame(&c2, pos, dir, upv))
                memset(o1m, 0, sizeof(o1m)); memset(o2m, 0, sizeof(o2m));
                ORIG_FN(fn_caminterp, 0x406c30)(ma, mb, cur, tot, o1m); camInterpolate(ma, mb, cur, tot, o2m);
                cmp_floats(&st_fly3, o1m, o2m, 16);
            }
#undef CAMTEST
            memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
            ORIG_FN(fn_m, 0x406b30)(m1); mtxNormalizeRows3(m2); cmp_floats(&st_rows, m1, m2, 16);
            memcpy(m1, a, sizeof(a)); memcpy(m2, a, sizeof(a));
            ORIG_FN(fn_m, 0x406b80)(m1); mtxInvertOrtho(m2); cmp_floats(&st_inv, m1, m2, 16);
        }

        {   /* scalar helpers; the original returns in ST0, read as double */
            float x = frand(-2000.0f, 2000.0f), y = frand(-2000.0f, 2000.0f), st = frand(0.0f, 30.0f), r1f, r2f;
            float lo = frand(-50.0f, 50.0f), hi = lo + (urand() % 8 == 0 ? frand(0.0f, 1e-6f) : frand(0.0f, 100.0f));
            float sx1, sy1, sx2, sy2, abcd[6];
            if (urand() % 8 == 0) x = (float)((int)(urand() % 9) - 4) * 360.0f;
            if (urand() % 4 == 0) y = x + frand(-0.2f, 0.2f);
            r1f = (float)ORIG_FN(fn_d_f, 0x40c4f0)(x); r2f = (float)angleWrap360(x); cmp_floats(&st_ang, &r1f, &r2f, 1);
            r1f = (float)ORIG_FN(fn_d_f, 0x40c550)(x); r2f = (float)angleWrap180(x); cmp_floats(&st_ang, &r1f, &r2f, 1);
            r1f = r2f = x;
            ORIG_FN(fn_m, 0x40c6b0)(&r1f); angleWrap180InPlace(&r2f); cmp_floats(&st_ang, &r1f, &r2f, 1);
            r1f = (float)ORIG_FN(fn_d_fff, 0x40c580)(x, y, st); r2f = (float)angleApproach(x, y, st); cmp_floats(&st_appr, &r1f, &r2f, 1);
            r1f = (float)ORIG_FN(fn_d_fff, 0x40c6d0)(x * 0.1f, lo, hi); r2f = (float)rangeWrap(x * 0.1f, lo, hi); cmp_floats(&st_rw, &r1f, &r2f, 1);
            for (k = 0; k < 6; k++) abcd[k] = frand(-5.0f, 5.0f);
            if (urand() % 8 == 0) { abcd[2] = abcd[0]; abcd[3] = abcd[1]; }
            sx1 = sy1 = sx2 = sy2 = -1.0f;
            r1 = ORIG_FN(fn_solve, 0x40c750)(abcd[0], abcd[1], abcd[2], abcd[3], abcd[4], abcd[5], &sx1, &sy1);
            r2 = solve2x2(abcd[0], abcd[1], abcd[2], abcd[3], abcd[4], abcd[5], &sx2, &sy2);
            { float o1s[2] = {sx1, sy1}, o2s[2] = {sx2, sy2}; cmp_floats(&st_s22, o1s, o2s, 2); }
            if (r1 != r2) st_s22.bad++;
            ORIG_FN(fn_mtxMul, 0x40c7c0)(a, b, o1); mtxSub(a, b, o2); cmp_floats(&st_msub, o1, o2, 16);
        }

        {   /* 0x407620: random directions; every 6th pair parallel, every 7th opposite, some unit, some tiny */
            float va[3], vb[3], sc = urand() % 5 == 0 ? 1.0f : frand(0.01f, 30.0f);
            int kind = (int)(urand() % 42);
            for (k = 0; k < 3; k++) { va[k] = frand(-1, 1); vb[k] = frand(-1, 1); }
            if (urand() % 4 == 0) { vecNormalize(va); vecNormalize(vb); }
            if (kind % 6 == 0) for (k = 0; k < 3; k++) vb[k] = va[k] * sc;
            else if (kind % 7 == 0) for (k = 0; k < 3; k++) vb[k] = -va[k] * sc;
            else if (kind == 5) for (k = 0; k < 3; k++) vb[k] = va[k] + frand(-1e-6f, 1e-6f);
            else if (kind == 11) for (k = 0; k < 3; k++) va[k] *= 1e-7f;
            memset(o1, 0, sizeof(o1)); memset(o2, 0, sizeof(o2));
            r1 = ORIG_FN(fn_onto, 0x407620)(va, vb, o1);
            r2 = mtxRotOnto(va, vb, o2);
            cmp_floats(&st_onto, o1, o2, 16);
            if (r1 != r2) st_onto.bad++;
        }

        axis[0] = frand(-1, 1); axis[1] = frand(-1, 1); axis[2] = frand(-1, 1);
        {
            float deg = frand(-720.0f, 720.0f);
            ORIG_FN(fn_quat, 0x407cf0)(deg, axis, q1);
            quatFromAxisAngle(deg, axis, q2);
            cmp_floats(&st_q, q1, q2, 4);
        }
    }

    for (i = -1; i <= 12; i++) {
        int k2;
        for (k2 = 1; k2 <= 20; k2++) {
            ORIG(int, 0x149afb4) = i;
            ORIG(int, 0x149af54) = k2;
            cmp_int(&st_laps, ORIG_FN(fn_int_void, 0x4a4cd0)(), gmGetLapCount());
        }
    }
    for (i = 0; i < 0x2000; i++)
        cmp_int(&st_surf, ORIG_FN(fn_int_u32, 0x5351d0)((uint32_t)i), surfFromTexBits((uint32_t)i));
    {
        static const char *tags[] = {"BAS1", "BAS2", "BAS3", "BAS4", "BAS5", "LM_1", "LM_2", "DET1", "DET2",
                                     "ALP1", "ALP2", "ALP3", "ALP4", "ALP5", "XXXX"};
        for (i = 0; i < (int)(sizeof(tags) / sizeof(tags[0])); i++) {
            uint32_t cc = ((uint32_t)tags[i][0] << 24) | ((uint32_t)tags[i][1] << 16) | ((uint32_t)tags[i][2] << 8) | (uint32_t)tags[i][3];
            int s1 = -7, s2 = -7, ra = ORIG_FN(fn_slot, 0x46fc20)(cc, &s1), rb = layerToRenderSlot(cc, &s2);
            cmp_int(&st_slot, ra * 0x10000 + s1, rb * 0x10000 + s2);
        }
    }

    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        report(all[i]);
        if (all[i]->bad) fails++;
    }
    {   /* 0x487960's float slider conversion is inline there (the loader needs CRSGame20.dll and the config
         * groups), so it is checked against the values of research\reimpl\settings_crs_overlay.md: known answers,
         * not a comparison with the original's code */
        static const struct { int min, max, value; float fmin, fmax; uint32_t bits; const char *name; } sl[] = {
            {1, 100, 30, 10.0f, 30.0f, 0x417dbcc5u, "MAX_IMPULSE maxImpLinear"},
            {1, 100, 5, 0.01f, 1.0f, 0x3d4ccccdu, "BUCKET dySmall"},
            {1, 100, 151, 0.01f, 10.0f, 0x41725781u, "Camera CDT_AngleUp_SPEED_DIR_ADD"},
            {1, 1, 1, 0.0f, 1.0f, 0x00000000u, "empty range"},
        };
        int bad = 0;
        for (i = 0; i < (int)(sizeof(sl) / sizeof(sl[0])); i++) {
            float f = setSliderFloat(sl[i].min, sl[i].max, sl[i].value, sl[i].fmin, sl[i].fmax);
            uint32_t b;
            memcpy(&b, &f, 4);
            if (b != sl[i].bits) {
                printf("  setSliderFloat %s: 0x%08x, expected 0x%08x\n", sl[i].name, b, sl[i].bits);
                bad++;
            }
        }
        printf("%-20s %7d known values (settings_crs_overlay.md)  %5d bad  %s\n", "setSliderFloat", i, bad,
               bad ? "FAIL" : "ok");
        fails += bad;
    }
    fails += test_geom(iters);
    fails += test_frustum(iters);
    fails += test_gmp(iters);
    fails += test_tio(iters);
    fails += test_rbody(iters);
    fails += test_coll(iters);
    fails += test_antenna(iters);
    fails += test_camera(iters);
    fails += test_pose(iters);
    fails += test_obj(iters);
    fails += test_carcoll(iters);
    fails += test_snd(iters);
    fails += test_frict(iters);
    fails += test_race(iters);
    fails += test_npc(iters);
    fails += test_shd(iters);
    fails += test_lm(iters);
    fails += test_hud(iters);
    fails += test_env(iters);
    fails += test_sfx(iters);
    fails += test_burst(iters);
    fails += test_sld(iters);
    fails += test_mods(iters);
    fails += test_inp(iters);
    fails += test_discord(iters);
    fails += test_plrfile(iters);
    fails += test_crs(iters);
    fails += test_garage(iters);
    fails += test_champ(iters);
    fails += test_champbonus(iters);
    fails += test_ghost(iters);
    fails += test_vsb(iters);
    fails += test_net(iters);
    fails += test_sun(iters);
    fails += test_wspl(iters);
    fails += test_noise(iters);
    return fails ? 1 : 0;
}
