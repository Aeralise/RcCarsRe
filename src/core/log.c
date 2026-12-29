/* Log channels (0x401130 - 0x401270) and game_dbg.log (0x488eb0, writer 0x488fa0).
 * The channel thresholds are those of the callbacks installed by 0x488eb0: message always, error from level 2,
 * warning from level 5, trace from level 8. The original's in-game console target is not rebuilt; the rebuild's
 * developer mode (-dev, src\modern\devmode.c) gets every written line for its own console window instead, and with
 * it the file is buffered and flushed once a frame (devLogBuffered) instead of after every line. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <stdlib.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
#include "gm.h"
#include "plat.h"
#include "devmode.h"
#include "net.h"

int g_logLevel = 5;                 /* 0x57dcc8: 5 from logOpen until the command line / config change it */
static FILE *s_log;                 /* 0x148f920 */
static void *s_logCs;               /* platMutex (a CRITICAL_SECTION on Windows) */    /* (rebuild only: the developer mode's console thread reads while others log) */
static int s_csMade;

/* @ 0x488eb0 (file part): game_dbg.log, opened "wt". The original writes it into its own folder; the rebuilt exe
 * does the same (its folder, not the game data folder), so it never touches the original's log. */
void logOpen(void)
{
    char path[MAX_PATH], *slash;
    if (!s_csMade) {
        s_logCs = platMutexCreate();
        s_csMade = 1;
    }
    platExePath(path, MAX_PATH - 16);
    slash = strrchr(path, '\\');
    if (slash)
        slash[1] = 0;
    lstrcatA(path, netInstanceLogName());    /* (modern: game_dbg_N.log for -instance N, src\net\netinst.c) */
    g_logLevel = 5;
#ifdef _WIN32
    s_log = fopen(path, "wt");
#else
    /* (Linux) the log file is also the single-instance lock (the Win32 build's check is gmCheckInstance's window
     * search, which the SDL build does not have): opened without truncating, locked, then emptied. A second start
     * with the same log (the Steam Deck's desktop mode starts a program twice on a double click in single-click
     * mode) used to truncate and overwrite the running game's log at its own offset - the interleaved lines of the
     * first Deck logs ("LeveLevel: 0; ...") - and ran a second game on the same window system. -instance N has a log
     * of its own (game_dbg_N.log) and so a lock of its own. Append mode: the crash handler's raw writes
     * (src\plat\crash_posix.c) land at the end too. */
    s_log = fopen(path, "a");
    if (s_log) {
        fcntl(fileno(s_log), F_SETFD, FD_CLOEXEC);     /* (no child process - fc-match's popen - keeps the lock) */
        if (flock(fileno(s_log), LOCK_EX | LOCK_NB) != 0) {
            fprintf(stderr, "RcCarsRe: another RcCarsRe already runs with this log (%s); this start ends.\n", path);
            fclose(s_log);
            s_log = NULL;
            exit(0);
        }
        if (ftruncate(fileno(s_log), 0) != 0)
            fprintf(stderr, "RcCarsRe: the log %s could not be emptied\n", path);
    }
#endif
}

/* (rebuild only) the developer mode's file buffer: 1 MB, written out by logFlush once a frame and at the exit */
void logSetBuffered(void)
{
#ifdef _WIN32
    static char buf[1 << 20];
    if (s_log)
        setvbuf(s_log, buf, _IOFBF, sizeof(buf));
#endif
    /* (Linux: never buffered - every line is written out at once, -dev / -logs too, so that a crash or a hang
     * leaves the last line in the file; the crash handler src\plat\crash_posix.c writes after it) */
}

#ifndef _WIN32
/* (Linux diagnostics) the log file's descriptor for the crash handler's raw writes, -1 without a log */
int logFd(void)
{
    return s_log ? fileno(s_log) : -1;
}
#endif

void logFlush(void)
{
    if (!s_csMade)
        return;
    platMutexLock(s_logCs);
    if (s_log)
        fflush(s_log);
    platMutexUnlock(s_logCs);
}

void logClose(void)
{
    if (s_csMade)
        platMutexLock(s_logCs);
    if (s_log) {
        fclose(s_log);
        s_log = NULL;
    }
    if (s_csMade)
        platMutexUnlock(s_logCs);
}

/* one formatted line into the file (and the developer console) */
static void put(int kind, unsigned level, const char *text, int newline)
{
    if (s_log && s_csMade) {
        platMutexLock(s_logCs);
        if (s_log) {
            fprintf(s_log, newline ? "Level: %i; %s\n" : "Level: %i; %s", level, text);
#ifdef _WIN32
            if (!devLogBuffered())
#endif
                fflush(s_log);
        }
        platMutexUnlock(s_logCs);
    }
    if (g_dev)
        devLogLine(kind, level, text);
}

/* @ 0x488fa0 */
static void logWrite(unsigned level, const char *fmt, va_list ap)
{
    char buf[1024];
    if (!g_dev) {                   /* the original's write, unformatted length */
        if (s_log && level <= (unsigned)g_logLevel) {
            platMutexLock(s_logCs);
            if (s_log) {
                fprintf(s_log, "Level: %i; ", level);
                vfprintf(s_log, fmt, ap);
                fflush(s_log);
            }
            platMutexUnlock(s_logCs);
        }
        return;
    }
    if (level <= (unsigned)g_logLevel) {
        _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
        buf[sizeof(buf) - 1] = 0;
        put(DEVLOG_LEVEL, level, buf, 0);
    }
}

static void channel(int kind, unsigned min, unsigned level, const char *fmt, va_list ap)
{
    char buf[1024];
    if (!fmt || (unsigned)g_logLevel < min)
        return;
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    buf[sizeof(buf) - 1] = 0;
    platDebugString(buf);
    platDebugString("\n");
    if (level <= (unsigned)g_logLevel)
        put(kind, level, buf, 1);
}

/* @ 0x401130 -> 0x489170 */
void __cdecl logMsg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    channel(DEVLOG_MSG, 0, 0, fmt, ap);
    va_end(ap);
}

/* @ 0x401180 -> 0x489010 */
void __cdecl logTrace(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    channel(DEVLOG_TRACE, 8, 8, fmt, ap);
    va_end(ap);
}

/* @ 0x4011d0 -> 0x489070 */
void __cdecl logWarn(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    channel(DEVLOG_WARN, 5, 5, fmt, ap);
    va_end(ap);
}

/* @ 0x401220 -> 0x4890d0 */
void __cdecl logErr(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    channel(DEVLOG_ERR, 2, 2, fmt, ap);
    va_end(ap);
}

/* @ 0x401270 */
void __cdecl logLevel(unsigned level, const char *fmt, ...)
{
    va_list ap;
    if (!fmt) {
        if (level == 0 && g_logLevel == 0)
            logClose();
        return;
    }
    va_start(ap, fmt);
    logWrite(level, fmt, ap);
    va_end(ap);
}
