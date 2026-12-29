/* Functions of CRSGame20.dll (2002) that the game uses, rebuilt into the exe. A 64-bit exe cannot load the
 * 32-bit DLL, so its parts move here one by one; addresses are in CRSGame20.dll (image base 0x10000000).
 * Its resources are not used: the startup dialog 102 (CRSShowStartup 0x10003990) was dropped on 2026-11-20 (no
 * part of the original's files in the exe; research\restored\removed\startup_dlg.rc keeps the decoded dialog). */
#include "gm.h"
#include "crsdll.h"

/* @ 0x10003a90  the DLL's '&CMD' address. GMP_CREATE starts the DLL's own tio, error ring and settings
 * (0x10005a30, 0x10004ae0, 0x10002b60), GMP_DESTROY stops them; 0x84 (sent by _GM_INIT_INIT_APP) installs the crash
 * report dialog (0x10003c60) as the unhandled-exception filter and sets SEM_NOGPFAULTERRORBOX. It takes no commands
 * but answers 1 to GMP_COMMAND. Interim: the DLL internals and the crash dialog are not rebuilt, so Windows' own
 * error reporting stays on. */
static int crsDllCmdProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    (void)from;
    (void)param;
    (void)user;
    (void)self;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_COMMAND:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
    case 0x84:
        return 1;
    }
    return 0;
}

/* @ 0x10003960 CRSGameInitDll(devMode): returns the handler of the DLL's '&CMD' address */
GMPPROC crsGameInitDll(int devMode)
{
    (void)devMode;
    return crsDllCmdProc;
}

