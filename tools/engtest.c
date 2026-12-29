/* The live engine alone, without the game (new code, a test tool; src\sound\engsnd.c): a scripted drive rendered to a
 * WAV, with a CSV of the revs. engtest <Sound folder> <motor|motor_b|motor_h|ai> <out.wav> <out.csv> [steady <Hz>] */
#include <windows.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engsnd.h"

void __cdecl logMsg(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); printf("\n"); }
void *platMutexCreate(void) { CRITICAL_SECTION *c = calloc(1, sizeof(*c)); InitializeCriticalSection(c); return c; }
void platMutexLock(void *m) { EnterCriticalSection(m); }
void platMutexUnlock(void *m) { LeaveCriticalSection(m); }
void *platThreadCreate(unsigned (*fn)(void *), void *arg) { return CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)fn, arg, 0, NULL); }
void platThreadJoin(void *t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }

static ENGSRC s_src[16];
static int s_n;
static void add(const char *dir, int layer, const char *name)
{
    char p[300];
    FILE *f;
    long n;
    unsigned char *d;
    sprintf(p, "%s\\%s.au", dir, name);
    if (!(f = fopen(p, "rb"))) { printf("no %s\n", p); return; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = malloc(n); fread(d, 1, n, f); fclose(f);
    s_src[s_n].layer = layer, s_src[s_n].name = name, s_src[s_n].wave = d, s_src[s_n].size = (unsigned)n, s_src[s_n++].dB = 0.0f;
}
static double now(void) { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart / f.QuadPart; }

int main(int argc, char **argv)
{
    char nm[64];
    const char *dir = argv[1], *m = argv[2];
    ENGSET *s;
    ENGINE *e;
    ENGIN in;
    FILE *w, *c;
    float buf[800], v = 0.0f, thr = 0.0f, tm;
    double t0, cost = 0.0;
    int fr, total = 0, i;
    unsigned char h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0x80,0xbb,0,0,0,0x77,1,0,2,0,16,0,'d','a','t','a'};
    if (argc < 5) return 2;
    if (!strcmp(m, "ai")) add(dir, EL_ON, "motorAI_accel1");
    else {
#define A(l, x) sprintf(nm, "%s_%s", m, x), add(dir, l, _strdup(nm))
        A(EL_ON, "accel1"); A(EL_ON, "engine"); A(EL_IDLE, "idle"); A(EL_OFF, "decel1"); A(EL_OFF, "decel2"); A(EL_OFF, "decel3");
        A(EL_REV, "reverse"); A(EL_SPIN, "accel1_ws"); A(EL_SPIN, "engine_ws");
        add(dir, EL_BOOST, "car_boost");
        add(dir, EL_AIR, !strcmp(m, "motor") ? "Motor_flying2" : !strcmp(m, "motor_b") ? "Motor_b_flying2" : "Motor_h_flying2");
    }
    t0 = now();
    s = engSetMake(m, s_src, s_n);
    engSetWait(s);
    printf("analysis %.0f ms, state %i\n", (now() - t0) * 1000.0, engSetReady(s));
    if (!(e = engCreate(s, 1))) return 1;
    w = fopen(argv[3], "wb"); c = fopen(argv[4], "w");
    fwrite(h, 1, 44, w);
    fprintf(c, "t,speed,thr,gear,freq,src,load,idle,on,off,rev,spin,boost,air,jumps\n");
    for (fr = 0; fr < 60 * 60; fr++) {
        ENGINFO n;
        float acc;
        tm = fr / 60.0f;
        memset(&in, 0, sizeof(in));
        in.on = 1;
        thr = tm < 2 ? 0 : tm < 14 ? 1 : tm < 18 ? 0 : tm < 26 ? 0.4f : tm < 32 ? 1 : tm < 33.2f ? 1 : tm < 36 ? 1 : tm < 41 ? 0 : tm < 47 ? 1 : tm < 50 ? 0 : 0;
        in.air = tm > 32 && tm < 33.2f;
        in.boost = tm > 34 && tm < 36;
        in.reverse = tm > 41 && tm < 47;
        acc = thr * (in.reverse ? 8.0f : 11.0f) * (1.0f - v / (in.reverse ? 18.0f : 48.0f * (0.45f + 0.55f * thr))) - (thr > 0 ? 0 : tm > 36 && tm < 41 ? 12.0f : 6.0f);
        v += acc / 60.0f;
        if (v < 0) v = 0;
        if (tm > 50 && tm < 54) { thr = 1; v = 2.0f + (tm - 50); in.spin = 1; }
        if (tm >= 54) thr = 0;
        in.speed = v; in.wheel = tm > 50 && tm < 54 ? 14.0f : v; in.throttle = thr;
        if (argc > 6 && !strcmp(argv[5], "steady")) { in.speed = in.wheel = (float)atof(argv[6]); in.throttle = 1; in.air = in.boost = in.reverse = 0; in.spin = 0; }
        engControl(e, &in, 1.0f / 60.0f);
        t0 = now();
        engRender(e, buf, 800);
        cost += now() - t0;
        for (i = 0; i < 800; i++) {
            float x = buf[i] * 32767.0f;
            short q = (short)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
            fwrite(&q, 2, 1, w);
        }
        total += 800;
        engInfo(e, &n);
        fprintf(c, "%.3f,%.2f,%.2f,%i,%.2f,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u\n", tm, in.speed, thr, n.gear, n.freq, n.src, n.load,
                n.gain[0], n.gain[1], n.gain[2], n.gain[3], n.gain[4], n.gain[5], n.gain[6], n.jumps);
    }
    *(unsigned *)(h + 4) = 36 + total * 2; *(unsigned *)(h + 40) = total * 2;
    fseek(w, 0, SEEK_SET); fwrite(h, 1, 44, w); fclose(w); fclose(c);
    printf("render cost %.2f %% of a core\n", cost / 60.0 * 100.0);
    return 0;
}
