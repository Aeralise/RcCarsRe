/* The snow and the ice of a weather (not in the PC original; src\modern\snow.c, the user's request of 2026-12-05;
 * since then a mod's rc.registerWeather "snow" / "ice", weather.h WEATHERDEF): snow falls, the level's up-facing surfaces turn white (the 3D pixel
 * shaders, d3d8emu.c d8SnowCover), its water freezes flat and carries the cars (an ice layer in the collision
 * queries, collide.c), the tyres grip less (on the ice far less) and spin when pulling away, and every surface keeps
 * the tyre tracks (cartrace.c). A network race takes the host's weather from the session ('WTHR', gmnet.c); the
 * tracks are laid by every machine from the cars' synced places. */
#ifndef SNOW_H
#define SNOW_H

struct R3D_CAMERA;
struct R3DOBJ;
struct CARPHYS;
struct COLLHIT;

int snowActive(void);                       /* this race's weather has snow or ice */
int snowFrozen(void);                       /* its water is ice (water.c: no waves, no sound, no "in water") */
int snowTracks(void);                       /* cartrace.c: every surface keeps the tracks of all four wheels */
int snowDust(unsigned *color);              /* cardust.c: every surface throws dust of this colour (0xRRGGBB) */
struct WEATHERDEF;
void snowStart(const struct WEATHERDEF *d); /* weather.c: the map's start (a weather with snow or ice) */
void snowEnd(void);                         /* ... its end */
void snowFrame(float dt);                   /* weather.c: the frame */
void snowViewFlakes(struct R3D_CAMERA *cam, int index, int step);  /* weather.c: a view's falling snow */
int snowSurfaceKind(const struct R3DOBJ *o);    /* drv3d.c: 0 no snow (the sky), 1 the ground, 2 the ice, 3 plants */

/* the ice layer (collide.c): a sphere's nearest ice contact within radius (1: *hit filled, inst NULL), a ray's
 * nearest ice crossing within len (from above) */
int snowIceSphere(const float *centre, float radius, struct COLLHIT *hit);
int snowIceRay(const float *o, const float *dir, float len, struct COLLHIT *hit);

/* carphys.c: the axle's grip factor (1 without snow), the speed under which a wheel spins when pulling away */
float snowGrip(const struct CARPHYS *c, int rear);
float snowSpinSpeed(const struct CARPHYS *c, int wheel);
#endif
