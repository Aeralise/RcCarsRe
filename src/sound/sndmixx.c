/* The extended mixing of the software mixer (new code, not in the original; 2026-12-29; include\sndmix.h "the extended
 * mixing", research\reimpl\sound_modern.md). Runs only while one of the [Sound] keys is on; the plain mix is sndmix.c.
 *
 * A block (at most XB frames):
 *   voices   rendered with cubic interpolation, their pitch gliding over the block, through a 12 dB / octave low-pass
 *            (topology-preserving state variable filter: its cutoff may move at audio rate without zipper noise), then
 *            to their bus with ramped gains, and to the room's and the echoes' sends;
 *   head     (headphones) a 3D voice instead goes through each ear's delay (Woodworth), head shadow (one pole, one
 *            zero: Brown / Duda 1998) and pinna echoes (the same paper's), so front, back and above differ;
 *   room     an eight line feedback delay network behind two all-passes per side; its lines' lengths are fixed (30 ..
 *            58 ms), its decay and damping glide, so moving from the open into a tunnel never clicks;
 *   echoes   up to four taps of a delay line, each cross-faded over 0.1 s when its delay moves;
 *   listener a low-pass over everything but the dry voices (under water, in snow);
 *   mix      the impact bus and the message bus duck the others, then a look-ahead limiter (2.7 ms) at -1 dBFS. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "sndmixint.h"
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#include <xmmintrin.h>
#define X_SSE
#endif

#define XB 256                      /* frames a block at most */
#define PI 3.14159265358979f

/* ---- tuning ---- */
#define X_MAXVOICES 48              /* louder ones are mixed, the rest only move on */
#define DUCK_IMPACT_DB 4.0f         /* the deepest ducking by impacts */
#define DUCK_MSG_DB 2.5f            /* .. by messages */
#define DUCK_FLOOR_DB (-30.0f)      /* an impact bus this loud (RMS) begins to duck, */
#define DUCK_FULL_DB (-14.0f)       /* .. this loud ducks fully */
#define DUCK_ATTACK 0.012f          /* s */
#define DUCK_HOLD 0.06f
#define DUCK_RELEASE 0.38f
#define LIM_CEIL 0.891f             /* -1 dBFS */
#define LIM_LOOK 128                /* samples of look-ahead */
#define LIM_RELEASE 0.16f           /* s */

typedef struct SVF {
    float z1, z2;
} SVF;

#define EAR_LEN 256                 /* the ears' delay line (ITD 0.7 ms, pinna echoes to 0.3 ms) */
struct SMXSTATE {
    SMX t;                          /* the target */
    float gl, gr, gain, pitch, cutoff, send, echo;  /* at the last block's end */
    int started, filter;
    SVF f[2];
    float line[EAR_LEN];            /* headphones: the voice's own past */
    int lineAt;
    float itd[2], shA[2], shZ[2], shX[2], pin[2], back;     /* the ears at the last block's end */
    float backZ[2];
    int earOn;
};

static int s_on, s_ownDoppler, s_mixOn, s_head, s_limitOn;
static double (*s_clock)(void);
static void (*s_stem)(int bus, const float *stereo, int frames);
static SMSTATS s_st;

static float s_bus[SMB_BUSES][2 * XB], s_dry[2 * XB], s_roomSend[XB], s_echoSend[XB], s_tmp[2][XB];

/* the listener's own filter */
static float s_lisCut = SMX_OPEN, s_lisCutT = SMX_OPEN, s_lisGain = 1.0f, s_lisGainT = 1.0f;
static SVF s_lisF[2];

void smXEnable(int on)
{
    s_on = on;
}

int smXOn(void)
{
    return s_on;
}

void smXOptions(int ownDoppler, int mix, int headphones, int limit)
{
    s_ownDoppler = ownDoppler;
    s_mixOn = mix;
    s_head = headphones;
    s_limitOn = mix || headphones || limit;
}

void smXClock(double (*seconds)(void))
{
    s_clock = seconds;
}

void smXStems(void (*stem)(int bus, const float *stereo, int frames))
{
    s_stem = stem;
}

void smXStats(SMSTATS *s)
{
    smLock();
    *s = s_st;
    memset(&s_st, 0, sizeof(s_st));
    smUnlock();
}

void smXDefaults(SMX *x)
{
    memset(x, 0, sizeof(*x));
    x->gain = x->pitch = 1.0f;
    x->cutoff = SMX_OPEN;
}

static struct SMXSTATE *stateOf(SMBUF *b)
{
    if (!b->x && (b->x = (struct SMXSTATE *)calloc(1, sizeof(*b->x))) != NULL) {
        smXDefaults(&b->x->t);
        b->x->gain = b->x->pitch = 1.0f;
        b->x->cutoff = SMX_OPEN;
    }
    return b->x;
}

void smxFree(SMBUF *b)
{
    free(b->x);
    b->x = NULL;
}

void smXSet(SMBUF *b, const SMX *x, int now)
{
    struct SMXSTATE *s;
    if (!b || !s_on)
        return;
    smLock();
    if ((s = stateOf(b)) != NULL) {
        s->t = *x;
        s->t.cutoff = x->cutoff < 40.0f ? 40.0f : x->cutoff > SMX_OPEN ? SMX_OPEN : x->cutoff;
        s->t.pitch = x->pitch < 0.25f ? 0.25f : x->pitch > 4.0f ? 4.0f : x->pitch;
        if (now)
            s->started = 0;
    }
    smUnlock();
}

void smXListener(float cutoff, float gain)
{
    smLock();
    s_lisCutT = cutoff < 40.0f ? 40.0f : cutoff > SMX_OPEN ? SMX_OPEN : cutoff;
    s_lisGainT = gain;
    smUnlock();
}

SMBUF *smCreateGen(SMGEN gen, void *ctx, int is3d)
{
    SMBUF *b = (SMBUF *)calloc(1, sizeof(*b));
    if (!b)
        return NULL;
    b->gen = gen;
    b->genCtx = ctx;
    b->is3d = is3d;
    b->cur.mode = SM_MODE_NORMAL;
    b->cur.minDist = 1.0f;
    b->cur.maxDist = 1e9f;
    b->pend = b->cur;
    smLink(b);
    return b;
}

/* ---- the low-pass (a Butterworth pair) ---- */

static void lowpass(SVF *f, float *x, int n, float c0, float c1)
{
    const float k = 1.41421356f;
    int i = 0;
    float r = powf(c1 / c0, 1.0f / (float)n * 32.0f), c = c0;
    while (i < n) {                 /* (the coefficients anew every 32 samples along a geometric glide) */
        int e = i + 32 < n ? i + 32 : n;
        float w = c * r / (float)g_smRate, g, a1, a2, a3;
        c *= r;
        if (w > 0.46f)
            w = 0.46f;
        g = tanf(PI * w);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        for (; i < e; i++) {
            float v3 = x[i] - f->z2, v1 = a1 * f->z1 + a2 * v3, v2 = f->z2 + a2 * f->z1 + a3 * v3;
            f->z1 = 2.0f * v1 - f->z1;
            f->z2 = 2.0f * v2 - f->z2;
            x[i] = v2;
        }
    }
    if (fabsf(f->z1) < 1e-15f)
        f->z1 = 0.0f;
    if (fabsf(f->z2) < 1e-15f)
        f->z2 = 0.0f;
}

/* a filter that begins: its state as if the first sample had always been there (no thump) */
static void lowpassBegin(SVF *f, float first)
{
    f->z1 = 0.0f;
    f->z2 = first;
}

/* ---- the voices ---- */

static float pcmAt(const SMPCM *p, int f, int ch, int loop)
{
    int n = (int)p->frames;
    if (f < 0)
        f = loop ? f + n : 0;
    else if (f >= n)
        f = loop ? f % n : n - 1;
    if (p->bits == 16)
        return (float)((const short *)p->data)[f * p->channels + ch] * (1.0f / 32768.0f);
    return ((float)p->data[f * p->channels + ch] - 128.0f) * (1.0f / 128.0f);
}

static float cubic(float a, float b, float c, float d, float t)
{
    float m = 0.5f * (c - a), k = 0.5f * (d - b);
    float p = 2.0f * (b - c) + m + k, q = 3.0f * (c - b) - 2.0f * m - k;
    return ((p * t + q) * t + m) * t + b;
}

/* the voice's samples of this block into s_tmp (one or two channels); the channels used, 0 when it was silent */
static int renderVoice(SMBUF *b, int frames, double step0, double step1)
{
    const SMPCM *p = b->pcm;
    int i, k, nch;
    if (b->gen) {
        b->gen(b->genCtx, s_tmp[0], frames);
        return 1;
    }
    nch = p->channels;
    for (i = 0; i < frames; i++) {
        int f = (int)b->pos;
        float t = (float)(b->pos - (double)f);
        for (k = 0; k < nch; k++)
            s_tmp[k][i] = cubic(pcmAt(p, f - 1, k, b->loop), pcmAt(p, f, k, b->loop), pcmAt(p, f + 1, k, b->loop),
                                pcmAt(p, f + 2, k, b->loop), t);
        b->pos += step0 + (step1 - step0) * (double)(i + 1) / (double)frames;
        if (b->pos >= (double)p->frames) {
            if (b->loop)
                b->pos = fmod(b->pos, (double)p->frames);
            else {
                b->pos = 0.0;
                b->playing = 0;
                for (i++; i < frames; i++)
                    for (k = 0; k < nch; k++)
                        s_tmp[k][i] = 0.0f;
                break;
            }
        }
    }
    return nch;
}

/* the voice only moved on (it is culled) */
static void skipVoice(SMBUF *b, int frames, double step)
{
    if (b->gen) {
        b->gen(b->genCtx, s_tmp[0], frames);
        return;
    }
    b->pos += step * frames;
    if (b->pos >= (double)b->pcm->frames) {
        if (b->loop)
            b->pos = fmod(b->pos, (double)b->pcm->frames);
        else {
            b->pos = 0.0;
            b->playing = 0;
        }
    }
}

static float dot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* the voice's place in the listener's frame: right, up, front (unit); 0 when it is no 3D voice */
static int voiceDir(const SMBUF *b, float d[3], float *dist)
{
    float rel[3], right[3], l;
    const float *t = g_smLis.top, *f = g_smLis.front;
    int i;
    if (!b->is3d || b->cur.mode == SM_MODE_DISABLE)
        return 0;
    for (i = 0; i < 3; i++)
        rel[i] = b->cur.pos[i] - g_smLis.pos[i];
    right[0] = t[1] * f[2] - t[2] * f[1];
    right[1] = t[2] * f[0] - t[0] * f[2];
    right[2] = t[0] * f[1] - t[1] * f[0];
    l = sqrtf(dot(rel, rel));
    *dist = l;
    if (l < 1e-4f)
        return 0;
    d[0] = dot(rel, right) / l;
    d[1] = dot(rel, t) / l;
    d[2] = dot(rel, f) / l;
    return 1;
}

/* ---- the head (headphones) ---- */
#define HEAD_C 343.0f
#define HEAD_LEVEL 1.0f             /* the whole mix about as loud as without it (measured in a race) */
#define HEAD_A 0.0875f              /* m */

static float lineAt(const struct SMXSTATE *x, int at, float delay)
{
    int i = (int)delay;
    float t = delay - (float)i;
    float a = x->line[(at - i) & (EAR_LEN - 1)], b = x->line[(at - i - 1) & (EAR_LEN - 1)];
    return a + (b - a) * t;
}

static void headVoice(struct SMXSTATE *x, const float d[3], float dist, float g0, float g1, float *out, int frames)
{
    /* Brown / Duda's pinna echoes: gain, and the delay A cos(az / 2) sin(D (90 - el)) + B in 44.1 kHz samples */
    static const float rho[3] = {0.5f, -0.6f, 0.4f}, pa[3] = {1.0f, 5.0f, 5.0f}, pb[3] = {2.0f, 4.0f, 7.0f},
                       pd[3] = {1.0f, 0.5f, 0.5f};
    float w0 = HEAD_C / HEAD_A, itd[2], alpha[2], back, tau[2][3], el, az;
    /* very near sources lose the direction smoothly (a source that passes through the head) */
    float near_ = dist < 0.5f ? dist / 0.5f : 1.0f;
    int e, i, k;
    float dt = 1.0f / (float)frames, h = 2.0f * (float)g_smRate;
    el = asinf(d[1] < -1.0f ? -1.0f : d[1] > 1.0f ? 1.0f : d[1]);
    az = atan2f(d[0], d[2]);
    back = d[2] < 0.0f ? -d[2] * near_ : 0.0f;
    for (e = 0; e < 2; e++) {
        float c = (e ? d[0] : -d[0]) * near_, th = acosf(c < -1.0f ? -1.0f : c > 1.0f ? 1.0f : c);
        itd[e] = th < PI / 2 ? HEAD_A / HEAD_C * (1.0f - cosf(th)) : HEAD_A / HEAD_C * (1.0f + th - PI / 2);
        itd[e] *= (float)g_smRate;
        alpha[e] = 1.05f + 0.95f * cosf(th * (180.0f / 150.0f));
        for (k = 0; k < 3; k++)
            tau[e][k] = (pa[k] * cosf(az * 0.5f) * sinf(pd[k] * (PI / 2 - el)) + pb[k]) * (float)g_smRate / 44100.0f;
    }
    if (!x->earOn) {
        for (e = 0; e < 2; e++)
            x->itd[e] = itd[e], x->shA[e] = alpha[e], x->pin[e] = tau[e][1];
        x->back = back;
        x->earOn = 1;
    }
    for (i = 0; i < frames; i++) {
        float t = (float)(i + 1) * dt, g = g0 + (g1 - g0) * t, bk = x->back + (back - x->back) * t;
        x->lineAt = (x->lineAt + 1) & (EAR_LEN - 1);
        x->line[x->lineAt] = s_tmp[0][i] * g;
        for (e = 0; e < 2; e++) {
            float dl = x->itd[e] + (itd[e] - x->itd[e]) * t, al = x->shA[e] + (alpha[e] - x->shA[e]) * t, v, y;
            float shift = (x->pin[e] - tau[e][1]) * (1.0f - t);
            v = lineAt(x, x->lineAt, dl + 1.0f);
            for (k = 0; k < 3; k++)
                v += 0.45f * rho[k] * near_ * lineAt(x, x->lineAt, dl + 1.0f + tau[e][k] + shift);
            /* the head's shadow: H = (1 + alpha s / 2 w0) / (1 + s / 2 w0), bilinear */
            {
                float q = h / (2.0f * w0), b0 = 1.0f + al * q, b1 = 1.0f - al * q, a0 = 1.0f + q, a1 = 1.0f - q;
                y = (b0 * v + b1 * x->shX[e] - a1 * x->shZ[e]) / a0;
                x->shX[e] = v;
                x->shZ[e] = y;
            }
            /* behind: the ear's shell takes the highs (a one-pole mix) */
            x->backZ[e] += 0.42f * (y - x->backZ[e]);
            y += (x->backZ[e] - y) * 0.65f * bk;
            out[2 * i + e] += y * HEAD_LEVEL;
        }
    }
    for (e = 0; e < 2; e++) {
        x->itd[e] = itd[e], x->shA[e] = alpha[e], x->pin[e] = tau[e][1];
        if (fabsf(x->shZ[e]) < 1e-15f)
            x->shZ[e] = 0.0f;
        if (fabsf(x->backZ[e]) < 1e-15f)
            x->backZ[e] = 0.0f;
    }
    x->back = back;
}

/* ---- the room ---- */
#define FDN 8
#define FDN_MAX 4096
#define ECHO_LEN 65536              /* 1.36 s at 48 kHz */
static const int s_fdnLen[FDN] = {1433, 1601, 1867, 2053, 2251, 2399, 2617, 2797};     /* at 48 kHz */
static const int s_apLen[2][2] = {{241, 577}, {271, 631}};

static struct {
    SMROOM t, c;                    /* the target, the current values */
    float line[FDN][FDN_MAX], lp[FDN];
    int len[FDN], at;
    float ap[2][2][1024];
    float hpX, hpY, dcX[2], dcY[2];
    float pre[ECHO_LEN], ech[ECHO_LEN];
    int preAt;
    struct {
        float d0, d1, x, gl, gr, z;  /* the delay now, the one it fades to, the fade 0 .. 1 */
    } e[SM_ECHOES];
    long idle;
} s_rm;

void smXRoom(const SMROOM *r)
{
    smLock();
    s_rm.t = *r;
    smUnlock();
}

static float preAt(const float *line, float delay)
{
    int i;
    if (delay < 1.0f)
        delay = 1.0f;
    if (delay > ECHO_LEN - 4)
        delay = ECHO_LEN - 4;
    i = (int)delay;
    return line[(s_rm.preAt - i) & (ECHO_LEN - 1)];
}

static void roomRun(float *out, int frames)
{
    SMROOM *c = &s_rm.c;
    const SMROOM *t = &s_rm.t;
    float g[FDN], damp[FDN], lvl0 = c->level, lvl1, k = 1.0f - expf(-(float)frames / (0.12f * (float)g_smRate)), norm = 0.0f;
    float cw = cosf(2.0f * PI * 5000.0f / (float)g_smRate), pre;
    int i, j, s, any = 0;
    for (i = 0; i < frames && !any; i++)
        any = s_roomSend[i] != 0.0f || s_echoSend[i] != 0.0f;
    if (any)
        s_rm.idle = 0;
    else if ((s_rm.idle += frames) > (long)(4.0f * (float)g_smRate))
        return;
    if (!c->decay)
        c->decay = 0.4f, c->hfRatio = 0.5f, c->preDelay = 0.01f;
    c->decay += ((t->decay > 0.1f ? t->decay : 0.1f) - c->decay) * k;
    c->hfRatio += ((t->hfRatio > 0.05f ? t->hfRatio : 0.05f) - c->hfRatio) * k;
    c->level += (t->level - c->level) * k;
    lvl1 = c->level;
    c->preDelay = t->preDelay;      /* (read through a smoothed place below) */
    for (i = 0; i < FDN; i++) {
        float hf, q, b;
        s_rm.len[i] = s_fdnLen[i];
        g[i] = powf(10.0f, -3.0f * (float)s_rm.len[i] / (c->decay * (float)g_smRate));
        hf = powf(10.0f, -3.0f * (float)s_rm.len[i] / (c->decay * c->hfRatio * (float)g_smRate)) / g[i];
        hf = hf > 0.9995f ? 0.9995f : hf < 0.02f ? 0.02f : hf;
        q = hf * hf;                /* the one-pole whose gain at 5 kHz is hf */
        b = (1.0f - q * cw) / (1.0f - q);
        damp[i] = b - sqrtf(b * b - 1.0f);
        norm += 1.0f - g[i] * g[i];
    }
    norm = sqrtf(norm / FDN) * 0.5f;
    pre = c->preDelay * (float)g_smRate;
    for (j = 0; j < SM_ECHOES; j++) {
        float d = t->echo[j].delay * (float)g_smRate;
        if (s_rm.e[j].x >= 1.0f)
            s_rm.e[j].d0 = s_rm.e[j].d1, s_rm.e[j].x = 0.0f;
        if (s_rm.e[j].x == 0.0f && fabsf(d - s_rm.e[j].d1) > 0.02f * s_rm.e[j].d1 + 24.0f && t->echo[j].gain > 0.0f)
            s_rm.e[j].d1 = d;
    }
    for (i = 0; i < frames; i++) {
        float x, sum = 0.0f, o[FDN], in[2], l = 0.0f, r = 0.0f, a = (float)(i + 1) / (float)frames, lvl = lvl0 + (lvl1 - lvl0) * a;
        s_rm.preAt = (s_rm.preAt + 1) & (ECHO_LEN - 1);
        s_rm.hpY = s_roomSend[i] - s_rm.hpX + 0.985f * s_rm.hpY;    /* (a 115 Hz high-pass: no mud) */
        s_rm.hpX = s_roomSend[i];
        s_rm.pre[s_rm.preAt] = s_rm.hpY;
        s_rm.ech[s_rm.preAt] = s_echoSend[i];
        x = preAt(s_rm.pre, pre);
        for (s = 0; s < 2; s++) {   /* two all-passes a side */
            float v = x;
            for (j = 0; j < 2; j++) {
                float *line = s_rm.ap[s][j], z = line[(s_rm.preAt - s_apLen[s][j]) & 1023], w = v + 0.62f * z;
                line[s_rm.preAt & 1023] = w;
                v = z - 0.62f * w;
            }
            in[s] = v;
        }
        for (j = 0; j < FDN; j++) {
            float z = s_rm.line[j][(s_rm.at - s_rm.len[j]) & (FDN_MAX - 1)];
            s_rm.lp[j] = z + (s_rm.lp[j] - z) * damp[j];
            o[j] = s_rm.lp[j] * g[j];
            sum += o[j];
        }
        sum *= 2.0f / FDN;          /* the Householder matrix */
        for (j = 0; j < FDN; j++)
            s_rm.line[j][s_rm.at] = o[j] - sum + in[j & 1] + 1e-18f;
        s_rm.at = (s_rm.at + 1) & (FDN_MAX - 1);
        l = o[0] - o[2] + o[4] - o[6] + 0.4f * (o[1] - o[5]);
        r = o[1] - o[3] + o[5] - o[7] + 0.4f * (o[2] - o[6]);
        l *= norm * lvl;
        r *= norm * lvl;
        for (j = 0; j < SM_ECHOES; j++) {
            float ggl, ggr, v, tg = t->echo[j].gain, p = t->echo[j].pan, cf;
            float gl = tg * sqrtf(0.5f * (1.0f - p)), gr = tg * sqrtf(0.5f * (1.0f + p));
            s_rm.e[j].gl += (gl - s_rm.e[j].gl) * 0.0004f;
            s_rm.e[j].gr += (gr - s_rm.e[j].gr) * 0.0004f;
            ggl = s_rm.e[j].gl, ggr = s_rm.e[j].gr;
            if (ggl + ggr < 1e-5f)
                continue;
            v = preAt(s_rm.ech, s_rm.e[j].d0);
            if (s_rm.e[j].d1 != s_rm.e[j].d0) {
                s_rm.e[j].x += 1.0f / (0.1f * (float)g_smRate);
                if (s_rm.e[j].x > 1.0f)
                    s_rm.e[j].x = 1.0f;
                v += (preAt(s_rm.ech, s_rm.e[j].d1) - v) * s_rm.e[j].x;
            }
            cf = 1.0f - expf(-2.0f * PI * (t->echo[j].cutoff > 100.0f ? t->echo[j].cutoff : 100.0f) / (float)g_smRate);
            s_rm.e[j].z += cf * (v - s_rm.e[j].z);
            l += s_rm.e[j].z * ggl;
            r += s_rm.e[j].z * ggr;
        }
        out[2 * i] += l;
        out[2 * i + 1] += r;
    }
}

/* ---- the ducking and the limiter ---- */
static float s_duckDb, s_duckHold, s_duckOut = 1.0f;    /* the envelope (dB), the gain at the last block's end */

float smXDuckDb(void)
{
    return s_duckDb;
}

static float busDb(int bus, int frames)
{
    float e = 0.0f;
    int i;
    for (i = 0; i < 2 * frames; i++)
        e += s_bus[bus][i] * s_bus[bus][i];
    return e > 0.0f ? 10.0f * log10f(e / (float)(2 * frames)) : -200.0f;
}

static float duckTarget(float db, float depth)
{
    float x = (db - DUCK_FLOOR_DB) / (DUCK_FULL_DB - DUCK_FLOOR_DB);
    return -depth * (x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x);
}

static void duckRun(int frames)
{
    float want = duckTarget(busDb(SMB_IMPACT, frames), DUCK_IMPACT_DB), m = duckTarget(busDb(SMB_MSG, frames) + 4.0f, DUCK_MSG_DB);
    float sec = (float)frames / (float)g_smRate, g0 = s_duckOut, g1;
    int b, i;
    if (m < want)
        want = m;
    if (want < s_duckDb) {
        s_duckDb += (want - s_duckDb) * (1.0f - expf(-sec / DUCK_ATTACK));
        s_duckHold = DUCK_HOLD;
    } else if ((s_duckHold -= sec) < 0.0f)
        s_duckDb += (want - s_duckDb) * (1.0f - expf(-sec / DUCK_RELEASE));
    g1 = s_duckOut = powf(10.0f, s_duckDb / 20.0f);
    if (s_duckDb < s_st.duckDb)
        s_st.duckDb = s_duckDb;
    if (g0 > 0.9999f && g1 > 0.9999f)
        return;
    for (b = 0; b < SMB_BUSES; b++)
        if (b != SMB_IMPACT && b != SMB_MSG)
            for (i = 0; i < frames; i++) {
                float g = g0 + (g1 - g0) * (float)(i + 1) / (float)frames;
                s_bus[b][2 * i] *= g;
                s_bus[b][2 * i + 1] *= g;
            }
}

static struct {
    float line[LIM_LOOK][2];
    float win[LIM_LOOK];            /* the gains asked for, a sliding minimum over them */
    float box[LIM_LOOK];            /* the held minima, averaged */
    double boxSum;
    float env;
    int at, set;
} s_lim;

static void limiterRun(float *out, int frames)
{
    float rel = 1.0f - expf(-1.0f / (LIM_RELEASE * (float)g_smRate));
    int i, k;
    if (!s_lim.set) {
        for (k = 0; k < LIM_LOOK; k++)
            s_lim.win[k] = s_lim.box[k] = 1.0f;
        s_lim.boxSum = LIM_LOOK;
        s_lim.env = 1.0f;
        s_lim.set = 1;
    }
    for (i = 0; i < frames; i++) {
        float l = out[2 * i], r = out[2 * i + 1], p = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r), g, m;
        s_lim.win[s_lim.at] = p > LIM_CEIL ? LIM_CEIL / p : 1.0f;
        m = s_lim.env;
        if (s_lim.win[s_lim.at] < 1.0f || m < 1.0f) {
            m = 1.0f;
            for (k = 0; k < LIM_LOOK; k++)
                if (s_lim.win[k] < m)
                    m = s_lim.win[k];
        }
        /* down at once (the average below makes it a ramp that is there when the peak is), up slowly */
        s_lim.env = m < s_lim.env ? m : s_lim.env + (m - s_lim.env) * rel;
        if (s_lim.env > 0.99999f)
            s_lim.env = 1.0f;
        s_lim.boxSum += (double)s_lim.env - (double)s_lim.box[s_lim.at];
        s_lim.box[s_lim.at] = s_lim.env;
        g = (float)(s_lim.boxSum / LIM_LOOK);
        if (g > 1.0f)
            g = 1.0f;
        out[2 * i] = s_lim.line[s_lim.at][0] * g;
        out[2 * i + 1] = s_lim.line[s_lim.at][1] * g;
        s_lim.line[s_lim.at][0] = l;
        s_lim.line[s_lim.at][1] = r;
        s_lim.at = (s_lim.at + 1) % LIM_LOOK;
        if (g < 1.0f) {
            float db = 20.0f * log10f(g);
            if (db < s_st.limitDb)
                s_st.limitDb = db;
        }
    }
}

/* ---- the block ---- */

/* the voices released while they faded out are given back (the lock is held by the mixer's caller) */
static void bury(void)
{
    SMBUF **pp = &g_smVoices, *b;
    while ((b = *pp) != NULL)
        if (b->dead && !b->tail) {
            *pp = b->next;
            smxFree(b);
            if (b->pcm && --b->pcm->refs == 0) {
                free(b->pcm->data);
                free(b->pcm);
            }
            free(b);
        } else
            pp = &b->next;
}

static void mixX(float *out, int frames)
{
    SMBUF *b;
    float loud[X_MAXVOICES + 1], cut = 0.0f, master = smDbGain(g_smMaster);
    int i, k, bus, n = 0, sends = 0;
    memset(s_bus, 0, sizeof(s_bus));
    memset(s_dry, 0, sizeof(s_dry));
    memset(s_roomSend, 0, sizeof(float) * (size_t)frames);
    memset(s_echoSend, 0, sizeof(float) * (size_t)frames);
    memset(g_smSend, 0, sizeof(float) * (size_t)frames);
    /* the voices' ranking: beyond X_MAXVOICES the quietest only move on */
    for (b = g_smVoices; b; b = b->next)
        if (b->playing && (b->gen || (b->pcm && b->pcm->frames))) {
            float gl, gr, l;
            double pt;
            smVoiceGains(b, &gl, &gr, &pt);
            l = (gl > gr ? gl : gr) * (b->x ? b->x->t.gain : 1.0f);
            if (b->x && (b->x->t.bus == SMB_MSG || b->x->t.bus == SMB_IMPACT || b->x->t.bus == SMB_ENGINE))
                l *= 4.0f;
            for (k = n < X_MAXVOICES ? n : X_MAXVOICES; k > 0 && loud[k - 1] < l; k--)
                if (k <= X_MAXVOICES)
                    loud[k] = loud[k - 1];
            loud[k] = l;
            n++;
        }
    if (n > X_MAXVOICES)
        cut = loud[X_MAXVOICES - 1];
    if (n > s_st.voices)
        s_st.voices = n;
    if (n - X_MAXVOICES > s_st.culled)
        s_st.culled = n - X_MAXVOICES;
    for (b = g_smVoices; b; b = b->next) {
        struct SMXSTATE *x;
        float gl, gr, dir[3], dist = 0.0f, l, s0, s1, *to;
        double pitch, base;
        int nch, head, fresh = 0, tail = b->tail;
        if (tail) {                 /* stopped: a last block down to nothing (no click) */
            b->tail = 0;
            if (!b->x || !b->pcm || !b->pcm->frames || !b->started)
                continue;
        } else if (!b->playing || (!b->gen && (!b->pcm || !b->pcm->frames))) {
            b->sendPrev = 0.0f;
            continue;
        }
        if (!(x = stateOf(b)))
            continue;
        smVoiceGains(b, &gl, &gr, &pitch);
        l = (gl > gr ? gl : gr) * x->t.gain;
        if (x->t.bus == SMB_MSG || x->t.bus == SMB_IMPACT || x->t.bus == SMB_ENGINE)
            l *= 4.0f;
        if (s_ownDoppler)
            pitch = 1.0;
        pitch *= x->t.pitch;
        head = s_head && voiceDir(b, dir, &dist);
        if (head) {                 /* the level alone: the ears make the sides */
            float w = (gl > gr ? gl : gr);
            gl = gr = w;
        }
        gl *= tail ? 0.0f : x->t.gain;
        gr *= tail ? 0.0f : x->t.gain;
        if (!b->started || !x->started) {
            if (!b->started || b->gen) {
                x->gl = gl;
                x->gr = gr;
                fresh = 1;
            }
            x->pitch = (float)pitch;
            x->cutoff = x->t.cutoff;
            x->filter = x->cutoff < SMX_OPEN ? 2 : 0;
            x->earOn = x->earOn && b->started;
            b->started = x->started = 1;
        }
        base = b->pcm ? (double)(b->freq > 0 ? b->freq : b->pcm->rate) / (double)g_smRate : 1.0;
        if ((l < cut && !tail) || (l <= 0.0f && x->gl <= 0.0f && x->gr <= 0.0f)) {
            skipVoice(b, frames, base * pitch);
            x->gl = x->gr = 0.0f;
            x->send = x->echo = 0.0f;
            continue;
        }
        nch = renderVoice(b, frames, base * x->pitch, base * pitch);
        if (x->cutoff < SMX_OPEN || x->t.cutoff < SMX_OPEN) {
            for (k = 0; k < nch; k++) {
                if (x->filter != 1)
                    lowpassBegin(&x->f[k], x->filter == 2 ? 0.0f : s_tmp[k][0]);
                lowpass(&x->f[k], s_tmp[k], frames, x->cutoff, x->t.cutoff);
            }
            x->filter = 1;
        } else
            x->filter = 0;
        bus = x->t.bus < 0 || x->t.bus >= SMB_BUSES ? SMB_FX : x->t.bus;
        to = x->t.dry ? s_dry : s_bus[bus];
        s0 = b->sendPrev;           /* (the I3DL2 send of [Restored] TunnelReverb, as in the plain mix) */
        s1 = b->fx ? b->send : 0.0f;
        sends += s0 > 0.0f || s1 > 0.0f;
        if (head)
            headVoice(x, dir, dist, x->gl, gl, to, frames);
        {
            const float *sl = s_tmp[0], *sr = nch == 2 ? s_tmp[1] : s_tmp[0];
            float gs = x->t.send * x->t.gain, ge = x->t.echo * x->t.gain;
            /* the sends follow the voice's volume and distance, too */
            float vol = b->is3d && b->cur.mode != SM_MODE_DISABLE ? (gl > gr ? gl : gr) : 0.5f * (gl + gr);
            vol = x->t.gain > 1e-6f ? vol / x->t.gain : 0.0f;
            gs *= vol, ge *= vol;
            if (fresh)
                x->send = gs, x->echo = ge;
            for (i = 0; i < frames; i++) {
                float a = (float)(i + 1) / (float)frames, m = nch == 2 ? 0.5f * (sl[i] + sr[i]) : sl[i];
                if (!head) {
                    to[2 * i] += sl[i] * (x->gl + (gl - x->gl) * a);
                    to[2 * i + 1] += sr[i] * (x->gr + (gr - x->gr) * a);
                }
                s_roomSend[i] += m * (x->send + (gs - x->send) * a);
                s_echoSend[i] += m * (x->echo + (ge - x->echo) * a);
                if (s0 > 0.0f || s1 > 0.0f)
                    g_smSend[i] += m * (x->gl + (gl - x->gl) * a) * (s0 + (s1 - s0) * a);
            }
            x->send = gs;
            x->echo = ge;
        }
        x->gl = gl;
        x->gr = gr;
        x->pitch = (float)pitch;
        x->cutoff = x->t.cutoff;
        b->sendPrev = b->playing ? s1 : 0.0f;
        b->gl = gl, b->gr = gr;
    }
    {   /* the rooms: the restored tunnel's and the surroundings' */
        float room[2 * XB];
        memset(room, 0, sizeof(float) * 2 * (size_t)frames);
        smReverbRun(room, frames);
        roomRun(room, frames);
        for (i = 0; i < 2 * frames; i++)
            s_bus[SMB_FX][i] += room[i];
        if (s_stem)
            s_stem(SMB_BUSES, room, frames);
    }
    bury();
    if (s_mixOn)
        duckRun(frames);
    if (s_stem)
        for (bus = 0; bus < SMB_BUSES; bus++)
            s_stem(bus, s_bus[bus], frames);
    for (bus = 0; bus < SMB_BUSES; bus++)
        for (i = 0; i < 2 * frames; i++)
            out[i] += s_bus[bus][i];
    /* the listener's own filter */
    {
        float k2 = 1.0f - expf(-(float)frames / (0.06f * (float)g_smRate)), c1, g0 = s_lisGain;
        c1 = s_lisCut * powf(s_lisCutT / s_lisCut, k2);
        if (c1 > SMX_OPEN * 0.99f && s_lisCutT >= SMX_OPEN)
            c1 = SMX_OPEN;
        s_lisGain += (s_lisGainT - s_lisGain) * k2;
        if (s_lisCut < SMX_OPEN || c1 < SMX_OPEN)
            for (k = 0; k < 2; k++) {
                for (i = 0; i < frames; i++)
                    s_tmp[0][i] = out[2 * i + k];
                if (s_lisCut >= SMX_OPEN)
                    lowpassBegin(&s_lisF[k], s_tmp[0][0]);
                lowpass(&s_lisF[k], s_tmp[0], frames, s_lisCut, c1);
                for (i = 0; i < frames; i++)
                    out[2 * i + k] = s_tmp[0][i];
            }
        s_lisCut = c1;
        for (i = 0; i < frames; i++) {
            float g = g0 + (s_lisGain - g0) * (float)(i + 1) / (float)frames;
            out[2 * i] = out[2 * i] * g + s_dry[2 * i];
            out[2 * i + 1] = out[2 * i + 1] * g + s_dry[2 * i + 1];
        }
    }
    for (i = 0; i < 2 * frames; i++)
        if (fabsf(out[i]) > s_st.peakIn)
            s_st.peakIn = fabsf(out[i]);
    if (s_limitOn)                  /* (also with the head: the facing ear gets more; with the rooms: they add to the dry sound) */
        limiterRun(out, frames);
    for (i = 0; i < 2 * frames; i++) {
        float v = out[i];
        v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;    /* (without the limiter: DirectSound's own clipping) */
        if (fabsf(v) > s_st.peakOut)
            s_st.peakOut = fabsf(v);
        out[i] = v * master;
    }
    s_st.seconds += (double)frames / (double)g_smRate;
}

void smxMix(float *out, int frames)
{
    double t0 = s_clock ? s_clock() : 0.0;
#ifdef X_SSE
    unsigned csr = _mm_getcsr();    /* tails die into denormal numbers, ten times as slow: they count as zero here */
    _mm_setcsr(csr | 0x8040);
#endif
    memset(out, 0, sizeof(float) * 2 * (size_t)frames);
    while (frames > 0) {
        int n = frames > XB ? XB : frames;
        mixX(out, n);
        out += 2 * n;
        frames -= n;
    }
#ifdef X_SSE
    _mm_setcsr(csr);                /* (the capture mixes on the game's thread: the physics' numbers stay) */
#endif
    if (s_clock)
        s_st.cost += s_clock() - t0;
}
