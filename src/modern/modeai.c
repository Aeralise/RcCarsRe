/* The AI cars of a game mode (modern, not in the original game; Lua API 1.4 rc.ai, include\luamode.h). An AI racer
 * normally replays its recorded path (racers.c followPath); with a mode's order it runs as a rigid body, as the
 * original's car off its path does (0x4fe360), with the controls set here.
 *
 * The drivable network (the road graph, built at GO): every racer's recorded paths (the track's AI<n>Path profiles,
 * so only ground the original's AI drives), sampled every ROAD_STEP metres; consecutive points are linked, and
 * points of different paths within LINK_DIST (and LINK_DY in height) of each other too. Each point is checked on both
 * sides HAZARD_SIDE metres off the path: ground under the water surface (water.c's water ray), or no ground within
 * DROP_DEPTH below (an edge), marks it hazardous on that side; the car slows there and keeps off that side.
 * Every TICK seconds each car's graph distances to every point are found (Dijkstra from the point nearest to the
 * car); the orders then use them:
 *  - "chase": the target (or, without one, the nearest by the graph of the order's targets / of the other teams,
 *    taken again only when another is clearly nearer, CHASE_SWITCH); within CHASE_DIRECT metres, both cars on the
 *    graph, straight at it, aimed ahead by its velocity (at most 1 s); else along the graph's shortest way to it;
 *  - "flee": of the points within FLEE_RANGE metres by the graph, the one with the best score (its graph distance
 *    from the nearest threat, plus a quarter of the mean over the threats, plus a little of its own distance: as far
 *    away as it can go) whose way there never comes nearer to a threat than the order's caution; when there is none
 *    (cornered) the way with the most clearance, so the car breaks out past the chaser instead of stopping; a threat
 *    ahead within AVOID_DIST pushes the steering to its other side;
 *  - "stop" (and a frozen car): no throttle, the brake;
 *  - "path": the original's driving (back to its path, then the replay).
 * The car steers to the point STEER_AHEAD metres on along its way (close to the path over bridges and piers): the
 * heading error x 1.2 degrees of wheel, at most the original's 35, at 120 degrees a second; the throttle is the
 * order's speed, less in turns (x 0.6 over 35 degrees, x 0.35 over 90) and beside hazards (x 0.7); a target behind
 * within 5 m is reached in reverse. Off the graph (more than ROAD_FAR) the car drives back to it first.
 * Stuck (no STUCK_MOVE metres of progress in STUCK_WINDOW seconds, slower than 1.5 m/s): the car probes left and
 * right ahead (rays of PROBE_LEN metres against the level, then the ground at their ends: water and edges count as
 * blocked), backs off for REVERSE_TIME seconds turning its nose away from the obstacle's side, then drives a
 * waypoint round it on the freer side (DETOUR_TIME at most) and goes on with its order; for BLOCK_MEMORY seconds
 * its targets are shifted to that side, so it does not take the same line again. Each step is logged. Only when
 * the mode allows respawns (rc.mode.respawn) a car stuck three times within 12 s is put back (carphys.c's hook:
 * the nearest graph point). racers.c keeps the original's roof check (0x4fe480: set upright in place). Entries into
 * the water of a driven car are logged. */
#include <windows.h>
#include <math.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "geom.h"
#include "follow.h"
#include "collide.h"
#include "r3dscene.h"
#include "water.h"
#include "carphys.h"
#include "racers.h"
#include "racelogic.h"
#include "luamode.h"

#define ROAD_MAX 8192
#define ROAD_STEP 1.5f
#define LINK_DIST 2.5f
#define LINK_DY 0.6f
#define MAX_ADJ 6
#define HAZARD_SIDE 1.3f
#define DROP_DEPTH 1.2f
#define ROAD_FAR 8.0f
#define STEER_AHEAD 3.5f
#define CHASE_DIRECT 8.0f
#define CHASE_SWITCH 0.75f
#define FLEE_RANGE 30.0f
#define AVOID_DIST 7.0f
#define TICK 0.2f
#define STUCK_WINDOW 1.75f
#define STUCK_MOVE 0.8f
#define PROBE_LEN 3.0f
#define REVERSE_TIME 0.9f
#define DETOUR_TIME 2.5f
#define BLOCK_MEMORY 4.0f
#define WAY_MAX 64
#define CHAIN_MAX 1024
#define HZ_WATER 1
#define HZ_DROP 2

static float (*s_pt)[3];            /* the graph's points */
static int *s_line;
static unsigned char *s_hz;         /* HZ_* */
static float (*s_hzDir)[2];         /* towards the hazard (x / z), 0 none */
static int (*s_adj)[MAX_ADJ];
static unsigned char *s_nAdj;
static int s_n;
static int s_lineFirst[32], s_lineLast[32], s_lineLoop[32], s_nLines;
static float *s_dist[MODE_CARS];    /* each car's graph distances (from its nearest point) */
static int *s_prev[MODE_CARS];
static int s_node[MODE_CARS];       /* each car's nearest point, -1 off the graph */
static float s_nodeD[MODE_CARS];
static float s_tick, s_logT;
static int *s_heap;                 /* Dijkstra's heap of points */
static int *s_heapAt;

static struct {
    int target;                     /* chase: the chosen target */
    int way[WAY_MAX], nWay;         /* the way's points, from the car on */
    int breakout;                   /* flee: cornered, the way with the most clearance */
    float moveT;                    /* the stuck watch */
    float movePos[3];
    int detour;                     /* 0 none, 1 backing off, 2 round the obstacle */
    float detourT;
    float revSteer;                 /* the wheels while backing off */
    float side[3];                  /* the freer side (unit, x / z) */
    float wp[3];                    /* the waypoint round it */
    float blockedUntil;             /* the clock until the side bias ends */
    float clock;                    /* this car's own clock (driven time) */
    float stuckAt[3];               /* the clocks of the last three stucks */
    int givenUp;                    /* detours in a row that got nowhere */
    float detourFrom[3];            /* where the detour began */
    int inWater;
    int waterEntries;
} s_ai[MODE_CARS];

static float d3(const float *a, const float *b)
{
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

static float dxz(const float *a, const float *b)
{
    float x = a[0] - b[0], z = a[2] - b[2];
    return sqrtf(x * x + z * z);
}

void modeAiEnd(void)
{
    int i;
    memFree(s_pt), memFree(s_line), memFree(s_hz), memFree(s_hzDir), memFree(s_adj), memFree(s_nAdj);
    memFree(s_heap), memFree(s_heapAt);
    s_pt = NULL, s_line = NULL, s_hz = NULL, s_hzDir = NULL, s_adj = NULL, s_nAdj = NULL, s_heap = NULL;
    s_heapAt = NULL;
    for (i = 0; i < MODE_CARS; i++) {
        memFree(s_dist[i]), memFree(s_prev[i]);
        s_dist[i] = NULL, s_prev[i] = NULL;
    }
    s_n = s_nLines = 0;
}

static void link(int a, int b)
{
    int k;
    if (a == b || s_nAdj[a] >= MAX_ADJ || s_nAdj[b] >= MAX_ADJ)
        return;
    for (k = 0; k < s_nAdj[a]; k++)
        if (s_adj[a][k] == b)
            return;
    s_adj[a][s_nAdj[a]++] = b;
    s_adj[b][s_nAdj[b]++] = a;
}

/* the hazards beside point i (dir: the path's unit direction in x / z): HAZARD_SIDE metres off the path on both
 * sides, the ground by a ray down from 1 m above; under the water surface, or none within DROP_DEPTH under the
 * point */
static void hazards(int i, const float *dir)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    int side;
    s_hz[i] = 0;
    s_hzDir[i][0] = s_hzDir[i][1] = 0.0f;
    for (side = -1; side <= 1; side += 2) {
        float q[3], o[3], wy, depth;
        COLLHIT h;
        int bad = 0;
        q[0] = s_pt[i][0] + (float)side * dir[2] * HAZARD_SIDE;
        q[1] = s_pt[i][1];
        q[2] = s_pt[i][2] - (float)side * dir[0] * HAZARD_SIDE;
        o[0] = q[0], o[1] = q[1] + 1.0f, o[2] = q[2];
        if (!g_scene || !collRay(g_scene, o, down, 1.6f + DROP_DEPTH, COLLQ_NO_INST, &h) ||
            h.point[1] < s_pt[i][1] - 0.6f - DROP_DEPTH)
            bad = HZ_DROP;
        else {
            float g[3];
            g[0] = q[0], g[1] = h.point[1] + 0.02f, g[2] = q[2];
            if (waterLevel(g, &wy, &depth) && depth < 0.0f)
                bad = HZ_WATER;
        }
        if (bad) {
            s_hz[i] |= (unsigned char)bad;
            s_hzDir[i][0] += (float)side * dir[2];
            s_hzDir[i][1] -= (float)side * dir[0];
        }
    }
}

/* GO: the graph from the racers' paths (an AI racer's three, the player's start path when it has one) */
#define SPARE_PATHS 15

void modeAiBegin(void)
{
    int i, p, k, nHz = 0, nWet = 0, nLinks = 0;
    modeAiEnd();
    memset(s_ai, 0, sizeof(s_ai));
    s_tick = s_logT = 0.0f;
    if (!modeActive())
        return;
    s_pt = (float (*)[3])memAlloc(sizeof(float) * 3 * ROAD_MAX);
    s_line = (int *)memAlloc(sizeof(int) * ROAD_MAX);
    s_hz = (unsigned char *)memCalloc(ROAD_MAX, 1);
    s_hzDir = (float (*)[2])memCalloc(ROAD_MAX, sizeof(float) * 2);
    s_adj = (int (*)[MAX_ADJ])memCalloc(ROAD_MAX, sizeof(int) * MAX_ADJ);
    s_nAdj = (unsigned char *)memCalloc(ROAD_MAX, 1);
    s_heap = (int *)memAlloc(sizeof(int) * ROAD_MAX);
    s_heapAt = (int *)memAlloc(sizeof(int) * ROAD_MAX);
    if (!s_pt || !s_line || !s_hz || !s_hzDir || !s_adj || !s_nAdj || !s_heap || !s_heapAt) {
        modeAiEnd();
        return;
    }
    for (i = 0; i < MODE_CARS; i++)
        s_ai[i].target = -1;
    for (i = 0; i < MODE_CARS + SPARE_PATHS; i++)    /* (then the track's own AI paths, loaded only for a race
                                                      * without AI cars: the network's, racers.c) */
        for (p = 0; p < 3; p++) {
            const float *f;
            int stride, cnt, first = s_n;
            float last[3];
            if (i < MODE_CARS)
                cnt = racersPathFrames(i, p, &f, &stride);
            else
                cnt = p ? 0 : racersSparePathFrames(i - MODE_CARS, &f, &stride);
            if (cnt < 2 || s_nLines >= 32)
                continue;
            for (k = 0; k < cnt && s_n < ROAD_MAX; k++) {
                const float *q = f + k * stride + 1;
                if (k && d3(q, last) < ROAD_STEP)
                    continue;
                memcpy(s_pt[s_n], q, 12);
                s_line[s_n] = s_nLines;
                memcpy(last, q, 12);
                s_n++;
            }
            if (s_n - first < 2) {
                s_n = first;
                continue;
            }
            s_lineFirst[s_nLines] = first;
            s_lineLast[s_nLines] = s_n - 1;
            s_lineLoop[s_nLines] = d3(s_pt[first], s_pt[s_n - 1]) < 6.0f;
            for (k = first; k < s_n - 1; k++)
                link(k, k + 1);
            if (s_lineLoop[s_nLines])
                link(s_n - 1, first);
            s_nLines++;
        }
    for (i = 0; i < s_n; i++)               /* the paths' crossings and side by side stretches */
        for (k = i + 1; k < s_n; k++)
            if (s_line[k] != s_line[i] && dxz(s_pt[i], s_pt[k]) < LINK_DIST &&
                fabsf(s_pt[i][1] - s_pt[k][1]) < LINK_DY) {
                link(i, k);
                nLinks++;
            }
    for (i = 0; i < s_n; i++) {
        float dir[3], l;
        int a = i > s_lineFirst[s_line[i]] ? i - 1 : i, b = i < s_lineLast[s_line[i]] ? i + 1 : i;
        dir[0] = s_pt[b][0] - s_pt[a][0], dir[1] = 0.0f, dir[2] = s_pt[b][2] - s_pt[a][2];
        l = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
        if (l < 1e-4f)
            continue;
        dir[0] /= l, dir[2] /= l;
        hazards(i, dir);
        nHz += s_hz[i] != 0;
        nWet += (s_hz[i] & HZ_WATER) != 0;
    }
    for (i = 0; i < MODE_CARS; i++) {
        s_dist[i] = (float *)memAlloc(sizeof(float) * (size_t)(s_n ? s_n : 1));
        s_prev[i] = (int *)memAlloc(sizeof(int) * (size_t)(s_n ? s_n : 1));
        s_node[i] = -1;
    }
    logMsg("Game modes: the AI's road graph: %i point(s) on %i path(s), %i cross link(s), %i point(s) beside a "
           "hazard (%i water)", s_n, s_nLines, nLinks, nHz, nWet);
}

/* ---- Dijkstra over the graph ---- */

static void heapUp(int k, const float *d)
{
    int v = s_heap[k];
    while (k > 0) {
        int p = (k - 1) / 2;
        if (d[s_heap[p]] <= d[v])
            break;
        s_heap[k] = s_heap[p];
        s_heapAt[s_heap[k]] = k;
        k = p;
    }
    s_heap[k] = v;
    s_heapAt[v] = k;
}

static void heapDown(int k, int n, const float *d)
{
    int v = s_heap[k];
    for (;;) {
        int c = 2 * k + 1;
        if (c >= n)
            break;
        if (c + 1 < n && d[s_heap[c + 1]] < d[s_heap[c]])
            c++;
        if (d[s_heap[c]] >= d[v])
            break;
        s_heap[k] = s_heap[c];
        s_heapAt[s_heap[k]] = k;
        k = c;
    }
    s_heap[k] = v;
    s_heapAt[v] = k;
}

/* s_heapAt: -1 never reached, -2 done, else the place in the heap */
static void dijkstra(int src, float *d, int *prev)
{
    int i, n = 0;
    for (i = 0; i < s_n; i++) {
        d[i] = 1e30f;
        prev[i] = -1;
        s_heapAt[i] = -1;
    }
    if (src < 0)
        return;
    d[src] = 0.0f;
    s_heap[n++] = src;
    s_heapAt[src] = 0;
    while (n > 0) {
        int u = s_heap[0], k;
        s_heapAt[u] = -2;
        s_heap[0] = s_heap[--n];
        if (n > 0) {
            s_heapAt[s_heap[0]] = 0;
            heapDown(0, n, d);
        }
        for (k = 0; k < s_nAdj[u]; k++) {
            int v = s_adj[u][k];
            float nd = d[u] + d3(s_pt[u], s_pt[v]);
            if (s_heapAt[v] == -2 || nd >= d[v])
                continue;
            d[v] = nd;
            prev[v] = u;
            if (s_heapAt[v] < 0) {
                s_heap[n] = v;
                s_heapAt[v] = n;
                n++;
            }
            heapUp(s_heapAt[v], d);
        }
    }
}

static int nearest(const float *p, float *dist)
{
    int i, best = -1;
    float bd = 1e30f;
    for (i = 0; i < s_n; i++) {
        float d = d3(p, s_pt[i]);
        if (d < bd)
            bd = d, best = i;
    }
    if (dist)
        *dist = bd;
    return best;
}

int modeRoadNearest(const float *p, float *pos, float *dir)
{
    float d, l, sgn;
    int i = nearest(p, &d), j;
    if (i < 0)
        return 0;
    memcpy(pos, s_pt[i], 12);
    j = i < s_lineLast[s_line[i]] ? i + 1 : i - 1;
    sgn = j > i ? 1.0f : -1.0f;
    dir[0] = (s_pt[j][0] - s_pt[i][0]) * sgn;
    dir[2] = (s_pt[j][2] - s_pt[i][2]) * sgn;
    dir[1] = 0.0f;
    l = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
    if (l < 1e-6f)
        dir[0] = 0.0f, dir[2] = 1.0f;
    else
        dir[0] /= l, dir[2] /= l;
    logLevel(5, "Game modes: respawn on the road graph at %.2f %.2f %.2f (%.1f m from %.2f %.2f %.2f)\n", pos[0],
             pos[1], pos[2], d, p[0], p[1], p[2]);
    return 1;
}

static const float *carPos(int i)
{
    RACECAR *c = racersCar(i);
    return c && c->matrix ? c->matrix + 12 : NULL;
}

/* the graph distance from car a to car b (a's field); off the graph the straight one, made worse */
static float graphDist(int a, int b)
{
    const float *p = carPos(a), *q = carPos(b);
    if (!p || !q)
        return 1e30f;
    if (s_node[a] < 0 || s_node[b] < 0 || !s_dist[a] || s_dist[a][s_node[b]] > 1e29f)
        return d3(p, q) * 1.5f + 50.0f;
    return s_dist[a][s_node[b]] + s_nodeD[a] + s_nodeD[b];
}

/* the way from car c's point to point t (by c's field) into s_ai[c].way, from the car on */
static void wayTo(int c, int t)
{
    static int chain[CHAIN_MAX];
    int n = 0, i;
    while (t >= 0 && n < CHAIN_MAX) {
        chain[n++] = t;
        if (t == s_node[c])
            break;
        t = s_prev[c][t];
    }
    s_ai[c].nWay = 0;
    for (i = n - 1; i >= 0 && s_ai[c].nWay < WAY_MAX; i--)
        s_ai[c].way[s_ai[c].nWay++] = chain[i];
}

/* the clearance of the way from the car to t: the least graph distance of its points from the threats */
static float wayClear(int c, int t, unsigned threats)
{
    float clear = 1e30f;
    int n = 0, k;
    while (t >= 0 && n++ < CHAIN_MAX) {
        for (k = 0; k < MODE_CARS; k++)
            if ((threats & (1u << k)) && s_node[k] >= 0 && s_dist[k][t] < clear)
                clear = s_dist[k][t];
        if (t == s_node[c])
            break;
        t = s_prev[c][t];
    }
    return clear;
}

static unsigned otherTeams(int car)
{
    unsigned set = 0;
    int i, n = racersCarCount();
    for (i = 0; i < n && i < MODE_CARS; i++)
        if (i != car && modeTeam(i) != modeTeam(car))
            set |= 1u << i;
    return set;
}

/* the flight's way: the best scored point within FLEE_RANGE whose way keeps the caution, else the clearest */
static void fleeDecide(int i, unsigned set, float caution)
{
    int k, best = -1, bestClear = -1;
    float bs = -1e30f, bc = -1e30f;
    for (k = 0; k < s_n; k++) {
        float dmin = 1e30f, sum = 0.0f, s, cl;
        int z, nz = 0;
        if (s_dist[i][k] > FLEE_RANGE)
            continue;
        for (z = 0; z < MODE_CARS; z++)
            if ((set & (1u << z)) && s_node[z] >= 0) {
                float dz = s_dist[z][k] > 500.0f ? 500.0f : s_dist[z][k];
                dmin = dz < dmin ? dz : dmin;
                sum += dz;
                nz++;
            }
        if (!nz)
            dmin = 500.0f, sum = 500.0f, nz = 1;
        s = dmin + 0.25f * sum / (float)nz + 0.15f * s_dist[i][k] - (s_hz[k] ? 2.0f : 0.0f);
        cl = wayClear(i, k, set);
        if (cl >= caution && s > bs)
            bs = s, best = k;
        if (cl + 0.1f * s > bc)
            bc = cl + 0.1f * s, bestClear = k;
    }
    s_ai[i].breakout = best < 0;
    if (best < 0)
        best = bestClear;
    if (best >= 0)
        wayTo(i, best);
}

/* every TICK: the cars' nearest points and fields, then each driven car's way */
static void tick(void)
{
    int i, n = racersCarCount();
    for (i = 0; i < n && i < MODE_CARS; i++) {
        const float *p = carPos(i);
        s_node[i] = p ? nearest(p, &s_nodeD[i]) : -1;
        if (s_node[i] >= 0 && s_nodeD[i] > ROAD_FAR)
            s_node[i] = -1;
        if (s_dist[i] && s_prev[i])
            dijkstra(s_node[i], s_dist[i], s_prev[i]);
    }
    for (i = 0; i < n && i < MODE_CARS; i++) {
        int target, mode, k;
        unsigned set;
        float speed, caution;
        mode = modeAiOrder(i, &target, &set, &speed, &caution);
        s_ai[i].nWay = 0;
        if (s_node[i] < 0 || (mode != MODEAI_CHASE && mode != MODEAI_FLEE))
            continue;
        if (!set)
            set = otherTeams(i);
        if (mode == MODEAI_CHASE) {
            if (target < 0) {               /* the nearest reachable one; another only when clearly nearer */
                int best = -1;
                float bd = 1e30f, cur;
                for (k = 0; k < n && k < MODE_CARS; k++)
                    if ((set & (1u << k)) && graphDist(i, k) < bd)
                        bd = graphDist(i, k), best = k;
                cur = s_ai[i].target >= 0 && (set & (1u << s_ai[i].target)) ? graphDist(i, s_ai[i].target) : 1e30f;
                if (best >= 0 && (cur > 1e29f || bd < cur * CHASE_SWITCH)) {
                    if (best != s_ai[i].target)
                        logLevel(5, "Game modes: AI racer %i now chases racer %i (%.1f m by the road)\n", i, best, bd);
                    s_ai[i].target = best;
                }
                target = s_ai[i].target;
            } else
                s_ai[i].target = target;
            if (target >= 0 && s_node[target] >= 0)
                wayTo(i, s_node[target]);
        } else
            fleeDecide(i, set, caution);
    }
}

/* the steering point: along the way from its point nearest to the car, STEER_AHEAD on; *hz the hazards there */
static int wayPoint(int c, const float *p, float *out, int *hz)
{
    int i, at = 0, w;
    float bd = 1e30f, run = 0.0f;
    if (s_ai[c].nWay < 1)
        return 0;
    for (i = 0; i < s_ai[c].nWay; i++) {
        float d = d3(p, s_pt[s_ai[c].way[i]]);
        if (d < bd)
            bd = d, at = i;
    }
    for (i = at; i < s_ai[c].nWay - 1 && run < STEER_AHEAD; i++)
        run += d3(s_pt[s_ai[c].way[i]], s_pt[s_ai[c].way[i + 1]]);
    w = s_ai[c].way[i];
    memcpy(out, s_pt[w], 12);
    *hz = s_hz[s_ai[c].way[at]] | s_hz[w];
    out[0] -= s_hzDir[w][0] * 0.4f;         /* (keep off the hazard's side) */
    out[2] -= s_hzDir[w][1] * 0.4f;
    return 1;
}

static void brake(CARPHYS *c)
{
    memset(c->ctrl, 0, sizeof(c->ctrl));
    c->ctrl[CTRL_BRAKE].flags |= 1;
    c->ctrl[CTRL_BRAKE].value = 1.0f;
}

/* towards the target with the throttle k; push: extra wheel angle (avoidance) */
static void drive(CARPHYS *c, const float *matrix, const float *target, float k, float push, float dt)
{
    float z[3], d[3], ang, steer, dist, v;
    mtxGetAxisZ(matrix, z);
    d[0] = target[0] - c->rb.pos[0], d[1] = 0.0f, d[2] = target[2] - c->rb.pos[2];
    z[1] = 0.0f;
    dist = sqrtf(d[0] * d[0] + d[2] * d[2]);
    if (dist < 1e-4f)
        d[0] = z[0], d[2] = z[2];
    ang = (float)vecYawAngle(z, d);
    memset(c->ctrl, 0, sizeof(c->ctrl));
    if (fabsf(ang) > 120.0f && dist < 5.0f) {   /* just behind: reverse into it */
        steer = ang > 0.0f ? -35.0f : 35.0f;
        c->ctrl[CTRL_BACK].flags |= 1;
        c->ctrl[CTRL_BACK].value = k;
    } else {
        steer = ang * 1.2f + push;
        if (steer > 35.0f)
            steer = 35.0f;
        else if (steer < -35.0f)
            steer = -35.0f;
        v = fabsf(ang) > 90.0f ? 0.35f : fabsf(ang) > 35.0f ? 0.6f : 1.0f;
        c->ctrl[CTRL_FORW].flags |= 1;
        c->ctrl[CTRL_FORW].value = k * v;
    }
    c->steer = (float)moveTowards(c->steer, steer, 120.0f, dt);
}

/* a threat ahead within AVOID_DIST: the wheel angle that turns away from it */
static float avoid(int car, const float *matrix, unsigned threats)
{
    float z[3], push = 0.0f;
    const float *p = matrix + 12;
    int i, n = racersCarCount();
    mtxGetAxisZ(matrix, z);
    z[1] = 0.0f;
    for (i = 0; i < n && i < MODE_CARS; i++) {
        const float *q;
        float d[3], dist, ang;
        if (i == car || !(threats & (1u << i)) || !(q = carPos(i)))
            continue;
        d[0] = q[0] - p[0], d[1] = 0.0f, d[2] = q[2] - p[2];
        dist = sqrtf(d[0] * d[0] + d[2] * d[2]);
        if (dist > AVOID_DIST || dist < 1e-3f)
            continue;
        ang = (float)vecYawAngle(z, d);
        if (fabsf(ang) > 50.0f)
            continue;
        push += (ang >= 0.0f ? -1.0f : 1.0f) * 30.0f * (1.0f - dist / AVOID_DIST);
    }
    return push;
}

/* (once a second, level 5) the driven cars' distances: the log of a chase */
static void logState(void)
{
    int i, n = racersCarCount();
    for (i = 0; i < n && i < MODE_CARS; i++) {
        int target, mode;
        unsigned set;
        float speed, caution;
        mode = modeAiOrder(i, &target, &set, &speed, &caution);
        if (mode == MODEAI_CHASE && s_ai[i].target >= 0)
            logLevel(5, "Game modes: AI racer %i chases racer %i: %.1f m by the road (%.1f straight), %i point(s) "
                     "of way\n", i, s_ai[i].target, graphDist(i, s_ai[i].target),
                     d3(carPos(i), carPos(s_ai[i].target)), s_ai[i].nWay);
        else if (mode == MODEAI_FLEE) {
            int z, near_ = -1;
            float nd = 1e30f;
            if (!set)
                set = otherTeams(i);
            for (z = 0; z < n && z < MODE_CARS; z++)
                if ((set & (1u << z)) && graphDist(z, i) < nd)
                    nd = graphDist(z, i), near_ = z;
            if (near_ >= 0)
                logLevel(5, "Game modes: AI racer %i flees: nearest threat racer %i %.1f m by the road%s, %i point(s) "
                         "of way\n", i, near_, nd, s_ai[i].breakout ? " (cornered: breaking out)" : "",
                         s_ai[i].nWay);
        }
    }
}

static float len3(const float *v)
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* how far the car can go from p along dir (x / z, unit): a ray of PROBE_LEN 0.25 above the ground against the level,
 * then at its end the ground (a ray down): water or no ground within DROP_DEPTH counts as 0 */
static float probe(const float *p, const float *dir)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    float o[3], d[3], e[3], wy, depth, free_ = PROBE_LEN;
    COLLHIT h;
    o[0] = p[0], o[1] = p[1] + 0.25f, o[2] = p[2];
    d[0] = dir[0], d[1] = 0.0f, d[2] = dir[2];
    if (g_scene && collRay(g_scene, o, d, PROBE_LEN, COLLQ_NO_INST, &h))
        free_ = d3(o, h.point);
    e[0] = o[0] + d[0] * free_, e[1] = o[1] + 0.75f, e[2] = o[2] + d[2] * free_;
    if (!g_scene || !collRay(g_scene, e, down, 1.0f + DROP_DEPTH + 0.25f, COLLQ_NO_INST, &h))
        return 0.0f;                        /* (an edge) */
    {
        float g[3];
        g[0] = e[0], g[1] = h.point[1] + 0.02f, g[2] = e[2];
        if (waterLevel(g, &wy, &depth) && depth < 0.0f)
            return 0.0f;                    /* (water) */
    }
    return free_;
}

/* stuck: the probes ahead left and right, the backing off away from the obstacle, the side to go round it */
static void detourStart(int car, const float *matrix, const float *p)
{
    float z[3], x[3], nx[3], dl[3], dr[3], fl, fr, ang, l;
    mtxGetAxisZ(matrix, z);
    x[0] = matrix[0], x[1] = 0.0f, x[2] = matrix[2];
    z[1] = 0.0f;
    l = len3(z);
    if (l > 1e-4f)
        z[0] /= l, z[2] /= l;
    l = len3(x);
    if (l > 1e-4f)
        x[0] /= l, x[2] /= l;
    dl[0] = (z[0] - x[0]) * 0.7071f, dl[1] = 0.0f, dl[2] = (z[2] - x[2]) * 0.7071f;
    dr[0] = (z[0] + x[0]) * 0.7071f, dr[1] = 0.0f, dr[2] = (z[2] + x[2]) * 0.7071f;
    nx[0] = -x[0], nx[1] = 0.0f, nx[2] = -x[2];
    fl = probe(p, dl) + 0.5f * probe(p, nx);
    fr = probe(p, dr) + 0.5f * probe(p, x);
    s_ai[car].detour = 1;
    s_ai[car].detourT = 0.0f;
    memcpy(s_ai[car].detourFrom, p, 12);
    if (fr >= fl)
        s_ai[car].side[0] = x[0], s_ai[car].side[2] = x[2];
    else
        s_ai[car].side[0] = -x[0], s_ai[car].side[2] = -x[2];
    s_ai[car].side[1] = 0.0f;
    /* backing off with the wheels turned towards the obstacle's side swings the nose to the freer side */
    ang = (float)vecYawAngle(z, fr >= fl ? dl : dr);
    s_ai[car].revSteer = ang >= 0.0f ? 35.0f : -35.0f;
    s_ai[car].blockedUntil = s_ai[car].clock + BLOCK_MEMORY;
    logLevel(5, "Game modes: AI racer %i stuck at %.2f %.2f %.2f: free %.1f m left, %.1f m right: backing off, "
             "then round it on the %s\n", car, p[0], p[1], p[2], fl, fr, fr >= fl ? "right" : "left");
}

/* the detour's frame: backing off, then the waypoint round the obstacle, then the order again */
static int detourDrive(int car, CARPHYS *c, const float *matrix, const float *p, float dt, int *reset)
{
    float z[3];
    s_ai[car].detourT += dt;
    if (s_ai[car].detour == 1) {
        memset(c->ctrl, 0, sizeof(c->ctrl));
        c->ctrl[CTRL_BACK].flags |= 1;
        c->ctrl[CTRL_BACK].value = 0.8f;
        c->steer = (float)moveTowards(c->steer, s_ai[car].revSteer, 150.0f, dt);
        if (s_ai[car].detourT >= REVERSE_TIME) {
            mtxGetAxisZ(matrix, z);
            s_ai[car].detour = 2;
            s_ai[car].detourT = 0.0f;
            s_ai[car].wp[0] = p[0] + z[0] * 2.5f + s_ai[car].side[0] * 2.5f;
            s_ai[car].wp[1] = p[1];
            s_ai[car].wp[2] = p[2] + z[2] * 2.5f + s_ai[car].side[2] * 2.5f;
        }
        return 1;
    }
    if (dxz(p, s_ai[car].wp) < 1.2f || s_ai[car].detourT >= DETOUR_TIME) {
        logLevel(5, "Game modes: AI racer %i detour %s at %.2f %.2f %.2f: back to its order\n", car,
                 dxz(p, s_ai[car].wp) < 1.2f ? "done" : "given up", p[0], p[1], p[2]);
        s_ai[car].detour = 0;
        s_ai[car].moveT = 0.0f;
        memcpy(s_ai[car].movePos, p, 12);
        s_ai[car].givenUp = dxz(p, s_ai[car].detourFrom) < STUCK_MOVE ? s_ai[car].givenUp + 1 : 0;
        if (s_ai[car].givenUp >= 2) {       /* (hung up: set on its wheels where it is, pushed out of the level,
                                             * never moved elsewhere: 0x508770) */
            s_ai[car].givenUp = 0;
            logLevel(5, "Game modes: AI racer %i hung up at %.2f %.2f %.2f: set free where it is\n", car, p[0], p[1],
                     p[2]);
            *reset = 2;
            return 1;
        }
        return 0;
    }
    drive(c, matrix, s_ai[car].wp, 0.7f, 0.0f, dt);
    return 1;
}

int modeAiDrive(int car, CARPHYS *c, const float *matrix, float dt, int *reset)
{
    int mode, target, hz = 0;
    unsigned set;
    float speed, caution, t[3], p[3], push = 0.0f, wl;
    *reset = 0;
    if (!modeActive() || car < 0 || car >= MODE_CARS)
        return 0;
    if (modeFrozen(car)) {
        brake(c);
        return 1;
    }
    mode = modeAiOrder(car, &target, &set, &speed, &caution);
    if (mode == MODEAI_PATH)
        return 0;
    mtxGetPos(matrix, p);
    if (mode == MODEAI_STOP) {
        brake(c);
        s_ai[car].moveT = 0.0f;
        return 1;
    }
    {   /* the water entries (logged) */
        float q[3];
        int wet;
        q[0] = p[0], q[1] = p[1] + 0.2f, q[2] = p[2];
        wet = waterUnder(q, &wl);
        if (wet && !s_ai[car].inWater) {
            s_ai[car].waterEntries++;
            logLevel(5, "Game modes: AI racer %i entered the water at %.2f %.2f %.2f (entry %i, %.2f under: %s), %s\n",
                     car, p[0], p[1], p[2], s_ai[car].waterEntries, -wl, wl < -0.3f ? "deep" : "shallow, a ford",
                     s_ai[car].nWay ? "on its way" : "off the graph");
        }
        s_ai[car].inWater = wet;
    }
    s_ai[car].clock += dt;
    if (s_ai[car].detour)
        return detourDrive(car, c, matrix, p, dt, reset);
    s_ai[car].moveT += dt;                  /* the stuck watch */
    if (dxz(p, s_ai[car].movePos) > STUCK_MOVE || len3(c->rb.vel) > 1.5f) {
        if (dxz(p, s_ai[car].movePos) > STUCK_MOVE) {
            s_ai[car].moveT = 0.0f;
            memcpy(s_ai[car].movePos, p, 12);
        }
    } else if (s_ai[car].moveT > STUCK_WINDOW) {
        float *at = s_ai[car].stuckAt;
        s_ai[car].moveT = 0.0f;
        memcpy(s_ai[car].movePos, p, 12);
        at[0] = at[1], at[1] = at[2], at[2] = s_ai[car].clock;
        if (!modeNoRespawn() && at[0] > 0.0f && at[2] - at[0] < 12.0f) {
            logLevel(5, "Game modes: AI racer %i stuck three times at %.2f %.2f %.2f: put back\n", car, p[0], p[1],
                     p[2]);
            at[0] = at[1] = at[2] = 0.0f;
            *reset = 1;
            return 1;
        }
        detourStart(car, matrix, p);
        return detourDrive(car, c, matrix, p, dt, reset);
    }
    if (!set)
        set = otherTeams(car);
    if (mode == MODEAI_CHASE) {
        int tg = s_ai[car].target >= 0 ? s_ai[car].target : target;
        const float *q = tg >= 0 ? carPos(tg) : NULL;
        if (!q) {
            brake(c);
            return 1;
        }
        if (d3(p, q) < CHASE_DIRECT && s_node[car] >= 0 && s_node[tg] >= 0) {
            const float *vel = NULL;
            float lead = d3(p, q) / 15.0f;
            racerCar(tg, NULL, NULL, &vel, NULL);
            if (lead > 1.0f)
                lead = 1.0f;
            t[0] = q[0] + (vel ? vel[0] * lead : 0.0f);
            t[1] = q[1];
            t[2] = q[2] + (vel ? vel[2] * lead : 0.0f);
        } else if (!wayPoint(car, p, t, &hz)) {
            float d;
            int i0 = nearest(p, &d);
            if (i0 < 0) {
                brake(c);
                return 1;
            }
            memcpy(t, d > ROAD_FAR ? s_pt[i0] : q, 12);
        }
    } else {                                /* MODEAI_FLEE */
        if (!wayPoint(car, p, t, &hz)) {
            float d;
            int i0 = nearest(p, &d);
            if (i0 < 0) {
                brake(c);
                return 1;
            }
            memcpy(t, s_pt[i0], 12);
        }
        push = avoid(car, matrix, set);
    }
    if (s_ai[car].clock < s_ai[car].blockedUntil) {    /* (not the blocked line again: towards the freer side) */
        t[0] += s_ai[car].side[0] * 1.5f;
        t[2] += s_ai[car].side[2] * 1.5f;
    }
    drive(c, matrix, t, speed * (hz ? 0.7f : 1.0f), push, dt);
    return 1;
}

/* once a frame while racing (luamod.c): the shared tick of the fields and the ways, the log */
void modeAiFrame(float dt)
{
    if (!modeActive() || !s_n)
        return;
    s_tick -= dt;
    if (s_tick <= 0.0f) {
        s_tick = TICK;
        tick();
    }
    s_logT -= dt;
    if (s_logT <= 0.0f) {
        s_logT = 1.0f;
        logState();
    }
}
