/* Linux diagnostics: the fatal-signal handler and the stall watchdog (new code, not in the original; 2026-11-17,
 * after the first Steam Deck run, _re\research\reimpl\linux.md 11). The Win32 build has its own crash filter
 * (gminit.c crashFilter, SetUnhandledExceptionFilter); this is the Linux counterpart, with more detail because the
 * Deck's logs are the only evidence we get from there.
 *
 *  - SIGSEGV / SIGBUS / SIGFPE / SIGILL / SIGABRT: one block appended to game_dbg.log (and stderr) with the signal,
 *    the faulting address, the instruction pointer, the last breadcrumb (plat.h PLAT_STAGE), the main loop's
 *    iteration count, glibc's backtrace (backtrace_symbols_fd: the exe's frames as RcCarsRe(+0x...)[0x...]) and the
 *    exe's mappings from /proc/self/maps. The exe is not linked with -rdynamic (that would export every game symbol
 *    to the shared libraries - Mesa, SDL, PipeWire - and could interpose theirs), so the frames are resolved here
 *    with out\linux\RcCarsRe.map or llvm-symbolizer: tools\linux_addr2sym.py <game_dbg.log>. Then the handler that
 *    was there before (the default: a core dump) runs.
 *  - the watchdog thread: when the main loop has not completed an iteration for 5 s (and is not waiting on purpose,
 *    platWatchIdle), it appends the breadcrumb and the main thread's backtrace (taken in the main thread through
 *    SIGUSR2) to the log, and a line when the loop moves again. It never stops the game (a long load step is
 *    reported the same way). RCCARSRE_WATCHDOG=0 turns it off.
 * Only async-signal-safe calls in the handlers (write, open, read, backtrace after its first call, which loads
 * libgcc_s at install time). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include "plat.h"

int logFd(void);                    /* src\core\log.c: the log's descriptor, -1 without a log */

#define STALL_SECONDS 5

static const int s_sigs[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
#define NSIGS ((int)(sizeof(s_sigs) / sizeof(s_sigs[0])))
static struct sigaction s_old[NSIGS];
static volatile sig_atomic_t s_inCrash;
static pthread_t s_mainThread;
static volatile unsigned s_progress;
static volatile int s_idle;
static volatile int s_wantStack;    /* the watchdog asked the main thread for its backtrace */
static char s_altStack[64 * 1024];

/* ---- async-signal-safe output: the log's descriptor and stderr ---- */

static void out(const char *s)
{
    size_t n = strlen(s);
    int fd = logFd();
    if (fd >= 0 && write(fd, s, n) < 0) {
        /* nothing to do */
    }
    if (write(2, s, n) < 0) {
        /* nothing to do */
    }
}

static void outHex(uint64_t v)
{
    char b[19];
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 0; i < 16; i++)
        b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15];
    b[18] = 0;
    out(b);
}

static void outDec(unsigned long long v)
{
    char b[24];
    int i = 23;
    b[i] = 0;
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v && i > 0);
    out(b + i);
}

static const char *sigName(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGFPE: return "SIGFPE";
    case SIGILL: return "SIGILL";
    case SIGABRT: return "SIGABRT";
    case SIGUSR2: return "SIGUSR2";
    }
    return "?";
}

/* the frames of this thread, both to the log and to stderr */
static void outBacktrace(void)
{
    void *frames[64];
    int n = backtrace(frames, 64), fd = logFd();
    if (fd >= 0)
        backtrace_symbols_fd(frames, n, fd);
    backtrace_symbols_fd(frames, n, 2);
}

/* the exe's lines of /proc/self/maps (its load address; the shared libraries' frames carry their own names) */
static void outExeMaps(void)
{
    static char self[512];
    char buf[4096], line[700];
    ssize_t n, len;
    int fd, k = 0;
    len = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (len <= 0)
        return;
    self[len] = 0;
    if ((fd = open("/proc/self/maps", O_RDONLY)) < 0)
        return;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        ssize_t i;
        for (i = 0; i < n; i++) {
            if (k < (int)sizeof(line) - 2)
                line[k++] = buf[i];
            if (buf[i] == '\n') {
                line[k] = 0;
                if (strstr(line, self)) {
                    out("  map ");
                    out(line);
                }
                k = 0;
            }
        }
    }
    close(fd);
}

static void outStage(void)
{
    const char *st = g_platStage;
    out("  stage: ");
    out(st ? st : "(none)");
    out(", main loop iterations ");
    outDec(s_progress);
    out("\n");
}

static void crashHandler(int sig, siginfo_t *si, void *ctx)
{
    int i;
    if (s_inCrash++)                /* a fault inside the handler: straight to the old handler */
        goto chain;
    out("\nLevel: 0; === CRASH (Linux): signal ");
    outDec((unsigned)sig);
    out(" ");
    out(sigName(sig));
    out(", code ");
    outDec((unsigned)si->si_code);
    out(", address ");
    outHex((uint64_t)(uintptr_t)si->si_addr);
#if defined(__x86_64__)
    if (ctx) {
        const ucontext_t *uc = (const ucontext_t *)ctx;
        out(", instruction ");
        outHex((uint64_t)uc->uc_mcontext.gregs[REG_RIP]);
    }
#endif
    out(", thread ");
    out(pthread_equal(pthread_self(), s_mainThread) ? "main" : "other");
    out("\n");
    outStage();
    out("  backtrace (resolve here with tools\\linux_addr2sym.py and out\\linux\\RcCarsRe.map of the same build):\n");
    outBacktrace();
    outExeMaps();
    out("Level: 0; === end of the crash report\n");
    if (logFd() >= 0)
        fsync(logFd());
chain:
    for (i = 0; i < NSIGS; i++)
        if (s_sigs[i] == sig) {
            sigaction(sig, &s_old[i], NULL);    /* the handler before ours (SIG_DFL: the core dump) */
            break;
        }
    if (sig == SIGABRT || si->si_code <= 0)     /* raised, not a fault: raise it again */
        raise(sig);
    /* a fault: returning re-runs the instruction under the old handler */
}

/* SIGUSR2 from the watchdog: the main thread's own backtrace */
static void stackHandler(int sig, siginfo_t *si, void *ctx)
{
    int e = errno;
    (void)sig;
    (void)si;
    (void)ctx;
    if (s_wantStack) {
        out("  main thread backtrace:\n");
        outBacktrace();
        s_wantStack = 0;
    }
    errno = e;
}

void platCrashInstall(void)
{
    struct sigaction sa;
    stack_t ss;
    void *warm[4];
    int i;
    s_mainThread = pthread_self();
    backtrace(warm, 4);             /* loads libgcc_s now: the first call is not async-signal-safe */
    ss.ss_sp = s_altStack;          /* (a stack overflow still gets its report) */
    ss.ss_size = sizeof(s_altStack);
    ss.ss_flags = 0;
    sigaltstack(&ss, NULL);
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = crashHandler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (i = 0; i < NSIGS; i++)
        sigaction(s_sigs[i], &sa, &s_old[i]);
    sa.sa_sigaction = stackHandler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigaction(SIGUSR2, &sa, NULL);
}

void platWatchTick(void)
{
    s_progress++;
}

void platWatchIdle(int idle)
{
    s_idle = idle;
}

static void *watchMain(void *arg)
{
    unsigned last = s_progress, stalled = 0;
    int reported = 0;
    (void)arg;
    for (;;) {
        struct timespec t = {1, 0};
        struct sigaction cur;
        nanosleep(&t, NULL);
        /* someone (a library) replaced our SIGSEGV handler: logged once, ours put back in front of it */
        if (sigaction(SIGSEGV, NULL, &cur) == 0 && cur.sa_sigaction != crashHandler) {
            static int told;
            struct sigaction sa;
            if (!told) {
                told = 1;
                out("Level: 0; crash handler: SIGSEGV's handler was replaced by a library, ours installed again in "
                    "front of it\n");
            }
            memset(&sa, 0, sizeof(sa));
            sigemptyset(&sa.sa_mask);
            sa.sa_sigaction = crashHandler;
            sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
            sigaction(SIGSEGV, &sa, &s_old[0]);
        }
        if (s_idle || s_progress != last) {
            if (reported) {
                out("Level: 0; watchdog: the main loop moves again after ");
                outDec(stalled);
                out(" s\n");
            }
            last = s_progress;
            stalled = 0;
            reported = 0;
            continue;
        }
        stalled++;
        if (stalled >= STALL_SECONDS && !reported) {
            reported = 1;
            out("Level: 0; watchdog: no main loop progress for ");
            outDec(stalled);
            out(" s (a hang, or a long load step)\n");
            outStage();
            s_wantStack = 1;
            pthread_kill(s_mainThread, SIGUSR2);
            {   /* up to 2 s: the main thread may not run its handler (signals blocked) */
                int tries;
                t.tv_sec = 0;
                t.tv_nsec = 100000000;
                for (tries = 0; s_wantStack && tries < 20; tries++)
                    nanosleep(&t, NULL);
            }
            if (s_wantStack) {
                s_wantStack = 0;
                out("  (the main thread did not answer SIGUSR2)\n");
            }
            if (logFd() >= 0)
                fsync(logFd());
        }
    }
    return NULL;
}

void platWatchStart(void)
{
    static int started;
    pthread_t t;
    const char *e = getenv("RCCARSRE_WATCHDOG");
    if (started || (e && *e == '0'))
        return;
    started = 1;
    if (pthread_create(&t, NULL, watchMain, NULL) == 0)
        pthread_detach(t);
}
