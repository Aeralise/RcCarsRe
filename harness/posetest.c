/* Vehicle tests against the mapped original:
 *  - the pose tables' inverses 0x505ed0 (Buggy, the four wheels' tables at 0x14dcd24) and 0x5071c0 (Hummer, the
 *    roll tables 0x14e3dcc and the pitch tables 0x14e922c), with random monotonic tables written into the
 *    original's globals and heights inside, outside and exactly on the entries;
 *  - the booster: the full charge 0x50b960 and the frame step 0x4f3970, on a fake car object (obj + 0xe8 -> car
 *    data with the model + 0x54, the booster upgrade + 0xe458 + model * 0xb0, the controller + 0x5d3c -> + 4 = 1
 *    and the booster's fields + 0x5728 .. + 0x5740) and random ENGINE entries written to 0x14c5010; sequences of
 *    frames with the keys held and let go are compared field by field.
 * Floats are compared bit for bit. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "posemath.h"
#include "carboost.h"

static unsigned s_seed = 4242;
static float fr(float lo, float hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_seed >> 8) & 0xffffff) / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static int same(float a, float b)
{
    return !memcmp(&a, &b, 4);
}

/* a table falling (dir < 0) or rising with the entry index, with some equal neighbours */
static void makeTable(float *t, int dir)
{
    float v = fr(-0.2f, 0.2f);
    int i;
    for (i = 0; i < POSE_STEPS; i++) {
        t[i] = v;
        if (i % 37)
            v += (float)dir * fr(0.0f, 0.0004f);
    }
}

static float pickY(const float *t, int i)
{
    switch (i % 5) {
    case 0: return t[(unsigned)(fr(0.0f, 1.0f) * (POSE_STEPS - 1))];        /* exactly an entry */
    case 1: return fr(-0.3f, 0.3f) + t[0];                                  /* around the first */
    case 2: return fr(-0.3f, 0.3f) + t[POSE_STEPS - 1];                     /* around the last */
    default: return fr(t[0] < t[POSE_STEPS - 1] ? t[0] : t[POSE_STEPS - 1],
                       t[0] < t[POSE_STEPS - 1] ? t[POSE_STEPS - 1] : t[0]);
    }
}

int test_pose(int iters)
{
    typedef double (__cdecl *f_arm)(int, float);
    typedef double (__cdecl *f_axle)(int, float, int);
    typedef double (__cdecl *f_max)(void *);
    typedef void (__cdecl *f_boost)(void *, void *, int, float);
    static float arm[4][POSE_STEPS], roll[3][POSE_STEPS], pitch[3][POSE_STEPS];
    static unsigned char obj[0x100], car[0xe800];
    long calls, bad;
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        if (i % 500 == 0) {
            for (k = 0; k < 4; k++)
                makeTable(arm[k], k == 0 || k == 2 ? -1 : 1);
            memcpy(ORIG_PTR(float, 0x14dcd24), arm, sizeof(arm));
        }
        k = i % 4;
        {
            float y = pickY(arm[k], i / 4);
            float a = (float)ORIG_FN(f_arm, 0x505ed0)(k, y);
            float b = (float)poseArmAngle((const float (*)[POSE_STEPS])arm, k, y);
            calls++;
            if (!same(a, b))
                bad++;
        }
    }
    fails += line("poseArmAngle", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        int sel = i & 1;
        if (i % 500 == 0) {
            for (k = 0; k < 3; k++) {
                makeTable(roll[k], -1);
                makeTable(pitch[k], -1);
            }
            memcpy(ORIG_PTR(float, 0x14e3dcc), roll, sizeof(roll));
            memcpy(ORIG_PTR(float, 0x14e922c), pitch, sizeof(pitch));
        }
        k = i % 3;
        {
            const float *t = sel ? roll[k] : pitch[k];
            float y = pickY(t, i / 3);
            float a = (float)ORIG_FN(f_axle, 0x5071c0)(k, y, sel);
            float b = (float)poseAxleAngle(t, y);
            calls++;
            if (!same(a, b))
                bad++;
        }
    }
    fails += line("poseAxleAngle", calls, bad);

    /* the booster */
    {
        long callsM = 0, badM = 0;
        int ctl[2] = {0, 1};
        CARENGINE eng[3];
        calls = bad = 0;
        memset(obj, 0, sizeof(obj));
        memset(car, 0, sizeof(car));
        *(void **)(obj + 0xe8) = car;
        *(void **)(car + 0x5d3c) = ctl;
        for (i = 0; i < n; i++) {
            CARBOOST b;
            int model = i % 3, up = (i / 3) % 4, step, on = 0;
            memset(eng, 0, sizeof(eng));
            for (k = 0; k < 3; k++) {
                int j;
                eng[k].boostSpeedUp = i % 11 == 0 ? fr(-1.0f, 0.2f) : fr(0.1f, 1.5f) * (i % 7 == 0 ? 20.0f : 1.0f);
                eng[k].boostSpeedDown = fr(1.0f, 10.0f) * (i % 5 == 0 ? 8.0f : 1.0f);
                for (j = 0; j < 4; j++)
                    eng[k].booster[j] = fr(0.8f, 1.3f);
            }
            if (i % 13 == 0)                    /* an empty range between the Buggy's and the Hummer's */
                eng[2] = eng[1], eng[2].booster[3] = eng[1].booster[0];
            memcpy(ORIG_PTR(void, 0x14c5010), eng, sizeof(eng));
            *(int *)(car + 0x54) = model;
            *(int *)(car + 0xe458 + model * 0xb0) = up;
            {
                float a = (float)ORIG_FN(f_max, 0x50b960)(obj), c = (float)boostMax(eng, model, up);
                callsM++;
                if (!same(a, c))
                    badM++;
            }
            memset(&b, 0, sizeof(b));
            b.level = i % 4 == 0 ? 0.0f : fr(0.0f, 100.0f);
            b.held = fr(0.0f, 2.0f);
            memcpy(car + 0x5728, &b, sizeof(b));
            for (step = 0; step < 40; step++) {
                float dt = fr(0.001f, 0.05f) * (step % 9 == 0 ? 10.0f : 1.0f);
                CARBOOST o;
                if (fr(0.0f, 1.0f) < 0.15f)
                    on = !on;
                ORIG_FN(f_boost, 0x4f3970)(obj, car, on, dt);
                boostStep(&b, eng, model, up, on, dt);
                memcpy(&o, car + 0x5728, sizeof(o));
                calls++;
                if (o.on != b.on || o.lock != b.lock || o.firing != b.firing || !same(o.held, b.held) ||
                    !same(o.time, b.time) || !same(o.level, b.level)) {
                    bad++;
                    memcpy(&b, &o, sizeof(b));  /* go on from the original's state */
                }
            }
        }
        fails += line("boostMax", callsM, badM);
        fails += line("boostStep", calls, bad);
    }
    return fails;
}
