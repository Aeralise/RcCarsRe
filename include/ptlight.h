/* PointLights=1 (RcCarsRe.ini [Lighting], experimental; not in the original): the levels' lamps as realtime point
 * lights (src\modern\ptlight.c, the shader in src\render\d3d8emu.c, the passes in src\render\drv3d.c). */
#ifndef PTLIGHT_H
#define PTLIGHT_H

struct R3D_CAMERA;
struct R3DOBJ;

#define PTL_LM_GAIN 0.5f            /* the gain on light-mapped surfaces (the baked light pools are not doubled) */

void ptLightLevel(void);                        /* the level is loaded: its lamps found by their meshes' names */
void ptLightLevelEnd(void);
void ptLightFrame(void);                        /* once a frame, before the views (timing / test aids) */
/* test aid RCCARSRE_PTLCAM=<n>: view 0's camera circles lamp n (1 ..) of the level; saved: the camera before (to
 * be put back after the view with *cam = *saved); 1 when it was moved */
int ptLightCamAid(struct R3D_CAMERA *cam, int view, struct R3D_CAMERA *saved);
void ptLightView(struct R3D_CAMERA *cam);       /* after the view's rendCamBegin: its lights to the shader */
void ptLightViewEnd(void);
int ptLightWanted(void);            /* (modern Night) PointLights=1 or a night race: the view pass runs */
/* the view's lights (a bit each) that reach an object's bounds; emissive (rgb) set and 1 returned in *glow when the
 * object is a lamp's own glass / bulb */
unsigned ptLightObject(const struct R3DOBJ *o, float *emissive, int *glow);
/* a short light of its own (MuzzleFlash, src\modern\muzzle.c): rgb at pos, reach range m, fading out linearly over
 * seconds (the modern clock); taken before the lamps into every view while it lasts; nothing with PointLights=0 */
void ptLightFlash(const float *pos, const float *rgb, float range, float seconds);
/* API 1.26 rc.addLight: a mod's light of a level (its file name, without .sb): rgb (strength in it) at pos, reach
 * range m; dir (NULL or zero: a point light) and cosEdge (the cone's edge) a spot; taken when that level starts,
 * whatever PointLights says; -1 when PL_MOD_MAX lights are kept */
int ptLightModAdd(const char *level, const float *pos, const float *rgb, float range, const float *dir,
                  float cosEdge);
int ptLightModActive(void);         /* the level running has lights of the mods (the lit shader is on for them) */
#ifdef RC_NATIVE_RENDER
/* API 1.27, native renderer only (src\modern\menu3d.c, the menus' 3D scene): a view's lights given as they are (pos + range, colour,
 * dir + cos(the cone's edge), at most D8_POINTLIGHTS), the lit shader on for the view; 1 when set. The End puts
 * the shader back as the game's state wants it (PointLights, a night, the level's mod lights). */
int ptLightViewCustom(const float (*pos)[4], const float (*col)[4], const float (*dir)[4], int n);
void ptLightViewCustomEnd(void);
#endif

#endif
