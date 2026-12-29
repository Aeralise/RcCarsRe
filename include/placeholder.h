/* Placeholders for files that exist nowhere (rebuild only, not in the original; src\modern\placeholder.c). Internal:
 * documented only in research\reimpl\compatibility_notes.md. When a texture, a sound or a model is found neither in
 * the mods nor in the game's own data, the game goes on with a stand-in instead of failing, hanging or skipping:
 * a magenta / black checkerboard texture, a short error sound, a red "ERROR" model. Undocumented switch:
 * RcCarsRe.ini [Modern] Placeholders=0 (not written to the file) gives the original's failures back. Test aid
 * (default off): RCCARSRE_MISSING=<name>,<name>,... makes the lookups of those textures / sounds / models fail. */
#ifndef PLACEHOLDER_H
#define PLACEHOLDER_H

#include "csi.h"

struct R3DOBJ;
struct R3DPROTO;
struct GMPADDR;

#define PH_MODEL_CLASS_NAME "MissingModel"  /* the game object class of a missing model's level instance */

int phOn(void);                             /* the placeholders are used ([Modern] Placeholders, default 1) */
int phTestMissing(const char *name);        /* RCCARSRE_MISSING lists the name (case-insensitive) */

/* the checkerboard: w x h (8 x 8 squares, magenta first), RGB565 with its mip levels; the caller destroys it */
csiPICTURE *phTexturePicture(int w, int h);

/* the error sound: the RIFF WAVE bytes (mono 22050 Hz 16-bit PCM) of the exe's resource; NULL when missing */
const unsigned char *phSoundData(unsigned *size);

/* the red "ERROR" model as one render object: width units along x, standing on y = 0, its front towards +z */
struct R3DOBJ *phModelObject(float width);
void phMarkProto(struct R3DPROTO *p);       /* p is a placeholder prototype */
int phIsProto(const struct R3DPROTO *p);
const struct R3DPROTO *phCarRef(int car);   /* the width a missing Car<car + 1> takes: its LOD1, else another car */

/* the game object class of a missing model's level instance (registered with the level's classes) */
int phModelClassRegister(void);

#endif
