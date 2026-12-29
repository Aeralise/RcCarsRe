/* The ghost car's recorded paths (src\game\ghost.c): the original's carPATH record (0x24 bytes, made by 0x5020f0),
 * the recorder 0x502d00 with 0x502c70, the copy 0x502070, the distance 0x501f20, the .scg writer 0x502180 and its
 * reader (0x502550 / 0x5025f0 / 0x502840). */
#ifndef GHOST_H
#define GHOST_H

#define GHOST_CAPACITY 100000       /* 0x5020f0: +0x14 = 100000 frames (0xcf8500 bytes) and table records */
#define GHOST_FRAME_FLOATS 34       /* 0x88 bytes: the time, the 32-float state of 0x4f52f0, the flag byte (+0x84) */

typedef struct CARREC {             /* carPATH: car data + 0x3fb8 + i * 0xf4 (the paths followed) / + 0x4294 (the
                                     * player's recording, car data + 0x438c) */
    int frame;                      /* +0x00 playback: the frame; recording: the frames written */
    float time;                     /* +0x04 */
    int booster;                    /* +0x08 written by 0x502180 (0x2070) from the car's parts */
    int reson;                      /* +0x0c (0x2071) */
    int tires;                      /* +0x10 (0x2072) */
    int count;                      /* +0x14 the frames; while recording the capacity */
    float *frames;                  /* +0x18 count x 0x88 bytes */
    int nTable;                     /* +0x1c the contact records */
    float *table;                   /* +0x20 nTable x 12 bytes {surface, hit, speed} */
} CARREC;

/* the car's parts as 0x502180 reads them (car data + 0xe454 + type * 0xb0: +0 resonator, +4 booster, +8 tires,
 * +0xc paint) */
typedef struct GHOSTPARTS {
    int reson, booster, tires, paint;
} GHOSTPARTS;

int ghostRecAlloc(CARREC *r);                                           /* 0x5020f0 */
void ghostRecFree(CARREC *r);
void ghostRecCopy(CARREC *dst, const CARREC *src);                      /* 0x502070 */
double ghostDistance(const CARREC *r, int from, int to);                /* 0x501f20 */
unsigned ghostFrameFlags(int forw, int back, int jump, int brake, int boost, int left, int right);  /* 0x502c70 */
/* 0x502d00: the frame time dt added; a frame written when force, the first, or 0.02 s after the last one;
 * state = the 32 floats of 0x4f52f0, flags the byte of 0x502c70, hit = the contact summary (car data + 0x4554:
 * surface, hit, speed bits) */
void ghostRecordAdd(CARREC *r, int force, float dt, const float *state, unsigned flags, const unsigned *hit);
int ghostWrite(CARREC *r, unsigned cycle, int carType, const GHOSTPARTS *parts);   /* 0x502180 (current handle) */
/* 0x502550 / 0x5025f0 / 0x502840: a .scg / .dat file into r (frame and time 0); the chunk 0x2061 into *loop, a
 * paint (0x2073) into *paint when paint is not NULL; 0 without the file */
int ghostLoad(const char *path, CARREC *r, int *loop, int *paint);

#endif
