/* The race's interface: its widgets, made once at _GM_INIT_REND_USER (0x4a5f60: two cockpits '&CCK' 0x2714 /
 * 0x2715, two map racers '&MPR' 0x2716 / 0x2717, the progress bar '&PGS' 0x2718, the chat '&CHA' 0x2719, the chat
 * screen 0x4c8940, the "cubemap_racer" texture) and freed by its shutdown (0x4a6190), and the race screen
 * (0x4c8aa0) pushed when a level has loaded. Rebuilt so far: the progress bar (the loading screen's) and the race
 * screen's frame: its background colour, Esc - the pause menu (0x4de690 with 0x4c73d0, src\game\racepause.c) or
 * the end of the quick pause (0x4caa60), the quick pause's sign and its starts (0x27d, GMP_SYSTEM_RESUME), the race's
 * hot keys 0x14ab5c4 at 0x6f (Pause, Space, F7, and the keys 1 .. 7 sending the prepared chat messages in a network
 * race; -dev F8 is only logged), and the
 * cockpit '&CCK' 0x2714 and the gauges '&CCK' 0x2715 (src\game\cockpit.c) as
 * members of the race screen, the map '&MPR' 0x2716 (src\game\maprace.c) and the chat '&CHA' 0x2719
 * (src\game\chat.c). The second map racer, the chat screen 0x4c8940 and the results screen's widgets come later. */
#include "net.h"
#include "gmnet.h"
#include "players.h"
#include "gm.h"
#include "gmp.h"
#include "gmview.h"
#include "gminput.h"
#include "gamefont.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gmload.h"
#include "race.h"
#include "racers.h"
#include "music.h"
#include "racelogic.h"
#include "chat.h"
#include "luafx.h"
#include "devmode.h"
#include "plat.h"
#include <stdlib.h>
#include <string.h>

GMPADDR *g_raceProgress;           /* 0x149afc0 */

/* @ 0x4a5f60  _GM_INIT_REND_USER: the game fonts, then the race's widgets */
int raceWidgetsCreate(void)
{
    static const float rect[4] = {0.025f, 0.9f, 0.975f, 0.95f};
    if (!gameFontsInit())
        return 0;
    g_raceProgress = gmpCreateAddress(GMR_PGS, 0x2718, 2, NULL, NULL, 99);
    if (!g_raceProgress)
        return 0;
#ifdef RC_NATIVE_RENDER
    gmrProgressSetRange(g_raceProgress, 0, 1000, 100);     /* (native renderer: ten times finer, nload.c nloadProgress) */
#else
    gmrProgressSetRange(g_raceProgress, 0, 100, 10);
#endif
    gmpSetRect(g_raceProgress, rect);
    /* '&CCK' 0x2714 / 0x2715 (src\game\cockpit.c), '&MPR' 0x2716 (src\game\maprace.c) */
    return cockpitCreate() && dialsCreate() && mapRacerCreate() && chatCreate();    /* '&CHA' 0x2719 (chat.c) */
}

/* @ 0x4a6190  its shutdown: the widgets, then the screens. The original pops only the top screen; after a race the
 * main menu lies under the menu of the mode that raced, and gmpTerm would destroy it after the textures are gone
 * (its shot list unloads its pictures), so every screen goes here. */
void raceWidgetsDestroy(void)
{
    gmpDestroyAddress(GMR_PGS, 0x2718);
    while (gmpPopScreen(NULL, 1, 1, 0))
        ;
    cockpitDestroy();                   /* (unless it went with the race screen's members) */
    dialsDestroy();
    mapRacerDestroy();
    chatDestroy();
    g_raceProgress = NULL;
}

/* @ 0x4c8d71 .. 0x4c90d3  the race screen's 0x6f (the frame's keys, from GINP to the owner of focus slot 0): the
 * race's hot keys 0x14ab5c4 refreshed (0x490e50 with the device manager) and read, the first fired one of
 *  - F8 (bound with -dev only, 0x4c8d99): 0x83 {1, 2}, the race screen 0x148fe18 popped (0x43fb40(0x148fe18, 0, 1,
 *    1)) and forgotten, gmp idle (0x4411e0). Not rebuilt: the rebuild's pop destroys the group whose procedure is
 *    running (0x48eae0 is called with it afterwards), so the key is only logged;
 *  - F7 (0x4c8df7): a screenshot, 0x47aea0(2) (Shot%04i.tga in the game's folder), and the chat line 0x4ef9 when it
 *    was written, else 0x4efa (0x4ad250(0, ..), in the network modes sent to everybody). Interim: the rebuild's
 *    screenshot (devmode.c: the next presented frame as a PNG in <exe dir>\Screenshots), the line 0x4ef9 when it is
 *    asked for (its writing is logged);
 *  - Space (0x4c8e24): the quick pause ends (0x4caa60(0)) when it is on;
 *  - Pause (0x4c8e46): with the quick pause on, the host of a network race (mode 7) sends the timed net id 0xd
 *    (0x4a8330(0xd, 1000); it has no receiver, research\CUT_CONTENT.md B4), any other mode ends it; with it off the
 *    network modes 7 / 8 do nothing, the others start it (0x4caa60(1)). The two network cases jump past the rest
 *    (0x4c90da);
 * then, in the network modes 7 / 8 (0x4c8ea2), the keys 1 .. 7: ChatMessages/Message1 .. Message7 (0x4047e0 into
 * 0x57d8c0, 0x20 bytes: a longer message, the Options page takes 0x3c characters, is cut to 31) and, when it is not
 * empty, "name>message" in the player's colour to everybody (0x4ad2e0(0, strlen(name) + 1, 0x4e8850(0x4a7d50(0)),
 * "%s>%s", 0x4a7dd0(0), message)). Last the original hands 0x6f on to the owners of the focus slots 4 .. (the
 * players' cars, 0x4c909a); the rebuild's cars read their keys in their own frame (racers.c playerKeys), so they
 * also get them in the frames whose Pause the network modes jump past. Modern: nothing while the in-race chat line
 * is open (netadmin.c; it holds focus slot 0 then, so 0x6f does not come here anyway); the name is shown with the
 * host's "[HOST] " as on the typed lines (gmRaceNetShownName; the original: 0x4a7dd0's plain name). */
static void raceHotKeys(void)
{
    static const char *const msgKey[7] = {"Message1", "Message2", "Message3", "Message4", "Message5", "Message6",
                                          "Message7"};
    const INPUTMAP *k = inpRaceKeys();
    int mode = gsGetMode(), i;
    char text[0x20];                            /* 0x57d8c0 */
    if (netChatTyping())
        return;
    if (inpFired(k, INPK_DEVQUIT)) {
        logMsg("RACE: -dev F8 (0x4c8d99: the race screen popped, gmp idle) is not rebuilt");
    } else if (inpFired(k, INPK_SHOT)) {
        const char *path = devScreenshot(1);
        chatLine(0, path && *path ? 0x4ef9 : 0x4efa);   /* 0x4c8e01: 0x4efa - (0x47aea0(2) != 0) */
    } else if (inpFired(k, INPK_RESUME)) {
        if (racePauseIsQuick())
            racePauseQuick(0);
    } else if (inpFired(k, INPK_PAUSE)) {
        if (racePauseIsQuick()) {
            if (mode == 7) {
                gmRaceNetTimed0(0xd, 1000);
                return;
            }
            racePauseQuick(0);
        } else {
            if (mode == 8 || mode == 7)
                return;
            racePauseQuick(1);
        }
    }
    if (mode != 7 && mode != 8)
        return;
    text[0] = 0;
    for (i = 0; i < 7; i++)
        if (inpFired(k, INPK_MSG1 + i))
            break;
    if (i < 7 && cfgGetStr("ChatMessages", msgKey[i], text, sizeof(text)) && text[0]) {
        const char *name = gmRaceNetShownName(0);
        logMsg("NET chat: the prepared message %i (key %i): \"%s\"", i + 1, i + 1, text);
        chatSend(0, (int)strlen(name) + 1, (int)chatColourOf(gmRaceNetGetColour(0)), "%s>%s", name, text);
    }
}

/* rebuild only, a test aid (default off): RCCARSRE_HOTKEYTEST=<frame>:<dik>[:<text>][;<frame>:<dik>[:<text>]...]
 * - in the race screen's frame <frame> (its GMP_TIMER since the race screen came) the key's window messages go
 * through the window procedure (WM_KEYDOWN with its scan code, WM_KEYUP two frames later; the entry the real key
 * takes), e.g. 2 = the key 1, 0xc5 Pause, 0x39 Space, 0x41 F7 (hexadecimal with 0x). With a text and one of the keys
 * 1 .. 7 (DIK 2 .. 8) the prepared message ChatMessages/Message<n> is set to it first (this session's
 * configuration, as the Options page "Chat messages" sets it). Nothing reaches other windows or the system. */
static void hotKeyTest(int frame)
{
    static int inited, n, at[8], dik[8], up[8];
    static char text[8][0x20];
    int i;
    if (!inited) {
        const char *e = getenv("RCCARSRE_HOTKEYTEST");
        inited = 1;
        while (e && *e && n < 8) {
            char *end;
            at[n] = (int)strtol(e, &end, 0);
            if (*end != ':')
                break;
            dik[n] = (int)strtol(end + 1, &end, 0) & 0xff;
            text[n][0] = 0;
            if (*end == ':') {
                const char *s = end + 1, *semi = strchr(s, ';');
                int len = semi ? (int)(semi - s) : (int)strlen(s);
                if (len > (int)sizeof(text[n]) - 1)
                    len = (int)sizeof(text[n]) - 1;
                memcpy(text[n], s, (size_t)len);
                text[n][len] = 0;
                end = (char *)(semi ? semi : s + strlen(s));
            }
            logMsg("RCCARSRE_HOTKEYTEST: DIK 0x%02x in race screen frame %i%s%s", dik[n], at[n],
                   text[n][0] ? ", the prepared message " : "", text[n]);
            n++;
            if (*end != ';')
                break;
            e = end + 1;
        }
    }
    for (i = 0; i < n; i++) {
        unsigned vk = dik[i] == 0xc5 ? VK_PAUSE : platScanToVk((unsigned)dik[i]);
        LPARAM lp = 1 | ((LPARAM)(dik[i] & 0x7f) << 16) | (dik[i] & 0x80 ? (LPARAM)1 << 24 : 0);
        if (!g_hWnd)
            return;
        if (frame == at[i]) {
            if (text[i][0] && dik[i] >= 2 && dik[i] <= 8) {
                char key[0x10];
                _snprintf(key, sizeof(key) - 1, "Message%i", dik[i] - 1);
                key[sizeof(key) - 1] = 0;
                cfgSetStr("ChatMessages", key, text[i]);
            }
            logMsg("RCCARSRE_HOTKEYTEST: WM_KEYDOWN of DIK 0x%02x (race screen frame %i)", dik[i], frame);
            platSendToGame(WM_KEYDOWN, vk, lp);
            up[i] = 1;
        } else if (up[i] && frame == at[i] + 2) {
            platSendToGame(WM_KEYUP, vk, lp | 0xc0000000);
            up[i] = 0;
        }
    }
}

/* @ 0x4c8aa0  the race screen (pushed by gmMapEvent 7 with flags 2; the group is the user data) */
int raceScreenProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    static int s_frame;                         /* (test aid RCCARSRE_HOTKEYTEST) */
    switch (msg) {
    case 0x6f:                                  /* 0x4c8d71: the race's hot keys (then 0x48eae0: 0x8c below) */
        raceHotKeys();
        break;
    case 0x8c:                                  /* the frame's actions */
        if (gmpFindAddress(GMP_FOURCC('&', 'S', 'T', 'A'), 0))
            break;
        if (!inpFired((const INPUTMAP *)param, INP_ESC)) {
            if ((g_gameFlags & 0x200) && inpFired((const INPUTMAP *)param, INP_ENTER)) {
                char next[0x40] = "";           /* 0x4c9285: the demo race's Enter loads the next demo (the level
                                                 * script's Set "NextDemoRace") with its DemoEntry script */
                cfgGetStr(NULL, "NextDemoRace", next, sizeof(next));
                if (next[0]) {
                    gmLoadMap(next, "DemoEntry");
                    return 0;
                }
            }
            break;
        }
        if (netChatTyping())                    /* (modern: Esc closes the chat input line, netadmin.c) */
            return 0;
        if (luaFxInputCaptured())               /* (modern Lua rc.input.capture: the script takes Esc) */
            return 0;
        if (((const INPUTMAP *)param)->act[INP_ESC].flags & INPA_PAD_B_ONLY)
            break;                              /* (modern) the pad's B / Circle brakes in the race; Start pauses */
        if (g_gameFlags & 0x200) {              /* the demo race ends */
            gmUnload(2);
            return 0;
        }
        if (raceScriptRunning())                /* 0x149a708 & 1: not while a race script runs (the countdown) */
            return 0;
        racePauseOpen();                        /* the quick pause ends (0x4caa60(0)), else 0x83 {1, 2} and the
                                                 * pause menu 0x43fa50(0x4de690, 0x4c73d0, 4, -1) */
        break;
    case GMP_TIMER:                             /* 0x4c90f9: the quick pause's sign */
        hotKeyTest(s_frame++);
        racePauseSign();
        if (gmpGetTopScreen() == g && !netChatTyping()) {
            /* (modern, 2026-12-07, players: Esc dead in the race after a restart / the chat: the frame's keys go to
             * focus slot 0's owner only (gminput.c 0x491bf0); with nobody there, or an address outside the race
             * screen (a closed page's), the race on top takes it again) */
            GMPADDR *f = gmpGetFocus(0);
            static int s_healed;
            if ((!f || (f != g->addr && gmpGetGroup(f) != g)) && gmpSetFocus(g->addr, 0, NULL) && s_healed < 20)
                logMsg("race screen: focus slot 0 was %s, the race screen took it (Esc works again; %i)",
                       f ? "another screen's" : "empty", ++s_healed);
        }
        if (gsGetMode() == 7 || gsGetMode() == 8)
            netChatFrame(g);                    /* (modern: the in-race chat input, netadmin.c) */
        break;
    case GMP_SYSTEM_RESUME:                     /* 0x4c915b: back from a system stop with the race on top */
        if (gmpGetTopScreen() == g)
            racePauseQuick(1);
        break;
    case 0x27d:                                 /* the textures again after the pause menu: the quick pause (the
                                                 * network modes 7 / 8 do not pause) */
        if (gsGetMode() != 7 && gsGetMode() != 8)
            racePauseQuick(1);
        break;
    case GMP_INIT_DIALOG:                       /* the map's track ready, the race on (0x83 {0, 3}); the scene
                                                 * '&SCN' into the group and shown (it draws the views); the race
                                                 * widgets (cockpits, map racers, chat) and their layout (0x4ca8d0)
                                                 * come with the race */
        musicPlay(1, 0, soundStyle());
        s_frame = 0;
        if (g_sceneAddr) {
            gmpGroupAdd(g, g_sceneAddr);
            gmpShowAddress(g_sceneAddr, 1);
        }
        {
            int on[2] = {0, 3};
            gmpBroadcastMsg(0x83, on, 0);
        }
        if (g_cockpit) {                        /* (0x4ca8d0: the race widgets into the group; the cockpit only) */
            gmpGroupAdd(g, g_cockpit);
            gmpShowAddress(g_cockpit, 1);
        }
        if (g_dials) {                          /* the gauges '&CCK' 0x2715 */
            gmpGroupAdd(g, g_dials);
            gmpShowAddress(g_dials, 1);
        }
        if (g_mapRacer) {                       /* the map '&MPR' 0x2716 */
            gmpGroupAdd(g, g_mapRacer);
            gmpShowAddress(g_mapRacer, 1);
        }
        if (g_mapRacer2) {                      /* the split screen's second map '&MPR' 0x2717 (drawn in the
                                                 * modes 9 / 10 only) */
            gmpGroupAdd(g, g_mapRacer2);
            gmpShowAddress(g_mapRacer2, 1);
        }
        if (g_chatRace) {                       /* the chat '&CHA' 0x2719; interim for the race reset broadcast
                                                 * 0x27e (not rebuilt): the widget alone gets it, so the last
                                                 * race's lines are gone */
            gmpGroupAdd(g, g_chatRace);
            gmpShowAddress(g_chatRace, 1);
            gmpSendMsg(g_chatRace, 0x27e, NULL, NULL);
        }
        racersStart();                         /* the cars' frames run; the entry script gives the start */
        if (gsGetMode() == 7 || gsGetMode() == 8) {     /* 0x4c8aa0: "Race again" / "Back" of the network */
            gmNetRegister(0xf, 0x3ff, self);
            gmNetRegister(0x12, 0x403, self);
        }
        if (!g_devMode) {
            cfgSetInt(NULL, "REND_UseBkColor", 1);
            cfgSetInt(NULL, "REND_BkColor", (int)0xff4f4f4fu);
        }
        break;
    case GMP_TERM_DIALOG:
        if (!g_devMode) {
            cfgSetInt(NULL, "REND_UseBkColor", 1);
            cfgSetInt(NULL, "REND_BkColor", 0);
        }
        if (gsGetMode() == 7 || gsGetMode() == 8)
            gmNetUnregister(self);
        netChatEnd();
        break;
    case 0x3ff:                                 /* net id 0xf ("Race again", timed): after its delay every screen
                                                 * over the race goes and the race reset 0x27e is broadcast */
    case 0x403:                                 /* net id 0x12 ("Back", timed): after its delay the flags are reset
                                                 * (0x4a7750) and the level unloads to the lobby (0x48c5e0(3)) */
        if (param) {
            unsigned ms = 0;
            const GMNETMSG *m = (const GMNETMSG *)param;
            if (m->data && m->size >= 4)
                memcpy(&ms, m->data, 4);
            gmpSetTimer(self, msg, (float)ms * 0.001f, NULL, 0, self, 1);
            if (gsGetMode() == 8 && gmpGetTopScreen() == g)
                gmrMessageBox(g, 0xa47e, 0x274e, 0, 0x274e);
            logMsg("Network: %s in %u ms", msg == 0x3ff ? "race again" : "back to the lobby", ms);
            break;
        }
        {
            GMPGROUP *top;
            while ((top = gmpGetTopScreen()) != NULL && top != g)
                gmpPopScreen(top, 1, 1, 1);
        }
        if (msg == 0x3ff) {
            gmpBroadcastMsg(0x27e, NULL, 0x20);
            break;
        }
        gmRaceNetResetFlags();
        if (g_gameFlags & 0x20)
            gmUnload(3);
        return 0;
    case 0x3ed:                                 /* a player left: the line 0xaf00 (the host announces it) */
        if (!param || gsGetMode() != 7)
            break;
        {
            struct {
                char text[0x3c];
                int split, color1, color2, prio;
            } line;
            memset(&line, 0, sizeof(line));
            line.color1 = line.color2 = -1;
            _snprintf(line.text, sizeof(line.text) - 1, (const char *)crsConvertPtr(0xaf00),
                      ((const NETREC *)param)->name);
            gmNetSend0(NET_TO_ALL, 6, &line, sizeof(line), 0);
        }
        break;
    case 0x3eb: {                               /* the session is lost: every screen over the race goes, the box */
        const int *reason = (const int *)param;
        unsigned text = reason && *reason == 2 ? 0xaf03 : reason && *reason == 3 ? 0xaf01 : 0xaf02;
        GMPGROUP *top;
        while ((top = gmpGetTopScreen()) != NULL && top != g)
            gmpPopScreen(top, 1, 1, 1);
        gmrMessageBox(g, netAdminLostText(text), 0x274e, 0, 0x274e);
        break;
    }
    case 0x266:                                 /* the box closed: the network game ends, back to the menus */
        if (param && *(const int *)param == 0x274e && (gsGetMode() == 7 || gsGetMode() == 8)) {
            gmRaceNetLocalEnd(plrGetCurrent());
            if (gsGetMode() == 7)
                gmRaceNetSaveSession();
            gmNetEnd();
            gmUnload(2);
        }
        break;
    case GMP_SCREEN_CLOSE:                      /* stays when the screens close */
        return 0;
    case 0x8b:                                  /* the race's mouse */
        gmsiSetMode(2);
        return 0;
    }
    return gmrEngineDialogProc(msg, from, param, g, self);
}
