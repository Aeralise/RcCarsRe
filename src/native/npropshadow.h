/* [Lighting] PropShadows (native renderer): the level's standing objects as realtime casters (npropshadow.c) */
#ifndef NPROPSHADOW_H
#define NPROPSHADOW_H
struct R3DOBJ;
void npropFree(void);
void npropMesh(const struct R3DOBJ *o);
void npropGrid(const struct R3DOBJ *o);
void npropBuild(void);
void npropCast(const float *x, const float *y, const float *z, float qx, float qy, float h, float push);
int npropRest(const struct R3DOBJ *o);
#endif
