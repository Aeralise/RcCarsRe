/* the native renderer (RC_NATIVE_RENDER): what the Snow weather does to the cars' dust and dirt (nsnow.c), and the 3D snow of
 * [Weather] Snow3D (nrain.c with nsnowcar.h and nsnowhlsl.h). New code, not in the original game. */
#ifndef NSNOW_H
#define NSNOW_H

struct TEXTURE;
struct R3D_CAMERA;

/* the white stand-in of a dust or dirt texture while it snows (its own alpha: the same shapes); src itself in any
 * other weather or when none can be made. dirt: 0 dust (pure white), 1 a car's dirt (clods of snow) */
struct TEXTURE *nsnowTex(struct TEXTURE *src, int dirt);

/* [Weather] Snow3D: the falling snow and the snow on the cars of a view; 0: not drawn (snow.c's flakes stay) */
int nsnowView(struct R3D_CAMERA *cam, int index, int step);

/* [Weather] Snow3D: the soft snow edge of low-poly round things and rocks: per face corner, in the faces' order (n of them), the
 * smooth normal's y less the face's (d): 0 a face without bent edges, (0.2 d + 0.5) / 4 a round one, (0.2 d + 1.5) / 4 rock;
 * NULL: nothing to smooth. free() it */
struct R3DOBJ;
float *nsnowRound(const struct R3DOBJ *o, int *n);

#endif
