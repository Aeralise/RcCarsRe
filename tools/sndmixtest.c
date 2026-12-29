/* Offline test of the software mixer (new code, not part of the game; 2026-11-17; include\sndmix.h). Builds with
 * tools\build_sndmixtest.bat (no audio device is opened, nothing is played):
 *   1. the gain rules: 1/100 dB -> linear, the distance gain at rolloff 0.25 (the game's, 0x4833e0) and 1, the 2D pan;
 *   2. a fly-by: a game sound file (RIFF WAVE PCM, e.g. Sound\Motor_flying2.au) as a looping mono 3D source passing
 *      the listener from left to right at 20 units/s, 5 units in front, min 2 / max 60 (as a car channel), rendered
 *      to a 16-bit 48 kHz stereo WAV for listening, with checks: louder left while left, right while right, loudest
 *      near the middle, pitch up while approaching and down while leaving (Doppler), silence beyond the maximum.
 * Usage: sndmixtest <in.wav|.au> <out.wav> */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sndmix.h"

#define RATE 48000

static unsigned rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static unsigned rd16(const unsigned char *p)
{
    return p[0] | p[1] << 8;
}

static int fails;

static void check(int ok, const char *what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static void wr32(FILE *f, unsigned v)
{
    unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24)};
    fwrite(b, 1, 4, f);
}

static void wr16(FILE *f, unsigned v)
{
    unsigned char b[2] = {(unsigned char)v, (unsigned char)(v >> 8)};
    fwrite(b, 1, 2, f);
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char *file;
    long size;
    unsigned off, ch = 0, bits = 0, rate = 0, dataLen = 0;
    const unsigned char *data = NULL;
    SMBUF *b;
    float lis0[3] = {0, 0, 0}, front[3] = {0, 0, 1}, top[3] = {0, 1, 0};
    int seconds = 6, frames = RATE * seconds, i, block = 480;
    float *mix;
    short *pcm16;
    double energyL[6] = {0}, energyR[6] = {0}, zc[6] = {0};
    if (argc < 3) {
        printf("usage: sndmixtest <in.wav|.au> <out.wav>\n");
        return 2;
    }
    /* 1. the gain rules */
    check(fabsf(smDbGain(0) - 1.0f) < 1e-6f, "0 dB = 1");
    check(fabsf(smDbGain(-600) - 0.501187f) < 1e-4f, "-6 dB = 0.501");
    check(smDbGain(-10000) == 0.0f, "-100 dB (DSBVOLUME_MIN) = silence");
    printf("distance gain, min 2 max 60:   d  rolloff 0.25  rolloff 1\n");
    for (i = 1; i <= 64; i *= 2)
        printf("                              %2d  %.4f (%5.1f dB)  %.4f (%5.1f dB)\n", i,
               smDistanceGain((float)i, 2, 60, 0.25f, 1), 20.0 * log10(smDistanceGain((float)i, 2, 60, 0.25f, 1) + 1e-12),
               smDistanceGain((float)i, 2, 60, 1.0f, 1), 20.0 * log10(smDistanceGain((float)i, 2, 60, 1.0f, 1) + 1e-12));
    check(fabsf(smDistanceGain(4, 2, 60, 1, 1) - 0.5f) < 1e-6f, "rolloff 1: 6 dB per doubling of the distance");
    check(smDistanceGain(61, 2, 60, 1, 1) == 0.0f, "muted beyond the maximum distance");
    check(smDistanceGain(1, 2, 60, 1, 1) == 1.0f, "full inside the minimum distance");
    /* 2. the fly-by */
    f = fopen(argv[1], "rb");
    if (!f) {
        printf("can't open %s\n", argv[1]);
        return 2;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    file = (unsigned char *)malloc((size_t)size);
    if (!file || fread(file, 1, (size_t)size, f) != (size_t)size)
        return 2;
    fclose(f);
    if (size < 12 || memcmp(file, "RIFF", 4) || memcmp(file + 8, "WAVE", 4)) {
        printf("not a RIFF WAVE file\n");
        return 2;
    }
    for (off = 12; off + 8 <= (unsigned)size; off += 8 + ((rd32(file + off + 4) + 1) & ~1u)) {
        unsigned len = rd32(file + off + 4);
        if (!memcmp(file + off, "fmt ", 4) && len >= 16 && rd16(file + off + 8) == 1) {
            ch = rd16(file + off + 10);
            rate = rd32(file + off + 12);
            bits = rd16(file + off + 22);
        } else if (!memcmp(file + off, "data", 4)) {
            data = file + off + 8;
            dataLen = len <= (unsigned)size - off - 8 ? len : (unsigned)size - off - 8;
        }
    }
    if (!data || !ch || !rate) {
        printf("no PCM data\n");
        return 2;
    }
    printf("%s: %u Hz, %u bit, %u ch, %u bytes\n", argv[1], rate, bits, ch, dataLen);
    if (ch == 2) {                  /* (snd.c mixes a 3D file down to mono, monoMix) */
        unsigned n = dataLen / (bits / 8 * 2), k;
        unsigned char *m = (unsigned char *)malloc(n * (bits / 8));
        for (k = 0; k < n; k++) {
            if (bits == 16)
                ((short *)m)[k] = (short)(((const short *)data)[2 * k] / 2 + ((const short *)data)[2 * k + 1] / 2);
            else
                m[k] = (unsigned char)((data[2 * k] + data[2 * k + 1]) / 2);
        }
        data = m;
        dataLen = n * (bits / 8);
        ch = 1;
    }
    smInit(RATE);
    smListenerFactors(0.25f, 1.0f, 1.0f);       /* the game's: rolloff 0.25, distance factor 1 */
    smListener(lis0, front, top, NULL, 0);
    b = smCreate(data, dataLen, (int)ch, (int)bits, (int)rate, 1);
    if (!b) {
        printf("no 3D buffer for this format\n");
        return 2;
    }
    sm3DDistances(b, 2.0f, 60.0f, 0);
    smPlay(b, 1);
    mix = (float *)malloc(sizeof(float) * 2 * (size_t)frames);
    pcm16 = (short *)malloc(sizeof(short) * 2 * (size_t)frames);
    for (i = 0; i < frames; i += block) {
        float t = (float)i / RATE, pos[3], vel[3] = {20.0f, 0.0f, 0.0f};
        int k, sec = i / RATE;
        pos[0] = -60.0f + 20.0f * t;            /* -60 .. +60 in 6 s */
        pos[1] = 0.0f;
        pos[2] = 5.0f;
        sm3DPosition(b, pos, 1);
        sm3DVelocity(b, vel, 1);
        smCommit();
        smMix(mix + 2 * i, block);
        for (k = 0; k < block; k++) {
            float l = mix[2 * (i + k)], r = mix[2 * (i + k) + 1];
            energyL[sec] += l * l;
            energyR[sec] += r * r;
            if (k && (mix[2 * (i + k - 1)] < 0.0f) != (l < 0.0f))
                zc[sec] += 1.0;
        }
    }
    for (i = 0; i < 2 * frames; i++) {
        float v = mix[i] * 32767.0f;
        pcm16[i] = (short)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
    }
    for (i = 0; i < seconds; i++)
        printf("second %d: x %+5.0f .. %+5.0f  rms L %.4f R %.4f  zero crossings %.0f\n", i, -60.0 + 20.0 * i,
               -40.0 + 20.0 * i, sqrt(energyL[i] / RATE), sqrt(energyR[i] / RATE), zc[i]);
    check(energyL[1] > energyR[1] * 2.0, "left louder while the source is left (x -40 .. -20)");
    check(energyR[4] > energyL[4] * 2.0, "right louder while the source is right (x +20 .. +40)");
    check(energyL[2] + energyR[2] > energyL[0] + energyR[0] && energyL[3] + energyR[3] > energyL[5] + energyR[5],
          "loudest near the middle");
    check(zc[1] > zc[4] * 1.05, "Doppler: higher pitch approaching than leaving");
    f = fopen(argv[2], "wb");
    if (f) {
        fwrite("RIFF", 1, 4, f);
        wr32(f, 36 + (unsigned)frames * 4);
        fwrite("WAVEfmt ", 1, 8, f);
        wr32(f, 16);
        wr16(f, 1);
        wr16(f, 2);
        wr32(f, RATE);
        wr32(f, RATE * 4);
        wr16(f, 4);
        wr16(f, 16);
        fwrite("data", 1, 4, f);
        wr32(f, (unsigned)frames * 4);
        fwrite(pcm16, 4, (size_t)frames, f);
        fclose(f);
        printf("written %s\n", argv[2]);
    }
    smRelease(b);
    /* 3. the I3DL2 reverb (added 2026-11-17, [Restored] TunnelReverb): a 0.5 s burst of the same sound in a 2D
     * buffer, 4 s dry, then 4 s with the tunnel's preset 0xe (0x5690e0 + 0xe * 0x30, as SetAllParameters gets it);
     * written to <out>_reverb.wav. Checks: nothing after the burst when dry, a tail when wet that falls with time. */
    {
        static const SMREVERB tunnel = {0, -237, 0.0f, 2.70f, 0.79f, -1214, 0.013f, 395, 0.020f, 100.0f, 100.0f,
                                        5000.0f};
        unsigned burst = rate * (bits / 8) / 2, k;
        int sec = 4, n = RATE * sec, pass;
        double e[2][4] = {{0}};
        char path[1024];
        float *m2 = (float *)malloc(sizeof(float) * 2 * (size_t)n * 2);
        short *p2 = (short *)malloc(sizeof(short) * 2 * (size_t)n * 2);
        if (burst > dataLen)
            burst = dataLen;
        for (pass = 0; pass < 2; pass++) {
            SMBUF *v = smCreate(data, burst, (int)ch, (int)bits, (int)rate, 0);
            if (!v)
                return 2;
            smSetVolume(v, -300);
            if (pass)
                smSetReverb(v, &tunnel);
            smPlay(v, 0);
            for (i = 0; i < n; i += block) {
                smMix(m2 + 2 * ((size_t)pass * n + i), block);
                for (k = 0; k < (unsigned)block; k++) {
                    float l = m2[2 * ((size_t)pass * n + i + k)], r = m2[2 * ((size_t)pass * n + i + k) + 1];
                    e[pass][(i + (int)k) / RATE] += l * l + r * r;
                }
            }
            smRelease(v);
        }
        {   /* the level: white noise, steady (looping), dry vs. with the reverb, the second second's rms */
            static short noise[RATE * 2];
            double en[2] = {0, 0};
            unsigned seed = 1;
            for (k = 0; k < RATE * 2; k++) {
                seed = seed * 1103515245u + 12345u;
                noise[k] = (short)((int)(seed >> 16 & 0x7fff) - 0x4000);
            }
            for (k = 0; k < 2; k++) {
                SMBUF *v = smCreate(noise, sizeof(noise), 1, 16, RATE, 0);
                int j, q;
                smSetVolume(v, -600);
                if (k)
                    smSetReverb(v, &tunnel);
                smPlay(v, 1);
                for (j = 0; j < RATE * 2; j += block) {
                    smMix(m2, block);
                    for (q = 0; j >= RATE && q < block; q++)
                        en[k] += m2[2 * q] * m2[2 * q];
                }
                smRelease(v);
            }
            printf("reverb level on white noise: dry rms %.4f, with preset 0xe %.4f (%.1f dB more)\n",
                   sqrt(en[0] / RATE), sqrt(en[1] / RATE), 10.0 * log10(en[1] / en[0]));
            for (k = 0; k < 4; k++)     /* (the reverb's tail rings out before the burst test) */
                smMix(m2, RATE);
        }
        for (pass = 0; pass < 2; pass++)
            printf("reverb %s: rms per second %.5f %.5f %.5f %.5f\n", pass ? "preset 0xe" : "off       ",
                   sqrt(e[pass][0] / RATE), sqrt(e[pass][1] / RATE), sqrt(e[pass][2] / RATE), sqrt(e[pass][3] / RATE));
        check(e[0][1] + e[0][2] + e[0][3] == 0.0, "dry: silence after the burst");
        check(e[1][1] > e[1][0] * 0.001 && e[1][1] > 1e-6, "reverb: a tail after the burst");
        check(e[1][2] < e[1][1] && e[1][3] < e[1][2], "reverb: the tail decays");
        check(e[1][0] > e[0][0], "reverb: louder than dry during the burst (lReverb +3.95 dB)");
        for (i = 0; i < 2 * n * 2; i++) {
            float v = m2[i] * 32767.0f;
            p2[i] = (short)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
        }
        _snprintf(path, sizeof(path), "%s", argv[2]);
        path[sizeof(path) - 1] = 0;
        if (strlen(path) > 4 && !_stricmp(path + strlen(path) - 4, ".wav"))
            path[strlen(path) - 4] = 0;
        strncat(path, "_reverb.wav", sizeof(path) - strlen(path) - 1);
        f = fopen(path, "wb");
        if (f) {
            fwrite("RIFF", 1, 4, f);
            wr32(f, 36 + (unsigned)n * 2 * 4);
            fwrite("WAVEfmt ", 1, 8, f);
            wr32(f, 16);
            wr16(f, 1);
            wr16(f, 2);
            wr32(f, RATE);
            wr32(f, RATE * 4);
            wr16(f, 4);
            wr16(f, 16);
            fwrite("data", 1, 4, f);
            wr32(f, (unsigned)n * 2 * 4);
            fwrite(p2, 4, (size_t)n * 2, f);
            fclose(f);
            printf("written %s (4 s dry, then 4 s with the reverb)\n", path);
        }
    }
    smTerm();
    printf("%d failed\n", fails);
    return fails ? 1 : 0;
}
