/* Modern (not in the original game): the plants of a converted level's mesh, see src\modern\plants.c. */
#ifndef PLANTS_H
#define PLANTS_H

struct R3DOBJ;

/* plants: 8 floats each {x, y, z of the foot, height, trample radius, largest bend (radians), sway (radians),
 * phase 0 .. 1}; map: 2 floats a vertex {plant index (-1: none), weight 0 .. 1 (the height's part)} */
void plantsAttach(struct R3DOBJ *o, const float *plants, int nPlants, const float *map, int nVerts);
void plantsDrop(struct R3DOBJ *o);
/* the mesh has plants (modern Snow: foliage) */
int plantsIs(const struct R3DOBJ *o);
/* a frame: the cars first, then the step */
void plantsCar(const float *pos, const float *vel);
void plantsFrame(float dt);
/* the bushes' drag spots of a mesh (chunk 0x74f4): 6 floats each {x, lowest y, z, radius, highest y, k} */
void plantsAttachSpots(struct R3DOBJ *o, const float *spots, int n);
/* the grass's drag on a car at pos with the velocity vel (carphys.c): the forces (at most max) into pts / f;
 * returns their number */
int plantsDrag(const float *pos, const float *vel, int max, float (*pts)[3], float (*f)[3]);

#endif
