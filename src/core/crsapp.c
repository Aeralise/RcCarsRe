/* CREAT runtime application setup (crsInitApp 0x401dd0). */
#include "gm.h"

unsigned g_crsFlags;                /* 0x584608 crsInitApp flags */

/* @ 0x401dd0  (flags 1 / 2 would set up the registry and system paths; the game passes 0x108 without them).
 * Bit 0x100 leaves out the machine check of the CREAT runtime (exe 0x535c70, DLL crsDllInit code 6). */
int crsInitApp(const char *name, const char *comment, unsigned flags)
{
    unsigned full = flags;
    g_crsFlags = flags;
    logLevel(8, "crsInitApp(): enter (%s, %s, %x)\n", name ? name : "", comment ? comment : "", flags);
    if (full & 0x14)
        full |= 1;
    if (full & 0x20)
        full |= 3;
    logLevel(8, "crsInitApp(): full states %x\n", full);
    return 1;
}
