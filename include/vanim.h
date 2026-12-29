/* Modern (not in the original game): vertex frames of a mod's model, see src\modern\vanim.c. */
#ifndef VANIM_H
#define VANIM_H

struct R3DOBJ;
struct R3DINST;

/* the template: frames x the object's vertices x 3 floats, played at fps frames a second (copied); clips:
 * {first frame, frame count} x nClips (NULL / 0: one loop over all frames) */
void vanimAttach(struct R3DOBJ *o, const float *frames, int nFrames, float fps, const unsigned *clips, int nClips);
/* an instance's copies with clips play that clip (from its start when it changes); others are left alone */
void vanimInstClip(struct R3DINST *inst, int clip);
/* the clip once (atEnd: its last frame at once), then its last frame held; its length in seconds, 0: no such clip */
float vanimInstClipOnce(struct R3DINST *inst, int clip, int atEnd);
/* a copy of a template's object (an instance's): it plays the template's frames */
void vanimClone(const struct R3DOBJ *src, struct R3DOBJ *o);
void vanimDrop(struct R3DOBJ *o);
void vanimFrame(float dt);

#endif
