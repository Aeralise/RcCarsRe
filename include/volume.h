/* Generic volumes (src\math\volume.c: the point tests 0x411f40 / 0x4133a0 and the bounds 0x412fc0) and the
 * level's volume table (src\game\volreg.c: the system address 0x481970's list of the level's EVOL objects with
 * the searches 0x481c40 / 0x481cd0).
 *
 * For the classes: an INST's own volume is found with modFindName(inst, name, MOD_EVOL, 0) (mod.h) and turned into
 * a VOLUME by modVolGet (0x42f7d0), or tested directly with modpVolIsBelongPoint (0x434fd0); the level's volumes
 * (e.g. the `car_reset*` zones of 0x5096e0 / 0x509800) come from volFindByPrefix + volIndexAtPoint. */
#ifndef VOLUME_H
#define VOLUME_H

#include <stddef.h>
#include "frustum.h"

struct MODOBJ;

#define VOL_BOX         1           /* {min, max} */
#define VOL_PRISM       2           /* a PRISM (frustum.h): corners in x / z, bottom and top y */
#define VOL_CYLINDER    3           /* {base centre, radius, height} */
#define VOL_SPHERE      4           /* {centre, radius} */
#define VOL_OBB         6           /* {origin, three edges} (an EVOL of type 5; no point test in 0x4133a0) */

typedef struct VOLUME {             /* 0xb0 bytes: the type and the shape's floats (0x42f7d0 fills it) */
    int type;                       /* +0x00 VOL_* */
    union {
        float f[0x2b];              /* +0x04 */
        float box[6];
        PRISM prism;
        float cyl[5];
        float sphere[4];
        float obb[12];
    } u;
} VOLUME;

typedef char volume_layout_check[sizeof(VOLUME) == 0xb0 && offsetof(VOLUME, u) == 4 ? 1 : -1];

/* math\volume.c */
int prismHasPoint(const float *p, const PRISM *prism);              /* 0x411f40 */
int volHasPoint(const float *p, const VOLUME *v);                   /* 0x4133a0 */
void volBounds(const VOLUME *v, float *box);                        /* 0x412fc0: {min, max} (box, prism, cylinder,
                                                                     * sphere; others leave box alone) */

struct CPOLY;
void prismFaces(const PRISM *p, struct CPOLY *faces);               /* 0x412000: the 6 faces of a 4-corner prism */

/* game\volreg.c */
#define VOLREG_MAX 100
int volRegLoad(struct MODOBJ *level);       /* 0x481970 msg 0x6b: the EVOLs of the level's model; 0: more than 100 */
void volRegFree(void);                      /* 0x481970 msg 0x6c (0x481e70) */
int volFindByPrefix(const char *prefix, int max, struct MODOBJ **out);     /* 0x481c40: the level's volumes whose
                                                                     * names begin with prefix (no case); the count */
int volIndexAtPoint(const float *p, int n, struct MODOBJ *const *vols);    /* 0x481cd0: the first of the EVOLs that
                                                                     * holds the point (0x434fd0), -1 none */

#endif
