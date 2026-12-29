/* 2D side tests and point-in-polygon (0x413c00 - 0x413c60). Points are (x, y) float pairs. */
#include "rc_base.h"
#include "geom.h"

/* @ 0x413c00  which side of the line a -> b the point p is on: -1 left (cross > eps), 1 right, 0 on it */
int side2d(const float *p, const float *a, const float *b, float eps)
{
    double s = ((((double)b[1] - p[1]) * a[0] - ((double)b[0] - p[0]) * a[1]) + (double)p[1] * b[0]) -
               (double)p[0] * b[1];
    if (s > eps)
        return -1;
    if (s < -eps)
        return 1;
    return 0;
}

/* @ 0x413c60  1 when p is inside the convex polygon (either winding, edges count as inside) */
int pointInPoly2(const POLY2 *poly, const float *p, float eps)
{
    int i;
    if (side2d(poly->pt[2], poly->pt[0], poly->pt[1], eps) == 1) {
        for (i = 0; i < poly->count - 1; i++)
            if (side2d(p, poly->pt[i], poly->pt[i + 1], eps) == -1)
                return 0;
        return side2d(p, poly->pt[i], poly->pt[0], eps) != -1;
    }
    for (i = 0; i < poly->count - 1; i++)
        if (side2d(p, poly->pt[i], poly->pt[i + 1], eps) == 1)
            return 0;
    return side2d(p, poly->pt[i], poly->pt[0], eps) != 1;
}
