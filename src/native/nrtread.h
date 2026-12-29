/* the native renderer (RC_NATIVE_RENDER, DepthTracks): a wheel's own tread, measured from its mesh (nrtread.c). */
#ifndef NRTREAD_H
#define NRTREAD_H

struct CARPHYS;

typedef struct TREAD {
    int ok;                         /* the tyre was found: the values below are its own */
    float centre[3];                /* the tread's middle in the world */
    float half;                     /* half the width of the tread's floor on the ground (m) */
    float axis[3];                  /* the wheel's axis in the world (unit; the tread strip's x runs along it) */
    float radius;                   /* the tread's radius (m) */
    int slice;                      /* the tread's height strip (treadStrip), -1 none */
} TREAD;

/* the wheel's tread as its model stands now; 0 (and ok 0) when no tyre is found there */
int treadMeasure(const struct CARPHYS *c, int wheel, TREAD *t);

#define TREAD_W 128                 /* a height strip: across the tread ... */
#define TREAD_H 512                 /* ... and once around the wheel */
#define TREAD_SLICES 24
/* strip `slice` (TREAD_W x TREAD_H bytes: 255 a block's top, 0 a groove's floor), NULL none */
const unsigned char *treadStrip(int slice);
int treadCount(void);

#endif
