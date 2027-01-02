/* MuzzleFlash=1 (RcCarsRe.ini [Graphics], not in the original: its guards and Btr fire without a flash) - a short
 * flash at the gun's muzzle at each shot of a burst (src\modern\muzzle.c). */
#ifndef MUZZLE_H
#define MUZZLE_H

struct R3DINST;
struct R3DOBJ;

/* a shooter: the instance and the part whose mesh holds the barrel (the guard's `gun`, the Btr's tower); kept until
 * muzzleRemoveShooter (its GMP_TERM / GMP_DESTROY) */
void muzzleAddShooter(struct R3DINST *inst, struct R3DOBJ *part);
void muzzleRemoveShooter(struct R3DINST *inst);
/* the object of that name in the tree (NULL: none) */
struct R3DOBJ *muzzleFindPart(struct R3DOBJ *root, const char *name);
/* the map's start / end (the burst manager's GMP_INIT / GMP_TERM): the emitter and the texture `muzzleflash` */
void muzzleMapInit(void);
void muzzleMapTerm(void);
/* a shot towards the point target: shooter NULL (a client: the host's shot, net id 3) = the registered shooter
 * nearest to the target */
void muzzleShot(struct R3DINST *shooter, const float *target);
/* the registered shooter's barrel reach towards target (its furthest vertex along the direction from the part's
 * origin; the guard's gun about 0.48 m when it points at the target); -1 when not registered */
float muzzleReach(struct R3DINST *inst, const float *target);
/* the registered shooter (guard, Btr) nearest to p within 80 m, NULL none */
struct R3DINST *muzzleNearestShooter(const float *p);

#endif
