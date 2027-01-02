/* The rebuild's developer mode (modern, not in the original; the user's wish, 2026-11-15). See include\devmode.h
 * and README "Developer mode".
 *
 * The original's -dev (gmcParseCmdLine 0x488320: "-dev" found by 0x405290 -> 0x147d544 = 1, "-dev mode on") is kept
 * as it is (g_devMode, set in gminit.c): no intro (0x4a26b0 event 0xf), no loading screens (0x4dfc10), no menu music,
 * no main menu demo timer (0x4c9610), Esc closes the main menu (0x8c), F11 quits (0x48c16b), Config.gm FixedTime /
 * VIDEO_FrontBuf, debug.gm (_GM_INIT_DEBUG_GM), the player "Player" for a map without a chosen profile (0x4a5514),
 * and the engine's console commands registered by 0x47a660 ("constr", "stat", "C1", "burst", "road", "dt0" .. "dtx";
 * their console, the GLEX "Console" opcode and the debug variables of 0x47b0a0 are not rebuilt). The original's -dev
 * does not show the main menu (the engine console takes the screen, 0x4a26b0 event 0x12); since that console is not
 * rebuilt, the rebuild's -dev shows the main menu all the same, and -dev -nomenu is the original's startup.
 *
 * Added by the rebuild, only with -dev (g_dev):
 *  - a console window "RcCarsRe console" (AllocConsole): every log line as it is written, coloured (errors red,
 *    warnings yellow, traces grey), written by a worker thread from a buffer so logging never waits for the console;
 *    typed lines are read by another worker thread into a queue that the main thread runs between frames
 *    (devFrameBegin). Closing the console window quits the game (the log is flushed first).
 *  - the log file buffered (1 MB) and flushed once a frame, at the exit and in the crash filter (logClose);
 *    -logs: the highest log level everywhere (every logLevel(n) line), to the file and the console.
 *  - the missing-file overlay: a logErr line, or a line saying a file was not found / a placeholder was used, is shown
 *    in red at the top left of the screen for 6 s (stacked, fading) and listed by `missing`.
 *  - Saves\Dev: the session's save folder, a copy of Saves made at the start (saves.c), so cheats never reach the
 *    real profiles (-devkeep keeps the last copy instead of a fresh one).
 *  - the switches -tracks <track> and -test model <name>, and the console commands (`help`).
 * Test aid (default off): RCCARSRE_DEVCMDS="cmd;cmd;..." queues console commands at the start (`wait <s>` pauses the
 * queue that many seconds of wall time), for runs without key or mouse input. */
#define COBJMACROS
#include <windows.h>
#ifdef _WIN32
#include <wincodec.h>
#else
/* (Linux) the screenshots' PNG through stb_image_write (third_party\stb_headers, public domain / MIT) */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#endif
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gmnet.h"
#include "plat.h"
#include "gm.h"
#include "gmp.h"
#include "modern.h"
#include "modtracks.h"
#include "devmode.h"
#include "font.h"
#include "gamefont.h"
#include "rhw.h"
#include "rend.h"
#include "gmview.h"
#include "gmload.h"
#include "gmrdlg.h"
#include "players.h"
#include "gameinfo.h"
#include "racers.h"
#include "racelogic.h"
#include "carphys.h"
#include "carsfx.h"
#include "collide.h"
#include "collreg.h"
#include "r3d_camera.h"
#include "r3dscene.h"
#include "d3d8emu.h"
#include "padcam.h"
#include "gamepad.h"
#include "gminput.h"
#include "music.h"
#include "sndmix.h"
#include "modreload.h"
#include "race.h"
#include "luamod.h"
#include "menutest.h"

int g_dev;

static int s_logs, s_logsAlone, s_noMenu, s_keepSaves;
static char s_argTrack[64], s_argModel[64];

/* ---- the switches ---- */

/* the next whitespace-separated token of *p (quotes group), into out; 0 at the end */
static int nextToken(const char **p, char *out, int size)
{
    const char *s = *p;
    int n = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return 0;
    if (*s == '"') {
        s++;
        while (*s && *s != '"') {
            if (n < size - 1)
                out[n++] = *s;
            s++;
        }
        if (*s == '"')
            s++;
    } else {
        while (*s && *s != ' ' && *s != '\t') {
            if (n < size - 1)
                out[n++] = *s;
            s++;
        }
    }
    out[n] = 0;
    *p = s;
    return 1;
}

void devParseCmdLine(const char *cmd)
{
    const char *p = cmd;
    char t[128];
    int dev = 0, logs = 0;
    while (p && nextToken(&p, t, sizeof(t))) {
        if (!_stricmp(t, "-dev"))
            dev = 1;
        else if (!_stricmp(t, "-logs"))
            logs = 1;
        else if (!_stricmp(t, "-nomenu"))
            s_noMenu = 1;
        else if (!_stricmp(t, "-devkeep"))
            s_keepSaves = 1;
        else if ((!_stricmp(t, "-tracks") || !_stricmp(t, "-track")) && nextToken(&p, t, sizeof(t)))
            lstrcpynA(s_argTrack, t, sizeof(s_argTrack));
        else if (!_stricmp(t, "-test")) {
            const char *q = p;
            if (nextToken(&q, t, sizeof(t)) && !_stricmp(t, "model") && nextToken(&q, t, sizeof(t))) {
                lstrcpynA(s_argModel, t, sizeof(s_argModel));
                p = q;
            }
        }
    }
    if (!dev) {
        if (logs || s_noMenu || s_argTrack[0] || s_argModel[0])
            logMsg("developer switches without -dev are ignored (-logs, -nomenu, -tracks, -test need -dev)");
        s_argTrack[0] = s_argModel[0] = 0;
        return;
    }
    g_dev = 1;
    s_logs = logs;
    logMsg("-dev: the developer mode (console window, overlay, commands)%s%s%s%s", logs ? ", -logs" : "",
           s_noMenu ? ", -nomenu" : "", s_argTrack[0] ? ", -tracks " : "", s_argTrack);
    if (s_argModel[0])
        logMsg("-dev: -test model %s", s_argModel);
    (void)s_logsAlone;
}

int devNoMenu(void)
{
    return g_dev && s_noMenu;
}

int devKeepSaves(void)
{
    return s_keepSaves;
}

int devLogBuffered(void)
{
    return g_dev;
}

/* ---- the console window ---- */

#define OUTBUF (1 << 20)
#define CMDQ 64
#define CMDLEN 256

enum { COL_NORMAL = 7, COL_TRACE = 8, COL_ERR = 12, COL_WARN = 14, COL_CMD = 11, COL_INFO = 10 };

static void *s_cs;                  /* (platMutex: a CRITICAL_SECTION on Windows) */
static HANDLE s_conOut, s_conIn, s_outEvent, s_outThread, s_inThread;
static char *s_out, *s_outSwap;
static size_t s_outLen;
static int s_outDropped;
static char s_cmdq[CMDQ][CMDLEN];
static int s_cmdHead, s_cmdTail;
static volatile LONG s_quitting;

static void outAppend(int color, const char *text)
{
    size_t n = strlen(text);
    if (!s_out)
        return;
    platMutexLock(s_cs);
    if (s_outLen + n + 3 >= OUTBUF)
        s_outDropped++;
    else {
        s_out[s_outLen++] = (char)(color + 1);
        memcpy(s_out + s_outLen, text, n);
        s_outLen += n;
        s_out[s_outLen++] = '\n';
    }
    platMutexUnlock(s_cs);
#ifdef _WIN32
    SetEvent(s_outEvent);
#endif
}

#ifndef _WIN32
/* (Linux) the console is the terminal the game was started from: the lines on stdout (errors red, warnings yellow
 * by ANSI colours), the commands from stdin; both on threads of their own as on Windows */
static unsigned outThreadPx(void *p)
{
    (void)p;
    for (;;) {
        size_t n, i, start;
        int dropped;
        char *buf;
        platSleep(50);
        platMutexLock(s_cs);
        buf = s_out, s_out = s_outSwap, s_outSwap = buf;
        n = s_outLen, s_outLen = 0;
        dropped = s_outDropped, s_outDropped = 0;
        platMutexUnlock(s_cs);
        for (i = 0; i < n;) {
            int col = buf[i++] - 1;
            start = i;
            while (i < n && buf[i] != '\n')
                i++;
            fputs(col == COL_ERR ? "\x1b[91m" : col == COL_WARN ? "\x1b[93m" : "", stdout);
            fwrite(buf + start, 1, i - start, stdout);
            fputs(col == COL_ERR || col == COL_WARN ? "\x1b[0m\n" : "\n", stdout);
            i++;
        }
        if (dropped)
            printf("\x1b[93m(console: %i line(s) dropped, see game_dbg.log)\x1b[0m\n", dropped);
        if (n || dropped)
            fflush(stdout);
    }
    return 0;
}

static void cmdPush(const char *line);

static unsigned inThreadPx(void *p)
{
    char line[CMDLEN];
    (void)p;
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0])
            cmdPush(line);
    }
    return 0;                       /* (stdin closed: no more commands) */
}
#else
/* the console's colours (the user, 2026-11-15): only the error lines red and the warning lines yellow; every other
 * line in the console's own attribute, which is put back right after each coloured line */
static DWORD WINAPI outThread(LPVOID p)
{
    CONSOLE_SCREEN_BUFFER_INFO ci;
    WORD def = COL_NORMAL;
    (void)p;
    if (GetConsoleScreenBufferInfo(s_conOut, &ci))
        def = ci.wAttributes;
    for (;;) {
        size_t n, i, start;
        int dropped;
        char *buf;
        WaitForSingleObject(s_outEvent, 200);
        platMutexLock(s_cs);
        buf = s_out, s_out = s_outSwap, s_outSwap = buf;
        n = s_outLen, s_outLen = 0;
        dropped = s_outDropped, s_outDropped = 0;
        platMutexUnlock(s_cs);
        for (i = 0; i < n;) {
            int col = buf[i++] - 1;
            DWORD w;
            start = i;
            while (i < n && buf[i] != '\n')
                i++;
            if (col == COL_ERR)
                SetConsoleTextAttribute(s_conOut, FOREGROUND_RED | FOREGROUND_INTENSITY);
            else if (col == COL_WARN)
                SetConsoleTextAttribute(s_conOut, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY);
            WriteConsoleA(s_conOut, buf + start, (DWORD)(i - start + 1), &w, NULL);
            if (col == COL_ERR || col == COL_WARN)
                SetConsoleTextAttribute(s_conOut, def);
            i++;
        }
        if (dropped) {
            DWORD w;
            char msg[96];
            int len = _snprintf(msg, sizeof(msg) - 1, "(console: %i line(s) dropped, see game_dbg.log)\n", dropped);
            SetConsoleTextAttribute(s_conOut, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY);
            WriteConsoleA(s_conOut, msg, (DWORD)(len > 0 ? len : 0), &w, NULL);
            SetConsoleTextAttribute(s_conOut, def);
        }
    }
}
#endif

static void cmdPush(const char *line)
{
    int next;
    platMutexLock(s_cs);
    next = (s_cmdTail + 1) % CMDQ;
    if (next != s_cmdHead) {
        lstrcpynA(s_cmdq[s_cmdTail], line, CMDLEN);
        s_cmdTail = next;
    }
    platMutexUnlock(s_cs);
}

static int cmdPop(char *out)
{
    int ok = 0;
    platMutexLock(s_cs);
    if (s_cmdHead != s_cmdTail) {
        lstrcpynA(out, s_cmdq[s_cmdHead], CMDLEN);
        s_cmdHead = (s_cmdHead + 1) % CMDQ;
        ok = 1;
    }
    platMutexUnlock(s_cs);
    return ok;
}

#ifdef _WIN32
static DWORD WINAPI inThread(LPVOID p)
{
    char line[CMDLEN];
    (void)p;
    for (;;) {
        DWORD n = 0;
        if (!ReadConsoleA(s_conIn, line, sizeof(line) - 1, &n, NULL)) {
            Sleep(100);
            continue;
        }
        line[n] = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (line[0])
            cmdPush(line);
    }
}

static BOOL WINAPI ctrlHandler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        outAppend(COL_WARN, "(Ctrl+C is ignored; type `quit` to leave the game)");
        return TRUE;
    }
    /* the console window is being closed: the game quits (the system ends the process after a few seconds) */
    InterlockedExchange(&s_quitting, 1);
    padResetAll("the console is closed");   /* (the gamepads handed back before the system ends the process) */
    logFlush();
    if (g_hWnd)
        PostMessageA(g_hWnd, WM_CLOSE, 0, 0);
    Sleep(3000);
    logFlush();
    return TRUE;
}
#endif

void devConsolePrint(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    if (!g_dev)
        return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    outAppend(COL_INFO, buf);
}

/* ---- the overlay and the missing list ---- */

#define OVL_MAX 8
#define OVL_TIME 6.0f
#define MISS_MAX 256

typedef struct OVLLINE {
    char text[160];
    unsigned color;
    float left;
    int count;
} OVLLINE;

static OVLLINE s_ovl[OVL_MAX];
static char s_miss[MISS_MAX][160];
static int s_nMiss;

static int ciFind(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

static int isMissingLine(const char *t)
{
    return ciFind(t, "not found") || ciFind(t, "placeholder") || ciFind(t, "can't find") ||
           ciFind(t, "can't be found") || ciFind(t, "can't read") || ciFind(t, "can't open") ||
           ciFind(t, "missing");
}

void devOverlayAdd(unsigned color, const char *text)
{
    int i, slot = -1;
    if (!g_dev)
        return;
    platMutexLock(s_cs);
    for (i = 0; i < OVL_MAX; i++)
        if (s_ovl[i].left > 0.0f && !strncmp(s_ovl[i].text, text, sizeof(s_ovl[i].text) - 1)) {
            s_ovl[i].left = OVL_TIME;           /* the same line again: its time restarts, counted */
            s_ovl[i].count++;
            platMutexUnlock(s_cs);
            return;
        }
    for (i = 0; i < OVL_MAX; i++)
        if (s_ovl[i].left <= 0.0f) {
            slot = i;
            break;
        }
    if (slot < 0) {                             /* full: the oldest goes */
        memmove(&s_ovl[0], &s_ovl[1], sizeof(OVLLINE) * (OVL_MAX - 1));
        slot = OVL_MAX - 1;
    }
    lstrcpynA(s_ovl[slot].text, text, sizeof(s_ovl[slot].text));
    s_ovl[slot].color = color;
    s_ovl[slot].left = OVL_TIME;
    s_ovl[slot].count = 1;
    platMutexUnlock(s_cs);
}

static void missAdd(const char *text)
{
    int i;
    platMutexLock(s_cs);
    for (i = 0; i < s_nMiss; i++)
        if (!strncmp(s_miss[i], text, sizeof(s_miss[i]) - 1))
            break;
    if (i == s_nMiss && s_nMiss < MISS_MAX)
        lstrcpynA(s_miss[s_nMiss++], text, sizeof(s_miss[0]));
    platMutexUnlock(s_cs);
}

void devLogLine(int kind, unsigned level, const char *text)
{
    char line[1100];
    int col, missing;
    size_t n;
    if (!g_dev || !s_out)
        return;
    lstrcpynA(line, text, sizeof(line));
    n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        line[--n] = 0;
    missing = isMissingLine(line) && level <= 5;
    if (kind == DEVLOG_ERR)
        col = COL_ERR;
    else if (kind == DEVLOG_WARN || ciFind(line, "warning"))
        col = COL_WARN;
    else if (missing)
        col = COL_WARN;                 /* (a missing file is a warning: yellow; the overlay keeps it red) */
    else if (kind == DEVLOG_TRACE || level >= 8)
        col = COL_TRACE;
    else
        col = COL_NORMAL;
    outAppend(col, line);
    if (kind == DEVLOG_ERR || missing)
        devOverlayAdd(0xffff4040u, line);
    if (missing)
        missAdd(line);
}

static void overlayDraw(float dt)
{
    const FONT *f = g_fontSmash20 && fontReady(g_fontSmash20) ? g_fontSmash20 : g_sysFont;
    float y = 8.0f, h;
    int i;
    if (!f || !fontReady(f))
        return;
    h = (float)fontLineHeight(f);    /* (already at the UI scale) */
    if (h < 12.0f)
        h = 12.0f;
    platMutexLock(s_cs);
    for (i = 0; i < OVL_MAX; i++) {
        OVLLINE *o = &s_ovl[i];
        char text[200];
        float r[4], a;
        if (o->left <= 0.0f)
            continue;
        a = o->left < 1.0f ? o->left : 1.0f;
        if (o->count > 1)
            _snprintf(text, sizeof(text) - 1, "%s  (x%i)", o->text, o->count);
        else
            lstrcpynA(text, o->text, sizeof(text));
        text[sizeof(text) - 1] = 0;
        r[0] = 10.0f, r[1] = y, r[2] = (float)g_screenW * 0.9f, r[3] = y + h;
        fontDrawTextF(f, text, r, FONT_PROP | FONT_ELLIPSIS, ((unsigned)(a * 255.0f) << 24) | (o->color & 0xffffff));
        y += h;
        o->left -= dt;
    }
    platMutexUnlock(s_cs);
}

/* ---- the start ---- */

static void queueList(const char *list)
{
    char line[CMDLEN];
    while (list && *list) {
        int n = 0;
        while (*list == ';' || *list == ' ')
            list++;
        while (*list && *list != ';' && n < CMDLEN - 1)
            line[n++] = *list++;
        line[n] = 0;
        while (n && line[n - 1] == ' ')
            line[--n] = 0;
        if (line[0])
            cmdPush(line);
    }
}

static int s_pendingTrack = -1, s_pendingCar = -1;
static char s_pendingModel[64];
static float s_startWait = 1.0f;
static int resolveTrack(const char *name);

void devInit(void)
{
    char env[2048];
#ifdef _WIN32
    DWORD id;
#endif
    if (!g_dev)
        return;
    s_cs = platMutexCreate();
    s_out = (char *)malloc(OUTBUF);
    s_outSwap = (char *)malloc(OUTBUF);
#ifndef _WIN32
    s_outThread = platThreadCreate(outThreadPx, NULL);  /* (Linux: the terminal; never joined, as on Windows) */
    s_inThread = platThreadCreate(inThreadPx, NULL);
    if (0) {
#else
    s_outEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (AllocConsole()) {
        SetConsoleTitleA("RcCarsRe console");
        s_conOut = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, 0, NULL);
        s_conIn = CreateFileA("CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, 0, NULL);
        SetConsoleCtrlHandler(ctrlHandler, TRUE);
        {
            COORD c = {160, 9000};
            SetConsoleScreenBufferSize(s_conOut, c);
        }
        s_outThread = CreateThread(NULL, 0, outThread, NULL, 0, &id);
        s_inThread = CreateThread(NULL, 0, inThread, NULL, 0, &id);
#endif
    } else {
        free(s_out);
        free(s_outSwap);
        s_out = s_outSwap = NULL;
        logErr("-dev: no console window (AllocConsole failed, error %lu)", (unsigned long)platLastError());
    }
    logSetBuffered();
    outAppend(COL_INFO, "RcCarsRe developer console. Type `help` for the commands.");
    if (s_logs) {
        g_logLevel = 1000;
        logMsg("-logs: full logging (every level) to game_dbg.log and this console");
    }
    if (platGetEnv("RCCARSRE_DEVCMDS", env, sizeof(env)) && env[0]) {
        logMsg("RCCARSRE_DEVCMDS: %s", env);
        queueList(env);
    }
    if (s_argModel[0])
        lstrcpynA(s_pendingModel, s_argModel, sizeof(s_pendingModel));
}

void devAfterConfig(void)
{
    if (g_dev && s_logs)
        g_logLevel = 1000;
}

void devTerm(void)
{
    if (!g_dev)
        return;
    devViewerClose();
    logFlush();
    if (s_out)
        platSleep(50);              /* (the console's last lines) */
}

/* ---- the commands ---- */

static float s_timeScale = 1.0f;
static int s_wire, s_showColl, s_noclip, s_freecam, s_vNoted;
static double s_waitUntil;

static double nowSec(void);
/* the clock of `wait`: the wall's; with the capture sink (RCCARSRE_SNDCAP) the captured sound's own, so that two runs do
 * the same at the same sample */
static double waitClock(void)
{
    return sndCapOn() ? sndCapClock() * 0.001 : nowSec();
}
static char s_shotPath[MAX_PATH];
static float s_ncYaw, s_ncPitch;
static float s_fcPos[3], s_fcYaw, s_fcPitch;
static LARGE_INTEGER s_qpcFreq, s_fcLast;

static double nowSec(void)
{
    LARGE_INTEGER q;
    if (!s_qpcFreq.QuadPart)
        s_qpcFreq.QuadPart = platCounterFreq();
    q.QuadPart = platCounter();
    return (double)q.QuadPart / (double)s_qpcFreq.QuadPart;
}

static int inRace(void)
{
    return (g_gameFlags & 0x20) && racersPlayerCar(0) != NULL;
}

static int levelBusy(void)
{
    return gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0) || gmpFindAddress(GMP_FOURCC('G', 'U', 'N', 'L'), 0);
}

/* a track by its level name (beach_1, Beach1), its display name (Surf) or its number 1 .. 10; -1: none */
static int resolveTrack(const char *name)
{
    char level[0x40], shown[0x40];
    int i;
    if (!name || !name[0])
        return -1;
    if (name[0] >= '0' && name[0] <= '9') {
        i = atoi(name);
        return i >= 1 && i <= 10 ? i - 1 : -1;
    }
    for (i = 0; i < 10; i++) {
        char a[0x40], b[0x40];
        int k, n;
        trackInfo(i, shown, level, NULL, NULL, NULL);
        if (!_stricmp(name, level) || !_stricmp(name, shown))
            return i;
        for (k = n = 0; level[k]; k++)          /* without the underscore: beach1 */
            if (level[k] != '_')
                a[n++] = level[k];
        a[n] = 0;
        for (k = n = 0; name[k]; k++)
            if (name[k] != '_')
                b[n++] = name[k];
        b[n] = 0;
        if (!_stricmp(a, b))
            return i;
    }
    return modTrackFind(name);          /* (2026-12-10: a mod's added track by its id, 10 ..) */
}

static void listTracks(void)
{
    char level[0x40], shown[0x40];
    int i;
    for (i = 0; i < 10; i++) {
        trackInfo(i, shown, level, NULL, NULL, NULL);
        devConsolePrint("  %2i  %-10s %s", i + 1, level, shown);
    }
}

/* the live [Modern] keys of `set` / `get` (this session only: RcCarsRe.ini is not written) */
enum { K_INT, K_FLOAT, K_ENUM, K_UISCALE, K_FPS, K_VSYNC };
typedef struct DEVKEY {
    const char *name;
    int type;
    void *ptr;
    float lo, hi;
    const char *names;              /* K_ENUM: "a|b|c" for 0, 1, 2 */
} DEVKEY;

static const DEVKEY s_keys[] = {
    {"ShowFps", K_INT, &g_modern.showFps, 0, 1, NULL},
    {"ShowVersion", K_INT, &g_modern.showVersion, 0, 1, NULL},
    {"UiScale", K_UISCALE, &g_modern.uiScale, 0.5f, 8, NULL},
    {"HudScale", K_FLOAT, &g_modern.hudScale, 0.25f, 2, NULL},
    {"FpsLimit", K_FPS, &g_modern.fpsLimit, 0, 1000, NULL},
    {"VSync", K_VSYNC, &g_modern.vsync, -1, 1, NULL},
    {"Shadows", K_ENUM, &g_modern.shadows, 0, 2, "original|off|realtime"},
    {"ShadowSoft", K_FLOAT, &g_modern.shadowSoft, 0, 8, NULL},
    {"ShadowBias", K_FLOAT, &g_modern.shadowBias, 0, 100, NULL},
    {"ShadowAmbient", K_FLOAT, &g_modern.shadowAmbient, -1, 1, NULL},
    {"ShadowAzimuth", K_FLOAT, &g_modern.shadowAzimuth, -360, 360, NULL},
    {"ShadowElevation", K_FLOAT, &g_modern.shadowElevation, 0, 90, NULL},
    {"SSAO", K_INT, &g_modern.ssao, 0, 1, NULL},
    {"SsaoRadius", K_FLOAT, &g_modern.ssaoRadius, 0.05f, 2, NULL},
    {"SsaoStrength", K_FLOAT, &g_modern.ssaoStrength, 0, 2, NULL},
    {"Reflections", K_ENUM, &g_modern.reflections, 0, 2, "original|realtime|off"},
    {"WaterFx", K_INT, &g_modern.waterFx, 0, 1, NULL},
    {"PointLights", K_INT, &g_modern.pointLights, 0, 1, NULL},
    {"PointLightRange", K_FLOAT, &g_modern.pointLightRange, 0.5f, 20, NULL},
    {"PointLightGain", K_FLOAT, &g_modern.pointLightGain, 0, 8, NULL},
    {"PointLightFlicker", K_FLOAT, &g_modern.pointLightFlicker, 0, 1, NULL},
    {"LmTint", K_INT, &g_modern.lmTint, 0, 1, NULL},
    {"LmTintVertex", K_INT, &g_modern.lmTintVertex, 0, 1, NULL},
    {"CreatureShadows", K_INT, &g_modern.creatureShadows, 0, 1, NULL},
    {"SolidAnimals", K_INT, &g_modern.solidAnimals, 0, 1, NULL},
    {"EngineFollowsThrottle", K_INT, &g_modern.engineFollowsThrottle, 0, 1, NULL},
    {"CrocoCatch", K_INT, &g_modern.crocoCatch, 0, 1, NULL},
    {"KnightAI", K_INT, &g_modern.knightAI, 0, 1, NULL},
    {"HorPlus", K_INT, &g_modern.horPlus, 0, 1, NULL},
    {"GaugeFix", K_INT, &g_modern.gaugeFix, 0, 1, NULL},
    {"AlphaCutout", K_INT, &g_modern.alphaCutout, 0, 1, NULL},
    {"AdditiveFog", K_INT, &g_modern.additiveFog, 0, 1, NULL},
    {"AiExhaust", K_INT, &g_modern.aiExhaust, 0, 1, NULL},
    {"GhostAlpha", K_FLOAT, &g_modern.ghostAlpha, 0, 1, NULL},
    {"PauseFreeze", K_INT, &g_modern.pauseFreeze, 0, 1, NULL},
    {"Rumble", K_FLOAT, &g_modern.rumble, 0, 1, NULL},
    {"RumbleWater", K_FLOAT, &g_modern.rumbleWater, 0, 1, NULL},
    {"LightBar", K_ENUM, &g_modern.lightBar, 0, 2, "off|place|gps"},
    {"AdaptiveTriggers", K_INT, &g_modern.adaptiveTriggers, 0, 1, NULL},
    {"PadCamera", K_INT, &g_modern.padCamera, 0, 1, NULL},
    {"PadCameraSpeed", K_FLOAT, &g_modern.padCameraSpeed, 0.1f, 5, NULL},
    {"PadCameraInvertY", K_INT, &g_modern.padCameraInvertY, 0, 1, NULL},
    {"PadCameraReturn", K_FLOAT, &g_modern.padCameraReturn, 0, 5, NULL},
    {"PadCameraYaw", K_FLOAT, &g_modern.padCameraYaw, 30, 180, NULL},
    {"MouseCamera", K_INT, &g_modern.mouseCamera, 0, 1, NULL},
    {"SplitInput", K_ENUM, &g_modern.splitInput, 0, 2, "original|kbpad|padpad"},
    {"MouseCameraSensitivity", K_FLOAT, &g_modern.mouseCameraSens, 0.1f, 10, NULL},
    {"MouseCameraInvertY", K_INT, &g_modern.mouseCameraInvertY, 0, 1, NULL},
    {"MouseCameraReturnDelay", K_FLOAT, &g_modern.mouseCameraReturnDelay, 0, 10, NULL},
    {NULL, 0, NULL, 0, 0, NULL}};

static const DEVKEY *findKey(const char *name)
{
    int i;
    for (i = 0; s_keys[i].name; i++)
        if (!_stricmp(s_keys[i].name, name))
            return &s_keys[i];
    return NULL;
}

static void keyText(const DEVKEY *k, char *out, int size)
{
    switch (k->type) {
    case K_INT:
        _snprintf(out, size, "%i", *(int *)k->ptr);
        break;
    case K_FLOAT:
        _snprintf(out, size, "%g", (double)*(float *)k->ptr);
        break;
    case K_UISCALE:
        _snprintf(out, size, g_modern.uiScaleAuto ? "auto (%g)" : "%g", (double)g_modern.uiScale);
        break;
    case K_FPS:
        _snprintf(out, size, g_modern.fpsLimit == FPS_ORIGINAL ? "original" : g_modern.fpsLimit == 0 ? "off" : "%i",
                  g_modern.fpsLimit);
        break;
    case K_VSYNC:
        lstrcpynA(out, g_modern.vsync < 0 ? "game" : g_modern.vsync ? "on" : "off", size);
        break;
    case K_ENUM: {
        const char *s = k->names;
        int v = *(int *)k->ptr, i = 0, n = 0;
        while (*s && i < v) {
            if (*s++ == '|')
                i++;
        }
        while (s[n] && s[n] != '|' && n < size - 1)
            out[n] = s[n], n++;
        out[n] = 0;
        break;
    }
    }
    out[size - 1] = 0;
}

static int keySet(const DEVKEY *k, const char *v)
{
    float f = (float)atof(v);
    switch (k->type) {
    case K_INT:
        *(int *)k->ptr = (int)(f < k->lo ? k->lo : f > k->hi ? k->hi : f);
        if (!_stricmp(v, "on"))
            *(int *)k->ptr = 1;
        return 1;
    case K_FLOAT:
        *(float *)k->ptr = f < k->lo ? k->lo : f > k->hi ? k->hi : f;
        return 1;
    case K_UISCALE:
        if (!_stricmp(v, "auto")) {
            g_modern.uiScaleAuto = 1;
            modernUiScaleUpdate(g_screenW, g_screenH);
        } else {
            g_modern.uiScaleAuto = 0;
            g_modern.uiScale = f < k->lo ? k->lo : f > k->hi ? k->hi : f;
            fontHdRefresh(g_fontSmash20);   /* (the fonts read the factor live; their HdFont pages' K here) */
            fontHdRefresh(g_fontSmash26);
        }
        return 1;
    case K_FPS:
        g_modern.fpsLimit = !_stricmp(v, "original") ? FPS_ORIGINAL : !_stricmp(v, "off") ? 0 : (int)f;
        return 1;
    case K_VSYNC:
        g_modern.vsync = !_stricmp(v, "on") || !strcmp(v, "1") ? 1 : !_stricmp(v, "off") || !strcmp(v, "0") ? 0 : -1;
        return 1;
    case K_ENUM: {
        const char *s = k->names;
        int i = 0;
        size_t n = strlen(v);
        while (*s) {
            if (!_strnicmp(s, v, n) && (s[n] == '|' || !s[n])) {
                *(int *)k->ptr = i;
                return 1;
            }
            while (*s && *s != '|')
                s++;
            if (*s == '|')
                s++;
            i++;
        }
        if (v[0] >= '0' && v[0] <= '9' && f >= k->lo && f <= k->hi) {
            *(int *)k->ptr = (int)f;
            return 1;
        }
        return 0;
    }
    }
    return 0;
}

/* a PNG of the next presented frame (devPresent) into <exe dir>\Screenshots */
static void shotRequest(void)
{
    char dir[MAX_PATH], *slash;
    SYSTEMTIME t;
    platExePath(dir, MAX_PATH - 64);
    slash = strrchr(dir, '\\');
    if (slash)
        slash[1] = 0;
    lstrcatA(dir, "Screenshots");
    platMkdir(dir);
    platLocalTime((PLATTIME *)&t);
    _snprintf(s_shotPath, sizeof(s_shotPath) - 1, "%s\\RcCarsRe_%04u%02u%02u_%02u%02u%02u_%03u.png", dir, t.wYear,
              t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

/* (the mods' Lua rc.screenshot, luafx.c) a screenshot's file name made (arm 0: kept for devScreenshotArm, so the
 * frame rendered after it is the one saved - the swap at the next frame's start shows the frame drawn before) or
 * asked for at once (arm 1); its path */
static char s_shotNext[MAX_PATH];

const char *devScreenshot(int arm)
{
    shotRequest();
    if (!arm) {
        lstrcpynA(s_shotNext, s_shotPath, sizeof(s_shotNext));
        s_shotPath[0] = 0;
        return s_shotNext;
    }
    return s_shotPath;
}

void devScreenshotArm(void)
{
    if (s_shotNext[0]) {
        lstrcpynA(s_shotPath, s_shotNext, sizeof(s_shotPath));
        s_shotNext[0] = 0;
    }
}

#ifndef _WIN32
static void pngWrite(void *ctx, void *data, int size)
{
    fwrite(data, 1, (size_t)size, (FILE *)ctx);
}

static int savePng(const char *path, const unsigned char *bgra, int w, int h)
{
    unsigned char *rgba = (unsigned char *)malloc((size_t)w * h * 4);
    FILE *f;
    int ok = 0;
    size_t i;
    if (!rgba)
        return 0;
    for (i = 0; i < (size_t)w * h; i++) {       /* BGRA -> RGBA */
        rgba[4 * i] = bgra[4 * i + 2];
        rgba[4 * i + 1] = bgra[4 * i + 1];
        rgba[4 * i + 2] = bgra[4 * i];
        rgba[4 * i + 3] = bgra[4 * i + 3];
    }
    if ((f = platFopen(path, "wb")) != NULL) {
        ok = stbi_write_png_to_func(pngWrite, f, w, h, 4, rgba, w * 4) != 0;
        if (fclose(f))
            ok = 0;
    }
    free(rgba);
    return ok;
}
#else
static int savePng(const char *path, const unsigned char *bgra, int w, int h)
{
    IWICImagingFactory *fac = NULL;
    IWICStream *st = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *fr = NULL;
    WCHAR wpath[MAX_PATH];
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    HRESULT hr;
    int ok = 0;
    MultiByteToWideChar(CP_ACP, 0, path, -1, wpath, MAX_PATH);
    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&fac);
    if (SUCCEEDED(hr) && SUCCEEDED(hr = IWICImagingFactory_CreateStream(fac, &st)) &&
        SUCCEEDED(hr = IWICStream_InitializeFromFilename(st, wpath, GENERIC_WRITE)) &&
        SUCCEEDED(hr = IWICImagingFactory_CreateEncoder(fac, &GUID_ContainerFormatPng, NULL, &enc)) &&
        SUCCEEDED(hr = IWICBitmapEncoder_Initialize(enc, (IStream *)st, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(hr = IWICBitmapEncoder_CreateNewFrame(enc, &fr, NULL)) &&
        SUCCEEDED(hr = IWICBitmapFrameEncode_Initialize(fr, NULL)) &&
        SUCCEEDED(hr = IWICBitmapFrameEncode_SetSize(fr, (UINT)w, (UINT)h)) &&
        SUCCEEDED(hr = IWICBitmapFrameEncode_SetPixelFormat(fr, &fmt)) &&
        SUCCEEDED(hr = IWICBitmapFrameEncode_WritePixels(fr, (UINT)h, (UINT)w * 4, (UINT)w * h * 4,
                                                         (BYTE *)bgra)) &&
        SUCCEEDED(hr = IWICBitmapFrameEncode_Commit(fr)) && SUCCEEDED(hr = IWICBitmapEncoder_Commit(enc)))
        ok = 1;
    if (fr)
        IWICBitmapFrameEncode_Release(fr);
    if (enc)
        IWICBitmapEncoder_Release(enc);
    if (st)
        IWICStream_Release(st);
    if (fac)
        IWICImagingFactory_Release(fac);
    return ok;
}
#endif

void devPresent(void)
{
    unsigned char *px;
    int w = 0, h = 0;
    if (!s_shotPath[0])
        return;
    px = d8CopyBackBuffer(&w, &h);
    if (px && savePng(s_shotPath, px, w, h))
        logMsg("screenshot: %s (%i x %i, frame %i)", s_shotPath, w, h, d8FrameNo());
    else
        logErr("screenshot: %s could not be written", s_shotPath);
    free(px);
    s_shotPath[0] = 0;
}

static void noclipSet(int on)
{
    CARPHYS *c = racersPlayerPhys(0);
    if (on == s_noclip)
        return;
    if (on) {
        if (!c) {
            devConsolePrint("noclip: only in a race");
            return;
        }
        carPhysDevHeading(c, &s_ncYaw, &s_ncPitch);
        c->noHit = 1;
        s_noclip = 1;
        logMsg("noclip: on (no collisions, no gravity; checkpoints do not count while it is on)");
        devOverlayAdd(0xff40ff40u, "noclip on");
        return;
    }
    s_noclip = 0;
    if (c) {
        static const float down[3] = {0.0f, -1.0f, 0.0f};
        float m[16], pos[3];
        COLLHIT hit;
        int ground;
        c->noHit = 0;
        carPhysMatrix(c, m);
        pos[0] = m[12], pos[1] = m[13], pos[2] = m[14];
        carPhysDevPlace(c, pos, s_ncYaw, 0.0f);
        memset(&hit, 0, sizeof(hit));
        ground = g_scene && collRay(g_scene, pos, down, 3.0f, COLLQ_NO_INST, &hit);
        if (!ground || carPhysBodyTouch(c, 0.0f)) {
            carPhysResetByHand(c);
            logMsg("noclip: off, %s: the car is put back on the track", ground ? "inside something" : "in the air");
        } else
            logMsg("noclip: off, the car drops back to its physics where it is");
    }
    devOverlayAdd(0xff40ff40u, "noclip off");
}

int devNoclipOn(void)
{
    return g_dev && s_noclip;
}

int devMouseTaken(void)
{
    return g_dev && (s_noclip || s_freecam);
}

int devNoclipSkipCheckpoint(const RACECAR *car)
{
    return g_dev && s_noclip && car && car == racersPlayerCar(0);
}

/* the flight: Forw / Back along the heading, Left / Right and the mouse turn it, the mouse's y pitches it, Jump /
 * Space / the pad's RB up, Brake / Ctrl / LB down, Boost three times faster */
int devNoclipStep(CARPHYS *c, float dt)
{
    float m[16], pos[3], dir[3], fwd, up, speed, yr, pr;
    int dx, dy;
    unsigned pad;
    int fg;
    if (!g_dev || !s_noclip || c != racersPlayerPhys(0))
        return 0;
    if (dt <= 0.0f)
        return 1;
    fg = platIsForeground();
    pad = padButtonsHeld(0);
    if (mouseCamTake(&dx, &dy)) {
        float k = 0.15f * g_modern.mouseCameraSens;
        s_ncYaw += (float)dx * k;
        s_ncPitch -= (float)(g_modern.mouseCameraInvertY ? -dy : dy) * k;
    }
    s_ncYaw += ((c->ctrl[CTRL_RIGHT].flags & 1 ? 1.0f : 0.0f) - (c->ctrl[CTRL_LEFT].flags & 1 ? 1.0f : 0.0f)) * 90.0f * dt;
    s_ncPitch = s_ncPitch < -60.0f ? -60.0f : s_ncPitch > 60.0f ? 60.0f : s_ncPitch;
    fwd = (c->ctrl[CTRL_FORW].flags & 1 ? 1.0f : 0.0f) - (c->ctrl[CTRL_BACK].flags & 1 ? 1.0f : 0.0f);
    up = ((c->ctrl[CTRL_JUMP].flags & 1) || (fg && (platKeyDown(VK_SPACE))) || (pad & PADB_RB) ? 1.0f
                                                                                                             : 0.0f) -
         ((c->ctrl[CTRL_BRAKE].flags & 1) || (fg && (platKeyDown(VK_CONTROL))) || (pad & PADB_LB) ? 1.0f
                                                                                                               : 0.0f);
    speed = c->ctrl[CTRL_BOOST].flags & 1 ? 36.0f : 12.0f;
    yr = s_ncYaw * 0.017453292f, pr = s_ncPitch * 0.017453292f;
    dir[0] = sinf(yr) * cosf(pr), dir[1] = sinf(pr), dir[2] = cosf(yr) * cosf(pr);
    carPhysMatrix(c, m);
    pos[0] = m[12] + dir[0] * fwd * speed * dt;
    pos[1] = m[13] + dir[1] * fwd * speed * dt + up * speed * dt;
    pos[2] = m[14] + dir[2] * fwd * speed * dt;
    carPhysDevPlace(c, pos, s_ncYaw, s_ncPitch);
    c->noHit = 1;
    return 1;
}

static void freecamSet(int on)
{
    R3D_CAMERA *cam = viewCount() > 0 ? viewGet(0) : NULL;
    if (on == s_freecam)
        return;
    if (on) {
        float up[3], right[3], dir[3];
        if (!cam || !inRace()) {
            devConsolePrint("freecam: only in a race");
            return;
        }
        camGetBasis(cam, s_fcPos, up, right, dir);
        s_fcYaw = (float)(atan2(dir[0], dir[2]) * 57.29577951308232);
        s_fcPitch = (float)(asin(dir[1] < -1.0f ? -1.0f : dir[1] > 1.0f ? 1.0f : dir[1]) * 57.29577951308232);
        s_fcLast.QuadPart = 0;
        s_freecam = 1;
        logMsg("freecam: on (WASD fly, Q / E down / up, Shift faster, the mouse or the arrow keys look; the car "
               "keeps its own controls)");
    } else {
        s_freecam = 0;
        logMsg("freecam: off");
    }
}

static void freecamFrame(R3D_CAMERA *cam)
{
    LARGE_INTEGER q;
    float dt, yr, pr, dir[3], right[3], up[3] = {0.0f, 1.0f, 0.0f}, sp;
    int dx, dy, fg = platIsForeground();
    q.QuadPart = platCounter();
    if (!s_qpcFreq.QuadPart)
        s_qpcFreq.QuadPart = platCounterFreq();
    dt = s_fcLast.QuadPart ? (float)((double)(q.QuadPart - s_fcLast.QuadPart) / (double)s_qpcFreq.QuadPart) : 0.0f;
    dt = dt > 0.1f ? 0.1f : dt;
    s_fcLast = q;
    if (mouseCamTake(&dx, &dy)) {
        s_fcYaw += (float)dx * 0.15f * g_modern.mouseCameraSens;
        s_fcPitch -= (float)dy * 0.15f * g_modern.mouseCameraSens;
    }
    if (fg) {
        if (platKeyDown(VK_LEFT))
            s_fcYaw -= 90.0f * dt;
        if (platKeyDown(VK_RIGHT))
            s_fcYaw += 90.0f * dt;
        if (platKeyDown(VK_UP))
            s_fcPitch += 60.0f * dt;
        if (platKeyDown(VK_DOWN))
            s_fcPitch -= 60.0f * dt;
    }
    s_fcPitch = s_fcPitch < -89.0f ? -89.0f : s_fcPitch > 89.0f ? 89.0f : s_fcPitch;
    yr = s_fcYaw * 0.017453292f, pr = s_fcPitch * 0.017453292f;
    dir[0] = sinf(yr) * cosf(pr), dir[1] = sinf(pr), dir[2] = cosf(yr) * cosf(pr);
    right[0] = cosf(yr), right[1] = 0.0f, right[2] = -sinf(yr);
    sp = (fg && (platKeyDown(VK_SHIFT)) ? 30.0f : 8.0f) * dt;
    if (fg) {
        int k;
        float f = (platKeyDown('W') ? 1.0f : 0.0f) - (platKeyDown('S') ? 1.0f : 0.0f);
        float s = (platKeyDown('D') ? 1.0f : 0.0f) - (platKeyDown('A') ? 1.0f : 0.0f);
        float u = (platKeyDown('E') ? 1.0f : 0.0f) - (platKeyDown('Q') ? 1.0f : 0.0f);
        for (k = 0; k < 3; k++)
            s_fcPos[k] += (dir[k] * f + right[k] * s + up[k] * u) * sp;
    }
    camSetFrame(cam, s_fcPos, dir, up);
}

void devViewCamera(int view, R3D_CAMERA *cam)
{
    if (!g_dev || !cam || view != 0)
        return;
    if (s_freecam) {
        if (!inRace())
            s_freecam = 0;
        else
            freecamFrame(cam);
    }
    if (devViewerActive())
        devViewerCamera(cam);
}

/* the cars' collision spheres (0x4efb50) and their contacts' state, projected into view 0 */
static void collDraw(void)
{
    R3D_CAMERA *cam = viewCount() > 0 ? viewGet(0) : NULL;
    int i, k, s, n;
    if (!cam || !inRace() || resultsShowing() || g_screenW <= 0 || g_screenH <= 0)
        return;
    for (i = 0; i < racersCarCount(); i++) {
        COLLOBJ *obj;
        CARPHYS *c;
        float sp[16][4];
        if (!racerCar(i, NULL, NULL, NULL, &obj) || !(c = racerPhys(obj)))
            continue;
        n = carPhysSpheres(c, sp);
        for (s = 0; s < n && s < 16; s++) {
            float prev[2] = {0, 0}, v[3];
            int havePrev = 0;
            unsigned color = s < c->nWheels ? 0xc040ff40u : 0xc0ffff40u;
            if (c->onGround == 0 && s < c->nWheels)
                color = 0xc0ff8040u;
            for (k = 0; k <= 16; k++) {
                float a = (float)k * 6.2831853f / 16.0f, w[3], p[2];
                /* a circle about the sphere's centre in the camera's view plane */
                camPointToView(cam, sp[s], v);
                w[0] = v[0] + cosf(a) * sp[s][3];
                w[1] = v[1] + sinf(a) * sp[s][3];
                w[2] = v[2];
                if (w[2] <= cam->nearZ * 1.01f) {
                    havePrev = 0;
                    continue;
                }
                p[0] = ((w[0] * cam->nearZ / w[2] - cam->winX) * cam->scaleX + cam->vpX) / (float)g_screenW;
                p[1] = (((cam->winH - w[1] * cam->nearZ / w[2]) + cam->winY) * cam->scaleY + cam->vpY) /
                       (float)g_screenH;
                if (havePrev)
                    r2dLine(prev, p, color);
                prev[0] = p[0], prev[1] = p[1];
                havePrev = 1;
            }
        }
    }
}

void devDraw(void)
{
    static double last;
    double t = nowSec();
    float dt = last > 0.0 ? (float)(t - last) : 0.0f;
    last = t;
    if (!g_dev)
        return;
    if (devViewerActive())
        devViewerDraw();
    if (s_showColl)
        collDraw();
    overlayDraw(dt > 0.25f ? 0.25f : dt);
}

int devWndMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)hwnd;
    if (devViewerActive() && devViewerKey(msg, wp, lp))
        return 1;
    if (msg == WM_KEYDOWN && wp == 'V' && !(lp & 0x40000000) && inRace() && gmRaceScreen() &&
        gmpGetTopScreen() == gmRaceScreen()) {
        if (inpKeyboardDikBound(0, 0x2f)) {         /* DIK_V */
            if (!s_vNoted)
                logMsg("noclip: V is bound in the player's keys: the binding wins, use the `noclip` command");
            s_vNoted = 1;
        } else
            noclipSet(!s_noclip);
    }
    return 0;
}

/* rebuild only (Lua rc.startRace): a track's index 0 .. 9 by its name (beach_1 ..., a display name, 1 .. 10), a mod's\n * added track's (10 ..) by its id, -1 */
int devTrackIndex(const char *name)
{
    return name ? resolveTrack(name) : -1;
}

static void startTrack(int track, int car)
{
    s_pendingTrack = track;
    s_pendingCar = car;
    s_startWait = 0.5f;
    if (inRace() || (g_gameFlags & 0x30)) {
        logMsg("track: the race is left first");
        gmUnload(3);
    }
}

/* a pending start (-tracks, `track`, -test model) once the menus are up with a chosen player and no level loads */
static int s_argsDone;

static void pendingFrame(float dt)
{
    if (s_pendingTrack < 0 && !s_pendingModel[0])
        return;
    if (s_pendingModel[0] && s_pendingTrack < 0) {     /* (the log: what the viewer waits for, every 2 s) */
        static double lastLog;
        double t = nowSec();
        if (t - lastLog > 2.0) {
            lastLog = t;
            logLevel(5, "-test model %s waits: flags 0x%x, player car %i, level busy %i, top screen %i\n",
                     s_pendingModel, g_gameFlags, racersPlayerCar(0) != NULL, levelBusy(), gmpGetTopScreen() != NULL);
        }
    }
    if (s_pendingModel[0] && s_pendingTrack < 0 && inRace() && !levelBusy() && (g_gameFlags & 0x20)) {
        char name[64];              /* -tracks with -test model: the viewer in the level, 2 s after the race shows */
        if ((s_startWait -= dt) > 0.0f)
            return;
        lstrcpynA(name, s_pendingModel, sizeof(name));
        s_pendingModel[0] = 0;
        devViewerOpen(name);
        return;
    }
    if (s_argTrack[0] && !s_argsDone)
        return;                     /* (-tracks is taken by the main menu's first tick, devMenuTick) */
    if (levelBusy() || (g_gameFlags & 0x30) || !gmpGetTopScreen() || gmHwBusy())
        return;
    if (s_pendingTrack >= 0 && !plrGetCurrent())
        return;
    if ((s_startWait -= dt) > 0.0f)
        return;
    if (s_pendingTrack >= 0) {
        int t = s_pendingTrack, c = s_pendingCar;
        s_pendingTrack = -1;
        if (s_pendingModel[0])
            logMsg("-test model: the model viewer opens in the level once the race shows (%s)", s_pendingModel);
        s_startWait = 2.0f;
        if (!menuQuickDevStart(t, c))
            logErr("track: the race could not start (no player chosen?)");
        return;
    }
    if (s_pendingModel[0] && !inRace()) {
        char name[64];
        lstrcpynA(name, s_pendingModel, sizeof(name));
        s_pendingModel[0] = 0;
        devViewerOpen(name);
    }
}

int devMenuTick(GMPGROUP *g)
{
    (void)g;
    if (!g_dev || s_argsDone)
        return 0;
    s_argsDone = 1;
    if (s_argTrack[0]) {
        int t = resolveTrack(s_argTrack);
        if (t < 0) {
            logErr("-tracks %s: no such track (beach_1 .. country_4, the display names, or 1 .. 10)", s_argTrack);
            listTracks();
        } else
            startTrack(t, -1);
    }
    return 0;
}

static void cmdHelp(void)
{
    static const char *const lines[] = {
        "help                      this list",
        "quit                      leave the game",
        "menu                      open the main menu (after -nomenu)",
        "track <name|1..10>        a Quick race on that track (beach_1, Surf, 3 ...); `tracks` lists them",
        "car <0..2>                the car of the next `track` (0 Overkill, 1 Buggy, 2 Hummer)",
        "model <name>              the model viewer (Car1, people, Dog, Arrow ...); `models [filter]` lists them",
        "set <key> <value> / get <key> / keys   the live [Modern] keys (this session only, the ini is not written)",
        "fps                       the frame rate display on / off",
        "timescale <x>             the game clock's speed (0.01 .. 10; 1 normal)",
        "freecam                   detach the race camera: WASD, Q / E, Shift, mouse / arrows; again to return",
        "noclip                    the car flies (no collisions, no gravity; V in a race does the same)",
        "wireframe                 the 3D scene as lines",
        "showcoll                  the cars' collision spheres (green wheels, orange wheels in the air, yellow body)",
        "collprobe <x> <y> <z> [r] the level meshes the car's query tests there (into the log)",
        "collray <x> <y> <z> [len]  a ray down from there as the NPCs' ground rays (0x455890 flag 4; into the log)",
        "pos                       the player's car: position, track, lap, next checkpoint",
        "tp <x> <y> <z> [yaw] / cp <n>   put the car at a point (heading in degrees) / above checkpoint n (1 ..)",
        "push <km/h>               the car moving at that speed along its heading",
        "reset                     the car back on the track (the Reset key)",
        "pause                     the pause menu (the race screen's Esc; test aid, then pick / click)",
        "esc                       one Esc press, through the input as the key's (test aid)",
        "finish / win              finish the race now (win: ahead of everyone not yet finished)",
        "cash <n>                  give the current profile n money (Saves\\Dev only)",
        "click <hex id>            click the top screen's button of that id (0x8fd / 0x8fe: a message box's answers)",
        "mclick <hex id>           the same as a mouse click at its centre (the hit test decides what gets it)",
        "pick <hex id> <value>     set the top screen's enum of that id to that value",
        "garage                    the open garage's state into the log",
        "screenshot                a PNG of the next frame into out\\Screenshots",
        "reload mods               the Mods screen's live Apply",
        "lua [<mod>] <code>        run Lua code in a mod's script state (default: the last loaded); `lua` lists them",
        "dirt <0..5|x>             the cars' dirt level (the original's console dt0 .. dt5 / dtx)",
        "log <level> / logs        the log level (logs: everything)",
        "missing                   the missing files of this session",
        "music                     the menus' music (the original's -dev plays none)",
        "clear                     the overlay emptied",
        "wait <s>                  (in RCCARSRE_DEVCMDS) the next command s seconds later",
        "padhaptics [name] [player] [gain]  a game sound on the DualSense's voice coils (PadHaptics; gain 0.5)",
        NULL};
    int i;
    for (i = 0; lines[i]; i++)
        devConsolePrint("  %s", lines[i]);
}

static void cmdPos(void)
{
    CARPHYS *c = racersPlayerPhys(0);
    RACECAR *rc = racersPlayerCar(0);
    float m[16];
    int place = 0, lap = 0;
    float total = 0, lapTime = 0, best = 0;
    if (!c || !rc) {
        devConsolePrint("pos: not in a race");
        return;
    }
    carPhysMatrix(c, m);
    raceGetRacer(rc, &place, &total, &lapTime, &best, &lap);
    devConsolePrint("pos: %.2f %.2f %.2f  track %s (%i)  lap %i of %i, place %i, next checkpoint %i of %i, lap time "
                    "%.2f", m[12], m[13], m[14], gmGetMap() ? gmGetMap()->name : "?", gsGetTrack() + 1, lap,
                    gsGetLaps(), place + 1, raceFindRacer(rc) ? raceFindRacer(rc)->nextCp + 1 : 0, raceCpCount(),
                    lapTime);
    {   /* (also into the log, for scripted runs: RCCARSRE_DEVCMDS) */
        float yaw, pitch;
        carPhysDevHeading(c, &yaw, &pitch);
        logLevel(5, "pos: %.3f %.3f %.3f heading %.1f, z axis %.3f %.3f\n", m[12], m[13], m[14], yaw, m[8], m[10]);
    }
}

static void runCommand(char *line)
{
    char *argv[8], *p = line;
    int argc = 0;
    outAppend(COL_CMD, line);
    logLevel(5, "dev command: %s\n", line);
    if (!_strnicmp(line, "lua", 3) && (line[3] == ' ' || line[3] == '\t' || !line[3])) {
        luaDevCommand(line + 3);    /* (modern Lua, src\modern\luamod.c: the rest of the line is Lua code) */
        return;
    }
    if (netAdminConsole(line))      /* (modern server features, src\net\netadmin.c: a hosted network game's kick / ban /
                                     * unban / bans / say / map / laps / players / votes) */
        return;
    while (*p && argc < 8) {
        while (*p == ' ' || *p == '\t')
            *p++ = 0;
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }
    if (!argc)
        return;
    if (!_stricmp(argv[0], "help") || !strcmp(argv[0], "?")) {
        cmdHelp();
    } else if (!_stricmp(argv[0], "quit") || !_stricmp(argv[0], "exit")) {
        platPostClose();            /* (PostMessageA(g_hWnd, WM_CLOSE)) */
    } else if (!_stricmp(argv[0], "wait")) {
        s_waitUntil = waitClock() + (argc > 1 ? atof(argv[1]) : 1.0);
    } else if (!_stricmp(argv[0], "padhaptics")) {  /* (PadHaptics, padspk.c: the DualSense's voice coils) */
        const char *n = argc > 1 ? argv[1] : "bullet";
        int pl = argc > 2 ? atoi(argv[2]) - 1 : 0;
        float g = argc > 3 ? (float)atof(argv[3]) : 0.5f;
        devConsolePrint("padhaptics %s (player %i, %.2f): %s", n, pl + 1, (double)g, padHapticsPlayGame(pl, n, g) ?
                        "queued for the pad" : "not played (PadHaptics=0, Rumble=0, not in front, paused, no DualSense: "
                        "see the log)");
    } else if (!_stricmp(argv[0], "menu")) {
        if (!gmpGetTopScreen() && !(g_gameFlags & 0x30))
            gmpPushScreen(gmrDialogProc, (void *)menuMainProc, 6);
        else
            devConsolePrint("menu: a screen is already up");
    } else if (!_stricmp(argv[0], "tracks")) {
        listTracks();
    } else if (!_stricmp(argv[0], "track")) {
        int t = argc > 1 ? resolveTrack(argv[1]) : -1;
        if (t < 0) {
            devConsolePrint("track: which one?");
            listTracks();
        } else {
            devViewerClose();
            startTrack(t, s_pendingCar);
        }
    } else if (!_stricmp(argv[0], "car")) {
        int c = argc > 1 ? atoi(argv[1]) : -1;
        if (c < 0 || c > 2)
            devConsolePrint("car: 0 Overkill, 1 Buggy, 2 Hummer");
        else {
            s_pendingCar = c;
            if (!inRace())
                gsSetCar(c);
            devConsolePrint("car %i for the next `track`", c);
        }
    } else if (!_stricmp(argv[0], "model")) {
        if (argc < 2)
            devConsolePrint("model <name>; `models` lists them");
        else if (levelBusy())
            devConsolePrint("model: a level is loading");
        else
            devViewerOpen(argv[1]);
    } else if (!_stricmp(argv[0], "models")) {
        devViewerList(argc > 1 ? argv[1] : NULL);
    } else if (!_stricmp(argv[0], "keys")) {
        int i;
        char v[64];
        for (i = 0; s_keys[i].name; i++) {
            keyText(&s_keys[i], v, sizeof(v));
            devConsolePrint("  %-24s %s", s_keys[i].name, v);
        }
    } else if (!_stricmp(argv[0], "get") || !_stricmp(argv[0], "set")) {
        const DEVKEY *k = argc > 1 ? findKey(argv[1]) : NULL;
        char v[64];
        if (!k)
            devConsolePrint("%s: unknown key (`keys` lists the live ones; Fov has no [Modern] key)", argv[0]);
        else if (!_stricmp(argv[0], "set") && (argc < 3 || !keySet(k, argv[2])))
            devConsolePrint("set %s: bad value", k->name);
        else {
            keyText(k, v, sizeof(v));
            devConsolePrint("%s = %s%s", k->name, v, !_stricmp(argv[0], "set") ? " (this session; the ini is not written)" : "");
            if (!_stricmp(argv[0], "set"))
                logMsg("dev: set %s %s", k->name, v);
            g_modern.splitPads = g_modern.splitInput != SPLITIN_ORIGINAL;  /* (SplitInput: read at the race's start) */
        }
    } else if (!_stricmp(argv[0], "fps")) {
        g_modern.showFps = !g_modern.showFps;
    } else if (!_stricmp(argv[0], "timescale")) {
        float f = argc > 1 ? (float)atof(argv[1]) : 1.0f;
        s_timeScale = f < 0.01f ? 0.01f : f > 10.0f ? 10.0f : f;
        logMsg("timescale %g", (double)s_timeScale);
    } else if (!_stricmp(argv[0], "freecam")) {
        freecamSet(!s_freecam);
    } else if (!_stricmp(argv[0], "noclip")) {
        noclipSet(!s_noclip);
    } else if (!_stricmp(argv[0], "wireframe")) {
        s_wire = !s_wire;
        devConsolePrint("wireframe %s", s_wire ? "on" : "off");
    } else if (!_stricmp(argv[0], "collprobe")) {     /* (the level's collision at a point, into the log) */
        float c[3];
        if (argc < 4) {
            devConsolePrint("collprobe <x> <y> <z> [r]: the meshes the car's query tests there, in the log");
        } else {
            c[0] = (float)atof(argv[1]), c[1] = (float)atof(argv[2]), c[2] = (float)atof(argv[3]);
            collProbe(g_scene, c, argc > 4 ? (float)atof(argv[4]) : 0.5f);
            devConsolePrint("collprobe: written to the log");
        }
    } else if (!_stricmp(argv[0], "collray")) {       /* (what an NPC's ground ray finds, into the log) */
        static const float down[3] = {0.0f, -1.0f, 0.0f};
        float o[3], len;
        COLLHIT h;
        if (argc < 4) {
            devConsolePrint("collray <x> <y> <z> [len]: a ray down, its hit in the log");
        } else {
            o[0] = (float)atof(argv[1]), o[1] = (float)atof(argv[2]), o[2] = (float)atof(argv[3]);
            len = argc > 4 ? (float)atof(argv[4]) : 2000000.0f;
            if (collRay(g_scene, o, down, len, COLLQ_NO_INST, &h))
                logMsg("collray: %.2f %.2f %.2f down %.0f: mesh %i face %i at y %.3f (%.3f away)", o[0], o[1], o[2],
                       len, h.meshId, h.face, h.point[1], h.dist);
            else
                logMsg("collray: %.2f %.2f %.2f down %.0f: nothing hit", o[0], o[1], o[2], len);
            devConsolePrint("collray: written to the log");
        }
    } else if (!_stricmp(argv[0], "showcoll")) {
        s_showColl = !s_showColl;
        devConsolePrint("showcoll %s", s_showColl ? "on" : "off");
    } else if (!_stricmp(argv[0], "pos")) {
        cmdPos();
    } else if (!_stricmp(argv[0], "tp") || !_stricmp(argv[0], "cp")) {
        CARPHYS *c = racersPlayerPhys(0);
        float pos[3], yaw, pitch;
        if (!c)
            devConsolePrint("%s: not in a race", argv[0]);
        else if (!_stricmp(argv[0], "tp") && argc >= 4) {
            pos[0] = (float)atof(argv[1]), pos[1] = (float)atof(argv[2]), pos[2] = (float)atof(argv[3]);
            carPhysDevHeading(c, &yaw, &pitch);
            if (argc >= 5)              /* (optional: the heading in degrees, as cp's) */
                yaw = (float)atof(argv[4]);
            carPhysDevPlace(c, pos, yaw, 0.0f);
            logMsg("tp: the car at %.2f %.2f %.2f, heading %.1f", pos[0], pos[1], pos[2], yaw);
        } else if (!_stricmp(argv[0], "cp") && argc >= 2 && raceCpGet(atoi(argv[1]) - 1, pos, NULL)) {
            float next[3];
            int n = atoi(argv[1]) - 1;
            yaw = 0.0f;
            if (raceCpGet((n + 1) % (raceCpCount() > 0 ? raceCpCount() : 1), next, NULL))
                yaw = (float)(atan2(next[0] - pos[0], next[2] - pos[2]) * 57.29577951308232);
            pos[1] += 1.0f;
            carPhysDevPlace(c, pos, yaw, 0.0f);
            logMsg("cp: the car 1 m above checkpoint %i (%.2f %.2f %.2f), facing the next one", n + 1, pos[0], pos[1],
                   pos[2]);
        } else
            devConsolePrint("tp <x> <y> <z> | cp <1 .. %i>", raceCpCount());
    } else if (!_stricmp(argv[0], "tpto")) {   /* (a test aid: the car <dy> m above / <back> m behind an instance) */
        CARPHYS *c = racersPlayerPhys(0);
        R3DINST *in = g_scene && argc >= 2 ? instFindName(g_scene, argv[1]) : NULL;
        if (!c || !in)
            devConsolePrint("tpto <instance> [dy] [back]: in a race, an instance of the scene");
        else {
            float pos[3], yaw, pitch, up = argc >= 3 ? (float)atof(argv[2]) : 0.4f, back = argc >= 4 ? (float)atof(argv[3]) : 0.0f;
            carPhysDevHeading(c, &yaw, &pitch);
            pos[0] = in->matrix[12] - (float)sin(yaw / 57.29578f) * back;
            pos[1] = in->matrix[13] + up;
            pos[2] = in->matrix[14] - (float)cos(yaw / 57.29578f) * back;
            carPhysDevPlace(c, pos, yaw, 0.0f);
            logMsg("tpto: the car at %.2f %.2f %.2f (%s)", pos[0], pos[1], pos[2], in->name);
        }
    } else if (!_stricmp(argv[0], "push")) {   /* (a test aid: drive into things without input) */
        CARPHYS *c = racersPlayerPhys(0);
        if (!c || argc < 2)
            devConsolePrint("push <km/h>: in a race");
        else {
            carPhysDevPush(c, (float)atof(argv[1]));
            logMsg("push: the car at %.1f km/h along its heading", atof(argv[1]));
        }
    } else if (!_stricmp(argv[0], "reset")) {
        if (!racersPlayerResetByHand(0))
            devConsolePrint("reset: not in a race");
    } else if (!_stricmp(argv[0], "pause")) {  /* (a test aid: the race screen's Esc without input; then `pick c82 <q>`
                                                * and `click c8d` for the texture quality and Apply) */
        if (!(g_gameFlags & 0x20))
            devConsolePrint("pause: not in a race");
        else {
            racePauseOpen();
            logMsg("dev: pause: the pause menu is opened (as the race screen's Esc)");
        }
    } else if (!_stricmp(argv[0], "esc")) {    /* (a test aid: one Esc press through the input, as the key's) */
        inpTapEsc();
    } else if (!_stricmp(argv[0], "finish") || !_stricmp(argv[0], "win")) {
        if (!raceDevFinish(!_stricmp(argv[0], "win")))
            devConsolePrint("%s: not racing", argv[0]);
        else
            logMsg("dev: %s: the race is finished now", argv[0]);
    } else if (!_stricmp(argv[0], "cash")) {
        PLAYER *pl = plrGetCurrent();
        if (!pl || argc < 2)
            devConsolePrint("cash <n>: a profile must be chosen");
        else {
            pl->points += atoi(argv[1]);
            logMsg("cash: %s has %i now (saved only into Saves\\Dev)", pl->name, pl->points);
        }
    } else if (!_stricmp(argv[0], "screenshot") || !_stricmp(argv[0], "shot")) {
        shotRequest();
    } else if (!_stricmp(argv[0], "reload")) {
        MODSLIVE res;
        if (argc < 2 || _stricmp(argv[1], "mods"))
            devConsolePrint("reload mods");
        else if (!modsApplyLive(&res))
            devConsolePrint("reload mods: refused (a level is loaded)");
        else
            devConsolePrint("reload mods: textures %i sounds %i fonts %i faces %i scripts %i tracks %i language %i%s",
                            res.textures, res.sounds, res.fonts, res.faces, res.scripts, res.tracks, res.language,
                            res.restart ? " (some files need a restart)" : "");
    } else if (!_stricmp(argv[0], "dirt") || !_strnicmp(argv[0], "dt", 2)) {
        char cmd[4] = {'d', 't', 0, 0};
        cmd[2] = !_stricmp(argv[0], "dirt") ? (argc > 1 ? argv[1][0] : 0) : argv[0][2];
        if ((cmd[2] >= '0' && cmd[2] <= '5') || cmd[2] == 'x') {
            carDirtForce(cmd);
            logMsg("dirt: the console command %s (0x532600)", cmd);
        } else
            devConsolePrint("dirt <0..5|x>");
    } else if (!_stricmp(argv[0], "log")) {
        if (argc > 1)
            g_logLevel = atoi(argv[1]);
        devConsolePrint("log level %i", g_logLevel);
    } else if (!_stricmp(argv[0], "logs")) {
        s_logs = 1;
        g_logLevel = 1000;
        devConsolePrint("full logging on");
    } else if (!_stricmp(argv[0], "missing")) {
        int i;
        platMutexLock(s_cs);
        devConsolePrint("%i missing file line(s) this session:", s_nMiss);
        for (i = 0; i < s_nMiss; i++)
            devConsolePrint("  %s", s_miss[i]);
        platMutexUnlock(s_cs);
    } else if (!_stricmp(argv[0], "music")) {
        musicPlay(2, 1, soundStyle());
    } else if (!_stricmp(argv[0], "consoletest")) {    /* (test aid: an error, a warning, 50 normal lines) */
        int k;
        logErr("consoletest: an error line");
        logWarn("consoletest: a warning line");
        for (k = 0; k < 50; k++)
            logMsg("consoletest: normal line %i", k);
    } else if (!_stricmp(argv[0], "consolecheck")) {   /* (test aid: the attributes of the consoletest lines) */
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO ci;
        char txt[64];
        WORD attr[4];
        DWORD got;
        SHORT y;
        int shown = 0;
        if (s_conOut && GetConsoleScreenBufferInfo(s_conOut, &ci))
            for (y = 0; y <= ci.dwCursorPosition.Y; y++) {
                COORD c;
                c.X = 0, c.Y = y;
                if (!ReadConsoleOutputCharacterA(s_conOut, txt, 40, c, &got))
                    continue;
                txt[got < 40 ? got : 40] = 0;
                if (!strstr(txt, "consoletest:") && !strstr(txt, "consolecheck"))
                    continue;
                ReadConsoleOutputAttribute(s_conOut, attr, 4, c, &got);
                if (shown++ < 6 || strstr(txt, "error") || strstr(txt, "warning") || strstr(txt, "consolecheck"))
                    logMsg("consolecheck: row %i attribute 0x%02x: %.40s", (int)y, attr[0], txt);
            }
#else
        logMsg("consolecheck: Windows' console only");
#endif
    } else if (!_stricmp(argv[0], "clear")) {
        platMutexLock(s_cs);
        memset(s_ovl, 0, sizeof(s_ovl));
        platMutexUnlock(s_cs);
    } else if (menuTestCommand(argc, argv)) {   /* click / pick / garage (src\game\menutest.c) */
    } else {
        devConsolePrint("unknown command `%s` (help)", argv[0]);
    }
}

void devFrameBegin(void)
{
    static double last;
    double t = nowSec();
    float dt = last > 0.0 ? (float)(t - last) : 0.0f;
    char line[CMDLEN];
    int n = 0;
    last = t;
    if (!g_dev)
        return;
    if (!(g_gameFlags & 0x20))      /* (in a race log.c's own thread writes: the disk can take its time) */
        logFlush();
    pendingFrame(dt > 0.25f ? 0.25f : dt);
    if (devViewerActive())
        devViewerFrame(dt > 0.1f ? 0.1f : dt);
    if (s_noclip && !racersPlayerPhys(0))
        s_noclip = 0;
    while (n++ < 8 && waitClock() >= s_waitUntil && !s_quitting && cmdPop(line)) {
        runCommand(line);
        t = nowSec();
    }
}

float devTimeScale(void)
{
    return s_timeScale;
}

int devWireframe(void)
{
    return s_wire;
}

/* (lvlexport.c: a texture as a PNG file) */
int devSavePng(const char *path, const unsigned char *bgra, int w, int h)
{
    return savePng(path, bgra, w, h);
}
