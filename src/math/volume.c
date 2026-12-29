/* Generic volumes: point tests and bounds (0x411f40, 0x412fc0, 0x4133a0). See volume.h. Compared bit for bit
 * with the original in harness\npctest.c. */
#include <math.h>
#include "rc_base.h"
#include "geom.h"
#include "collmath.h"
#include "volume.h"

/* @ 0x411f40  the point in a prism: its y within the heights (grown by 0.001), then its (x, z) in the polygon
 * with a tolerance of 0.2 (0x413c60) */
int prismHasPoint(const float *p, const PRISM *prism)
{
    float q[2];
    if (!((double)prism->y0 - 0.001f <= (double)p[1]))
        return 0;
    if ((double)prism->y1 + 0.001f < (double)p[1])
        return 0;
    q[0] = p[0];
    q[1] = p[2];
    return pointInPoly2(&prism->base, q, 0.2f);
}

/* @ 0x4133a0  the point in a volume: box (0x410a80), prism (0x411f40), cylinder (above its base by more than
 * 1e-6, up to its height, inside its radius), sphere (radius grown by 0.001); the other types answer 0 */
int volHasPoint(const float *p, const VOLUME *v)
{
    if (!v || !p)
        return 0;
    switch (v->type) {
    case VOL_BOX:
        return boxHasPoint(p, v->u.box);
    case VOL_PRISM:
        return prismHasPoint(p, &v->u.prism);
    case VOL_CYLINDER: {
        const float *c = v->u.cyl;
        double d = (double)p[1] - (double)c[1], dx, dz;
        if (d < 1e-06f)
            return 0;
        if (!(d <= (double)c[4] + 1e-06f))
            return 0;
        dx = (double)p[0] - (double)c[0];
        dz = (double)p[2] - (double)c[2];
        if ((double)c[3] * c[3] + 2e-06f <= dz * dz + dx * dx)
            return 0;
        return 1;
    }
    case VOL_SPHERE: {
        const float *c = v->u.sphere;
        double dx = (double)c[0] - (double)p[0], dy = (double)c[1] - (double)p[1], dz = (double)c[2] - (double)p[2];
        if ((double)c[3] + 0.001f < sqrt(dz * dz + dy * dy + dx * dx))
            return 0;
        return 1;
    }
    }
    return 0;
}

/* @ 0x412fc0  the volume's box {min, max}: a box as it is, a prism from its corners and heights, a cylinder,
 * a sphere; other types leave the box alone */
void volBounds(const VOLUME *v, float *box)
{
    int i;
    switch (v->type) {
    case VOL_BOX:
        for (i = 0; i < 6; i++)
            box[i] = v->u.box[i];
        return;
    case VOL_PRISM: {
        const PRISM *pr = &v->u.prism;
        box[1] = pr->y0;
        box[4] = pr->y1;
        box[0] = 2e+06f;
        box[2] = 2e+06f;
        box[3] = -2e+06f;
        box[5] = -2e+06f;
        for (i = 0; i < pr->base.count; i++) {
            float x = pr->base.pt[i][0], z = pr->base.pt[i][1];
            box[0] = x <= box[0] ? x : box[0];
            box[3] = box[3] <= x ? x : box[3];
            box[2] = z <= box[2] ? z : box[2];
            box[5] = box[5] <= z ? z : box[5];
        }
        return;
    }
    case VOL_CYLINDER: {
        const float *c = v->u.cyl;
        box[1] = c[1];
        box[4] = c[4] + c[1];
        box[0] = c[0] - c[3];
        box[3] = c[3] + c[0];
        box[2] = c[2] - c[3];
        box[5] = c[3] + c[2];
        return;
    }
    case VOL_SPHERE: {
        const float *c = v->u.sphere;
        box[0] = c[0], box[1] = c[1], box[2] = c[2];
        box[3] = c[0], box[4] = c[1], box[5] = c[2];
        box[0] = box[0] - c[3];
        box[1] = box[1] - c[3];
        box[2] = box[2] - c[3];
        box[3] = box[3] + c[3];
        box[4] = box[4] + c[3];
        box[5] = box[5] + c[3];
        return;
    }
    }
}

/* @ 0x412000  the six faces of a prism of 4 corners as polygons of 4 points (B: the corners at y0, T: at y1):
 * the sides B3 T3 T0 B0, B2 T2 T3 B3, T1 T2 B2 B1, T0 T1 B1 B0, the bottom B0 B1 B2 B3 and the top T3 T2 T1 T0.
 * Only the counts and the first 4 points of each record are written. */
void prismFaces(const PRISM *p, CPOLY *faces)
{
    static const signed char order[6][4] = {    /* 0 .. 3: B0 .. B3, 4 .. 7: T0 .. T3 */
        {3, 7, 4, 0}, {2, 6, 7, 3}, {5, 6, 2, 1}, {4, 5, 1, 0}, {0, 1, 2, 3}, {7, 6, 5, 4}};
    float pt[8][3];
    int i, k;
    for (i = 0; i < 6; i++)
        faces[i].n = 4;
    for (i = 0; i < 4; i++) {
        pt[i][0] = p->base.pt[i][0];
        pt[i][2] = p->base.pt[i][1];
        pt[i][1] = p->y0;
        pt[i + 4][0] = p->base.pt[i][0];
        pt[i + 4][2] = p->base.pt[i][1];
        pt[i + 4][1] = p->y1;
    }
    for (i = 0; i < 6; i++)
        for (k = 0; k < 4; k++) {
            faces[i].v[k][0] = pt[order[i][k]][0];
            faces[i].v[k][1] = pt[order[i][k]][1];
            faces[i].v[k][2] = pt[order[i][k]][2];
        }
}
