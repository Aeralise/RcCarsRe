/* The level's collision (src\phys\collide.c): the voxel grid of the COLL object (0x436ec0, scene + 0x34), the
 * sphere query (0x454970 / 0x4549f0 with the candidates 0x453660 and the face test 0x409760) and the segment test
 * (0x4557e0 / 0x455890 / 0x455af0) against the environment. */
#ifndef COLLIDE_H
#define COLLIDE_H

#include "collmath.h"

struct R3DSCENE;
struct R3DOBJ;
struct R3DINST;
struct MODOBJ;

typedef struct COLLGRID {           /* 0x452c40: 0x120 bytes in the original */
    unsigned flags;                 /* +0x00 */
    int n[3];                       /* +0x04 the voxels along x, y, z (from here: a GRIDDIM) */
    float min[3], max[3];           /* +0x10 / +0x1c */
    float cell[3];                  /* +0x28 a voxel's size (0x4563e0) */
    unsigned short *count;          /* +0x34 the entries of each voxel */
    unsigned *start;                /* +0x38 the voxel's first entry */
    unsigned *mesh;                 /* +0x3c each entry's mesh (the scene's meshes by id) */
    unsigned short *stamp;          /* +0x40 per mesh: the query that listed it */
    int nMeshes;                    /* +0x44 */
    unsigned nEntries;
    unsigned char **entryBits;      /* +0x6c each entry's faces in its voxel, a bit each */
    unsigned short *meshBitsLen;    /* +0x74 per mesh: the bytes of a face bit set */
    unsigned char **meshBits;       /* +0x80 per mesh: the faces of the voxels listed since its last clearing */
    unsigned char *bitBlock;
} COLLGRID;

typedef struct COLLHIT {            /* a hit record (0x3c bytes in the original) */
    struct R3DINST *inst;           /* +0x00 the mesh's instance, NULL for the environment */
    int meshId;                     /* +0x04 the mesh's id in the scene's table (the instance's sub index) */
    int face;                       /* +0x08 the face; 0 in the second pass's records of a 0x400 query */
    float point[3];                 /* +0x0c the hit point (world) */
    float dist;                     /* +0x18 centre -> point (sphere), along the ray (segment) */
    unsigned flags;                 /* +0x1c bit 2: a valid level hit */
    struct R3DOBJ *obj;             /* rebuild only: the mesh (0x455730 finds it from +0 / +4) */
} COLLHIT;

/* query flags (the query record's +0) */
#define COLLQ_NO_ENV        0x0001  /* skip the environment's meshes */
#define COLLQ_NO_INSTMESH   0x0002  /* skip instance-owned meshes */
#define COLLQ_NO_INST       0x0004  /* no instance pass (0x455270 / 0x455950) */
#define COLLQ_ALL           0x0400  /* every contact (second pass) */
#define COLLQ_NO_CONSTR     0x0800  /* skip meshes with flag 2 (`CONSTR`) */
#define COLLQ_MODERN_ALL    0x80000000u /* rebuild only (ShotsHitObjects): the instance pass takes every instance,
                                         * not only the original's ones without flag 0x40, and moves its volumes to
                                         * its place first (collinst.c) */

int collBuildGrid(struct R3DSCENE *s, struct MODOBJ *model);       /* 0x436ec0 */
int collLoadCdtf(struct R3DSCENE *s, const char *mapName);          /* 0x48d990 (the map's step CONVERT_LOCALCDT) */
void collFreeGrid(struct R3DSCENE *s);
void collEnvReady(struct R3DSCENE *s);      /* rebuild only: logs what the mesh filter 0x453580 removes */
/* 0x454970: the sphere against the faces; returns the records written (see collide.c). hits: 1 record, or
 * max + 1 with COLLQ_ALL */
int collSphere(struct R3DSCENE *s, const float *centre, float radius, unsigned flags, float extra, float merge,
               int max, COLLHIT *hits);
int spherePolygon(const float *c, const CPOLY *poly, const float *normal, int back, float *point, float *dist,
                  float radius);                                   /* 0x409330 */
struct PRISM;
int prismNearest(const float *p, const struct PRISM *prism, float *point, float *dist, int *face);   /* 0x412970 */
/* 0x453660: the candidate meshes around the segment a -> b within r (ids valid until the next call) */
int collCandidates(struct R3DSCENE *s, const float *a, const float *b, float r, unsigned flags, const int **ids);
void collProbe(struct R3DSCENE *s, const float *c, float r);  /* rebuild only: the dev command collprobe */
/* the radius-less tests against front faces; hit may be NULL */
int collRay(struct R3DSCENE *s, const float *o, const float *dir, float len, unsigned flags, COLLHIT *hit);
/* the instance pass (src\phys\collinst.c): 0x455950, the hit's normal 0x455480 / 0x44a910 */
int collRayInstances(struct R3DSCENE *s, const float *o, const float *dir, float len, unsigned flags, COLLHIT *hit);
int collInstHitNormal(const COLLHIT *hit, float *n);
                                                                    /* 0x455890 */
int collSegment(struct R3DSCENE *s, const float *a, const float *b, unsigned flags, COLLHIT *hit);  /* 0x4557e0 */
int collSegmentClear(struct R3DSCENE *s, const float *a, const float *b, unsigned flags, COLLHIT *hit);
                                                                    /* 0x456260: 1 = nothing in between */

#endif
