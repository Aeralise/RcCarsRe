/* The periscopes (not in the PC original): the PS2 Smash Cars' per::OBJ_PERISCOPE for the extension mod's converted
 * SIBERIA - they rise for a near car, turn to it and sink again (src\modern\periscope.c). */
#ifndef PERISCOPE_H
#define PERISCOPE_H
struct R3DINST;
void periscopeMapStart(void);
void periscopeMapEnd(void);
void periscopeFrame(float dt);                      /* racers.c: before vanimFrame */
int periscopeSpheres(const struct R3DINST *inst, const float *matrix, int *n, float (*spheres)[4]);    /* stone.c */
int periscopeHidden(const struct R3DINST *inst);    /* stone.c: 1 while it is down in its pit (no collision) */
void periscopeHit(const struct R3DINST *inst);      /* stone.c: a car hit it */
void periscopeNet(int nmb, const unsigned char *data, int len);     /* netsync.c, a client: the host's state */
void periscopeNetHit(int nmb);                                      /* netsync.c, the host: a client's hit */
#endif
