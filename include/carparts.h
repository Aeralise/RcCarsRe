/* Modern (not in the original game): a mod's placing of a car's upgrade parts and antenna, src\modern\carparts.c */
#ifndef CARPARTS_H
#define CARPARTS_H

struct R3DINST;

/* the car (instance or model root name), the node (booster_<n>, compressor_<n>, ANTENNA): move (m), rotate
 * (degrees about x, y, z), scale about the node's own place, in the model's space */
int carPartSet(const char *car, const char *node, const float move[3], const float rot[3], float scale);
/* after carSetup: the car's listed nodes placed */
void carPartsApply(struct R3DINST *inst);

#endif
