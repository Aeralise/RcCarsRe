/* The modern treatment of the sounds (new code, not in the original; 2026-12-29; include\sndfx.h).
 *
 * SoundSpaces      40 rays from the listener and 40 from the player's car, a few a frame, against the level's collision
 *                  (no objects, no CONSTR hulls): how much sky is open, the mean free path and what the walls are made of
 *                  give the room (Sabine: decay = 0.041 * path / absorption, widened), its level and its damping; the
 *                  level hits near the horizon give up to four slap echoes at their own distances and sides. A source
 *                  sends into it by its own enclosure (two rays up). Inside a car_tunnel volume the room is never
 *                  smaller than the restored tunnel reverb.
 * SoundOcclusion   the line between the nearest listener and a source, a ray beside it on either side and one over it:
 *                  the share that is blocked makes it quieter and duller; the air takes the highs with the distance;
 *                  under water everything is muffled.
 * SoundDoppler     the closing speed of source and listener along the line between them, both from their places (every
 *                  source moves, also those the game gives no velocity), smoothed; a jump (a reset, a camera cut)
 *                  starts anew at no shift.
 * SoundVariety     a small draw of pitch, level, tone and start for each hit; never near the last one of the channel.
 * SoundMix         the buses for the mixer's ducking; the music follows a third of it. */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "modern.h"
#include "plat.h"
#include "collide.h"
#include "r3dscene.h"
#include "carphys.h"
#include "water.h"
#include "music.h"
#include "sndmix.h"
#include "sndpriv.h"
#include "sndfx.h"

/* ---- tuning ---- */
#define PROBE_DIRS 40
#define PROBE_RANGE 45.0f           /* m */
#define PROBE_RATE 240.0f           /* rays a second for the two probes (a full turn in a third of a second) */
#define TEST_RATE 45.0f             /* sources tested a second (6 rays each at most) */
#define ROOM_TAU 0.35f              /* s, the room follows */
#define ROOM_WIDEN 1.6f             /* the rooms' decay against Sabine's (small cars, large ears) */
#define TUNNEL_DECAY 2.7f           /* the restored preset 0xe */
#define TUNNEL_LEVEL 1.75f          /* its level in the room's units, measured (sound_modern.md) */
#define OCC_DB 11.0f                /* a wholly blocked source */
#define OCC_CUT 750.0f              /* its cutoff, Hz */
#define OCC_TAU 0.14f
#define AIR_M 34.0f                 /* the air's cutoff falls by e in this many m */
#define WATER_CUT 520.0f
#define WATER_GAIN 0.7f
#define SOUND_C 343.0f              /* m/s */
#define VEL_TAU 0.07f
#define JUMP_MS 55.0f               /* m/s: faster is a teleport */
#define HIT_PITCH 0.055f            /* the largest shift of a hit */
#define MUSIC_DUCK 0.35f

static int s_run, s_spaces, s_occl, s_dopp, s_vary, s_mix, s_heads;

typedef struct PROBE {
    float dist[PROBE_DIRS], abso[PROBE_DIRS];
    int next, full;
    float pos[3];
} PROBE;

static float s_dir[PROBE_DIRS][3];
static PROBE s_probe[2];            /* the listener, the player's car */
static float s_probeOwed, s_testOwed;
static int s_testNext, s_testCount, s_testTurn;
static SMROOM s_room;
static float s_open = 1.0f, s_tunnelIn, s_under;
static int s_tunnel, s_carOk;
static float s_car[3];
static R3DSCENE *s_scene;

static int s_nLis, s_lisSeen;
static float s_lis[2][3], s_lisVel[3], s_lisRight[3], s_lisFront[3], s_dt;
static unsigned s_rnd = 22222;

static float rnd1(void)             /* -1 .. 1 */
{
    s_rnd = s_rnd * 1664525u + 1013904223u;
    return (float)(int)(s_rnd >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

int sfxWanted(void)
{
    return g_modern.engineSound || g_modern.soundSpaces || g_modern.soundOcclusion || g_modern.ambience > 0.0f ||
           g_modern.weatherSound || g_modern.soundDoppler || g_modern.soundVariety || g_modern.soundMix ||
           g_modern.headphones;
}

int sfxOn(void)
{
    return s_run;
}

int sfxSpaces(void)
{
    return s_run && s_spaces;
}

static double clockSec(void)
{
    static double f;
    if (f == 0.0)
        f = 1.0 / (double)platCounterFreq();
    return (double)platCounter() * f;
}

void sfxStart(int on)
{
    int i;
    s_run = on;
    smXEnable(on);
    if (!on)
        return;
    smXClock(clockSec);
    s_spaces = g_modern.soundSpaces, s_occl = g_modern.soundOcclusion, s_dopp = g_modern.soundDoppler;
    s_vary = g_modern.soundVariety, s_mix = g_modern.soundMix, s_heads = g_modern.headphones;
    smXOptions(s_dopp, s_mix, s_heads, s_spaces);
    ambMapEnd();
    for (i = 0; i < PROBE_DIRS; i++) {      /* a spiral from just under the horizon to the zenith */
        float y = -0.08f + 1.06f * ((float)i + 0.5f) / PROBE_DIRS, r, a = 2.39996323f * (float)i;
        y = y > 1.0f ? 1.0f : y;
        r = sqrtf(1.0f - y * y);
        s_dir[i][0] = r * cosf(a), s_dir[i][1] = y, s_dir[i][2] = r * sinf(a);
    }
    memset(&s_room, 0, sizeof(s_room));
    s_room.decay = 0.4f, s_room.hfRatio = 0.5f, s_room.preDelay = 0.01f;
    logMsg("SND: the own mixer: EngineSound=%i SoundSpaces=%i SoundOcclusion=%i Ambience=%.2f WeatherSound=%i SoundDoppler=%i "
           "SoundVariety=%i SoundMix=%i Headphones=%i", g_modern.engineSound, s_spaces, s_occl, (double)g_modern.ambience,
           g_modern.weatherSound, s_dopp, s_vary, s_mix, s_heads);
}

void sfxEnd(void)
{
    if (s_run)
        ambMapEnd();
    s_run = 0;
    smXEnable(0);
    s_scene = NULL;
}

void sfxSrcInit(SFXSRC *s)
{
    memset(s, 0, sizeof(*s));
    s->strength = 1.0f;
    s->pitch = s->vPitch = s->vGain = s->lastPitch = 1.0f;
    s->vCut = SMX_OPEN;
    s->roof = s->roofT = -1.0f;
    s->tested = 1e3f;
    s->lastFile = -1;
}

void sndChannelStrength(SNDCHAN *ch, float v)
{
    if (ch)
        ch->sx.strength = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

void sfxTunnel(int in)
{
    s_tunnel = in;
}

void sfxCar(int player, const float *pos)
{
    if (player == 0) {
        memcpy(s_car, pos, sizeof(s_car));
        s_carOk = 2;
    }
}

const float *sfxListener(int *n, const float **vel)
{
    if (n)
        *n = s_nLis;
    if (vel)
        *vel = s_lisVel;
    return s_nLis ? s_lis[0] : NULL;
}

float sfxOpen(void)
{
    return s_open;
}

int sfxUnder(void)
{
    return s_under > 0.5f;
}

/* ---- the rays ---- */

#define RAYF (COLLQ_NO_INST | COLLQ_NO_CONSTR)

/* how much of the sound a surface takes (the game's surface ids) */
static float absorption(int surf)
{
    static const float a[11] = {0.12f, 0.45f, 0.35f, 0.50f, 0.12f, 0.35f, 0.10f, 0.13f, 0.06f, 0.07f, 0.04f};
    return surf >= 0 && surf <= 10 ? a[surf] : 0.12f;
}

static double s_rayCost;            /* (the log: seconds in the rays since the last line) */
static int s_rays;

static void probeStep(PROBE *p, const float *from)
{
    COLLHIT h;
    int i = p->next;
    memcpy(p->pos, from, sizeof(p->pos));
    p->dist[i] = PROBE_RANGE;
    p->abso[i] = 1.0f;
    if (collRay(g_scene, from, s_dir[i], PROBE_RANGE, RAYF, &h) && h.dist > 0.02f) {
        p->dist[i] = h.dist;
        p->abso[i] = absorption(carPhysSurfaceAt(h.obj, h.face));
    }
    if (++p->next == PROBE_DIRS)
        p->next = 0, p->full = 1;
}

typedef struct PLACE {
    float sky, side, path, abso;
} PLACE;

static void placeOf(const PROBE *p, PLACE *o)
{
    float skyN = 0.0f, sky = 0.0f, sideN = 0.0f, side = 0.0f, l = 0.0f, a = 0.0f;
    int i, n = 0;
    for (i = 0; i < PROBE_DIRS; i++) {
        float y = s_dir[i][1], hit = p->dist[i] < PROBE_RANGE ? 1.0f : 0.0f;
        if (y > 0.42f) {            /* a roof counts by its nearness: a bridge 30 m up is no room */
            float w = y;
            skyN += w;
            sky += w * (hit > 0.0f ? (p->dist[i] < 14.0f ? 0.0f : (p->dist[i] - 14.0f) / (PROBE_RANGE - 14.0f)) : 1.0f);
        } else {
            sideN += 1.0f;
            side += hit * (p->dist[i] < 14.0f ? 1.0f : 1.0f - (p->dist[i] - 14.0f) / (PROBE_RANGE - 14.0f));
        }
        if (hit > 0.0f) {
            l += logf(p->dist[i] > 0.1f ? p->dist[i] : 0.1f);
            a += p->abso[i];
            n++;
        }
    }
    o->sky = skyN > 0.0f ? sky / skyN : 1.0f;
    o->side = sideN > 0.0f ? side / sideN : 0.0f;
    o->path = n ? expf(l / (float)n) : PROBE_RANGE;
    o->abso = n ? a / (float)n : 0.5f;
}

static void roomOf(float dt)
{
    PLACE a, b, m;
    float closed, rt, lvl, k = 1.0f - expf(-dt / ROOM_TAU), hf, alpha, tun;
    SMROOM r = s_room;
    int i, j, used = 0;
    struct { float w; int i; } best[SM_ECHOES] = {{0.0f, 0}};
    placeOf(&s_probe[0], &a);
    if (s_probe[1].full && s_carOk)
        placeOf(&s_probe[1], &b);
    else
        b = a;
    m.sky = 0.55f * a.sky + 0.45f * b.sky;
    m.side = 0.55f * a.side + 0.45f * b.side;
    m.path = 0.55f * a.path + 0.45f * b.path;
    m.abso = 0.55f * a.abso + 0.45f * b.abso;
    s_open += (a.sky - s_open) * k;
    closed = 1.0f - m.sky;
    /* what leaves through the open sky never comes back: it counts as wholly absorbing */
    alpha = m.abso * (1.0f - m.sky) + m.sky;
    alpha = alpha * 0.72f + (1.0f - 0.8f * m.side) * 0.28f * m.sky + 0.02f;
    rt = ROOM_WIDEN * 0.041f * (m.path * 1.35f) / alpha;
    rt = rt < 0.28f ? 0.28f : rt > 3.8f ? 3.8f : rt;
    /* level: a small hard closed room is loud, an open field nearly silent, between cliffs a little */
    lvl = 0.62f * closed * closed * (0.45f + 0.55f * (4.0f / (4.0f + m.path))) * sqrtf(1.0f - m.abso * 0.8f) + 0.10f * m.side * m.sky + 0.018f;
    hf = 0.75f - 0.45f * m.abso;
    s_tunnelIn += ((s_tunnel ? 1.0f : 0.0f) - s_tunnelIn) * (1.0f - expf(-dt / 0.18f));
    tun = s_tunnelIn;
    if (rt < TUNNEL_DECAY)
        rt += (TUNNEL_DECAY - rt) * tun;
    if (lvl < TUNNEL_LEVEL)
        lvl += (TUNNEL_LEVEL - lvl) * tun;
    if (hf < 0.79f)
        hf += (0.79f - hf) * tun;
    r.decay += (rt - r.decay) * k;
    r.level += (lvl - r.level) * (1.0f - expf(-dt / (tun > 0.02f ? 0.12f : ROOM_TAU)));
    r.hfRatio += (hf - r.hfRatio) * k;
    r.preDelay = 0.004f + 0.0f * m.path;
    /* the slaps: the hard near-level hits, the strongest of each side */
    for (i = 0; i < PROBE_DIRS; i++) {
        float d = s_probe[0].dist[i], w;
        if (s_dir[i][1] > 0.32f || d < 4.0f || d >= PROBE_RANGE)
            continue;
        w = (1.0f - s_probe[0].abso[i]) / (1.0f + d / 7.0f);
        for (j = 0; j < used; j++)  /* (one a direction: 50 degrees apart) */
            if (s_dir[best[j].i][0] * s_dir[i][0] + s_dir[best[j].i][2] * s_dir[i][2] > 0.64f)
                break;
        if (j < used) {
            if (w > best[j].w)
                best[j].w = w, best[j].i = i;
            continue;
        }
        if (used < SM_ECHOES)
            best[used].w = w, best[used++].i = i;
        else {
            for (j = 0, used = SM_ECHOES; j < SM_ECHOES; j++)
                if (best[j].w < w) {
                    best[j].w = w, best[j].i = i;
                    break;
                }
        }
    }
    for (j = 0; j < SM_ECHOES; j++) {
        float g = 0.0f, d = 10.0f, pan = 0.0f;
        if (j < used) {
            const float *q = s_dir[best[j].i];
            d = s_probe[0].dist[best[j].i];
            g = 0.42f * best[j].w * (0.35f + 0.65f * m.sky);    /* (in a closed room they are the room itself) */
            pan = 0.8f * (q[0] * s_lisRight[0] + q[1] * s_lisRight[1] + q[2] * s_lisRight[2]);
            r.echo[j].delay = 2.0f * d / SOUND_C;
            r.echo[j].cutoff = 6500.0f * expf(-d / 28.0f) + 700.0f;
            r.echo[j].pan = pan;
        }
        r.echo[j].gain += (g - r.echo[j].gain) * k;
    }
    s_room = r;
    smXRoom(&r);
}

/* the line from the listener to a source: 0 free .. 1 blocked, and the source's own roof */
static void testSource(SFXSRC *s, const float *pos)
{
    const float *l = s_lis[0];
    float d[3], side[3], a[3], b[3], len, w = 0.0f;
    static const float up[3] = {0.0f, 1.0f, 0.0f};
    COLLHIT h;
    int i, k;
    if (s_nLis > 1) {               /* (the split screen: the nearer player's) */
        float x = 0.0f, y = 0.0f;
        for (i = 0; i < 3; i++)
            x += (pos[i] - s_lis[0][i]) * (pos[i] - s_lis[0][i]), y += (pos[i] - s_lis[1][i]) * (pos[i] - s_lis[1][i]);
        if (y < x)
            l = s_lis[1];
    }
    for (i = 0; i < 3; i++)
        d[i] = pos[i] - l[i];
    len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    s->tested = 0.0f;
    if (s_occl && len > 0.6f) {
        float m = sqrtf(d[0] * d[0] + d[2] * d[2]);
        side[0] = m > 1e-4f ? -d[2] / m : 1.0f, side[1] = 0.0f, side[2] = m > 1e-4f ? d[0] / m : 0.0f;
        for (k = 0; k < 4; k++) {   /* straight, 0.7 m left and right, 1.2 m over it: a post hides nothing */
            static const float sw[4] = {0.0f, -0.7f, 0.7f, 0.0f}, sh[4] = {0.12f, 0.2f, 0.2f, 1.2f}, wt[4] = {0.4f, 0.2f, 0.2f, 0.2f};
            for (i = 0; i < 3; i++) {
                b[i] = pos[i] + side[i] * sw[k];
                a[i] = l[i];
            }
            b[1] += sh[k];
            if (!collSegmentClear(g_scene, a, b, RAYF, &h) && h.dist < len - 0.35f)
                w += wt[k];
            else if (!k)
                break;              /* (seen: free) */
        }
        s->occT = w;
    } else
        s->occT = 0.0f;
    if (s_spaces) {
        memcpy(a, pos, sizeof(a));
        a[1] += 0.25f;
        b[0] = 0.35f, b[1] = 0.8f, b[2] = 0.48f;
        s->roofT = 0.6f * (collRay(g_scene, a, up, 12.0f, RAYF, &h) ? 1.0f : 0.0f) +
                   0.4f * (collRay(g_scene, a, b, 14.0f, RAYF, &h) ? 1.0f : 0.0f);
        if (s->roof < 0.0f)
            s->roof = s->roofT;
    }
}

/* ---- the frame ---- */

void sfxFrame(float dt, int n, const float *const *cams, int paused)
{
    int i, k, cut = 0;
    float p[3];
    s_dt = dt;
    if (g_scene != s_scene) {       /* another map (or none): nothing carries over */
        ambMapEnd();
        s_scene = g_scene;
        memset(s_probe, 0, sizeof(s_probe));
        for (i = 0; i < PROBE_DIRS; i++)
            s_probe[0].dist[i] = s_probe[1].dist[i] = PROBE_RANGE;
        s_carOk = 0;
        s_tunnel = 0;
        s_tunnelIn = 0.0f;
        s_lisSeen = 0;
        s_open = 1.0f;
        s_under = 0.0f;
        s_room.level = 0.0f;
        for (i = 0; i < SM_ECHOES; i++)
            s_room.echo[i].gain = 0.0f;
        smXRoom(&s_room);
        smXListener(SMX_OPEN, 1.0f);
    }
    s_nLis = n > 2 ? 2 : n;
    if (n < 1 || !cams)
        return;
    for (i = 0; i < s_nLis; i++) {
        mtxGetPos(cams[i], p);
        if (!i) {
            float v[3], sp = 0.0f, turn;
            for (k = 0; k < 3; k++) {
                v[k] = dt > 1e-5f ? (p[k] - s_lis[0][k]) / dt : 0.0f;
                sp += v[k] * v[k];
            }
            turn = cams[0][8] * s_lisFront[0] + cams[0][9] * s_lisFront[1] + cams[0][10] * s_lisFront[2];
            cut = !s_lisSeen || sp > JUMP_MS * JUMP_MS || turn < 0.5f;
            if (cut)
                memset(s_lisVel, 0, sizeof(s_lisVel));
            else if (!paused && dt > 1e-5f)
                for (k = 0; k < 3; k++)
                    s_lisVel[k] += (v[k] - s_lisVel[k]) * (1.0f - expf(-dt / VEL_TAU));
            s_lisSeen = 1;
            memcpy(s_lisRight, cams[0], sizeof(s_lisRight));
            memcpy(s_lisFront, cams[0] + 8, sizeof(s_lisFront));
        }
        memcpy(s_lis[i], p, sizeof(p));
    }
    if (paused || g_gmp.idle || !g_scene || !g_scene->coll)
        return;
    if (s_carOk)
        s_carOk--;
    if (s_spaces || g_modern.ambience > 0.0f || g_modern.weatherSound) {    /* (the last two: only the open sky) */
        double t0 = clockSec();
        s_probeOwed += dt * PROBE_RATE;
        if (cut)                    /* a new place: heard as it is at once */
            s_probeOwed = PROBE_DIRS * 2.0f;
        else if (s_probeOwed > 24.0f)
            s_probeOwed = 24.0f;
        for (i = 0; s_probeOwed >= 1.0f; i++, s_probeOwed -= 1.0f)
            if ((i & 1) && s_carOk) {
                p[0] = s_car[0], p[1] = s_car[1] + 0.3f, p[2] = s_car[2];
                probeStep(&s_probe[1], p);
            } else
                probeStep(&s_probe[0], s_lis[0]);
        s_rays += i;
        s_rayCost += clockSec() - t0;
        if (s_probe[0].full && s_spaces)
            roomOf(cut ? 1.0f : dt);
        else if (s_probe[0].full) {
            PLACE a;
            placeOf(&s_probe[0], &a);
            s_open += (a.sky - s_open) * (cut ? 1.0f : 1.0f - expf(-dt / ROOM_TAU));
        }
    }
    if (s_occl || s_spaces) {
        s_testOwed += dt * TEST_RATE;
        if (s_testOwed > 4.0f)
            s_testOwed = 4.0f;
    }
    {   /* the listener's own ears: under water, in snow */
        float d, cutoff = SMX_OPEN, gain = 1.0f, m = ambMuffle();
        int under = s_occl && waterUnder(s_lis[0], &d) && d < -0.03f;
        s_under += ((under ? 1.0f : 0.0f) - s_under) * (1.0f - expf(-dt / 0.05f));
        if (s_under > 0.02f) {
            cutoff = SMX_OPEN * powf(WATER_CUT / SMX_OPEN, s_under);
            gain = 1.0f + (WATER_GAIN - 1.0f) * s_under;
        }
        smXListener(cutoff < m ? cutoff : m, gain);
    }
}

/* the turn of the tests: the sources are asked in the order they come, the ones waiting longest first */
static int testTurn(SFXSRC *s, int now)
{
    if (!g_scene || !g_scene->coll || g_gmp.idle)
        return 0;
    if (now || s->tested > 0.6f)
        return s_testOwed > -6.0f;
    return s_testOwed >= 1.0f && s->tested > 0.12f;
}

void sfxSource(SFXSRC *s, SMBUF *voice, const float *pos, int now)
{
    SMX x;
    float k = 1.0f - expf(-s_dt / OCC_TAU), room;
    if (!voice || !s_run)
        return;
    smXDefaults(&x);
    x.pitch = s->vPitch;
    x.gain = s->vGain;
    x.cutoff = s->vCut;
    room = 1.0f - s_open;
    switch (s->role) {
    case SFXR_ENGINE: x.bus = SMB_ENGINE; break;
    case SFXR_HIT: x.bus = s->strength > 0.6f ? SMB_IMPACT : SMB_FX; break;
    case SFXR_IMPACT: x.bus = SMB_IMPACT; break;
    case SFXR_MSG: x.bus = SMB_MSG; x.dry = 1; break;
    case SFXR_AMB: case SFXR_RAIN: x.bus = SMB_AMB; break;
    default: x.bus = SMB_FX; break;
    }
    if (s->solo)
        x.bus = SMB_MSG;
    if (g_modern.weatherSound && s->role == SFXR_RAIN) {        /* under a roof the rain is outside */
        float c = SMX_OPEN * powf(1100.0f / SMX_OPEN, room * room);
        x.cutoff = c < x.cutoff ? c : x.cutoff;
        x.gain *= 1.0f - 0.45f * room;
    } else if (g_modern.weatherSound && s->role == SFXR_THUNDER) {      /* strength: 1 overhead .. 0 far off */
        float dim = 1.0f - s->strength;
        x.cutoff = 16000.0f * powf(450.0f / 16000.0f, dim);
        x.gain *= powf(10.0f, (3.0f - 9.0f * dim) / 20.0f);
        x.pitch *= 1.0f - 0.10f * dim;
    }
    if (pos && s_nLis) {
        float d[3], dist = 0.0f, vr = 0.0f, sp = 0.0f, v[3];
        int i, jump;
        for (i = 0; i < 3; i++) {
            d[i] = pos[i] - s_lis[0][i];
            dist += d[i] * d[i];
            v[i] = s_dt > 1e-5f ? (pos[i] - s->last[i]) / s_dt : 0.0f;
            sp += v[i] * v[i];
        }
        dist = sqrtf(dist);
        jump = now || !s->seen || sp > JUMP_MS * JUMP_MS;
        if (jump) {
            memset(s->vel, 0, sizeof(s->vel));
            s->pitch = 1.0f;
        } else if (s_dt > 1e-5f)
            for (i = 0; i < 3; i++)
                s->vel[i] += (v[i] - s->vel[i]) * (1.0f - expf(-s_dt / VEL_TAU));
        memcpy(s->last, pos, sizeof(s->last));
        s->seen = 1;
        if (s_dopp && s_nLis == 1 && dist > 0.05f) {
            float want;
            for (i = 0; i < 3; i++)         /* the distance grows: lower */
                vr += (s->vel[i] - s_lisVel[i]) * d[i] / dist;
            vr *= dist < 1.0f ? dist : 1.0f;    /* (through the head: no step) */
            want = SOUND_C / (SOUND_C + (vr < -80.0f ? -80.0f : vr > 80.0f ? 80.0f : vr));
            s->pitch += (want - s->pitch) * (1.0f - expf(-s_dt / 0.03f));
        } else if (s_dopp)
            s->pitch = 1.0f;
        if (s_dopp)
            x.pitch *= s->pitch;
        s->tested += s_dt;
        if ((s_occl || s_spaces) && s->role != SFXR_AMB && testTurn(s, now)) {
            double t0 = clockSec();
            s_testOwed -= 1.0f;
            testSource(s, pos);
            s_rayCost += clockSec() - t0;
            if (now)
                s->occ = s->occT;
        }
        s->occ += (s->occT - s->occ) * k;
        s->roof += (s->roofT - s->roof) * k;
        if (s_occl) {
            float c;
            x.gain *= powf(10.0f, -OCC_DB * s->occ / 20.0f);
            c = SMX_OPEN * powf(OCC_CUT / SMX_OPEN, powf(s->occ, 0.8f));
            c *= expf(-(dist > 3.0f ? dist - 3.0f : 0.0f) / AIR_M);
            if (c < x.cutoff)
                x.cutoff = c;
        }
        if (s_spaces) {             /* a hidden source is heard through the room, a source in a tunnel brings its own */
            float r = s->roof < 0.0f ? room : s->roof;
            x.send = 0.45f + 0.55f * (r > room ? r : room);
            x.send *= 1.0f + 0.6f * (s_occl ? s->occ : 0.0f);
            x.echo = 0.7f * (1.0f - (s_occl ? 0.5f * s->occ : 0.0f));
        }
    } else if (s_spaces && s->role != SFXR_MSG && s->role != SFXR_AMB && s->role != SFXR_SCRIPT && s->role != SFXR_RAIN) {
        x.send = 1.0f;              /* the player's own car */
        x.echo = 1.0f;
        if (s->role == SFXR_THUNDER)
            x.send = 0.5f, x.echo = 0.6f;
    }
    s->lastPitch = x.pitch;
    {   /* a test aid (default off): RCCARSRE_SFXLOG=<file.csv>, every source every frame */
        static FILE *f;
        static int tried;
        if (!tried) {
            const char *e = getenv("RCCARSRE_SFXLOG");
            tried = 1;
            if (e && *e && (f = fopen(e, "w")) != NULL)
                fprintf(f, "t,src,role,x,y,z,lx,ly,lz,doppler,occ,roof,gain,pitch,cutoff,send,now\n");
        }
        if (f)
            fprintf(f, "%.3f,%p,%i,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.4f,%.3f,%.3f,%.3f,%.4f,%.0f,%.3f,%i\n", (double)sndCapClock() * 0.001,
                    (void *)s, s->role, (double)(pos ? pos[0] : 0.0f), (double)(pos ? pos[1] : 0.0f), (double)(pos ? pos[2] : 0.0f),
                    (double)s_lis[0][0], (double)s_lis[0][1], (double)s_lis[0][2], (double)s->pitch, (double)s->occ, (double)s->roof,
                    (double)x.gain, (double)x.pitch, (double)x.cutoff, (double)x.send, now);
    }
    smXSet(voice, &x, now);
}

/* ---- the channels ---- */

static int startsWith(const char *s, const char *p)
{
    return !_strnicmp(s, p, strlen(p));
}

/* what a channel's sound is */
static int roleOf(const SNDCHAN *ch, int idx)
{
    const char *n = ch->name;
    if (startsWith(n, "car_CDT"))
        return idx == 4 || idx == 5 ? SFXR_ENGINE : idx == 3 ? SFXR_WORLD : SFXR_IMPACT;
    if (startsWith(n, "car_Surfaces"))
        return (idx >= 5 && idx <= 8) || (idx >= 10 && idx <= 14) || idx == 17 ? SFXR_HIT : SFXR_WORLD;
    if (startsWith(n, "carAI_Surfaces"))
        return idx < 3 ? SFXR_HIT : SFXR_WORLD;
    if (startsWith(n, "car_suspension"))
        return SFXR_HIT;
    if (startsWith(n, "car_motor") || startsWith(n, "carAI_motor"))
        return SFXR_ENGINE;
    if (startsWith(n, "Checkpoint") || startsWith(n, "Prestart") || startsWith(n, "Menu") || (ch->flags & SNDC_INPAUSE))
        return SFXR_MSG;
    if (startsWith(n, "burst") || startsWith(n, "bullet"))
        return SFXR_IMPACT;
    if (startsWith(n, "ground_noise") || ch->kind == 3)
        return SFXR_AMB;
    return SFXR_WORLD;
}

void sfxBegin(SNDCHAN *ch)
{
    SFXSRC *s = &ch->sx;
    const SNDENTRY *e = ch->cur;
    int vary;
    s->role = roleOf(ch, ch->curIndex);
    s->vPitch = s->vGain = 1.0f;
    s->vCut = SMX_OPEN;
    ch->clockLeft = 0.0f;
    vary = s_vary && s->role != SFXR_MSG && s->role != SFXR_ENGINE && s->role != SFXR_AMB && !(e->flags & SNDE_LOOP) &&
           e->loops <= 1 && e->file->lengthMs > 20 && e->file->lengthMs < 3500 && !e->start;
    if (startsWith(ch->name, "car_Surfaces") || startsWith(ch->name, "carAI_Surfaces"))
        s->strength = s->role == SFXR_HIT ? 1.0f + e->volume / 5.0f : 1.0f;     /* (0x50a940: -5 .. 0 dB over 1 .. 35 km/h) */
    if (s->strength < 0.0f)
        s->strength = 0.0f;
    if (vary) {
        static float last[SND_WAVES][2];
        int f = (int)(e->file - sndWaves()), tries;
        float p = 0.0f, g = 0.0f;
        for (tries = 0; tries < 8; tries++) {
            p = rnd1() * HIT_PITCH, g = rnd1();
            if (f < 0 || f >= SND_WAVES || fabsf(p - last[f][0]) > 0.35f * HIT_PITCH)
                break;
        }
        if (f >= 0 && f < SND_WAVES)
            last[f][0] = p, last[f][1] = g;
        /* a harder hit is a little lower, brighter and louder */
        s->vPitch = 1.0f + p - 0.03f * (s->strength - 0.5f);
        s->vGain = powf(10.0f, (g * 1.3f - 2.5f * (1.0f - s->strength)) / 20.0f);
        s->vCut = 2800.0f * powf(SMX_OPEN / 2800.0f, 0.25f + 0.75f * s->strength) * (1.0f + 0.25f * rnd1());
        ch->elapsed += (unsigned)((rnd1() + 1.0f) * 3.5f);     /* (0 .. 7 ms into it) */
    }
    s->lastPitch = s->vPitch;
}

unsigned sfxClock(SNDCHAN *ch, unsigned ms)
{
    float t;
    unsigned n;
    if ((ch->cur->flags & SNDE_LOOP) || ch->sx.lastPitch == 1.0f)
        return ms;
    t = (float)ms * ch->sx.lastPitch + ch->clockLeft;
    n = (unsigned)t;
    ch->clockLeft = t - (float)n;
    return n;
}

void sfxChannel(SNDCHAN *ch, SMBUF *voice, int now)
{
    int placed = !(ch->cur->flags & SNDE_2D) && (ch->kind == 1 || ch->kind == 2);
    sfxSource(&ch->sx, voice, placed ? ch->pos : NULL, now);
}

void sfxLate(float dt)
{
    static float duck;
    sndLiveFrame();
    sndOneShotFrame();
    ambFrame(dt, g_gmp.idle || !g_scene);
    if (s_mix) {
        float d = MUSIC_DUCK * smXDuckDb();
        if (fabsf(d - duck) > 0.2f || (d > -0.05f && duck != 0.0f)) {
            duck = d > -0.05f ? 0.0f : d;
            musicMixDuck(duck);
        }
    }
    if (sndDiag()) {                /* (RCCARSRE_SNDDIAG: every second what the layer thinks) */
        static float t;
        SMSTATS st;
        if ((t += dt) >= 1.0f) {
            t = 0.0f;
            smXStats(&st);
            logLevel(5, "SNDFX: room decay %.2f s level %.3f hf %.2f, open sky %.2f, tunnel %.2f, echoes %.0f ms %.2f / %.0f ms %.2f / "
                        "%.0f ms %.2f / %.0f ms %.2f; listener %.1f %.1f %.1f, %.1f m/s; %i voices (%i culled), peak %.2f -> %.2f, "
                        "limiter %.1f dB, duck %.1f dB, mixing %.2f %% of a core; %i probe rays, all rays %.2f ms\n", (double)s_room.decay, (double)s_room.level,
                     (double)s_room.hfRatio, (double)s_open, (double)s_tunnelIn, s_room.echo[0].delay * 1000.0, (double)s_room.echo[0].gain,
                     s_room.echo[1].delay * 1000.0, (double)s_room.echo[1].gain, s_room.echo[2].delay * 1000.0, (double)s_room.echo[2].gain,
                     s_room.echo[3].delay * 1000.0, (double)s_room.echo[3].gain, (double)s_lis[0][0], (double)s_lis[0][1], (double)s_lis[0][2],
                     (double)sqrtf(s_lisVel[0] * s_lisVel[0] + s_lisVel[1] * s_lisVel[1] + s_lisVel[2] * s_lisVel[2]), st.voices, st.culled,
                     (double)st.peakIn, (double)st.peakOut, (double)st.limitDb, (double)st.duckDb,
                     st.seconds > 0.0 ? st.cost / st.seconds * 100.0 : 0.0, s_rays, s_rayCost * 1000.0);
            s_rays = 0;
            s_rayCost = 0.0;
        }
    }
}
