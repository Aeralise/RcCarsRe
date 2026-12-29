/* The level's volume table: the system address 0x481970 collects every EVOL of the level's model at GMP_INIT_MAP
 * (0x481df0, at most 100, table 0x1481670 / 0x1481678: 0x20 bytes each) and the game searches it by name
 * (0x481c40) and by a point (0x481cd0), e.g. for the `car_reset*` zones (0x5096e0 / 0x509800).
 *
 * Interim:
 *  - the address 0x481970 itself is not registered: volRegLoad / volRegFree are called from the scene's
 *    GMP_INIT_MAP / GMP_TERM_MAP (gmscene.c). volRegLoad may also be called by a user that needs the table earlier
 *    in the same broadcast: a second call with the same level does nothing;
 *  - the original keeps a duplicate of each EVOL's tree (modDuplicateTree) and its converted script (0x437910);
 *    here the table points at the level's own objects (alive until the level is unloaded) and the scripts are not
 *    converted (an EVOL's script text is its SCRI child);
 *  - the rest of the address is not rebuilt: the per-frame part 0x481f40 (message 3), the callbacks set by
 *    0x481bb0 (entry + 0x10 / + 0x14) and message 0x7d (0x4820f0). */
#include <string.h>
#include "gm.h"
#include "mod.h"
#include "volume.h"

static MODOBJ *s_vol[VOLREG_MAX];   /* 0x148167c (+ 4 of the 0x20-byte entries) */
static int s_count;                 /* 0x1481670 */
static MODOBJ *s_level;             /* (rebuild only) */

/* @ 0x481df0 */
static int collect(MODOBJ *o, int msg, void *param)
{
    (void)msg;
    if (o->cls == MOD_EVOL) {
        if (s_count > VOLREG_MAX - 1)
            return 0;
        s_vol[s_count++] = o;
    }
    return modForAllChild(o, collect, param);
}

/* @ 0x481970 (message 0x6b) */
int volRegLoad(MODOBJ *level)
{
    int ok;
    if (level && level == s_level)
        return 1;
    s_count = 0;
    s_level = level;
    if (!level)
        return 1;
    ok = modForAllChild(level, collect, NULL);
    logLevel(5, "VOLREG: %i volumes in the level%s\n", s_count, ok ? "" : " (more than 100: stopped)");
    return ok != 0;
}

/* @ 0x481e70 (message 0x6c) */
void volRegFree(void)
{
    memset(s_vol, 0, sizeof(s_vol));
    s_count = 0;
    s_level = NULL;
}

/* @ 0x481c40 */
int volFindByPrefix(const char *prefix, int max, MODOBJ **out)
{
    int n = 0, i;
    size_t len;
    if (!prefix || !out || max < 1)
        return 0;
    len = strlen(prefix);
    for (i = 0; i < s_count; i++) {
        if (s_vol[i] && !_strnicmp(s_vol[i]->name, prefix, len)) {      /* 0x5489d0 */
            out[n++] = s_vol[i];
            if (n >= max)
                return n;
        }
    }
    return n;
}

/* @ 0x481cd0 */
int volIndexAtPoint(const float *p, int n, MODOBJ *const *vols)
{
    int i;
    for (i = 0; i < n; i++)
        if (modpVolIsBelongPoint(vols[i], p))
            return i;
    return -1;
}
