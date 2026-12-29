/* The capture sink (new code, a test aid, default off; 2026-12-29): RCCARSRE_SNDCAP=<file.wav> sends the effects' mix
 * to a 16-bit 48 kHz stereo WAV instead of a device: none is opened, nothing is heard. The game's frame pulls the mix
 * by its own frame time (g_gmp.dt), so with RCCARSRE_FIXEDDT two runs give the same sound at the same sample, faster
 * or slower than real time alike; the channels' clock (snd.c) then runs on the same time. RCCARSRE_SNDCAPSTEMS=1 also
 * writes each bus before the limiter: <file>.fx / .engine / .impact / .msg / .amb / .room.wav. The headers are brought
 * up to date every second, so a run that is ended hard leaves valid files. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sndmix.h"

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...);
#else
void logMsg(const char *fmt, ...);
#endif

#define CAP_RATE 48000
#define CAP_MAX (CAP_RATE * 1800u)  /* half an hour */

typedef struct WAV {
    FILE *f;
    unsigned frames;
} WAV;

static WAV s_out, s_stems[SMB_BUSES + 1];
static double s_time, s_owed;
static unsigned s_hdr;

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v, p[1] = (unsigned char)(v >> 8), p[2] = (unsigned char)(v >> 16), p[3] = (unsigned char)(v >> 24);
}

static void header(WAV *w)
{
    unsigned char h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0,
                           2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0};
    long at;
    if (!w->f)
        return;
    put32(h + 4, 36 + w->frames * 4);
    put32(h + 24, CAP_RATE);
    put32(h + 28, CAP_RATE * 4);
    put32(h + 40, w->frames * 4);
    at = ftell(w->f);
    fseek(w->f, 0, SEEK_SET);
    fwrite(h, 1, sizeof(h), w->f);
    fseek(w->f, at > 44 ? at : 44, SEEK_SET);
    fflush(w->f);
}

static void put(WAV *w, const float *s, int frames)
{
    short pcm[2 * 1024];
    if (!w->f || w->frames >= CAP_MAX)
        return;
    while (frames > 0) {
        int n = frames > 1024 ? 1024 : frames, i;
        for (i = 0; i < 2 * n; i++) {
            float v = s[i] * 32767.0f;
            pcm[i] = (short)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v < 0.0f ? v - 0.5f : v + 0.5f);
        }
        fwrite(pcm, 4, (size_t)n, w->f);
        w->frames += (unsigned)n;
        s += 2 * n;
        frames -= n;
    }
}

static void stem(int bus, const float *s, int frames)
{
    if (bus >= 0 && bus <= SMB_BUSES)
        put(&s_stems[bus], s, frames);
}

int sndCapOn(void)
{
    const char *e = getenv("RCCARSRE_SNDCAP");
    return e && *e;
}

int sndCapOpen(void)
{
    static const char *const names[SMB_BUSES + 1] = {"fx", "engine", "impact", "msg", "amb", "room"};
    const char *e = getenv("RCCARSRE_SNDCAP"), *st = getenv("RCCARSRE_SNDCAPSTEMS");
    char path[1024];
    int i;
    if (!(s_out.f = fopen(e, "wb"))) {
        logMsg("sndcap: %s can't be written: no sound at all", e);
        return 0;
    }
    s_out.frames = 0;
    header(&s_out);
    s_time = s_owed = 0.0;
    if (st && *st == '1') {
        for (i = 0; i <= SMB_BUSES; i++) {
            snprintf(path, sizeof(path), "%s.%s.wav", e, names[i]);
            s_stems[i].f = fopen(path, "wb");
            s_stems[i].frames = 0;
            header(&s_stems[i]);
        }
        smXStems(stem);
    }
    logMsg("sndcap: the sound goes to %s only (RCCARSRE_SNDCAP), no device is opened", e);
    return 1;
}

void sndCapPump(float dt)
{
    static float buf[2 * 1024];
    int n;
    if (!s_out.f)
        return;
    s_time += dt;
    s_owed += (double)dt * CAP_RATE;
    for (n = (int)s_owed, s_owed -= n; n > 0;) {
        int c = n > 1024 ? 1024 : n;
        smMix(buf, c);
        put(&s_out, buf, c);
        n -= c;
    }
    if (s_out.frames - s_hdr >= CAP_RATE) {
        s_hdr = s_out.frames;
        header(&s_out);
        for (n = 0; n <= SMB_BUSES; n++)
            header(&s_stems[n]);
    }
}

unsigned sndCapClock(void)
{
    return (unsigned)(s_time * 1000.0);
}

void sndCapClose(void)
{
    int i;
    if (s_out.f) {
        header(&s_out);
        fclose(s_out.f);
    }
    s_out.f = NULL;
    for (i = 0; i <= SMB_BUSES; i++) {
        if (s_stems[i].f) {
            header(&s_stems[i]);
            fclose(s_stems[i].f);
        }
        s_stems[i].f = NULL;
    }
    smXStems(NULL);
}
