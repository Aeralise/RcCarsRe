/* the native renderer (RC_NATIVE_RENDER): SmoothGeometry, the wheels round, tyres and rims (src\native\nsmooth.c; not in the original) */
#ifndef NSMOOTH_H
#define NSMOOTH_H
#ifdef RC_NATIVE_RENDER

struct R3DFACE;
struct R3DOBJ;

#define NSMOOTH_RINGS 24
typedef struct NSMOOTH {
    int ax, u, v;                   /* the axle's local axis and the two across it */
    float c[2];                     /* the axle's place on u, v */
    float rOut;                     /* the tyre's radius */
    int rings;
    struct { float x, r, to; } ring[NSMOOTH_RINGS];     /* a ring's place along the axle, a vertex's radius, the circle's */
    unsigned char follow[NSMOOTH_RINGS + 1][NSMOOTH_RINGS + 1];     /* between two rings (the last: the axle): the texture
                                     * coordinates follow the place */
    int crown;                      /* 1: the tyre gets the crown, 0: the model's own section */
    float mid, half;                /* the section's middle along the axle, half its width */
    float rWide, bend;              /* the radius where it is widest; the crown's share of a parabola */
    int cut;                        /* a triangle's edge is cut into so many pieces */
} NSMOOTH;

/* 1 when o is a wheel to be rounded (SmoothGeometry=1, its axle found) */
int nsmoothWheel(const struct R3DOBJ *o, NSMOOTH *s);
/* 1 when the face (of o) is to be cut */
int nsmoothFace(const NSMOOTH *s, const struct R3DOBJ *o, const struct R3DFACE *f);
/* a texture as it is loaded: a wheel's brightness is kept (ndrv.c texUpload) */
void nsmoothTexUpload(const char *name, const unsigned char *bgra, int width, int height);
/* the vertices and triangles a face of so many corners becomes */
void nsmoothCount(const NSMOOTH *s, int corners, int *verts, int *tris);
/* the filled corners of a face (stride bytes each: XYZ, a normal, the colour, texture coordinates) cut and pushed out:
 * writes vertices to dst and 3 indices per triangle to idx (the first vertex is number base); the vertices written */
int nsmoothFill(const NSMOOTH *s, const unsigned char *face, int corners, int stride, int normal, unsigned char *dst,
                unsigned *idx, unsigned base);

#endif
#endif
