/* The Options screen (handler 0x4d1a80): the "Options" header with the way back to the main menu and seven tab
 * buttons (radio buttons: Video options, Cockpit options, Sound FX, Input devices, Customize controls, Advanced
 * video, Chat messages). Each tab is a page with its own handler (table 0x5718ac by button id) that gets every
 * message of the screen, 0xe to build its widgets and 0xf to remove them; changing the tab fades the page out
 * (0x270) and builds the next one after 0.5 s (0x271). Rebuilt: the screen, the tabs and every page - Video
 * options and Advanced video (menuoptvideo.c), Cockpit options (menuoptcock.c), Sound FX (menuoptsound.c), Input
 * devices (menuoptinput.c), Customize controls (menuoptctrl.c) and Chat messages (menuoptchat.c).
 * Restored cut content ([Restored] VisualOptions=1, research\CUT_CONTENT.md B5): an eighth tab, 0x27a6 "Visual
 * options" (button 0x6ae in the dialog's eighth slot, below Chat messages), with the per-effect page of
 * menuoptvis.c. With VisualOptions=0 the screen is the original's. */
#include "gm.h"
#include "gmp.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "modern.h"

#define OPT_FIRST 0x6a7                 /* the tab buttons 0x6a7 .. 0x6ad */
#define OPT_LAST_ORIG 0x6ad
#define OPT_VISUAL 0x6ae                /* (restored) Visual options */
#define OPT_LAST (g_modern.visualOptions ? OPT_VISUAL : OPT_LAST_ORIG)

static int s_page = OPT_FIRST;          /* 0x14a5c2c */

/* the pages (0x4c6280 Video options, 0x4c1ae0 Cockpit options, 0x4d77b0 Sound FX, 0x4c2500 Input devices,
 * 0x4c2f70 Customize controls, 0x4c6300 Advanced video, 0x4bf770 Chat messages) */
static int pageProc(int page, int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    if (page == 0x6a7)                          /* Video options 0x4c6280 (menuoptvideo.c) */
        return optVideoProc(msg, from, param, g, self);
    if (page == 0x6a8)                          /* Cockpit options 0x4c1ae0 (menuoptcock.c) */
        return optCockProc(msg, from, param, g, self);
    if (page == 0x6ac)                          /* Advanced video 0x4c6300 (menuoptvideo.c) */
        return optAdvVideoProc(msg, from, param, g, self);
    if (page == 0x6ad)                          /* Chat messages 0x4bf770 (menuoptchat.c) */
        return optChatProc(msg, from, param, g, self);
    if (page == 0x6a9)                          /* Sound FX 0x4d77b0 (menuoptsound.c) */
        return optSoundProc(msg, from, param, g, self);
    if (page == 0x6aa)                          /* Input devices 0x4c2500 (menuoptinput.c) */
        return optInputProc(msg, from, param, g, self);
    if (page == 0x6ab)                          /* Customize controls 0x4c2f70 (menuoptctrl.c) */
        return optCtrlProc(msg, from, param, g, self);
    if (page == OPT_VISUAL && g_modern.visualOptions)  /* (restored) Visual options (menuoptvis.c) */
        return optVisualProc(msg, from, param, g, self);
    if (msg == GMP_INIT_DIALOG)
        logMsg("Options: page 0x%x is not rebuilt yet", page);
    return 1;
}

/* @ 0x4d1c90  GMP_NOTIFY: the back button, or another tab */
static void optNotify(GMPGROUP *g, GMPADDR *from)
{
    int id;
    if (!from)
        return;
    id = from->nmb;
    if (id == 0x6a6) {
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        return;
    }
    if (id >= OPT_FIRST && id <= OPT_LAST && id != s_page && s_page >= OPT_FIRST && s_page <= OPT_LAST)
        gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)id);
}

/* @ 0x4d1a80 */
int menuOptionsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    static const unsigned tabs[7] = {0x2735, 0x272f, 0x2730, 0x2732, 0x2733, 0x2736, 0x2751};
    int i;
    switch (msg) {
    case 0x271:                                 /* the next page */
        pageProc(s_page, GMP_TERM_DIALOG, NULL, NULL, g, self);
        s_page = (int)(INT_PTR)param;
        pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
        gmrDialogSelectTab(g, s_page - OPT_FIRST);
        break;
    case 0x26b:                                 /* back: the screen goes; 'GSYS' saves the settings (0x27a, comes
                                                 * with the game system) */
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case GMP_INIT_DIALOG:
        /* the back button reads "Main menu", or "Back to the race" in a race (0x4a4db0() 7 / 8: 0x2713) */
        gmrDialogHeader(g, 0x273c, 0x6a4, 0, 0x6a5, 0x2716, 0x6a6);
        for (i = 0; i < 7; i++)
            gmrDialogButton(g, i, tabs[i], OPT_FIRST + i, 1, 0, 1);
        if (g_modern.visualOptions)             /* (restored) the eighth tab */
            gmrDialogButton(g, 7, 0x27a6, OPT_VISUAL, 1, 0, 1);
        s_page = menuTestPage(OPT_FIRST, OPT_LAST);     /* (OPT_FIRST; the test aid RCCARSRE_PAGE) */
        gmrDialogSelectTab(g, s_page - OPT_FIRST);
        break;
    case GMP_NOTIFY:
        optNotify(g, from);
        break;
    }
    if (s_page >= OPT_FIRST && s_page <= OPT_LAST)
        pageProc(s_page, msg, from, param, g, self);
    return 1;
}
