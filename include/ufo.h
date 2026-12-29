/* The UFOs (not in the PC original): the PS2 Smash Cars' ufo::OBJ_UFO for the extension mod's converted AREA51,
 * read from Settings\ufo_<level>.ini (src\modern\ufo.c). */
#ifndef UFO_H
#define UFO_H

struct GMMAP;
struct R3D_CAMERA;

void ufoMapStart(const struct GMMAP *map);  /* the map's start: the level's UFOs, if its ini exists */
void ufoMapEnd(void);
void ufoViewDraw(struct R3D_CAMERA *cam, int index, int move);  /* gmscene.c: a view's UFOs (move: they move) */

void ufoNet(int i, const unsigned char *data, int len);     /* netsync.c, a client: the host's state of a UFO */
#endif
