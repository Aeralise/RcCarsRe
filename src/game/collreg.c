/* The class-pair sphere collisions between game objects (0x533220 - 0x533a80; registered by 0x534e70, run by
 * 0x5335a0 from the '$CAR' number 0's message 0x80, i.e. once a frame after every car's physics, message 100).
 * Tables: classes 0x165dc10 (id, sphere getter; count 0x165dc60, 10), pairs 0x165cec8 (class A, class B, pre-filter,
 * response; count 0x165dc64, 20), objects 0x165cd38 (count 0x165dc08, 100), the frame's pairs 0x165d008 (object A,
 * object B, pair entry; count 0x165dc68, 256).
 * The classes and pairs of 0x534e70 are registered by their owners: '$CAR' with car-car and car-STON (racers.c),
 * STON-STON (stone.c), PEOP (people.c), GUAM (guard.c), CRAB (crab.c), SPDR (spider.c), RDCR with car-RDCR and
 * STON-RDCR (roadcar.c), DOG$ (dog.c).
 * Interim: the objects are added by their owners (collRegAddObject) instead of 0x533220's walk over the scene's
 * instances (0x452520) at the map's start, so their order is the owners' order. */
#include <math.h>
#include <string.h>
#include "collreg.h"
#include "carcoll.h"
#include "geom.h"
#include "gmview.h"

#define CAR_CLASS 0x24434152u       /* '$CAR' */

typedef struct COLLCLASS {          /* 0x165dc10, 8 bytes */
    uint32_t id;                    /* +0 */
    COLLSPHERES spheres;            /* +4 */
} COLLCLASS;

typedef struct COLLPAIR {           /* 0x165cec8, 0x10 bytes */
    COLLCLASS *a, *b;               /* +0, +4 */
    COLLPRE pre;                    /* +8 */
    COLLHITFN hit;                  /* +0xc */
} COLLPAIR;

typedef struct COLLFRAMEPAIR {      /* 0x165d008, 0xc bytes */
    COLLOBJ *a, *b;                 /* +0, +4 */
    COLLPAIR *pair;                 /* +8 */
} COLLFRAMEPAIR;

static COLLCLASS s_class[10];       /* 0x165dc10 */
static int s_nClass;                /* 0x165dc60 */
static COLLPAIR s_pair[20];         /* 0x165cec8 */
static int s_nPair;                 /* 0x165dc64 */
static COLLOBJ *s_obj[100];         /* 0x165cd38 */
static int s_nObj;                  /* 0x165dc08 */
static COLLFRAMEPAIR s_fp[256];     /* 0x165d008 */
static int s_nFp;                   /* 0x165dc68 */
int g_collWide;                     /* 0x149a710 & 0x200 */

/* @ 0x533280 */
int collRegReset(void)
{
    s_nClass = 0;
    s_nPair = 0;
    s_nFp = 0;
    s_nObj = 0;
    return 1;
}

/* @ 0x533a80 */
static COLLCLASS *findClass(uint32_t id)
{
    int i;
    for (i = 0; i < s_nClass; i++)
        if (s_class[i].id == id)
            return &s_class[i];
    return NULL;
}

/* @ 0x5332a0 */
int collRegClass(uint32_t cls, COLLSPHERES spheres)
{
    if (!spheres || s_nClass > 9)
        return 0;
    s_class[s_nClass].id = cls;
    s_class[s_nClass].spheres = spheres;
    s_nClass++;
    return 1;
}

/* @ 0x5332e0 */
int collRegPair(uint32_t clsA, uint32_t clsB, COLLPRE pre, COLLHITFN hit)
{
    COLLPAIR *p = &s_pair[s_nPair];
    if (!hit || s_nPair > 0x13)
        return 0;
    if ((p->a = findClass(clsA)) == NULL)
        return 0;
    if ((p->b = findClass(clsB)) == NULL)
        return 0;
    p->pre = pre;
    p->hit = hit;
    s_nPair++;
    return 1;
}

/* @ 0x533220 (interim: one object at a time, see the file header)  only objects of a registered class; -1 when
 * the table is full */
int collRegAddObject(COLLOBJ *obj)
{
    if (!obj || !findClass(obj->cls))
        return s_nObj;
    if (s_nObj > 99)
        return -1;
    s_obj[s_nObj++] = obj;
    return s_nObj;
}

void collRegClearObjects(void)
{
    s_nObj = 0;
    s_nFp = 0;
}

/* @ 0x533a00  the pair entry of two classes; *swapped = 1 when it is registered the other way round */
static COLLPAIR *findPair(const COLLCLASS *a, const COLLCLASS *b, int *swapped)
{
    int i;
    *swapped = 0;
    for (i = 0; i < s_nPair; i++) {
        const COLLPAIR *p = &s_pair[i];
        if (p->a == a && p->b == b)
            return &s_pair[i];
        if (p->b == a && p->a == b) {
            *swapped = 1;
            return &s_pair[i];
        }
    }
    return NULL;
}

static float dist3(const float *a, const float *b)
{
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* @ 0x5334b0  the objects nearer than `range` to the position of one of the views (the first 10 views) */
static int nearObjects(COLLOBJ **out, float range)
{
    float cam[10][3];
    int nv = viewCount(), n = 0, i, k;
    for (i = 0; i < nv; i++)
        if (i < 10)
            mtxGetPos((const float *)viewGet(i), cam[i]);       /* 0x40cbb0 of the view (its world matrix) */
    if (nv > 10)                    /* (the original reads past its 10 positions; no more than 2 views exist) */
        nv = 10;
    for (i = 0; i < s_nObj; i++) {
        float p[3];
        mtxGetPos(s_obj[i]->matrix, p);
        for (k = 0; k < nv; k++)
            if (dist3(p, cam[k]) < range) {
                out[n++] = s_obj[i];
                break;
            }
    }
    return n;
}

/* @ 0x533370  the frame's pairs: every two listed objects whose classes have a pair entry (in the entry's class
 * order) and whose pre-filter, when there is one, agrees; 0 when the table (256) is full */
static int listPairs(int n, COLLOBJ **obj)
{
    int i, k;
    s_nFp = 0;
    for (i = 0; i < n; i++) {
        COLLCLASS *ca = findClass(obj[i]->cls);
        if (!ca)
            continue;
        for (k = i + 1; k < n; k++) {
            COLLCLASS *cb = findClass(obj[k]->cls);
            COLLPAIR *p;
            COLLOBJ *a, *b;
            int swapped;
            if (!cb || (p = findPair(ca, cb, &swapped)) == NULL)
                continue;
            if (s_nFp > 0xff)
                return 0;
            if (!swapped)
                a = obj[i], b = obj[k];
            else
                a = obj[k], b = obj[i];
            if (p->pre && !p->pre(a, b))
                continue;
            s_fp[s_nFp].pair = p;
            s_fp[s_nFp].a = a;
            s_fp[s_nFp].b = b;
            s_nFp++;
        }
    }
    return 1;
}

/* @ 0x533710  one pair: two cars are taken with player 1's active car (0x4870c0(0)) first; with the objects'
 * positions no more than 2.5 apart, both sphere sets are fetched and the first overlapping pair of spheres (A's
 * outer, B's inner loop; 0x5338b0) calls the response; 1 then */
static int testPair(COLLFRAMEPAIR *fp)
{
    COLLOBJ *a = fp->a, *b = fp->b, *act = collActiveCar(0);
    COLLPAIR *p = fp->pair;
    float pa[3], pb[3], sa[COLLREG_SPHERES][4], sb[COLLREG_SPHERES][4], point[3], normal[3];
    int na = 0, nb = 0, i, k;
    if (act && a->cls == CAR_CLASS && b->cls == CAR_CLASS && act == b)
        a = fp->b, b = fp->a;
    mtxGetPos(a->matrix, pa);
    mtxGetPos(b->matrix, pb);
    if (!(dist3(pa, pb) <= 2.5f))
        return 0;
    p->a->spheres(a, &na, sa);
    p->b->spheres(b, &nb, sb);
    for (i = 0; i < na; i++)
        for (k = 0; k < nb; k++)
            if (sphereTouch(sa[i], sb[k], g_collWide, point, normal)) {
                p->hit(a, b, i, k, sa[i], sb[k], point, normal);
                return 1;
            }
    return 0;
}

/* @ 0x5335a0  the frame: the objects within 10 of a view, their pairs, each pair's test and, after a response,
 * 0x533620 with the pair as listed */
int collRegFrame(float dt)
{
    COLLOBJ *near_[100];
    int n = nearObjects(near_, 10.0f), i;
    (void)dt;                       /* (passed on to 0x533620, which does not read it) */
    listPairs(n, near_);
    for (i = 0; i < s_nFp; i++)
        if (testPair(&s_fp[i]))
            collCrashMeasure(s_fp[i].a, s_fp[i].b);
    return 1;
}
