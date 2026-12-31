/* Reflections=realtime and WaterFx (RcCarsRe.ini [Graphics]; not in the original): src\modern\reflect.c. */
#ifndef REFLECT_H
#define REFLECT_H

struct R3D_CAMERA;
struct R3DINST;
struct D8TEXTURE;

/* a view is about to be drawn (gmscene.c drawView, before its camera pass): the realtime cube's faces of this frame
 * (view 0) and the water's mirror and constants of this view */
void reflView(struct R3D_CAMERA *cam, int index);
/* the same; cubes 0: the cubes are not drawn again (VR's second eye: the first eye's are used) */
void reflViewEye(struct R3D_CAMERA *cam, int index, int cubes);
/* the view's camera pass has ended */
void reflViewEnd(int index);
/* the realtime cube for the car about to be drawn (carenv.c): the player's car's, when it is ready; else NULL */
struct D8TEXTURE *reflCubeFor(const struct R3DINST *car);

#endif
