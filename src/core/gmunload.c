/* Unloading (0x48c5e0, the 'GUNL' address 0x48c650): closes the screens, then one step per frame the map, the
 * scene, the sounds and the map's textures, and finally does what the mode asks: 1 back to the console, 2 / 3 the
 * game's own continuation (hooks 0xf / 0x10: the main menu, or the menu of the mode that raced), 4 quit the game.
 * The game's hooks (gmMapEvent 0x4dfc10): 10 at the start, 0xb (its own steps) and 0xc while drawing, 0xe at the
 * end. The scripts' and the sounds' steps come with those parts. */
#include "gm.h"
#include "gmp.h"
#include "tex.h"
#include "r3dscene.h"
#include "gmload.h"
#include "gmscript.h"

static int s_state;                 /* 0x148fdd8 */

/* @ 0x48c650  'GUNL'; the user data is the mode */
static int gunlProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0, mode = (int)(INT_PTR)user, r, i;
    TEXTURE *t;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        s_state = 0;
        gmpCloseScreens(0);
        gmMapEvent(10);
        return 1;
    case GMP_DESTROY:
        if (mode != 4)
            gmMapEvent(0xe);
        if (mode == 1) {
            /* the console shown and focused ('&CON' 10000) comes with the console */
        } else if (mode == 4)
            gmQuit();
        else if (mode == 2)
            gmMapEvent(0xf);
        else if (mode == 3)
            gmMapEvent(0x10);
        return 1;
    case GMP_TIMER:
        switch (s_state) {
        case 1:                     /* the game's own steps (the video mode of the menus) */
            if (gmLoadAborted())    /* (rebuild only: it would load the rest of the level's textures first, 1 s) */
                break;
            r = gmMapEvent(0xb);
            if (r == -1)
                return 1;
            if (r == 0)
                return 0;
            break;
        case 3:                     /* the map's end to the classes, gmp idle */
            gmpBroadcast(GMP_TERM, NULL, 0, self, NULL, NULL);
            gmpBroadcast(GMP_TERM_MAP, NULL, GMPB_CLASSES, self, NULL, NULL);
            gmpSetGMPIdle();
            break;
        case 4:                     /* the scene's map part; the level's scripts out of the scripts' table
                                     * (0x487660, src\core\gmscript.c) */
            sceneClear(g_scene);
            gmcFreeLevelScripts();
            break;
        case 5:                     /* the map's sounds (0x496080) come with the sound */
            break;
        case 6:                     /* the map's textures (not those of the database, nor the manual ones) */
            for (i = 0; (t = texGetByIndex(i)) != NULL; i++)
                if ((t->flags & TEXF_MAP) && !(t->flags & (TEXF_DB | TEXF_MANUAL))) {
                    texDestroy(t);
                    i--;
                }
            break;
        case 7:
            r = gmMapEvent(0xe);
            if (r == -1)
                return 1;
            gmpClearGMPIdle();
            gmpDestroyAddressPtr(self);
            break;
        }
        s_state++;
        return 1;
    case GMP_RENDER:
        gmMapEvent(0xc);
        return 1;
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    }
    return 0;
}

/* @ 0x48c5e0 */
int gmUnload(int mode)
{
    return gmpCreateAddressParam(GMP_FOURCC('G', 'U', 'N', 'L'), 0, GMPA_CLASS_TICK | GMPA_VISIBLE, gunlProc,
                                 (void *)(INT_PTR)mode, NULL, 0xf) != NULL;
}
