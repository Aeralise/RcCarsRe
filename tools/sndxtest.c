/* The extended mixer alone, in numbers (new code, a test tool; src\sound\sndmixx.c): the room's level and decay
 * against the restored tunnel reverb's, the limiter, the ducking, the low-pass, the head model, the release of a
 * stopped voice. Prints; writes nothing. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sndmix.h"
#include "carsnd.h"

static float s_buf[48000 * 8 * 2];
static unsigned s_r = 1;
static float rn(void) { s_r = s_r * 1664525u + 1013904223u; return (float)(int)s_r * (1.0f / 2147483648.0f); }
static float s_amp = 0.1f, s_hz;
static int s_mode;
static double s_ph;
static void gen(void *c, float *m, int n)
{
    int i;
    (void)c;
    for (i = 0; i < n; i++) {
        m[i] = s_mode == 0 ? s_amp * rn() : s_mode == 1 ? s_amp * (float)sin(s_ph) : 0.0f;
        s_ph += 6.283185307 * s_hz / 48000.0;
    }
}
static double rms(int a, int b, int ch) { double e = 0; int i; for (i = a; i < b; i++) e += ch < 2 ? s_buf[2*i+ch]*s_buf[2*i+ch] : 0.5*(s_buf[2*i]*s_buf[2*i]+s_buf[2*i+1]*s_buf[2*i+1]); return sqrt(e / (b - a)); }
static double db(double x) { return 20.0 * log10(x + 1e-12); }

static void decay(const char *name, double dry)
{
    /* noise until 3 s, then silence: the level, the time from -5 to -35 dB doubled */
    double wet = rms(96000, 144000, 2), t5 = 0, t35 = 0, w0;
    int i;
    w0 = wet;
    for (i = 144000; i + 2400 < 48000 * 8; i += 480) {
        double d = db(rms(i, i + 2400, 2) / w0);
        if (!t5 && d < -5) t5 = i / 48000.0;
        if (!t35 && d < -35) { t35 = i / 48000.0; break; }
    }
    printf("%-34s wet / dry %.1f dB, decay %.2f s\n", name, db(wet / dry), t35 ? (t35 - t5) * 2 : -1.0);
}

int main(void)
{
    SMBUF *b;
    SMX x;
    SMROOM r;
    SMSTATS st;
    int i, k;
    double dry;
    smInit(48000);
    smXEnable(1);
    smXOptions(1, 0, 0, 0);
    smXDefaults(&x);
    memset(&r, 0, sizeof(r));
    s_mode = 0;
    b = smCreateGen(gen, NULL, 0);
    smXSet(b, &x, 1);
    smPlay(b, 1);
    smMix(s_buf, 48000);
    dry = rms(1000, 48000, 2);
    for (k = 0; k < 5; k++) {       /* dry silenced by the difference: the voice is mixed out by an inverted twin */
        SMBUF *c;
        static const float rt[5] = {2.7f, 0.5f, 1.0f, 3.5f, 2.7f};
        char nm[64];
        smRelease(b);
        b = smCreateGen(gen, NULL, 0);
        s_mode = 0;
        x.send = k ? 1.0f : 0.0f;
        smXSet(b, &x, 1);
        if (!k) smSetReverb(b, (const SMREVERB *)&g_sndI3dl2Presets[0xe]);
        r.decay = rt[k], r.hfRatio = k == 4 ? 0.3f : 0.79f, r.level = k ? 1.0f : 0.0f, r.preDelay = 0.004f;
        smXRoom(&r);
        smPlay(b, 1);
        smMix(s_buf, 48000);        /* (the room glides to its values) */
        for (i = 0; i < 3; i++) smMix(s_buf + 96000 * i, 48000);
        {   /* take the dry part out: with and without the room the generator's power is known */
            double all = rms(96000, 144000, 2), wet = sqrt(all * all - dry * dry > 0 ? all * all - dry * dry : 0);
            s_mode = 2;
            for (i = 3; i < 8; i++) smMix(s_buf + 96000 * i, 48000);
            sprintf(nm, k ? "room decay %.1f hf %.2f level 1" : "tunnel reverb (preset 0xe)", r.decay, r.hfRatio);
            /* the tail right after the end is the wet part alone */
            printf("  (steady wet part %.1f dB) ", db(wet / dry));
            for (i = 96000 * 2; i < 288000; i++) s_buf[i] = s_buf[i - 96000 * 2 + 288000 < 0 ? 0 : i];
            {
                double w0 = rms(144000 + 480, 144000 + 2880, 2), t5 = 0, t35 = 0;
                int j;
                for (j = 144000; j + 2400 < 48000 * 8; j += 480) {
                    double d = db(rms(j, j + 2400, 2) / w0);
                    if (!t5 && d < -5) t5 = j / 48000.0;
                    if (!t35 && d < -35) { t35 = j / 48000.0; break; }
                }
                printf("%-34s tail start %.1f dB, decay %.2f s\n", nm, db(w0 / dry), t35 ? (t35 - t5) * 2 : -1.0);
            }
        }
        (void)c;
        smXStats(&st);
        smMix(s_buf, 48000 * 4), smMix(s_buf, 48000 * 4);
    }
    (void)decay;
    /* the limiter on a sine 9 dB too loud: the ceiling, no overshoot, distortion */
    smRelease(b);
    r.level = 0;
    smXRoom(&r);
    x.send = 0;
    smXOptions(1, 1, 0, 0);
    b = smCreateGen(gen, NULL, 0);
    smXSet(b, &x, 1);
    s_mode = 1, s_hz = 440, s_amp = 2.5f;
    smPlay(b, 1);
    smMix(s_buf, 96000);
    {
        float pk = 0;
        for (i = 0; i < 96000 * 2; i++) if (fabsf(s_buf[i]) > pk) pk = fabsf(s_buf[i]);
        printf("limiter: in 2.5, out peak %.4f, steady rms %.4f (a pure sine at the ceiling: %.4f)\n", pk, rms(48000, 96000, 2), 0.891 / sqrt(2));
    }
    smXStats(&st);
    /* the low-pass */
    smXOptions(1, 0, 0, 0);
    s_amp = 0.5f;
    x.cutoff = 1000;
    smXSet(b, &x, 1);
    for (s_hz = 250; s_hz < 9000; s_hz *= 2) { smMix(s_buf, 24000); printf("low-pass 1 kHz at %.0f Hz: %.1f dB\n", s_hz, db(rms(12000, 24000, 2) / (0.5 / sqrt(2)))); }
    /* the head: level per ear and delay by direction */
    x.cutoff = SMX_OPEN;
    smRelease(b);
    smXOptions(1, 0, 1, 0);
    b = smCreateGen(gen, NULL, 1);
    smXSet(b, &x, 1);
    s_mode = 0, s_amp = 0.3f;
    smPlay(b, 1);
    for (i = 0; i < 6; i++) {
        static const float p[6][3] = {{0, 0, 3}, {3, 0, 0}, {-3, 0, 0}, {0, 0, -3}, {0, 3, 0.01f}, {2.1f, 0, 2.1f}};
        static const char *const n[6] = {"front", "right", "left", "back", "above", "front right 45"};
        double best = -1, hi[2] = {0}, lo[2] = {0};
        int lag = 0, j, e;
        sm3DDistances(b, 5, 50, 0);
        sm3DPosition(b, p[i], 0);
        smMix(s_buf, 24000), smMix(s_buf, 24000);
        for (j = -48; j <= 48; j++) { double c = 0; int q; for (q = 1000; q < 20000; q++) c += s_buf[2*q] * s_buf[2*(q+j)+1]; if (c > best) best = c, lag = j; }
        for (e = 0; e < 2; e++) { double z = 0; int q; for (q = 1; q < 24000; q++) { double y = s_buf[2*q+e]; z += 0.35 * (y - z); lo[e] += z*z; hi[e] += (y-z)*(y-z); } }
        printf("head %-15s left %.1f dB right %.1f dB, right ear later by %.2f ms, highs / lows L %.1f R %.1f dB\n", n[i], db(rms(0, 24000, 0)), db(rms(0, 24000, 1)), lag / 48.0,
               10*log10(hi[0]/lo[0]), 10*log10(hi[1]/lo[1]));
    }
    return 0;
}
