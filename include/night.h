/* The Night weather (not in the original; src\modern\night.c, the user's wish of 2026-12-03): a full moon night on
 * the Quick race page's / the network lobby's Weather row. */
#ifndef NIGHT_H
#define NIGHT_H

struct R3D_CAMERA;
struct R3DINST;

/* weather.c: a weather with lamps starts its map: with the moon (the night) or without (a storm's lamps and
 * emissive textures); light: the surfaces' own light kept (rgb), NULL the defaults */
void nightStart(int moon, const float *light);
void nightEnd(void);                /* ... and ends */
int nightOn(void);                  /* a night race's map runs */
/* the traffic's lamps by day ([Lighting] LampLights=1): nightRoadDay: a road car's lamps are lit this frame though no
 * night is on (the level's `roadcar_*` volumes: tunnels; fog); nightRoadHaze: a weather so thick that they are lit;
 * nightRoadInit: a level has road cars (their textures) */
int nightRoadDay(void);
int nightRoadHaze(void);
void nightRoadInit(void);
struct TEXTURE *nightGlowTexture(void);     /* the lamps' round soft glow (white, its alpha the brightness), any time */
/* ptlight.c ptLightView: the view's car lamps nearest to eye (spot lights with directions), at most max; their
 * count. pos: place, range (m); col: colour; dir: direction, the cosine of the cone's edge (0, 0, 0, 0: a point) */
int nightViewLights(const float *eye, float (*pos)[4], float (*col)[4], float (*dir)[4], int max);
/* rtshadow.c (2026-12-04): the head lamps that cast shadows in this view (the racers nearest to eye): their mean
 * place, direction, the half angle (rad) and reach (m) of a frustum over all their spots, the racer; called before
 * nightViewLights, which marks those racers' spots with their shadow (col w = index + 1) */
typedef struct NLAMPSHADOW {
    float pos[3], dir[3], halfAngle, range;
    int racer;
} NLAMPSHADOW;
int nightLampShadows(const float *eye, NLAMPSHADOW *out, int max);
int nightLightAt(const float *pos, float *rgb);   /* the night's light + the lamps' at a world place (0: day) */
const float *nightLight(void);      /* the night's own light (rgb) for d8NightLight */
void nightViewGlow(struct R3D_CAMERA *cam);
/* ptlight.c ptLightObject: a car model's lamp lens mesh lit at night (the user's wish 2026-12-03): 1 with its emissive
 * colour in rgb, else 0 */
struct R3DOBJ;
struct R3DINST;
int nightGlassEmissive(const struct R3DOBJ *o, float *rgb);
/* weather.c: a car's body box in its own axes (min x y z, max x y z; from its sphere without a body mesh) */
int nightBodyBox(const struct R3DINST *inst, float *box);
float nightInstBoost(const struct R3DINST *inst);       /* the boost-only emissive texels (0 .. 1, a flash) */
float nightInstBraking(const struct R3DINST *inst);     /* the emissive tails' gain while braking (1: none) */ /* gmscene.c, after the view's lit pass: the moon and the lamps' glows */
/* a test aid (rebuild only, off unless set): RCCARSRE_NIGHTCAM=front puts view 0's camera ahead of racer 0 looking
 * back at it, =rear behind it looking at its tail, =moon behind it looking at the moon (RCCARSRE_NIGHTLAMPS=brake /
 * reverse forces racer 0's brake / reversing lamps); 1 when the camera was moved (saved: the camera to put back) */
int nightCamAid(struct R3D_CAMERA *cam, int view, struct R3D_CAMERA *saved);

/* (for the Lua API, the user's wish 2026-12-03) a car's lamp places, instead of its model's FAR* / *LAMP* meshes and
 * the body box: car = the car instance's name (Car1, a mod's registered model) or its model root's (OVERKILL_MERG);
 * kind NIGHT_LAMP_*; pos[n] in the car's own axes in metres (x right, y up, z forward, from the car's origin); n 0:
 * no such lamps, -1: back to the model's own; size: a lamp's diameter in m (0: 0.024). Heads / tails: 1 or 2
 * places are used as they are, more are averaged per side; roof: a glow each, a spot per side. Holds for the
 * session (later races too); 1 done, 0 bad arguments / the table (32 cars) is full. */
#define NIGHT_LAMP_HEAD 0
#define NIGHT_LAMP_TAIL 1
#define NIGHT_LAMP_ROOF 2
#define NIGHT_LAMP_SIREN 3          /* beacons: lit only while the car boosts (a flashing orange glow and its light) */
int nightCarLamps(const char *car, int kind, const float (*pos)[3], int n, float size);

#endif
