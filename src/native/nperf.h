/* The frame-time recorder of the native renderer (RC_NATIVE_RENDER; not in the original game, a test aid, off unless the environment
 * has RCCARSRE_FRAMELOG=1): nperf.c. See research\reimpl\loading_stutter.md. */
#ifndef NPERF_H
#define NPERF_H

enum {                              /* what a slow frame did (nperfAdd) */
    NP_SHADER,                      /* D3DCompile */
    NP_SHOBJ,                       /* a generated shader's source, hash and object, its code from the cache */
    NP_TEX,                         /* a texture made on the device */
    NP_COMP,                        /* a relief companion */
    NP_MESH,                        /* a mesh's buffers */
    NP_LEVEL,                       /* a feature's level data made */
    NP_N
};

extern int g_nperf;                 /* 1: recording */

void nperfInit(void);               /* the main thread, once, before its loop */
long long nperfNow(void);           /* platCounter, 0 when not recording */
void nperfAdd(int kind, const char *name, long long t0);  /* from t0 (nperfNow) to now; the main thread's only */
void nperfExit(const char *what);    /* the exit's time line: what took over 20 ms since the last call (NULL: it begins) */
void nperfMark(const char *what);   /* a line of the load's time line (ms since the load's start) */
void nperfLoadStart(const char *level);
/* the frame's end: a = its start, b / c = its game part's / its present's end, d = its end (platCounter) */
void nperfFrame(long long a, long long b, long long c, long long d);

#endif
