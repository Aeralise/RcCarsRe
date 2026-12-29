/* The leaf geometry of the level queries (research\reimpl\contact_map.md sections 4 and 7). Ported from the
 * disassembly: a value the original keeps on the x87 stack is a double here, one it stores to memory a float, and
 * the sums keep the original's order. harness\colltest.c compares them with the original's functions.
 * Not from the disassembly (decompile only, see the comments): the tails of 0x409f00 / 0x40a040 and 0x4116e0. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "collmath.h"

/* @ 0x40a920  out = p * m (row vector, 4 x 4 with the translation in row 3); every partial sum stored */
void vecXform(const float *p, float *out, const float *m)
{
    int j;
    for (j = 0; j < 3; j++) {
        out[j] = (float)((double)m[j] * p[0]);
        out[j] = (float)((double)m[4 + j] * p[1] + out[j]);
        out[j] = (float)((double)m[8 + j] * p[2] + out[j]);
        out[j] = (float)((double)m[12 + j] + out[j]);
    }
}

/* @ 0x413e10  half of cross(b - a, p - a) in the x / z plane (left on the x87 stack) */
double triAreaXZ(const float *a, const float *b, const float *p)
{
    return ((((double)a[2] * p[0] - (double)a[0] * p[2]) + ((double)a[0] * b[2] - (double)a[2] * b[0])) +
            ((double)p[2] * b[0] - (double)p[0] * b[2])) * 0.5f;
}

/* @ 0x413e50  the same in the y / z plane (its own order of the terms) */
double triAreaYZ(const float *a, const float *b, const float *p)
{
    return ((((double)b[2] * a[1] - (double)a[2] * b[1]) + ((double)a[2] * p[1] - (double)a[1] * p[2])) +
            ((double)b[1] * p[2] - (double)b[2] * p[1])) * 0.5f;
}

/* @ 0x413ea0  the same in the x / y plane */
double triAreaXY(const float *a, const float *b, const float *p)
{
    return ((((double)a[1] * p[0] - (double)a[0] * p[1]) + ((double)a[0] * b[1] - (double)a[1] * b[0])) +
            ((double)p[1] * b[0] - (double)p[0] * b[1])) * 0.5f;
}

/* 0x409dd0 / 0x409f00 / 0x40a040: the point of the segment a -> b nearest to p in the plane of the axes u, v (the
 * third coordinate is a's); returns the squared distance in that plane. A segment shorter than 0.001 gives a, but
 * the distance to b. */
static double pointSegment2(const float *p, const float *a, const float *b, float *out, int u, int v)
{
    float tmp[3], eu, ev, t;
    double evd, len2, du, dv;
    int w = 3 - u - v;
    if (!out)
        out = tmp;
    eu = (float)((double)b[u] - a[u]);
    evd = (double)b[v] - a[v];
    ev = (float)evd;
    len2 = evd * ev + (double)eu * eu;
    if (len2 < 1e-06f) {
        out[0] = a[0], out[1] = a[1], out[2] = a[2];
        du = (double)b[u] - p[u];
        dv = (double)b[v] - p[v];
        return dv * dv + du * du;
    }
    t = (float)((((double)p[v] - a[v]) * ev + ((double)p[u] - a[u]) * eu) / len2);
    if (t < 0.0f) {
        out[0] = a[0], out[1] = a[1], out[2] = a[2];
        du = (double)a[u] - p[u];
        dv = (double)a[v] - p[v];
    } else if (t > 1.0f) {
        out[0] = b[0], out[1] = b[1], out[2] = b[2];
        du = (double)b[u] - p[u];
        dv = (double)b[v] - p[v];
    } else {
        out[u] = (float)((double)eu * t + a[u]);
        out[w] = a[w];
        out[v] = (float)((double)ev * t + a[v]);
        du = (double)out[u] - p[u];
        dv = (double)out[v] - p[v];
    }
    return dv * dv + du * du;
}

/* @ 0x409dd0 */
double pointSegmentXZ(const float *p, const float *a, const float *b, float *out)
{
    return pointSegment2(p, a, b, out, 0, 2);
}

/* @ 0x409f00  (the head from the disassembly, the rest by the decompile: the pattern of 0x409dd0) */
double pointSegmentYZ(const float *p, const float *a, const float *b, float *out)
{
    return pointSegment2(p, a, b, out, 1, 2);
}

/* @ 0x40a040  (as 0x409f00) */
double pointSegmentXY(const float *p, const float *a, const float *b, float *out)
{
    return pointSegment2(p, a, b, out, 0, 1);
}

/* @ 0x413d40  crossing count in the x / z plane: an edge counts when p.z is in [lo.z, hi.z) and p is on the
 * negative side of hi -> lo */
int pointInPolygonXZ(const CPOLY *poly, const float *p)
{
    const float *prev;
    int in = 0, i;
    if (poly->n <= 0)
        return 0;
    prev = poly->v[poly->n - 1];
    for (i = 0; i < poly->n; i++) {
        const float *cur = poly->v[i], *lo, *hi;
        double area;
        if (cur[2] < prev[2])
            lo = cur, hi = prev;
        else
            lo = prev, hi = cur;
        area = triAreaXZ(hi, lo, p);
        if (lo[2] <= p[2] && p[2] < hi[2] && area < 0.0f)
            in = !in;
        prev = cur;
    }
    return in;
}

/* 0x413ee0 (x / z), 0x413fe0 (y / z), 0x4140e0 (x / y): inside when within eps of an edge, else the crossing
 * count along v */
static int pointInPolygon2(const CPOLY *poly, const float *p, float eps, int u, int v)
{
    float e2 = (float)((double)eps * eps);
    const float *prev;
    int in = 0, i;
    if (poly->n <= 0)
        return 0;
    prev = poly->v[poly->n - 1];
    for (i = 0; i < poly->n; i++) {
        const float *cur = poly->v[i], *lo = prev, *hi = cur;
        double area;
        if (pointSegment2(p, prev, cur, NULL, u, v) < e2)
            return 1;
        if (cur[v] < prev[v])
            lo = cur, hi = prev;
        area = v == 1 ? triAreaXY(hi, lo, p) : u == 1 ? triAreaYZ(hi, lo, p) : triAreaXZ(hi, lo, p);
        if (lo[v] <= p[v] && p[v] < hi[v] && area < 0.0f)
            in = !in;
        prev = cur;
    }
    return in;
}

/* @ 0x414210  the point (in the polygon's plane) inside the polygon: tested in the plane normal to the normal's
 * dominant axis */
int pointInPolygon3(const CPOLY *poly, const float *p, const float *normal, float eps)
{
    float ax = (float)fabs(normal[0]), ay = (float)fabs(normal[1]), az = (float)fabs(normal[2]);
    if (ax <= ay) {
        if (az < ay)
            return pointInPolygon2(poly, p, eps, 0, 2);     /* 0x413ee0 */
    } else if (az < ax)
        return pointInPolygon2(poly, p, eps, 1, 2);         /* 0x413fe0 */
    return pointInPolygon2(poly, p, eps, 0, 1);             /* 0x4140e0 */
}

/* the back transform of 0x409760: out = l * inv, the first product stored, the next two summed on the stack */
static void frameBack(const float *l, const float *inv, float *out)
{
    int j;
    for (j = 0; j < 3; j++) {
        out[j] = (float)((double)inv[j] * l[0]);
        out[j] = (float)(((double)l[1] * inv[4 + j] + out[j]) + (double)l[2] * inv[8 + j]);
        out[j] = (float)((double)inv[12 + j] + out[j]);
    }
}

int mtxInverse(const float *m, float *out);         /* 0x40b1f0 (src\phys\rbody.c) */

/* @ 0x409760  a sphere (centre c, radius) against a polygon whose frame (local = p * frame: x along the first
 * edge, y the normal, z = x cross normal; 0x4508a0) is given: 1 when it touches the front side (back: either
 * side); point = the polygon's nearest point, dist = the centre's distance to it */
int spherePolygonFrame(const float *c, const CPOLY *poly, const float *normal, int back, float *point, float *dist,
                       float radius, const float *frame)
{
    CPOLY lp;
    float l[3], e[3], t[3], inv[16], dx, dy, d, best, dd;
    double dzd, dd0, r2, q, qx, qy, qz;
    int i;
    if (poly->n < 1)                    /* (the rebuild's guard) */
        return 0;
    dx = (float)((double)c[0] - poly->v[0][0]);
    dy = (float)((double)c[1] - poly->v[0][1]);
    dzd = (double)c[2] - poly->v[0][2];
    dd0 = (dzd * normal[2] + (double)dy * normal[1]) + (double)dx * normal[0];
    d = (float)dd0;
    if (dd0 > radius || -(double)radius > d)
        return 0;
    if (!back && d < -1e-06f)
        return 0;
    vecXform(c, l, frame);
    for (i = 0; i < poly->n; i++)
        vecXform(poly->v[i], lp.v[i], frame);
    lp.n = poly->n;
    if (pointInPolygonXZ(&lp, l)) {
        if (dist)
            *dist = (float)fabs(l[1]);
        if (point) {
            l[1] = 0.0f;
            mtxInverse(frame, inv);
            frameBack(l, inv, point);
        }
        return 1;
    }
    best = (float)pointSegmentXZ(l, lp.v[poly->n - 1], lp.v[0], e);
    for (i = 0; i < poly->n - 1; i++) {
        q = pointSegmentXZ(l, lp.v[i], lp.v[i + 1], t);
        if (q < best) {
            e[0] = t[0], e[1] = t[1], e[2] = t[2];
            best = (float)q;
        }
    }
    r2 = (double)radius * radius;
    if (best > r2)
        return 0;
    qx = (double)l[0] - e[0];
    qy = (double)l[1] - e[1];
    qz = (double)l[2] - e[2];
    dd = (float)((qz * qz + qy * qy) + qx * qx);
    if (r2 + 0.0001f < dd)
        return 0;
    if (dist)
        *dist = (float)sqrt(dd);
    if (point) {
        mtxInverse(frame, inv);
        frameBack(e, inv, point);
    }
    return 1;
}

/* @ 0x408f50  a ray against a sphere: 2 when the origin is inside (dist 0, point = origin), 1 with the nearer
 * crossing in front, 0 none. dist is written unconditionally in the "inside" case (as the original does). */
int raySphere(const float *o, const float *dir, const float *centre, float radius, float *point, float *dist)
{
    float dx, dy, d2, r2, dd, t1, p[3];
    double dzd, b, disc, s, t2, t, lx, ly, lz;
    dx = (float)((double)o[0] - centre[0]);
    dy = (float)((double)o[1] - centre[1]);
    dzd = (double)o[2] - centre[2];
    d2 = (float)((dzd * (float)dzd + (double)dy * dy) + (double)dx * dx);
    r2 = (float)((double)radius * radius);
    if (d2 < r2) {
        *dist = 0.0f;
        if (point)
            point[0] = o[0], point[1] = o[1], point[2] = o[2];
        return 2;
    }
    dd = (float)(((double)dir[2] * dir[2] + (double)dir[1] * dir[1]) + (double)dir[0] * dir[0]);
    if (sqrt(((double)dir[2] * dir[2] + (double)dir[1] * dir[1]) + (double)dir[0] * dir[0]) < 1e-06f)
        return 0;
    b = ((double)dx * dir[0] + (double)dy * dir[1]) + (double)(float)dzd * dir[2];
    disc = b * b - ((double)d2 - r2) * dd;
    if (disc < 0.0f)
        return 0;
    s = sqrt(disc);
    t1 = (float)((s - b) / dd);
    t2 = (-b - s) / dd;
    if (t1 < 0.0f) {
        if (t2 < 0.0f)
            return 0;
        t = t2;
    } else if (t2 <= 0.0f || t1 < t2)
        t = t1;
    else
        t = t2;
    p[0] = (float)(t * dir[0] + o[0]);
    p[1] = (float)(t * dir[1] + o[1]);
    p[2] = (float)(t * dir[2] + o[2]);
    if (point)
        point[0] = p[0], point[1] = p[1], point[2] = p[2];
    if (dist) {
        lx = (double)p[0] - o[0];
        ly = (double)p[1] - o[1];
        lz = (double)p[2] - o[2];
        *dist = (float)sqrt((lz * lz + ly * ly) + lx * lx);
    }
    return 1;
}

/* @ 0x410a80  the point in the box {min, max} grown by 0.0001 */
int boxHasPoint(const float *p, const float *box)
{
    if ((double)box[0] - 0.0001f > p[0] || (double)box[1] - 0.0001f > p[1] || (double)box[2] - 0.0001f > p[2])
        return 0;
    if ((double)box[3] + 0.0001f < p[0] || (double)box[4] + 0.0001f < p[1] || (double)box[5] + 0.0001f < p[2])
        return 0;
    return 1;
}

/* @ 0x413680  a ray against the front side of the plane through v0: 1 with the crossing (also behind the
 * origin's far side: t is only limited from below), *t its distance along dir */
int rayPlane(const float *o, const float *dir, const float *v0, const float *normal, float *point, float *t)
{
    double dn = ((double)dir[1] * normal[1] + (double)dir[0] * normal[0]) + (double)normal[2] * dir[2], a, b;
    float k;
    if (dn > -1e-06f)
        return 0;
    a = -(((double)v0[2] * normal[2] + (double)v0[1] * normal[1]) + (double)v0[0] * normal[0]);
    b = ((double)o[1] * normal[1] + (double)o[0] * normal[0]) + (double)o[2] * normal[2];
    k = (float)((b + a) / dn);
    if (k > 0.0f)
        return 0;
    if (point) {
        point[0] = (float)((double)o[0] - (double)k * dir[0]);
        point[1] = (float)((double)o[1] - (double)k * dir[1]);
        point[2] = (float)((double)o[2] - (double)k * dir[2]);
    }
    if (t)
        *t = -k;
    return 1;
}

static const float s_boxNormal[6][3] = {            /* 0x55ea58 */
    {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f},
    {0.0f, 1.0f, 0.0f}};

/* @ 0x4111a0  the point (on the box's side `face`) within the side's rectangle grown by 1e-6 */
static int boxFaceHasPoint(const float *box, int face, const float *p)
{
    int u, v;
    switch (face) {
    case 0: case 2: u = 0, v = 1; break;
    case 1: case 3: u = 1, v = 2; break;
    case 4: case 5: u = 0, v = 2; break;
    default: return 0;
    }
    if (!((double)box[u] - 1e-06f < p[u]) || !((double)box[v] - 1e-06f < p[v]))
        return 0;
    if ((double)box[3 + u] + 1e-06f <= p[u] || (double)box[3 + v] + 1e-06f <= p[v])
        return 0;
    return 1;
}

/* @ 0x4112e0  a ray of the given length against a box {min, max}: 2 the origin is inside, 1 it enters through
 * a side (point, dist, the side), 0 otherwise. The first side whose plane the ray crosses beyond the length ends
 * the search. */
int rayBox(const float *o, const float *dir, const float *box, float len, float *point, float *dist, int *face)
{
    float len2, p[3];
    int i;
    if (boxHasPoint(o, box))
        return 2;
    len2 = (float)((double)len * len);
    for (i = 0; i < 6; i++) {
        const float *n = s_boxNormal[i];
        /* 0x410ba0: a corner of the side: min for 0, 3, 4; max for 1, 2, 5 */
        const float *corner = (i == 0 || i == 3 || i == 4) ? box : box + 3;
        double dx, dy, dz, d2;
        if (((double)n[2] * dir[2] + (double)n[1] * dir[1]) + (double)dir[0] * n[0] > -1e-06f)
            continue;
        if (!rayPlane(o, dir, corner, n, p, NULL))
            continue;
        dx = (double)p[0] - o[0];
        dy = (double)p[1] - o[1];
        dz = (double)p[2] - o[2];
        d2 = (dz * dz + dy * dy) + dx * dx;
        if (len2 < d2)
            return 0;
        if (boxFaceHasPoint(box, i, p)) {
            if (point)
                point[0] = p[0], point[1] = p[1], point[2] = p[2];
            if (dist)
                *dist = (float)sqrt(d2);
            if (face)
                *face = i;
            return 1;
        }
    }
    return 0;
}

/* @ 0x411bb0  which sides of the box the point is outside of */
static unsigned boxOutCode(const float *p, const float *lo, const float *hi)
{
    unsigned c = p[0] < lo[0] ? 1u : 0u;
    if (p[1] < lo[1]) c |= 2;
    if (p[2] < lo[2]) c |= 4;
    if (hi[0] < p[0]) c |= 8;
    if (hi[1] < p[1]) c |= 0x10;
    if (hi[2] < p[2]) c |= 0x20;
    return c;
}

/* @ 0x4116e0  the segment a -> b clipped to the box {min, max} (either order per axis): 0 when it misses it.
 * Up to 1000 rounds of moving an outside end onto the plane it is beyond. (From the decompile.) */
int segClipBox(const float *a, const float *b, const float *box, float *A, float *B)
{
    static const unsigned bit[6] = {1, 2, 4, 8, 0x10, 0x20};
    float lo[3], hi[3];
    unsigned ca, cb;
    int k, n = 0;
    for (k = 0; k < 3; k++) {
        lo[k] = box[k], hi[k] = box[3 + k];
        if (hi[k] < lo[k])
            lo[k] = box[3 + k], hi[k] = box[k];
    }
    for (k = 0; k < 3; k++)
        A[k] = a[k], B[k] = b[k];
    ca = boxOutCode(A, lo, hi);
    cb = boxOutCode(B, lo, hi);
    while (ca || cb) {
        if (++n > 1000)
            return 1;
        if (ca & cb)
            return 0;
        for (k = 0; k < 6; k++)
            if (ca & bit[k]) {
                int ax = k % 3, m1 = (ax + 1) % 3, m2 = (ax + 2) % 3;
                float w = k < 3 ? lo[ax] : hi[ax], old = A[ax];
                A[m1] = (float)((((double)B[m1] - A[m1]) * ((double)w - old)) / ((double)B[ax] - old) + A[m1]);
                A[m2] = (float)((((double)B[m2] - A[m2]) * ((double)w - old)) / ((double)B[ax] - old) + A[m2]);
                A[ax] = w;
                break;
            }
        ca = boxOutCode(A, lo, hi);
        if (ca & cb)
            return 0;
        for (k = 0; k < 6; k++)
            if (cb & bit[k]) {
                int ax = k % 3, m1 = (ax + 1) % 3, m2 = (ax + 2) % 3;
                float w = k < 3 ? lo[ax] : hi[ax], old = B[ax];
                B[m1] = (float)((((double)B[m1] - A[m1]) * ((double)w - A[ax])) / ((double)old - A[ax]) + A[m1]);
                B[m2] = (float)((((double)B[m2] - A[m2]) * ((double)w - A[ax])) / ((double)old - A[ax]) + A[m2]);
                B[ax] = w;
                break;
            }
        cb = boxOutCode(B, lo, hi);
    }
    return 1;
}

/* @ 0x4564b0  the voxels the segment a -> b passes, in order (a 3D DDA): the segment is clipped to the grid's
 * box, brought to voxel units and clamped to 0 .. n * 0.999999; |dx| + |dy| + |dz| + 1 voxels, each step along
 * the axis whose next border is nearest (x before y before z on a tie is not the rule: x needs tx < ty and
 * tx < tz, y needs ty < tz, else z). A finished axis gets 2e6. *count = 0 when the segment misses the grid.
 * The x start and the z parameter stay on the x87 stack (doubles here).
 * Rebuild only: `limit` is honoured (the original is handed 2000 and does not test it), and when the walk ends
 * early (all three axes finished) the count is the voxels written (the original reports the full count). */
void gridSegmentVoxels(const GRIDDIM *g, const float *a, const float *b, int *out, int *count, int limit)
{
    float A[3], B[3], mx, my, mz, tx, ty, dtx = 0.0f, dty = 0.0f, dtz = 0.0f, d;
    double ax, bx, myd, mzd, tz, dd;
    int sx = 0, sy = 0, sz = 0, ix, iy, iz, ex, ey, ez, n, i;
    *count = 0;
    if (!segClipBox(a, b, g->min, A, B))
        return;
    ax = ((double)A[0] - g->min[0]) / g->cell[0];
    A[1] = (float)(((double)A[1] - g->min[1]) / g->cell[1]);
    A[2] = (float)(((double)A[2] - g->min[2]) / g->cell[2]);
    B[0] = (float)(((double)B[0] - g->min[0]) / g->cell[0]);
    B[1] = (float)(((double)B[1] - g->min[1]) / g->cell[1]);
    B[2] = (float)(((double)B[2] - g->min[2]) / g->cell[2]);
    mx = (float)((double)g->n[0] * 0.999999f);
    if (ax < 0.0f)
        ax = 0.0f;
    else if (ax > mx)
        ax = mx;
    A[0] = (float)ax;
    myd = (double)g->n[1] * 0.999999f;
    my = (float)myd;
    if (A[1] < 0.0f)
        A[1] = 0.0f;
    else if (A[1] > myd)
        A[1] = my;
    mzd = (double)g->n[2] * 0.999999f;
    mz = (float)mzd;
    if (A[2] < 0.0f)
        A[2] = 0.0f;
    else if (A[2] > mzd)
        A[2] = mz;
    if (B[0] < 0.0f)
        B[0] = 0.0f;
    else if (B[0] > mx)
        B[0] = mx;
    bx = B[0];
    if (B[1] < 0.0f)
        B[1] = 0.0f;
    else if (B[1] > my)
        B[1] = my;
    if (B[2] < 0.0f)
        B[2] = 0.0f;
    else if (B[2] > mz)
        B[2] = mz;
    /* x */
    dd = ax - bx;
    d = (float)dd;
    if (fabs(dd) < 1e-06f) {
        B[0] = (float)ax;
        tx = 2e6f;
    } else if (ax < bx) {
        sx = 1;
        dtx = (float)(1.0f / (bx - ax));
        tx = (float)((1.0f - ((double)A[0] - floor(ax))) * dtx);
    } else {
        sx = -1;
        dtx = (float)(1.0f / (double)d);
        tx = (float)(((double)A[0] - floor(ax)) * dtx);
    }
    /* y */
    dd = (double)A[1] - B[1];
    d = (float)dd;
    if (fabs(dd) < 1e-06f) {
        B[1] = A[1];
        ty = 2e6f;
    } else if (A[1] < B[1]) {
        sy = 1;
        dty = (float)(1.0f / ((double)B[1] - A[1]));
        ty = (float)((1.0f - ((double)A[1] - floor(A[1]))) * dty);
    } else {
        sy = -1;
        dty = (float)(1.0f / (double)d);
        ty = (float)(((double)A[1] - floor(A[1])) * dty);
    }
    /* z */
    dd = (double)A[2] - B[2];
    d = (float)dd;
    if (fabs(dd) < 1e-06f) {
        B[2] = A[2];
        tz = 2e6f;
    } else if (A[2] < B[2]) {
        sz = 1;
        dtz = (float)(1.0f / ((double)B[2] - A[2]));
        tz = (1.0f - ((double)A[2] - floor(A[2]))) * dtz;
    } else {
        sz = -1;
        dtz = (float)(1.0f / (double)d);
        tz = ((double)A[2] - floor(A[2])) * dtz;
    }
    ix = (int)A[0], iy = (int)A[1], iz = (int)A[2];
    ex = (int)B[0], ey = (int)B[1], ez = (int)B[2];
    n = abs(ez - iz) + abs(ey - iy) + abs(ex - ix) + 1;
    if (ix == ex)
        tx = 2e6f;
    if (iy == ey)
        ty = 2e6f;
    if (iz == ez)
        tz = 2e6f;
    if (n > limit)
        n = limit;
    for (i = 0; i < n; i++) {
        out[i] = (g->n[1] * ix + iy) * g->n[2] + iz;
        if (tx < ty) {
            if (tx < tz) {
                ix += sx;
                if (ix == ex)
                    tx = 2e6f;
                else
                    tx = (float)((double)dtx + tx);
                continue;
            }
        } else if (ty < tz) {
            iy += sy;
            if (iy == ey)
                ty = 2e6f;
            else
                ty = (float)((double)dty + ty);
            continue;
        } else if (!(tz < 2e6f)) {
            *count = i + 1;
            return;
        }
        iz += sz;
        if (iz == ez)
            tz = 2e6f;
        else
            tz = tz + dtz;
    }
    *count = n;
}

/* @ 0x44a8c0  1 when the point o lies farther from the volume's bounding sphere (centre +0x08, radius +0x14) than the
 * sphere's radius plus len (the ray of that length cannot reach it); x87: nothing rounded */
int volOutside(const float *o, float len, const float *centre, float radius)
{
    double dx = (double)o[0] - centre[0], dy = (double)o[1] - centre[1], dz = (double)o[2] - centre[2];
    double r = (double)radius + len;
    return r * r < dz * dz + dy * dy + dx * dx;
}

/* @ 0x449500 (type 1, a box)  the bounding sphere of the box {min, max}: its centre and half its diagonal */
void volBoxSphere(const float *box, float *centre, float *radius)
{
    double dx, dy, dz;
    centre[0] = (float)(((double)box[0] + box[3]) * 0.5);
    centre[1] = (float)(((double)box[4] + box[1]) * 0.5);
    centre[2] = (float)(((double)box[5] + box[2]) * 0.5);
    dx = (double)box[3] - box[0];
    dy = (double)box[4] - box[1];
    dz = (double)box[5] - box[2];
    *radius = (float)(sqrt(dz * dz + dy * dy + dx * dx) * 0.5);
}

/* @ 0x413180  a box {min, max} less a point */
void boxLessPoint(const float *p, const float *box, float *out)
{
    out[0] = box[0] - p[0];
    out[1] = box[1] - p[1];
    out[2] = box[2] - p[2];
    out[3] = box[3] - p[0];
    out[4] = box[4] - p[1];
    out[5] = box[5] - p[2];
}
