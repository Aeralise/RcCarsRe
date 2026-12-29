/* The walkers' collision move 0x473130 (used by the Dog 0x519390 and the Spider 0x5155a0): a body's place goes
 * towards the place its velocity wants, first along y (0x473190), then in x / z (0x473400 -> 0x4736e0), each time
 * as a sphere swept in steps against the level's faces (0x4547c0 -> 0x454810 -> 0x4542b0, the sphere test
 * 0x4549a0 = collSphere). A step that touches a face pushes the sphere out along the contact's normal and ends the
 * sweep there. Read from the disassembly 0x473130 - 0x4738cf and 0x454810 - 0x4547b0 (decompiles 0x4542b0.c,
 * 0x454810.c).
 *
 * Interim (not rebuilt):
 *  - the capsule (record flag 1: query flags 0x140 / 0xc0; 0x4542b0's branches for the query flags 0x40 / 0x80 /
 *    0x100): collSphere answers nothing for a query with 0x40, so such a move passes through the level;
 *  - the second shape of record flag 0x10 (and its flag 0x20) in 0x473190 / 0x473400: the first shape is used;
 *  - the scene's mesh filter 0x452930 / 0x4529d0 of a record without flag 8 (the Dog has flag 8);
 *  - the record's callbacks (+0x34 / +0x38 / +0x3c; NULL for the Dog);
 *  - the instance pass 0x455270 of 0x4549a0 (query flag 4 off; the Dog's queries have 4);
 *  - the hit records are kept only as far as the move reads them. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "r3dscene.h"
#include "collide.h"
#include "dog.h"

double crt_floor(double x);         /* 0x548195 (src\math\x87.c) */

typedef struct MOVEQ {              /* the query record (0x54 bytes in the original); its offsets */
    unsigned flags;                 /* +0x00 COLLQ_* (+ 8: at least one sweep step) */
    float radius;                   /* +0x14 */
    float height;                   /* +0x18 the capsule's (flag 0x40) */
    float from[3];                  /* +0x1c */
    float to[3];                    /* +0x28 the sphere's centre for the test */
    R3DSCENE *scene;                /* +0x4c */
} MOVEQ;

/* @ 0x4549a0  the sphere at the query's `to` against the faces (0x4549f0); 1 on a contact */
static int moveQuery(const MOVEQ *q, COLLHIT *hit)
{
    return collSphere(q->scene, q->to, q->radius, q->flags, 0.0f, 0.0f, 0, hit) != 0;
}

static float dist3(const float *a, const float *b)
{
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* the sphere pushed out of the contact: res += unit(res - point) x (radius - distance) */
static void pushOut(float *res, const COLLHIT *hit, float radius)
{
    float n[3], len, k;
    n[0] = res[0] - hit->point[0];
    n[1] = res[1] - hit->point[1];
    n[2] = res[2] - hit->point[2];
    len = sqrtf(n[1] * n[1] + n[0] * n[0] + n[2] * n[2]);
    if (1e-06f <= len && 1e-06f <= fabsf(len - 1.0f)) {
        k = 1.0f / len;
        n[0] = k * n[0], n[1] = k * n[1], n[2] = n[2] * k;
    }
    k = radius - hit->dist;
    res[0] = k * n[0] + res[0];
    res[1] = k * n[1] + res[1];
    res[2] = n[2] * k + res[2];
}

/* @ 0x4542b0  one step from -> to: 0 without a contact at `to` (res = to). With one, the sphere is pushed out;
 * when that place is not nearer than the radius to `from` the step stays at `from`; else it is tested again and
 * pushed out once more (without the query flags 0x50), back to `from` if it still touches (then the hit gets flag
 * 2). Returns 1. Interim: the capsule branches (query flag 0x40, see the file header). */
static int moveStep(const MOVEQ *q, float *res, COLLHIT *hitOut)
{
    COLLHIT hit;
    MOVEQ q2;
    memcpy(res, q->to, 12);
    memset(&hit, 0, sizeof(hit));
    if (!(q->flags & 8) && dist3(q->to, q->from) < 1e-05f)
        return 0;
    if (!moveQuery(q, &hit))
        return 0;
    memcpy(res, q->to, 12);         /* (query flag 0x40 clear) */
    pushOut(res, &hit, q->radius);
    if (dist3(res, q->from) <= q->radius - 1e-06f) {
        q2 = *q;
        memcpy(q2.to, res, 12);
        if (moveQuery(&q2, &hit)) {
            if (!(q->flags & 0x50)) {
                pushOut(res, &hit, q->radius);
                q2 = *q;
                memcpy(q2.to, res, 12);
                if (moveQuery(&q2, &hit))
                    memcpy(res, q->from, 12);
                if (1e-06f <= fabsf(q->from[0] - res[0]) || 1e-06f <= fabsf(q->from[1] - res[1]) ||
                    1e-06f <= fabsf(q->from[2] - res[2]))
                    goto done;
            } else {
                memcpy(res, q->from, 12);
            }
            hit.flags |= 2;
        }
    } else {
        memcpy(res, q->from, 12);
    }
done:
    if (hitOut)
        *hitOut = hit;
    return 1;
}

/* @ 0x4547c0 -> 0x454810  the sweep from -> to in ceil((0.3 r + length) / r) equal steps (at least one with query
 * flag 8); it stops at the first step with a contact (1). res: where the sphere ends. */
static int moveSweep(const MOVEQ *q, float *res, COLLHIT *hit)
{
    MOVEQ s;
    float step[3], inv;
    double len;
    int n, i;
    memcpy(res, q->to, 12);
    if (hit)
        memset(hit, 0, sizeof(*hit));
    if (q->radius < 1e-05f)
        return 0;
    len = sqrt((double)(q->from[0] - q->to[0]) * (q->from[0] - q->to[0]) +
               (double)(q->from[1] - q->to[1]) * (q->from[1] - q->to[1]) +
               (double)(q->from[2] - q->to[2]) * (q->from[2] - q->to[2]));
    n = -(int)crt_floor(-(((double)q->radius * 0.3f + len) / q->radius));
    if ((q->flags & 8) && n == 0)
        n = 1;
    if (n <= 0)
        return 0;
    s = *q;
    inv = 1.0f / (float)n;
    step[0] = (q->to[0] - q->from[0]) * inv;
    step[1] = (q->to[1] - q->from[1]) * inv;
    step[2] = (q->to[2] - q->from[2]) * inv;
    for (i = 0; i < n; i++) {
        s.to[0] = s.from[0] + step[0];
        s.to[1] = s.from[1] + step[1];
        s.to[2] = s.from[2] + step[2];
        if (moveStep(&s, res, hit))
            return 1;
        memcpy(s.from, res, 12);
    }
    return 0;
}

/* the query's flags from the record (0x473190 / 0x4736e0): record flag 4 -> 1, flag 1 -> the capsule's bits, flag
 * 8 -> 4 (without it the scene's filter 0x452930 / 0x4529d0: not rebuilt), the record's own, and 8 */
static void moveSetup(MOVEQ *q, R3DSCENE *sc, const NPCMOVEREC *rec, const float *shape, unsigned capsule)
{
    memset(q, 0, sizeof(*q));
    q->scene = sc;
    q->radius = shape[2];
    q->flags = (rec->flags & 4) ? 1 : 0;
    if (rec->flags & 1) {
        q->flags |= capsule;
        q->height = shape[1];
    }
    if (rec->flags & 8)
        q->flags |= 4;
    q->flags |= rec->qflags | 8;
}

/* @ 0x473190  along y: the sphere (centre shape[0] below the place) from the place to the wanted height; only
 * from[1] is written */
static int moveVertical(R3DSCENE *sc, float *from, const float *to, const NPCMOVEREC *rec, int *out)
{
    const float *sh = rec->shape;   /* (flag 0x10: rec->shape2, interim) */
    float d[3], yq, res[3];
    COLLHIT hit;
    MOVEQ q;
    int r;
    d[0] = to[0] - from[0];
    d[1] = to[1] - from[1];
    d[2] = to[2] - from[2];
    yq = from[1] - sh[0];
    moveSetup(&q, sc, rec, sh, 0x140);
    q.from[0] = from[0], q.from[1] = yq, q.from[2] = from[2];
    q.to[0] = from[0], q.to[1] = d[1] + yq, q.to[2] = from[2];
    if (fabs(sqrt((double)d[2] * d[2] + (double)d[0] * d[0] + (double)d[1] * d[1])) < 1e-06f) {
        r = moveQuery(&q, &hit);    /* 0x454970 */
        res[0] = from[0], res[1] = yq, res[2] = from[2];
    } else {
        r = moveSweep(&q, res, &hit);
    }
    *out = r;
    from[1] = res[1] + sh[0];       /* (rec->cbV: interim) */
    return r;
}

/* @ 0x4736e0  in x / z: the sphere from the place to the wanted x / z at the place's height; res (y back at the
 * place's level) */
static int moveFlat(R3DSCENE *sc, const float *from, const float *to, const NPCMOVEREC *rec, const float *sh,
                    COLLHIT *hit, float *res)
{
    float d[3], yq;
    MOVEQ q;
    int r;
    memcpy(res, to, 12);
    d[0] = res[0] - from[0];
    d[1] = res[1] - from[1];
    d[2] = res[2] - from[2];
    yq = from[1] - sh[0];
    moveSetup(&q, sc, rec, sh, 0xc0);
    q.from[0] = from[0], q.from[1] = yq, q.from[2] = from[2];
    q.to[0] = from[0] + d[0], q.to[1] = yq, q.to[2] = from[2] + d[2];
    if (1e-06f <= fabs(sqrt((double)d[1] * d[1] + (double)d[2] * d[2] + (double)d[0] * d[0]))) {
        r = moveSweep(&q, res, hit);
        res[1] = sh[0] + res[1];
        return r;
    }
    r = moveQuery(&q, hit);         /* 0x454970 */
    res[0] = from[0], res[1] = yq, res[2] = from[2];
    res[1] = sh[0] + res[1];
    return r;
}

/* @ 0x473400  (record flag 0x10 clear) x / z: from[0] / from[2] written */
static int moveHorizontal(R3DSCENE *sc, float *from, const float *to, const NPCMOVEREC *rec, int *out)
{
    float f[3], res[3];
    COLLHIT hit;
    int r;
    memcpy(f, from, 12);
    r = moveFlat(sc, f, to, rec, rec->shape, &hit, res);
    *out = r;
    from[0] = res[0];               /* (rec->cbH: interim) */
    from[2] = res[2];
    return r;
}

/* @ 0x473130 */
int npcMove(R3DSCENE *scene, float *from, const float *to, const NPCMOVEREC *rec, unsigned *outFlags, void *user)
{
    int a, b, ra, rb;
    (void)user;
    if (!scene)
        return 0;
    ra = moveVertical(scene, from, to, rec, &a);
    rb = moveHorizontal(scene, from, to, rec, &b);
    if (outFlags)
        *outFlags = (unsigned)(a | b);
    return ra | rb;
}
