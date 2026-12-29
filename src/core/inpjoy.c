/* The input layer's arithmetic, without the devices' system calls (harness\inptest.c compares it with the original):
 * the joystick's key values from a DIJOYSTATE (0x49ba40), the devices' key flags (0x49bd70 joystick, 0x49c830
 * keyboard), the dead zone's DirectInput value (0x49b910), the rest capture (0x49c2b0) and the action map's binding
 * match (0x4910e0) with its helpers (0x490ff0, 0x490d20, 0x491090).
 *
 * The joystick's engine key codes (0x49ba40; a key's value 0 .. 1):
 *   1 .. 20      the buttons 0 .. 19 (1 while down)
 *   0x17 / 0x18  X axis negative / positive, 0x19 / 0x1a Y, 0x1d / 0x1e Z, 0x27 / 0x28 Rx, 0x25 / 0x26 Ry,
 *                0x1f / 0x20 Rz (the axis / 10000 on its side)
 *   0x29 / 0x2a  the sliders 0 / 1 (0 .. 10000 / 10000)
 *   0x2b ..      the POV hats 0 .. 3, four keys each from 0x2b, 0x2f, 0x33, 0x37: left, right, up, down. */
#include <math.h>
#include <string.h>
#include "gminput.h"

/* the r3d tables 0x585e80 (sin) / 0x585e88 (cos) of r3dInit 0x408d00: 3600 steps of 0.1 degree. The POV keys only
 * compare them with +-0.0001, so the C library's sine gives the same keys as the original's fsin. */
static float s_sin[3600], s_cos[3600];
static int s_trig;

static void trigInit(void)
{
    int i;
    for (i = 0; i < 3600; i++) {
        double a = (double)i * 0.1f * 0.0174533f;
        s_cos[i] = (float)cos(a);
        s_sin[i] = (float)sin(a);
    }
    s_trig = 1;
}

/* @ 0x49ba40  the joystick's frame after Poll / GetDeviceState: the last frame's values kept, the new ones from the
 * state (none when Poll failed: the frame ends there; none when GetDeviceState failed), then the keys still at their
 * captured rest value read 0 (a key leaves its rest when it moves more than 0.2 from it) */
void joyFrame(INPDEV *d, const INPJOYSTATE *s, int status)
{
    static const int axisKey[6] = {0x17, 0x19, 0x1d, 0x27, 0x25, 0x1f};     /* lX, lY, lZ, lRx, lRy, lRz */
    static const int povKey[4] = {0x2b, 0x2f, 0x33, 0x37};
    static const union { unsigned u; float f; } k572 = {0x440f3d4d};    /* [0x554680] 572.958 = 1800 / pi */
    int i;
    memcpy(d->prev, d->cur, INP_JOYKEYS * sizeof(float));
    memset(d->cur, 0, INP_JOYKEYS * sizeof(float));
    if (status == JOYREAD_POLL_FAILED)
        return;
    if (status == JOYREAD_OK) {
        const long *axis = &s->lX;
        if (!s_trig)
            trigInit();
        for (i = 0; i < 6; i++) {
            float v = (float)((double)axis[i] * 0.0001f);
            if (axis[i] < 0)
                d->cur[axisKey[i]] = -v;
            else
                d->cur[axisKey[i] + 1] = v;
        }
        d->cur[0x29] = (float)((double)s->slider[0] * 0.0001f);
        d->cur[0x2a] = (float)((double)s->slider[1] * 0.0001f);
        for (i = 0; i < 4; i++) {
            unsigned long p = s->pov[i];
            int base = povKey[i], idx;
            float a, sn, cs;
            if ((p & 0xffff) == 0xffff)
                continue;
            a = (float)((double)p * 0.01f * 0.0174533f);
            idx = (int)((double)a * k572.f) % 3600;    /* (a >= 0: the original's negative branches never run) */
            cs = s_cos[idx];
            sn = s_sin[idx];
            if (sn < -0.0001f)
                d->cur[base] = 1.0f;
            else if (sn > 0.0001f)
                d->cur[base + 1] = 1.0f;
            if (cs > 0.0001f)
                d->cur[base + 2] = 1.0f;
            else if (cs < -0.0001f)
                d->cur[base + 3] = 1.0f;
        }
        for (i = 1; i <= 20; i++)
            if (s->button[i - 1] & 0x80)
                d->cur[i] = 1.0f;
    }
    if (d->nRest > 0)
        for (i = 0; i < INP_JOYKEYS; i++) {
            if (fabsf(d->rest[i]) < 1e-06f)
                continue;
            if (fabsf(d->rest[i] - d->cur[i]) > 0.2f) {
                d->nRest--;
                d->rest[i] = 0.0f;
            }
            d->prev[i] = 0.0f;
            d->cur[i] = 0.0f;
        }
}

/* @ 0x49c2b0 (after its frame 0x49ba40)  the binding capture's start: the keys that give a value now are their rest */
void joyRestCapture(INPDEV *d)
{
    int i;
    d->nRest = 0;
    memcpy(d->rest, d->cur, INP_JOYKEYS * sizeof(float));
    for (i = 0; i < INP_JOYKEYS; i++)
        if (fabsf(d->rest[i]) >= 1e-06f) {
            d->nRest++;
            d->cur[i] = 0.0f;
        }
}

/* @ 0x49bd70  a joystick key's flags: 2 for the axes and sliders (0x17 .. 0x2a); 4 when it went over 0.6 this frame,
 * 8 when it went under 0.4; a key at its captured rest has neither */
unsigned joyKeyFlags(const INPDEV *d, int key)
{
    unsigned f = 0;
    float prev, cur;
    if (key <= 0 || key >= INP_JOYKEYS)
        return 0;
    if (key >= 0x17 && key <= 0x2a)
        f = 2;
    prev = d->prev[key];
    cur = d->cur[key];
    if (d->nRest > 0 && fabsf(d->rest[key]) >= 1e-06f)
        return f;
    if (prev < 0.6f && cur >= 0.6f)
        return f | 4;
    if (prev >= 0.4f && cur < 0.4f)
        return f | 8;
    return f;
}

/* @ 0x49c830  a key's flags: 4 when it went down this frame, 8 when it came up */
unsigned kbdKeyFlags(const INPDEV *d, int key)
{
    if (key <= 0 || key >= INP_MAXKEYS)
        return 0;
    if (fabsf(d->prev[key] + d->cur[key] - 1.0f) < 1e-06f)
        return fabsf(d->cur[key]) < 1e-06f ? 8u : 4u;
    return 0;
}

/* @ 0x49b910(4, setting)  the dead zone: + 0x25c = setting / 100, DirectInput's DIPROP_DEADZONE (0 .. 10000) the
 * square of it times 5000 (the setting 50 gives 1250: an eighth of the axis' half) */
int joyDeadZoneDI(int setting, float *deadZone)
{
    double d = (double)(unsigned)setting * 0.01f;
    *deadZone = (float)d;
    return (int)(unsigned)(long long)(d * d * 5000.0f);    /* _ftol 0x547e2c: the 64-bit integer's low half */
}

/* @ 0x4910e0  the action's bindings of n keys on a device of the type: a binding's value is its keys' product (0 as
 * soon as a key is under 1e-6); with a value, by the action's mode (0 always, 1 only when a key of the binding went
 * down this frame, 2 as a digital 1), the action fires: + 0x68 bit 0, bit 1 when a key so far was analogue, else
 * bit 2 for a key of flag 1, else bit 3; + 0x64 += the value, and the binding's keys are used up (0) */
void inpMatchAction(int n, INPACTION *a, float *values, int type, void *dev, INPKEYFLAGSFN flags)
{
    int analog = 0, flag1 = 0, pressed = 0, i, k;
    for (i = 0; i < 4; i++) {
        INPBIND *b = &a->bind[i];
        float v = 1.0f;
        int cnt;
        if (b->count != n || b->type != type || (b->dev && (void *)b->dev != dev))
            continue;
        cnt = b->count;
        for (k = 0; k < cnt; k++) {
            int key = b->key[k];
            unsigned f;
            if (values[key] < 1e-06f) {
                v = 0.0f;
                break;
            }
            v = v * values[key];
            f = flags(dev, key);
            if (f & 2)
                analog = 1;
            if (f & 1)
                flag1 = 1;
            if (f & 4)
                pressed = 1;
        }
        if (fabsf(v) < 1e-06f)
            continue;
        if (a->mode == 1) {
            if (!pressed)
                continue;
        } else if (a->mode == 2) {
            analog = 0;
            flag1 = 0;
            v = 1.0f;
        } else if (a->mode != 0)
            continue;
        a->flags |= 1;
        a->flags |= analog ? 2u : flag1 ? 4u : 8u;
        a->value = v + a->value;
        for (k = 0; k < cnt; k++)
            values[b->key[k]] = 0.0f;
    }
}

/* @ 0x490ff0  the frame's values and flags cleared */
void inpMapClear(INPUTMAP *m)
{
    int i;
    for (i = 0; i < m->count; i++) {
        m->act[i].flags = 0;
        m->act[i].value = 0.0f;
    }
}

/* @ 0x491090  the longest binding */
void inpMapMaxCombo(INPUTMAP *m)
{
    int i, k;
    m->maxCombo = 0;
    if (!m->act)
        return;
    for (i = 0; i < m->count; i++)
        for (k = 0; k < 4; k++)
            if (m->maxCombo <= m->act[i].bind[k].count)
                m->maxCombo = m->act[i].bind[k].count;
}

/* @ 0x490d20  a binding into the action's first free slot (of four); 0 when there is none */
int inpMapAdd(INPUTMAP *m, int action, const INPBIND *b)
{
    int k;
    if (action < 0 || action >= m->count)
        return 0;
    for (k = 0; k < 4; k++)
        if (!m->act[action].bind[k].count) {
            m->act[action].bind[k] = *b;
            inpMapMaxCombo(m);
            return 1;
        }
    return 0;
}

/* @ 0x490e10  an action's bindings removed (the longest binding counted again) */
void inpMapClearAction(INPUTMAP *m, int action)
{
    int k;
    if (action < 0 || action >= m->count)
        return;
    for (k = 0; k < 4; k++)
        m->act[action].bind[k].count = 0;
    inpMapMaxCombo(m);
}

/* @ 0x490dc0  the action's binding idx (0 .. 3), NULL when out of range or free */
INPBIND *inpMapBind(INPUTMAP *m, int action, int idx)
{
    if (action < 0 || action >= m->count || idx < 0 || idx >= 4 || !m->act[action].bind[idx].count)
        return NULL;
    return &m->act[action].bind[idx];
}

/* @ 0x490890  two bindings share a key: the same device type, the same device (or either on any device of the
 * type), and a key of a among b's keys */
int inpBindConflict(const INPBIND *a, const INPBIND *b)
{
    int i, k;
    if (!b || a->type != b->type)
        return 0;
    if (a->dev && b->dev && a->dev != b->dev)
        return 0;
    for (i = 0; i < a->count; i++)
        for (k = 0; k < b->count; k++)
            if (a->key[i] == b->key[k])
                return 1;
    return 0;
}

/* @ 0x490800  the binding's device (NULL: any) and with it the type: the device's type 1 .. 3, else 0; NULL keeps
 * the type 0 */
void inpBindSetDev(INPBIND *b, INPDEV *dev)
{
    b->dev = dev;
    if (!dev) {
        b->type = 0;
        return;
    }
    b->type = dev->type >= 1 && dev->type <= 3 ? dev->type : 0;
}

/* @ 0x490900  the binding as text (0x148fe34): its keys' names (the device's vtable + 0x38) joined by sep; on the
 * keyboard (the binding's device, else kbd: the manager's 0x49b3d0) the modifier keys first (key codes 0x3a, 0x45,
 * 0x46, 0x48, 0x4a, 0x4d: Shift / Ctrl / Alt left and right, table 0x490c14); "???" without keys, without a device
 * or for another type */
const char *inpBindText(const INPBIND *b, INPDEV *kbd, char sep, INPKEYNAMEFN name)
{
    static char s_text[0x200];                      /* 0x148fe34 */
    char sp[2];
    int i, local[3], found;
    INPDEV *dev;
    if (!b->count)
        return "???";
    sp[0] = sep;
    sp[1] = 0;
    s_text[0] = 0;
    if (b->type == 2 || b->type == 3) {
        if (!b->dev)
            return "???";
        for (i = 0; i < b->count; i++) {
            strcat(s_text, name(b->dev, b->key[i]));
            if (i < b->count - 1)
                strcat(s_text, sp);
        }
        return s_text;
    }
    if (b->type != 1)
        return "???";
    dev = b->dev ? b->dev : kbd;
    if (!dev)
        return "???";
    local[0] = b->key[0];
    local[1] = b->key[1];
    local[2] = b->key[2];
    do {
        found = 0;
        for (i = 0; i < b->count; i++) {
            int k = local[i];
            if (k == 0x3a || k == 0x45 || k == 0x46 || k == 0x48 || k == 0x4a || k == 0x4d) {
                found = 1;
                local[i] = 0;
                strcat(s_text, name(dev, b->key[i]));
                strcat(s_text, sp);
            }
        }
    } while (found);
    for (i = 0; i < b->count; i++)
        if (local[i]) {
            strcat(s_text, name(dev, b->key[i]));
            strcat(s_text, sp);
        }
    i = (int)strlen(s_text);
    if (i > 0)
        s_text[i - 1] = 0;
    return s_text;
}

/* @ 0x49b540  a captured binding's keys: first (when not 0), then every key of the device over 0.5 (from key 0), up
 * to *count keys (*count in: the room, out: the keys); a lone escKey of escDev gives no keys (the capture's cancel) */
void inpCollectKeys(INPDEV *dev, const float *values, int nKeys, int *count, int *keys, int first, INPDEV *escDev,
                    int escKey)
{
    int max = *count, k;
    if (!max)
        return;
    *count = 0;
    if (first)
        keys[(*count)++] = first;
    for (k = 0; k < nKeys; k++)
        if (values[k] > 0.5f) {
            keys[(*count)++] = k;
            if (*count >= max)
                break;
        }
    if (escDev == dev && *count == 1 && escKey == keys[0])
        *count = 0;
}

/* @ 0x49caa0  the keyboard's rest capture: every key's value now is its rest (+ 0x764), + 0x908 the keys held */
void kbdRestCapture(INPDEV *d)
{
    int i;
    d->nRest = 0;
    memcpy(d->rest, d->cur, INP_MAXKEYS * sizeof(float));
    for (i = 0; i < INP_MAXKEYS; i++)
        if (fabsf(d->rest[i]) >= 1e-06f)
            d->nRest++;
}

/* @ 0x49c690 (its end)  the keys held since the rest capture read 0 (this frame and the last); a key whose value
 * left its rest is free again */
void kbdRestMask(INPDEV *d)
{
    int i;
    if (d->nRest <= 0)
        return;
    for (i = 0; i < INP_MAXKEYS; i++) {
        if (fabsf(d->rest[i]) < 1e-06f)
            continue;
        if (fabsf(d->rest[i] - d->cur[i]) >= 1e-06f) {
            d->nRest--;
            d->rest[i] = 0.0f;
        }
        d->prev[i] = 0.0f;
        d->cur[i] = 0.0f;
    }
}
