/* The pads' feedback tested without the game and without a pad (src\modern\padfx.c, padhid.c's trigger effects): every
 * surface, slide and event rendered into WAV files with their levels, and checks of what must hold - no clipping, no
 * clicks, silence in the air and after a stop, the side of a hit, the frame rate's independence, the triggers' bytes.
 * padfxtest <folder>: writes there; the exit code is the number of failed checks. Built by build_padfxtest.bat. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "padfx.h"
#include "gamepad.h"

static int s_fail;
static char s_dir[400];
static const PFXGAIN s_gain = {1.0f, 1.0f, 1.0f, 1.0f};

static void check(int ok, const char *what)
{
    if (!ok)
        s_fail++;
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

static void put(FILE *f, unsigned v, int n)
{
    while (n--)
        fputc((int)(v & 255), f), v >>= 8;
}

static void wav(const char *name, const float *s, int n)
{
    char path[500];
    FILE *f;
    int i;
    snprintf(path, sizeof(path), "%s/%s.wav", s_dir, name);
    for (i = (int)strlen(s_dir); path[i]; i++)
        if (path[i] == ' ')
            path[i] = '_';
    if (!(f = fopen(path, "wb")))
        return;
    fwrite("RIFF", 1, 4, f), put(f, 36u + (unsigned)n * 4u, 4), fwrite("WAVEfmt ", 1, 8, f);
    put(f, 16, 4), put(f, 1, 2), put(f, 2, 2), put(f, PFX_RATE, 4), put(f, PFX_RATE * 4, 4), put(f, 4, 2), put(f, 16, 2);
    fwrite("data", 1, 4, f), put(f, (unsigned)n * 4u, 4);
    for (i = 0; i < 2 * n; i++)
        put(f, (unsigned)(int)(s[i] * 32767.0f) & 0xffffu, 2);
    fclose(f);
}

static float rms(const float *s, int n, int ch)
{
    double a = 0;
    int i;
    for (i = 0; i < n; i++)
        a += (double)s[2 * i + ch] * s[2 * i + ch];
    return n ? (float)sqrt(a / n) : 0.0f;
}

static float peak(const float *s, int n, int ch)
{
    float m = 0;
    int i;
    for (i = 0; i < n; i++)
        m = fabsf(s[2 * i + ch]) > m ? fabsf(s[2 * i + ch]) : m;
    return m;
}

static void drive(PFXCAR *c, int surf, float speed)
{
    int i;
    memset(c, 0, sizeof(*c));
    c->run = 1;
    c->speed = speed;
    for (i = 0; i < 2; i++)
        c->side[i].surf = surf, c->side[i].contact = 1.0f, c->side[i].turn = speed;
}

/* a front wheel for sec seconds at fps: how long it vibrated (s), its highest level, how often the output changed */
static float wheelRun(PFXWHEEL *w, const PFXWHEELIN *in, float sec, int fps, int *top, int *changes)
{
    int i, n = (int)(sec * (float)fps), on = 0, l = w->level, h = w->hz;
    *top = *changes = 0;
    for (i = 0; i < n; i++) {
        pfxWheelStep(w, in, 1.0f / (float)fps);
        on += w->hz > 0;
        *top = w->level > *top ? w->level : *top;
        *changes += w->level != l || w->hz != h;
        l = w->level, h = w->hz;
    }
    return (float)on / (float)fps;
}

static int vib(const PFXWHEEL *l, const PFXWHEEL *r, int role0, int role1, float pull0, float pull1, unsigned char *o,
               unsigned char *u)       /* the triggers' bytes: bit 0 R2 vibrates, bit 1 L2 */
{
    PFXTRIG t;
    memset(&t, 0, sizeof(t));
    t.role[0] = role0, t.role[1] = role1, t.strength = 1, t.surf = PFXS_GRAVEL, t.pull[0] = pull0, t.pull[1] = pull1;
    pfxWheelsBoth(l, r, &t.level, &t.hz);
    pfxTriggers(&t, o, u);
    return (o[0] == 0x26) | (u[0] == 0x26) << 1;
}

/* the front wheels on the triggers: nothing vibrates unless that wheel turns on the ground */
static void wheels(void)
{
    static const PFXWHEEL zero;
    PFXWHEEL l = zero, r = zero;
    PFXWHEELIN in;
    unsigned char o[11], u[11];
    float on;
    int s, top, ch, fps, lv[2];
    memset(&in, 0, sizeof(in));
    in.surf = PFXS_GRAVEL, in.load = 0.5f, in.slip = 1.0f, in.kick = 1.0f;
    on = wheelRun(&r, &in, 3, 60, &top, &ch);       /* (full gas against a wall with this wheel still; the countdown) */
    check(on == 0 && top == 0 && vib(&l, &r, PFXT_THROTTLE, PFXT_BRAKE, 1, 0, o, u) == 0 && o[0] == 0x21,
          "a standing wheel (slip and bump asked for): no vibration, the resistance stays");
    in.kick = 0, in.slip = 0, in.v = 0.45f;
    check(wheelRun(&r, &in, 1, 60, &top, &ch) == 0, "creeping under the threshold: none");
    in.v = 8;
    on = wheelRun(&r, &in, 2, 60, &top, &ch);
    check(on > 1.8f && vib(&l, &r, PFXT_THROTTLE, PFXT_BRAKE, 1, 0, o, u) == 1, "only the right front wheel turns: the gas trigger vibrates");
    check(vib(&r, &l, PFXT_THROTTLE, PFXT_BRAKE, 1, 0, o, u) == 1, "only the left front wheel turns: the gas trigger vibrates");
    check(vib(&r, &r, PFXT_THROTTLE, PFXT_BRAKE, 0, 0, o, u) == 1 && vib(&r, &r, PFXT_THROTTLE, PFXT_BRAKE, 1, 1, o, u) == 1 && u[0] == 0x21,
          "the brake never vibrates, pulled or not");
    check(vib(&r, &r, PFXT_BRAKE, PFXT_THROTTLE, 0, 1, o, u) == 2, "other bindings: the vibration follows the gas");
    check(vib(&r, &r, PFXT_BOOST, PFXT_JUMP, 0, 0, o, u) == 0 && o[0] == 0x21 && u[0] == 0x25, "no gas on a trigger: none vibrates");
    {
        PFXWHEEL a = r, b = r;
        int lv, hz;
        a.level = 2, a.hz = 45, b.level = 4, b.hz = 30;
        pfxWheelsBoth(&a, &b, &lv, &hz);
        check(lv == 4 && hz == 30, "the stronger front wheel leads");
    }
    in.v = 0;                                       /* the brakes lock it */
    pfxWheelStep(&r, &in, 1.0f / 60);
    check(r.level == 0 && r.hz == 0, "locked: silent in the same frame");
    in.v = 8, wheelRun(&r, &in, 1, 60, &top, &ch);
    in.surf = PFXS_NONE;
    pfxWheelStep(&r, &in, 1.0f / 60);
    check(r.level == 0 && r.hz == 0, "in the air: silent in the same frame");
    in.surf = PFXS_ASPHALT;
    check(wheelRun(&r, &in, 3, 60, &top, &ch) == 0, "asphalt: only the resistance");
    in.kick = 1;
    on = wheelRun(&r, &in, 0.3f, 60, &top, &ch);
    check(on > 0.08f && on < 0.15f && top >= 3, "a bump on asphalt: one short kick");
    in.kick = 0;
    for (fps = 0; fps < 2; fps++) {                 /* 30 and 500 fps end at the same */
        r = zero, in.surf = PFXS_WOOD, in.v = 7;
        wheelRun(&r, &in, 2, fps ? 500 : 30, &top, &ch);
        lv[fps] = r.level * 100 + r.hz;
    }
    check(lv[0] == lv[1], "30 and 500 fps: the same level and rate");
    in.v = (float)sqrt(-1.0), in.load = in.slip = in.v;
    check(wheelRun(&r, &in, 1, 60, &top, &ch) < 0.1f, "a NaN: no vibration");
    printf("the front wheels on the triggers: level / Hz at 2, 5, 8, 12 m/s; changes of a speed wobbling 7 .. 8 m/s for 10 s\n");
    for (s = 1; s < PFXS_COUNT; s++) {
        static const float vs[4] = {2, 5, 8, 12};
        int i, n = 0;
        printf("  %-10s", pfxSurfName(s));
        in.surf = s, in.load = 0.5f, in.slip = 0;
        for (i = 0; i < 4; i++) {
            r = zero, in.v = vs[i];
            wheelRun(&r, &in, 1, 60, &top, &ch);
            printf("  %i / %2i", r.level, r.hz);
        }
        for (i = 0; i < 600; i++) {
            int a = r.level * 100 + r.hz;
            in.v = 7.5f + 0.5f * sinf((float)i * 0.1f);
            pfxWheelStep(&r, &in, 1.0f / 60);
            n += i > 30 && a != r.level * 100 + r.hz;
        }
        printf("   changes %i\n", n);
        check(n <= 4, "steady driving sends next to nothing");
    }
}

#define SEC PFX_RATE
static float s_buf[2 * 60 * SEC], s_buf2[2 * 60 * SEC];

/* TriggerWheels 1: single pulses only. n: how many began; the longest one in s */
static int pulses(PFXWHEEL *w, PFXWHEELIN *in, float v0, float v1, float slip0, float slip1, float sec, int fps, float *longest)
{
    int i, n = 0, was = w->hz > 0, len = 0, N = (int)(sec * (float)fps);
    for (*longest = 0, i = 0; i < N; i++) {
        float k = (float)i / (float)N;
        in->v = v0 + (v1 - v0) * k, in->slip = slip0 + (slip1 - slip0) * k;
        pfxWheelStep(w, in, 1.0f / (float)fps);
        n += w->hz > 0 && !was;
        was = w->hz > 0;
        len = was ? len + 1 : 0;
        *longest = (float)len / (float)fps > *longest ? (float)len / (float)fps : *longest;
        in->kick = 0;
    }
    return n;
}

static void singles(void)
{
    static const PFXWHEEL zero;
    PFXWHEEL w = zero;
    PFXWHEELIN in;
    PFXTRIG t;
    unsigned char o[11], u[11];
    float len;
    int fps, s, n;
    memset(&in, 0, sizeof(in));
    in.single = 1, in.load = 0.5f;
    for (n = 0, s = 1; s < PFXS_COUNT; s++)
        in.surf = s, w = zero, n += pulses(&w, &in, 0, 14, 0, 0, 6, 60, &len);
    check(n == 0, "single: an acceleration to 14 m/s without a slip, every ground: no vibration at all");
    for (fps = 30; fps <= 500; fps += 470) {
        in.surf = PFXS_GRAVEL, w = zero;
        n = pulses(&w, &in, 0, 10, 1, 0, 4, fps, &len);
        printf("  (wheelspin start at %i fps: %i pulse, %.0f ms at %i Hz)\n", fps, n, 1000 * len, 15);
        check(n == 1 && len < 0.1f, "single: a start with spinning wheels: one short pulse");
        check(pulses(&w, &in, 5, 5, 1, 1, 5, fps, &len) == 1, "single: they break loose again and spin on for 5 s: one more");
        w = zero, in.kick = 1;
        check(pulses(&w, &in, 8, 8, 0, 0, 1, fps, &len) == 1 && len < 0.1f, "single: a bump: one short pulse");
    }
    w = zero, in.kick = 1;
    check(pulses(&w, &in, 0, 0, 1, 1, 1, 60, &len) == 0, "single: a standing or locked wheel: none");
    w = zero, in.surf = PFXS_NONE, in.kick = 1;
    check(pulses(&w, &in, 8, 8, 1, 1, 1, 60, &len) == 0, "single: in the air, or TriggerWheels 0: none");
    w = zero, in.surf = PFXS_GRAVEL, in.v = 8, in.slip = 0, in.kick = 1;
    pfxWheelStep(&w, &in, 0.016f);
    check(w.level >= 2 && w.level <= 3 && w.hz == 15, "single: a full bump is level 3 of 8 at most");
    memset(&t, 0, sizeof(t));
    t.strength = 1, t.surf = PFXS_GRAVEL, t.speed = 8, t.role[0] = PFXT_THROTTLE, t.role[1] = PFXT_BRAKE, t.pull[0] = 1;
    pfxTriggers(&t, o, u);
    check(o[0] == 0x21 && u[0] == 0x21, "single: between the pulses the gas has its resistance");
    t.level = w.level, t.hz = w.hz, t.pull[0] = 0, t.pull[1] = 1;
    pfxTriggers(&t, o, u);
    check(o[0] == 0x26 && u[0] == 0x21, "single: braking: a pulse is on the gas, never on the brake");
    t.reverse = 1;
    pfxTriggers(&t, o, u);
    check(u[0] == 0x21, "single: driving backwards: the brake's trigger has the gas's resistance, no pulse");
    t.reverse = 0, t.role[0] = PFXT_THROTTLEBOOST, t.boostReady = 1, t.pull[0] = 1;
    pfxTriggers(&t, o, u);
    check(o[0] != 0x26, "single: gas and booster on one trigger, pressed to the step: the step stays, no pulse");
    t.boostFiring = 1;
    pfxTriggers(&t, o, u);
    check(o[0] == 0x26, "single: .. while it fires: a pulse is felt");
    t.level = t.hz = 0;
    pfxTriggers(&t, o, u);
    check(o[0] != 0x26, "single: .. and nothing goes on after it");
}

/* an acceleration to 14 m/s with a spinning start: no clipping, no gap, and no note that rises with the speed */
static double toneOf(const float *s, int n, float hz)      /* the share of the energy within +-6 Hz */
{
    double all = 0, in = 0, f;
    int i;
    for (i = 0; i < n; i++)
        all += (double)s[2 * i] * s[2 * i];
    for (f = hz - 6; f <= hz + 6; f += (double)PFX_RATE / n) {
        double re = 0, im = 0;
        for (i = 0; i < n; i++)
            re += s[2 * i] * cos(6.283185307 * f * i / PFX_RATE), im += s[2 * i] * sin(6.283185307 * f * i / PFX_RATE);
        in += 2 * (re * re + im * im) / n;
    }
    return all > 0 ? in / all : 0;
}

static void accelerate(void)
{
    static PADFX p;
    PFXCAR c;
    int i, k, n = 0, gap = 0, zeros = 0, worst = 0;
    float a[3];
    double most = 0, f;
    memset(&c, 0, sizeof(c));
    pfxInit(&p, 9);
    c.run = c.engine = 1;
    for (i = 0; i < 7 * 60; i++) {
        float t = (float)i / 60.0f - 0.5f, v = t > 0 ? 14.0f * (1.0f - expf(-t / 1.6f)) : 0.0f, slip = t > 0 ? expf(-t / 0.5f) : 0.0f;
        c.speed = v, c.throttle = t > 0 ? 1.0f : 0.0f, c.revs = (v + 4 * slip) / 10.0f > 1.0f ? 1.0f : (v + 4 * slip) / 10.0f;
        for (k = 0; k < 2; k++)
            c.side[k].surf = PFXS_ASPHALT, c.side[k].contact = 1, c.side[k].spin = slip, c.side[k].turn = v + 4 * slip;
        pfxSetCar(&p, &c, &s_gain);
        pfxRender(&p, s_buf + 2 * n, SEC / 60), n += SEC / 60;
    }
    wav("accelerate", s_buf, n);
    for (i = 2 * SEC / 3; i < n; i++) {
        zeros = s_buf[2 * i] == 0.0f ? zeros + 1 : 0;
        gap = zeros > gap ? zeros : gap;
        worst += fabsf(s_buf[2 * i]) > 0.99f;
    }
    check(worst == 0 && gap < 4, "acceleration: no clipping, no gap");
    for (f = 50; f < 175; f += 4) {
        double e = toneOf(s_buf + 2 * 3 * SEC, SEC, (float)f);
        most = e > most ? e : most;
    }
    a[0] = rms(s_buf + 2 * SEC, SEC, 0), a[1] = rms(s_buf + 2 * 3 * SEC, SEC, 0), a[2] = rms(s_buf + 2 * 5 * SEC, SEC, 0);
    printf("  (acceleration on asphalt: rms %.3f %.3f %.3f in seconds 1, 3, 5; the strongest note has %.0f %% of second 3)\n", a[0],
           a[1], a[2], 100 * most);
    check(most < 0.6, "acceleration: no steady note");
}

/* the menus' ticks, the car's feedback off as in the menus and in the paused race: heard one by one, different from each
 * other, the side, fast stepping without a build-up, the strength; menu.wav: move x 3, value left / right, stop, accept,
 * back, refused, then ten steps 80 ms apart */
static void menus(void)
{
    static const int seq[9] = {PFXE_MENUMOVE, PFXE_MENUMOVE, PFXE_MENUMOVE, PFXE_MENUMOVE, PFXE_MENUMOVE, PFXE_MENUSTOP,
                               PFXE_MENUPRESS, PFXE_MENUBACK, PFXE_MENUDENY};
    static const float side[9] = {0, 0, 0, -1, 1, 1, 0, 0, 0};
    static PADFX p;
    PFXCAR c;
    float pk[PFXE_COUNT] = {0}, one = 0, most = 0, low = 9, a, b;
    int i, e, n = 0, half = SEC / 2, step = SEC * 80 / 1000;
    memset(&c, 0, sizeof(c));
    pfxInit(&p, 3);
    pfxSetCar(&p, &c, &s_gain);             /* (run 0) */
    pfxRender(&p, s_buf, half), n = half;
    printf("menus: peak, length to 5 %%, rms over 100 ms\n");
    for (i = 0; i < 9; i++) {
        float *s = s_buf + 2 * n;
        int k, last = 0;
        e = seq[i];
        pfxEvent(&p, e, 1.0f, side[i], 0, 0);
        pfxRender(&p, s, half), n += half;
        a = peak(s, half, 0), b = peak(s, half, 1);
        pk[e] = a > b ? a : b;
        for (k = 0; k < half; k++)
            if (fabsf(s[2 * k]) > 0.05f * pk[e] || fabsf(s[2 * k + 1]) > 0.05f * pk[e])
                last = k;
        printf("  %-14s left %.3f right %.3f  %4.0f ms  rms %.3f\n", pfxEventName(e), a, b, last * 1000.0 / SEC,
               rms(s, SEC / 10, side[i] > 0));
        if (side[i] != 0.0f)
            check(side[i] < 0 ? a > 3 * b : b > 3 * a, "the value's side");
        check(peak(s + 2 * (half - 100), 100, 0) < 0.003f, "over within half a second");
    }
    check(pk[PFXE_MENUMOVE] > 0.33f && pk[PFXE_MENUMOVE] < 0.47f, "move 0.35 - 0.45");
    check(pk[PFXE_MENUPRESS] > 0.58f && pk[PFXE_MENUPRESS] < 0.72f, "accept 0.6 - 0.7");
    check(pk[PFXE_MENUBACK] > 0.40f && pk[PFXE_MENUBACK] < 0.50f, "back about 0.45");
    one = pk[PFXE_MENUMOVE];
    for (i = 0; i < 10; i++) {
        float *s = s_buf + 2 * n;
        pfxEvent(&p, PFXE_MENUMOVE, 1.0f, 0, 0, 0);
        pfxRender(&p, s, step), n += step;
        a = peak(s, step, 0);
        most = a > most ? a : most, low = a < low ? a : low;
        check(rms(s + 2 * (step - 60), 60, 0) < 0.02f, "a gap between two fast steps");
    }
    check(most < one * 1.05f && low > one * 0.95f, "fast stepping: every step the same, no build-up");
    pfxRender(&p, s_buf + 2 * n, half), n += half;
    wav("menu", s_buf, n);
    for (most = 0, i = 0; i < 40; i++) {        /* (a wild press every 16 ms) */
        pfxEvent(&p, i & 1 ? PFXE_MENUPRESS : PFXE_MENUBACK, 1.0f, 0, 0, 0);
        pfxRender(&p, s_buf, 48);
        a = peak(s_buf, 48, 0);
        most = a > most ? a : most;
    }
    check(most < 0.8f, "presses on every frame: no build-up");
    pfxRender(&p, s_buf, half);
    pfxEvent(&p, PFXE_MENUMOVE, 0.5f, 0, 0, 0);
    pfxRender(&p, s_buf, half);
    a = peak(s_buf, half, 0);
    check(a > 0.45f * one && a < 0.55f * one, "HapticsMenu 0.5: half as strong");
    pfxEvent(&p, PFXE_CAR, 1.0f, 0, 0, 0);
    pfxRender(&p, s_buf, half);
    check(peak(s_buf, half, 0) == 0.0f, "a car's hit stays silent while its feedback is off");
}

/* 3, 2, 1, GO: how long at how much, each stronger than the one before, GO the largest, over a full engine too; the
 * stream's lead-in and how long it runs on */
static void countdown(void)
{
    static PADFX p;
    PFXCAR c;
    float e[4], last = 0, a;
    int i, k, n = 0, body[4], first;
    memset(&c, 0, sizeof(c)), c.run = 1;
    pfxInit(&p, 3);
    pfxSetCar(&p, &c, &s_gain);
    pfxAwake(&p, 0, 1.0f);
    pfxRender(&p, s_buf, SEC / 2), n = SEC / 2;
    check(peak(s_buf, n, 0) == 0.0f && pfxStreaming(&p), "kept awake: silence, but the stream runs");
    for (i = 0; i < 4; i++, n += SEC) {
        float *s = s_buf + 2 * n;
        pfxEvent(&p, i < 3 ? PFXE_TICK : PFXE_GO, i < 3 ? (float)(i + 1) / 3 : 1.0f, 0, 0, 0);
        pfxRender(&p, s, SEC);
        for (e[i] = 0, body[i] = 0, k = 0; k < 2 * SEC; k++)
            e[i] += s[k] * s[k];
        for (k = 0; k + 30 <= SEC; k += 30)     /* 10 ms windows with half the peak */
            body[i] += peak(s + 2 * k, 30, 0) > 0.5f * peak(s, SEC, 0) ? 10 : 0;
        printf("  countdown %-4s peak %.3f, over half of it for %i ms, rms over 0.6 s %.3f\n", i == 0 ? "3" : i == 1 ? "2" :
               i == 2 ? "1" : "GO", peak(s, SEC, 0), body[i], rms(s, SEC * 6 / 10, 0));
        check(e[i] > last * 1.1f, "each step stronger than the one before");
        check(i < 3 ? body[i] >= 150 && body[i] <= 230 : body[i] >= 380 && body[i] <= 620, "its length");
        last = e[i];
    }
    check(e[3] > 2 * e[2], "GO is the largest by far");
    wav("countdown", s_buf, n);
    pfxRender(&p, s_buf, 3 * SEC);
    check(!pfxStreaming(&p), "the stream sleeps some seconds later");
    pfxEvent(&p, PFXE_MENUMOVE, 1.0f, 0, 0, 0);
    pfxRender(&p, s_buf, SEC / 2);
    for (first = 0; first < SEC / 2 && fabsf(s_buf[2 * first]) < 0.02f; first++)
        ;
    check(first >= PFX_LEAD && first < PFX_LEAD + 40, "asleep: the lead-in, then the click");
    pfxEvent(&p, PFXE_MENUMOVE, 1.0f, 0, 0, 0);
    pfxRender(&p, s_buf, SEC / 2);
    for (first = 0; first < SEC / 2 && fabsf(s_buf[2 * first]) < 0.02f; first++)
        ;
    check(first < 40, "awake: the click at once");
    c.run = 0;
    pfxAwake(&p, 0, 5.0f), pfxAwake(&p, 1, 0.5f);
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, SEC / 4);
    a = (float)pfxStreaming(&p);
    pfxRender(&p, s_buf, SEC);
    check(a > 0 && !pfxStreaming(&p), "feedback off: only the menus keep it awake, and not for long");
    c.run = 1, c.engine = 1, c.revs = 1, c.throttle = 1;
    pfxInit(&p, 3);
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, SEC);
    a = rms(s_buf + SEC, SEC / 2, 0);
    pfxEvent(&p, PFXE_TICK, 0.34f, 0, 0, 0);
    pfxRender(&p, s_buf, SEC / 5);
    printf("  engine at full revs rms %.3f, the 3 over it %.3f\n", a, rms(s_buf, SEC / 5, 0));
    check(rms(s_buf, SEC / 5, 0) > 3 * a, "the engine does not cover the countdown");
}

/* ---- PadSpeaker: the mixer of the hits' recordings ---- */

static void tiny(int n, float *out)      /* a stand-in recording: noise that dies away, to full scale */
{
    unsigned r = 12345;
    int i;
    for (i = 0; i < n; i++) {
        r = r * 1664525u + 1013904223u;
        out[i] = ((float)(r >> 16) / 32768.0f - 1.0f) * expf(-6.0f * (float)i / (float)n);
    }
    out[0] = 0.9f, out[n - 1] = 0.9f;       /* (hard edges on purpose) */
}

static float jump(const float *s, int n)                /* the largest step between two samples */
{
    float m = 0;
    int i;
    for (i = 1; i < n; i++)
        m = fabsf(s[i] - s[i - 1]) > m ? fabsf(s[i] - s[i - 1]) : m;
    return m;
}

static double energy(const float *s, int n)
{
    double e = 0;
    int i;
    for (i = 0; i < n; i++)
        e += (double)s[i] * s[i];
    return e;
}

static void speaker(void)
{
    enum { SPKR = 48000 };
    static float rec[44100], sine[44100], a[2 * SPKR], b[2 * SPKR];
    static PSPKMIX m;
    int i, k, last;
    double e[3];
    tiny(44100, rec);
    for (i = 0; i < 44100; i++)
        sine[i] = sinf(6.2831853f * 200.0f * (float)i / 44100.0f + 1.5f);   /* (starts and ends off zero) */
    memset(&m, 0, sizeof(m));
    pspkRender(&m, SPKR, a, SPKR);
    check(peak(a, SPKR / 2, 0) == 0.0f && !pspkBusy(&m), "speaker: silent with nothing to play");
    for (k = 0; k < 3; k++) {
        pspkCut(&m);
        pspkPlay(&m, rec, 44100, 44100, SPKR, 1.0f, pspkHitGain((float)k * 0.5f), 0.0f);
        pspkRender(&m, SPKR, a, 2 * SPKR);
        e[k] = energy(a, 2 * SPKR);
    }
    printf("  (hits of strength 0, 0.5, 1: %.1f %.1f %.1f dB)\n", 10 * log10(e[0] / e[2]), 10 * log10(e[1] / e[2]), 0.0);
    check(e[1] > 2.0 * e[0] && e[2] > 2.0 * e[1], "speaker: a harder hit is louder");
    pspkCut(&m);
    pspkPlay(&m, sine, 44100, 44100, SPKR, 1.0f, 0.9f, 0.0f);
    pspkRender(&m, SPKR, a, 2 * SPKR);
    for (last = 2 * SPKR - 1; last > 0 && a[last] == 0.0f; last--)
        ;
    check(abs(last - SPKR) < 60, "speaker: the length is the recording's (1 s)");
    check(jump(a, 2 * SPKR) < 0.06f, "speaker: no click at the edges of a sound");
    pspkCut(&m);
    pspkPlay(&m, sine, 44100, 44100, SPKR, 1.0f, 0.9f, 0.0f);
    pspkRender(&m, SPKR, a, 7000);
    pspkStop(&m);
    pspkRender(&m, SPKR, a + 7000, 2 * SPKR - 7000);
    check(jump(a, 2 * SPKR) < 0.06f && energy(a + 7000 + SPKR / 50, SPKR) == 0.0, "speaker: a stop fades out within 20 ms");
    pspkCut(&m);
    for (i = 0; i < 40; i++) {                          /* 40 hits in 0.8 s: more than there are voices */
        pspkPlay(&m, sine, 44100, 44100, SPKR, 1.0f, 1.0f, 0.0f);
        pspkRender(&m, SPKR, a + i * SPKR / 50, SPKR / 50);
    }
    pspkRender(&m, SPKR, a + 40 * SPKR / 50, 2 * SPKR - 40 * SPKR / 50);
    for (i = 0, k = 0; i < 2 * SPKR; i++)
        k += fabsf(a[i]) > 0.9501f;
    printf("  (40 hits at once: largest step %.3f, over the ceiling %i)\n", jump(a, 2 * SPKR), k);
    check(k == 0, "speaker: many hits at once do not clip");
    check(!pspkBusy(&m), "speaker: and it is quiet afterwards");
    pspkCut(&m);
    pspkPlay(&m, rec, 44100, 44100, SPKR, 1.06f, 0.7f, 5000.0f);
    pspkRender(&m, SPKR, a, 2 * SPKR);
    pspkCut(&m);
    pspkPlay(&m, rec, 44100, 44100, SPKR, 1.06f, 0.7f, 5000.0f);
    for (i = 0; i < 2 * SPKR; i += 37)
        pspkRender(&m, SPKR, b + i, 2 * SPKR - i < 37 ? 2 * SPKR - i : 37);
    check(!memcmp(a, b, sizeof(a)), "speaker: the same whatever the block size");
}

/* the USB report with and without the speaker */
static void speakerReport(void)
{
    PADOUT o;
    unsigned char a[78], b[78];
    int i, other = 0;
    memset(&o, 0, sizeof(o));
    padHidOutput(PADHID_DUALSENSE, 0, &o, 0, a, 48);
    o.speaker = 1;
    padHidOutput(PADHID_DUALSENSE, 0, &o, 0, b, 48);
    for (i = 0; i < 48; i++)
        other += a[i] != b[i] && i != 1 && i != 2 && i != 6 && i != 8 && i != 38;
    check((b[1] ^ a[1]) == 0xa0 && (b[2] ^ a[2]) == 0x80 && b[6] == 0x64 && b[8] == 0x30 && b[38] == 2 && !other,
          "speaker: the USB report's bytes");
    o.speaker = 0;
    padHidOutput(PADHID_DUALSENSE, 1, &o, 3, a, 78);
    o.speaker = 1;
    padHidOutput(PADHID_DUALSENSE, 1, &o, 3, b, 78);
    check(!memcmp(a, b, 78), "speaker: nothing in the Bluetooth report");
}

int main(int argc, char **argv)
{
    static PADFX p, q;
    PFXCAR c;
    int s, e, i, j, n;
    float hitMin = 9, roadMax = 0;
    char t[200];
    snprintf(s_dir, sizeof(s_dir), "%s", argc > 1 ? argv[1] : ".");
    menus();
    countdown();
    printf("ground at 8 m/s: rms / peak (left), as tuned\n");
    for (s = 1; s < PFXS_COUNT; s++) {      /* 1 s standing, 3 s from 0 to 14 m/s, 4 s at 8 m/s */
        pfxInit(&p, 77);
        n = 8 * SEC;
        for (i = 0; i < n; i += 50) {
            float tm = (float)i / SEC, v = tm < 1 ? 0 : tm < 4 ? (tm - 1) / 3 * 14 : 8;
            drive(&c, s, v);
            pfxSetCar(&p, &c, &s_gain);
            pfxRender(&p, s_buf + 2 * i, 50);
        }
        snprintf(t, sizeof(t), "surf_%02i_%s", s, pfxSurfName(s));
        wav(t, s_buf, n);
        printf("  %-10s rms %.3f peak %.3f   standing peak %.4f\n", pfxSurfName(s), rms(s_buf + 2 * 5 * SEC, 3 * SEC, 0),
               peak(s_buf + 2 * 4 * SEC, 4 * SEC, 0), peak(s_buf, SEC * 9 / 10, 0));
        roadMax = peak(s_buf, n, 0) > roadMax ? peak(s_buf, n, 0) : roadMax;
        if (peak(s_buf, SEC * 9 / 10, 0) > 0.003f)
            check(0, "standing on the ground is silent");
    }
    printf("slides (hard / loose), engine, booster, water, rain\n");
    for (s = 0; s < 12; s++) {
        static const char *const nm[12] = {"spin asphalt", "spin sand", "lock asphalt", "lock sand", "drift asphalt", "drift sand",
                                           "engine idle to full", "booster", "water", "rain", "wind", "spin left only"};
        pfxInit(&p, 5);
        n = 4 * SEC;
        for (i = 0; i < n; i += 50) {
            float on = i >= SEC && i < 3 * SEC ? 1.0f : 0.0f;
            drive(&c, s & 1 ? PFXS_SAND : PFXS_ASPHALT, s < 2 ? 2.0f : 7.0f);
            for (j = 0; j < 2; j++) {
                if (s < 2) c.side[j].spin = on;
                else if (s < 4) c.side[j].lock = on;
                else if (s < 6) c.side[j].drift = on;
            }
            if (s >= 6)
                c.speed = c.side[0].turn = c.side[1].turn = 0, c.side[0].surf = c.side[1].surf = PFXS_ASPHALT;
            if (s == 6) c.engine = i >= SEC / 2, c.revs = c.throttle = on;
            if (s == 7) c.boost = on > 0, c.speed = 10;
            if (s == 8) c.water = on;
            if (s == 9) c.rain = on;
            if (s == 10) c.wind = 1;
            if (s == 11) c.side[0].spin = on, c.speed = 2, c.side[0].turn = 2 + 6 * on, c.side[1].turn = 0;
            pfxSetCar(&p, &c, &s_gain);
            pfxRender(&p, s_buf + 2 * i, 50);
        }
        snprintf(t, sizeof(t), "car_%s", nm[s]);
        wav(t, s_buf, n);
        printf("  %-20s rms %.3f / %.3f peak %.3f\n", nm[s], rms(s_buf + 4 * SEC / 2 * 1, SEC, 0),
               rms(s_buf + 2 * SEC, SEC, 1), peak(s_buf, n, 0));
        if (s == 11)
            check(rms(s_buf + 2 * SEC, SEC, 0) > 6 * rms(s_buf + 2 * SEC, SEC, 1), "the left wheel's spin is on the left coil");
    }
    printf("events over gravel at 8 m/s, strength 1: peak, length to 5 %%\n");
    for (e = 0; e < PFXE_COUNT; e++) {
        float pk;
        int last = 0;
        pfxInit(&p, 9);
        memset(&c, 0, sizeof(c)), c.run = 1;
        pfxSetCar(&p, &c, &s_gain);
        pfxRender(&p, s_buf, SEC / 2);
        pfxEvent(&p, e, 1.0f, 0, 0, 0.5f);
        pfxRender(&p, s_buf, 6 * SEC);
        pk = peak(s_buf, 6 * SEC, 0);
        for (i = 0; i < 6 * SEC; i++)
            if (fabsf(s_buf[2 * i]) > 0.05f * pk)
                last = i;
        printf("  %-14s peak %.3f  %4.0f ms\n", pfxEventName(e), pk, last * 1000.0 / SEC);
        snprintf(t, sizeof(t), "event_%02i_%s", e, pfxEventName(e));
        wav(t, s_buf, 3 * SEC);
        if (!pfxAmbientEvent(e) && !pfxMenuEvent(e))
            hitMin = pk < hitMin ? pk : hitMin;
        check(pfxSilent(&p), "silent after the event");
        for (j = 0; j < 2; j++) {           /* the side */
            pfxInit(&p, 9);
            pfxSetCar(&p, &c, &s_gain);
            pfxRender(&p, s_buf, SEC / 2);
            pfxEvent(&p, e, 1.0f, j ? 1.0f : -1.0f, 0, 0.5f);
            pfxRender(&p, s_buf, SEC / 4);
            if (!(peak(s_buf, SEC / 4, j) > 2.5f * peak(s_buf, SEC / 4, !j)))
                check(0, pfxEventName(e));
        }
    }
    printf("  (peaks: hits from %.3f, ground up to %.3f)\n", hitMin, roadMax);
    for (s = 1; s < PFXS_COUNT; s++) {      /* a hit stands out: its first 60 ms against the ground before it */
        static const int hits[] = {PFXE_CAR, PFXE_WALL, PFXE_CONE, PFXE_CAN, PFXE_CRAB, PFXE_DOG, PFXE_PERSON, PFXE_LAND, PFXE_GO, PFXE_BLAST, PFXE_BOOST};
        for (i = 0; i < (int)(sizeof(hits) / sizeof(hits[0])); i++) {
            float before, during;
            pfxInit(&p, 21);
            drive(&c, s, 8);
            pfxSetCar(&p, &c, &s_gain);
            pfxRender(&p, s_buf, 2 * SEC);
            before = rms(s_buf + 2 * SEC, SEC, 0);
            pfxEvent(&p, hits[i], 1, 0, 0, 0);
            pfxRender(&p, s_buf, SEC / 10);
            during = rms(s_buf, SEC * 6 / 100, 0);
            if (during < 1.35f * before)
                printf("  %s on %s: %.3f against %.3f\n", pfxEventName(hits[i]), pfxSurfName(s), during, before), check(0, "a hit stands out");
        }
    }
    printf("light contacts (strength 0.25) over the ground at 8 m/s, rms over 100 ms: hit, times the ground's\n");
    {
        static const int hits[] = {PFXE_CAR, PFXE_STONE, PFXE_CONE, PFXE_CAN, PFXE_BALL, PFXE_PERSON, PFXE_CRAB, PFXE_DOG,
                                   PFXE_SPIDER, PFXE_GUARD, PFXE_ROADCAR, PFXE_WALL};
        static const int on[] = {PFXS_SAND, PFXS_SNOW, PFXS_ASPHALT, PFXS_DUNE, PFXS_PAVING, PFXS_ROCK};
        for (i = 0; i < (int)(sizeof(hits) / sizeof(hits[0])); i++) {
            float worst = 99, hold = 0;
            printf("  %-9s", pfxEventName(hits[i]));
            for (j = 0; j < (int)(sizeof(on) / sizeof(on[0])); j++) {
                float before, during;
                int k;
                pfxInit(&p, 21);
                drive(&c, on[j], 8);
                pfxSetCar(&p, &c, &s_gain);
                pfxRender(&p, s_buf, 2 * SEC);
                before = rms(s_buf + 2 * SEC, SEC, 0);
                pfxEvent(&p, hits[i], 0.25f, 0, 0, 0);
                pfxRender(&p, s_buf, SEC / 2);
                during = rms(s_buf, SEC / 10, 0);
                for (k = 0, hold = 0; k < 50; k++)  /* (how long it is over the ground) */
                    if (hold == 10.0f * (float)k && rms(s_buf + 2 * k * SEC / 100, SEC / 50, 0) > 1.2f * before)
                        hold = 10.0f * (float)(k + 1);
                printf("  %s %.2f x%.1f %3.0f ms", pfxSurfName(on[j]), during, during / before, hold);
                worst = during / before < worst ? during / before : worst;
            }
            printf("\n");
            check(worst >= 2.5f, "a light contact is at least 2.5 times the ground");
        }
    }
    printf("ground at 8 m/s by HapticsRoad (rms, left)      0.3    0.6    0.8    1.0\n");
    for (s = 1; s < PFXS_COUNT; s++) {
        static const float ks[4] = {0.5f, 1.0f, 1.3333f, 1.6667f};
        printf("  %-40s", pfxSurfName(s));
        for (i = 0; i < 4; i++) {
            PFXGAIN g = s_gain;
            g.road = ks[i];
            pfxInit(&p, 4);
            drive(&c, s, 8);
            pfxSetCar(&p, &c, &g);
            pfxRender(&p, s_buf, 3 * SEC);
            printf("  %.3f", rms(s_buf + 2 * SEC, 2 * SEC, 0));
        }
        printf("\n");
    }
    /* a hit holds the ground down */
    pfxInit(&p, 3), pfxInit(&q, 3);
    drive(&c, PFXS_DUNE, 12);
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, 2 * SEC);
    check(rms(s_buf + 2 * SEC, SEC, 0) > 0.03f, "dune sand is felt");
    /* the jump: silent within 80 ms */
    c.side[0].contact = c.side[1].contact = 0;
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, SEC);
    check(peak(s_buf + 2 * (SEC * 80 / 1000), SEC / 2, 0) < 0.03f, "in the air: silent after 80 ms");
    /* the stop: 60 ms, no step over 0.12 a sample */
    drive(&c, PFXS_GRAVEL, 12);
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, SEC);
    pfxEvent(&p, PFXE_BLAST, 1, 0, 0, 0);
    pfxRender(&p, s_buf, SEC / 20);
    pfxStop(&p);
    pfxRender(&p, s_buf, SEC);
    check(peak(s_buf + 2 * (SEC * 60 / 1000), SEC / 2, 0) == 0.0f, "a pause in the middle of a blast: silent after 60 ms");
    check(pfxSilent(&p), "... and nothing more is sent");
    /* the front wheels on the triggers: the coils a little lower, no front axle tap */
    for (j = 0; j < 2; j++) {
        pfxInit(&q, 6);
        drive(&c, PFXS_GRAVEL, 8), c.rearOnly = j;
        pfxSetCar(&q, &c, &s_gain);
        pfxRender(&q, s_buf2, 4 * SEC);
        printf("  gravel, coils %s: rms %.3f\n", j ? "rear wheels" : "all wheels", rms(s_buf2 + 2 * SEC, 3 * SEC, 0));
    }
    drive(&c, PFXS_GRAVEL, 12);
    c.run = 1;
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, SEC / 2);
    check(peak(s_buf, SEC / 100, 0) < 0.15f && rms(s_buf + SEC / 2, SEC / 4, 0) > 0.01f, "goes on softly after it");
    /* 30 and 500 frames a second give the same road */
    for (j = 0; j < 2; j++) {
        PADFX *x = j ? &q : &p;
        float *b = j ? s_buf2 : s_buf;
        int step = j ? 6 : 100;
        pfxInit(x, 1234);
        for (i = 0; i < 20 * SEC; i += step) {
            drive(&c, (i / (2 * SEC)) % 2 ? PFXS_GRAVEL : PFXS_WOOD, 3.0f + 6.0f * (float)(i / (4 * SEC)) / 5.0f);
            pfxSetCar(x, &c, &s_gain);
            pfxRender(x, b + 2 * i, step);
        }
    }
    printf("  (30 fps rms %.4f, 500 fps rms %.4f)\n", rms(s_buf, 20 * SEC, 0), rms(s_buf2, 20 * SEC, 0));
    check(fabsf(rms(s_buf, 20 * SEC, 0) / rms(s_buf2, 20 * SEC, 0) - 1.0f) < 0.1f, "30 fps and 500 fps are the same strength");
    /* everything at once at the highest settings: never over 1 */
    {
        static const PFXGAIN g = {1.25f, 1.43f, 1.67f, 2.0f};
        pfxInit(&p, 8);
        for (i = 0; i < 20 * SEC; i += 50) {
            drive(&c, 1 + i / SEC % (PFXS_COUNT - 1), 14);
            c.side[0].spin = c.side[1].drift = 1, c.water = c.rain = c.wind = c.revs = c.throttle = 1, c.engine = c.boost = 1;
            pfxSetCar(&p, &c, &g);
            if (i % 600 == 0)
                pfxEvent(&p, i / 600 % PFXE_COUNT, 1, (float)(i % 3) - 1, (float)(i % 5) / 2 - 1, 1);
            pfxRender(&p, s_buf + 2 * i, 50);
        }
        check(p.peak <= 1.0f && p.peak > 0.8f, "everything at the highest settings stays within 1");
    }
    /* a broken state (NaN) never reaches the coils */
    drive(&c, PFXS_SAND, 5);
    c.speed = (float)sqrt(-1.0), c.water = c.speed, c.side[0].contact = c.speed;
    pfxInit(&p, 8);
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, SEC);
    check(rms(s_buf, SEC, 0) == rms(s_buf, SEC, 0) && peak(s_buf, SEC, 0) <= 1.0f, "a NaN in the state does no harm");
    /* the habituation */
    pfxInit(&p, 2);
    drive(&c, PFXS_SAND, 10);
    pfxSetCar(&p, &c, &s_gain);
    pfxRender(&p, s_buf, 40 * SEC);
    printf("  (sand: second 1 rms %.3f, second 38 rms %.3f)\n", rms(s_buf + 2 * SEC, SEC, 0), rms(s_buf + 76 * SEC, SEC, 0));
    /* the triggers' bytes */
    {
        int z[10] = {0, 0, 3, 3, 3, 3, 3, 3, 3, 3};
        unsigned char o[11], l[11];
        PFXTRIG tr;
        padTrigFeedback(o, z);      /* zones 2 .. 9 at 3: mask 0x3fc, (2 << 3i) summed for i 2 .. 9 */
        check(o[0] == 0x21 && o[1] == 0xfc && o[2] == 0x03 && (o[3] | o[4] << 8 | o[5] << 16 | (unsigned)o[6] << 24) == 0x12492480u,
              "feedback bytes");
        padTrigVibration(o, z, 20);
        check(o[0] == 0x26 && o[9] == 20 && o[1] == 0xfc, "vibration bytes");
        padTrigWeapon(o, 3, 5, 6);
        check(o[0] == 0x25 && o[1] == 0x28 && o[2] == 0 && o[3] == 5, "weapon bytes");
        memset(&tr, 0, sizeof(tr));
        tr.role[0] = PFXT_THROTTLE, tr.role[1] = PFXT_BRAKE, tr.strength = 1, tr.surf = PFXS_ASPHALT;
        tr.pull[0] = tr.pull[1] = 1;
#define SHOW(txt) do { pfxTriggers(&tr, o, l); printf("  %-22s R", txt); for (i = 0; i < 11; i++) printf(" %02x", o[i]); \
        printf("   L"); for (i = 0; i < 11; i++) printf(" %02x", l[i]); printf("\n"); } while (0)
        SHOW("firm ground");
        check(o[0] == 0x21 && l[0] == 0x21, "firm ground: two resistances");
        tr.load = pfxTrigLoad(tr.surf = PFXS_MUD, 0); SHOW("mud"); tr.load = pfxTrigLoad(PFXS_MUD, 0.6f); SHOW("mud, uphill");
        tr.load = pfxTrigLoad(tr.surf = PFXS_ICE, 0); SHOW("ice"); tr.load = 0;
        tr.surf = PFXS_ASPHALT; tr.spin = 0.5f; SHOW("at the slip limit");
        check(o[0] == 0x21, "the rear wheels' slip does not vibrate on R2");
        tr.spin = 1; SHOW("spinning"); tr.spin = 0; tr.air = 1; SHOW("in the air"); tr.air = 0;
        tr.lock = 1; tr.speed = 10; SHOW("locked wheels"); check(l[0] == 0x21, "locked wheels: L2 stiffer, no vibration");
        tr.lock = 0; tr.reverse = 1; SHOW("driving backwards"); check(!memcmp(o, l, 11), "backwards L2 is the gas"); tr.reverse = 0;
        tr.role[0] = PFXT_BOOST; tr.role[1] = PFXT_JUMP; tr.boostReady = 1; SHOW("booster / jump");
        check(o[0] == 0x25 && l[0] == 0x25, "booster / jump: a point to press through");
        tr.boostFiring = 1; SHOW("booster fires"); check(o[0] == 0x21, "the booster does not vibrate on the trigger"); tr.boostFiring = tr.boostReady = 0; SHOW("booster empty");
        tr.strength = 0; SHOW("TriggerStrength 0"); check(o[0] == 0x05 && l[0] == 0x05, "TriggerStrength 0: off");
    }
    wheels();
    check(pfxSurface(8, "floor_2", NULL) == PFXS_PAVING && pfxSurface(7, "floor", NULL) == PFXS_WOOD &&
          pfxSurface(8, "cobble", NULL) == PFXS_ROCK && pfxSurface(4, "grass", NULL) == PFXS_GRASS &&
          pfxSurface(5, "broken_stone", NULL) == PFXS_PEBBLES && pfxSurface(8, "Beton", NULL) == PFXS_CONCRETE &&
          pfxSurface(0, NULL, NULL) == PFXS_ASPHALT, "the surfaces by the id and the base game's names");
    check(pfxSurface(0, "x", "wetsand") == PFXS_WETSAND && pfxSurface(1, "x", "Mud") == PFXS_MUD &&
          pfxSurface(5, "x", "pebbles") == PFXS_PEBBLES && pfxSurface(5, "x", "grass") == PFXS_GRAVEL &&
          pfxSurface(8, "x", "flagstone") == PFXS_PAVING && pfxSurface(6, "x", "sand") == PFXS_ASPHALT &&
          pfxSurface(0, "x", "none") == PFXS_ASPHALT && pfxSurface(0, "x", "nonsense") == PFXS_ASPHALT,
          "a mod's kind= where the id does not know the surface or is too coarse");
    singles();
    accelerate();
    speaker();
    speakerReport();
    printf("%i failed\n", s_fail);
    return s_fail;
}
