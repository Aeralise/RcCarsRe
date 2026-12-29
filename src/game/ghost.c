/* The ghost car's paths (the ghost race, modes 2 / 3): the record (carPATH, 0x24 bytes), its recorder, copy,
 * distance, the .scg file's writer 0x502180 and reader. Used by src\game\racers.c (the ghost racers, the
 * player's recording, the lap's swap 0x4fc020, the playback, the write at the car's destroy 0x4f1940).
 *
 * The file (chunks of a word tag and the absolute offset after the chunk, tio's binary chunk stream):
 *   0x2250 { word 1,
 *     0x260 { 0x2061 the cycle start (word), 0x2069 the car type (word), 0x4074 "Time path FULL: %f",
 *             0x4075 "Time path CYCLE: %f", 0x4076 "Distance FULL: %f", 0x4077 "Distance CYCLE: %f",
 *             0x4078 "Cycle NMB=%d, x=%f;y=%f;z=%f", 0x2070 booster, 0x2071 resonator, 0x2072 tires, 0x2073 paint,
 *             0x2066 0x24 (the record's size), 0x2067 0x88 (a frame's), 0x2068 0xc (a contact record's) },
 *     0x263 the record (0x24 bytes), 0x264 the frames (count x 0x88), 0x265 the contact records (nTable x 12) }
 * The shipped CarProfiles\*.dat are the same format (older ones without 0x4078 / 0x2073). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "ghost.h"

#if defined(_M_IX86)
typedef char ghostRecSizeCheck[sizeof(CARREC) == 0x24 ? 1 : -1];   /* the original's layout on 32 bits */
#endif

/* @ 0x5020f0  the record zeroed, room for 100000 frames and contact records (0x402ab0: zeroed memory) */
int ghostRecAlloc(CARREC *r)
{
    if (!r) {
        logErr("Car: wrong parameters for carCreatePath");
        return 0;
    }
    memset(r, 0, sizeof(*r));
    r->count = GHOST_CAPACITY;
    r->frames = (float *)memCalloc(1, (size_t)GHOST_CAPACITY * 0x88);
    if (!r->frames) {
        logErr("Car: can't allocate memory for path");
        return 0;
    }
    r->table = (float *)memCalloc(1, (size_t)r->count * 0xc);
    if (!r->table) {
        logErr("Car: can't allocate memory for path");
        return 0;
    }
    return 1;
}

/* (0x4f1940's frees of + 0x18 / + 0x20) */
void ghostRecFree(CARREC *r)
{
    if (!r)
        return;
    memFree(r->frames);
    memFree(r->table);
    r->frames = NULL;
    r->table = NULL;
}

/* @ 0x502070  the frames (src->count) and contact records (src->nTable) of src into dst, when both have their
 * buffers and src->count is not above dst->count */
void ghostRecCopy(CARREC *dst, const CARREC *src)
{
    if (dst && src && dst->frames && dst->table && src->frames && src->table && src->count <= dst->count) {
        memcpy(dst->frames, src->frames, (size_t)src->count * 0x88);
        memcpy(dst->table, src->table, (size_t)src->nTable * 0xc);
    }
}

/* the index modulo n as 0x501f20 computes it (a negative one wraps from the top) */
static int wrap(int i, int n)
{
    int m;
    if (i >= 0)
        return i % n;
    m = n - (-i) % n;
    return m != n ? m : 0;
}

/* @ 0x501f20  the way along the frames' positions from `from` to `to` (going on past the last frame to the first),
 * the segments' lengths summed on the x87 stack (returned unrounded); 0 for a wrong range or from == to */
double ghostDistance(const CARREC *r, int from, int to)
{
    double sum = 0.0;
    int n, a, b, k;
    if (!r || from < 0 || from > r->count - 1 || to < 0 || to > r->count - 1 || from == to)
        return 0.0;
    n = r->count;
    a = from;
    b = wrap(from + 1, n);
    for (k = 0; k < n; k++) {
        const float *p = r->frames + a * GHOST_FRAME_FLOATS, *q = r->frames + b * GHOST_FRAME_FLOATS;
        double dx = (double)p[1] - (double)q[1], dy = (double)p[2] - (double)q[2], dz = (double)p[3] - (double)q[3];
        sum = sum + sqrt(dz * dz + dy * dy + dx * dx);
        if (b == to)
            break;
        a = wrap(a + 1, n);
        b = wrap(a + 1, n);
    }
    return sum;
}

/* @ 0x502c70  a frame's control byte: 1 Forw (car data + 0x576c), 2 Back (+ 0x5774), 6 Jump (+ 0x577c: the Back bit
 * too), 8 the brake (+ 0x57ec), 0x10 the booster burning (+ 0x573c), 0x40 Left (+ 0x575c), 0x80 Right (+ 0x5764);
 * the actions by their held bit */
unsigned ghostFrameFlags(int forw, int back, int jump, int brake, int boost, int left, int right)
{
    unsigned f = 0;
    if (forw & 1)
        f = 1;
    if (back & 1)
        f |= 2;
    if (jump & 1)
        f |= 6;
    if (brake)
        f |= 8;
    if (boost)
        f |= 0x10;
    if (left & 1)
        f |= 0x40;
    if (right & 1)
        f |= 0x80;
    return f;
}

/* @ 0x502d00  the recorder: the record's time += dt (stored as a float, compared unrounded); a frame is written when
 * forced, as the first one, or 0.02 s after the last one, while there is room: the time, the state, the control
 * byte (only the frame's byte + 0x84 is written, the dword's other bytes stay); with a contact (the summary's
 * surface not 0) the byte gets 0x20 and the summary goes into the next contact record.
 * Rebuild difference: the contact records are not reset with the frames at a lap (0x4fc020 resets + 0 / + 4 only),
 * so the original writes them on past its 100000 records in a long session; the rebuild stops at the capacity. */
void ghostRecordAdd(CARREC *r, int force, float dt, const float *state, unsigned flags, const unsigned *hit)
{
    int i;
    double t;
    float *f;
    if (!r->frames)
        return;
    i = r->frame;
    t = (double)dt + (double)r->time;
    r->time = (float)t;
    f = r->frames + i * GHOST_FRAME_FLOATS;
    if (!force && i >= 1 && !(t - (double)f[-GHOST_FRAME_FLOATS] >= (double)0.02f))     /* (unordered: C0 set) */
        return;
    if (i >= r->count)
        return;
    f[0] = (float)t;
    memcpy(f + 1, state, 32 * sizeof(float));
    *(unsigned char *)(f + 33) = (unsigned char)flags;
    if (hit[0] != 0) {
        *(unsigned char *)(f + 33) |= 0x20;
        if (r->table && r->nTable < GHOST_CAPACITY) {
            memcpy((unsigned *)r->table + r->nTable * 3, hit, 12);
            r->nTable++;
        }
    }
    r->frame++;
}

/* @ 0x502180  the record into the current tio handle (see the file layout above); the record's + 8 / + 0xc / + 0x10
 * take the car's booster / resonator / tires first. 0 without frames.
 * The record's chunk 0x263 is the original's 0x24-byte memory image, its two pointers included (their low 32 bits
 * here; no reader uses them). */
int ghostWrite(CARREC *r, unsigned cycle, int carType, const GHOSTPARTS *parts)
{
    TIOCHUNK top, info, part;
    char buf[0x104];
    unsigned img[9];
    const float *last, *cyc;
    if (r->count < 1)
        return 0;
    tiohbWriteChunk(tioGetHandle(), &top, 0x2250, 0xffffffffu);
    tiohbWriteWord(tioGetHandle(), 1);
    tiohbWriteChunk(tioGetHandle(), &info, 0x260, 0xffffffffu);
    tiohbChWriteWord(tioGetHandle(), 0x2061, cycle);
    tiohbChWriteWord(tioGetHandle(), 0x2069, (unsigned)carType & 0xffff);
    last = r->frames + (r->count - 1) * GHOST_FRAME_FLOATS;
    cyc = r->frames + cycle * GHOST_FRAME_FLOATS;
    sprintf(buf, "Time path FULL: %f", (double)last[0] - (double)r->frames[0]);
    tiohbChWriteString(tioGetHandle(), 0x4074, buf);
    sprintf(buf, "Time path CYCLE: %f", (double)last[0] - (double)cyc[0]);
    tiohbChWriteString(tioGetHandle(), 0x4075, buf);
    sprintf(buf, "Distance FULL: %f", ghostDistance(r, 0, r->count - 1));
    tiohbChWriteString(tioGetHandle(), 0x4076, buf);
    sprintf(buf, "Distance CYCLE: %f", ghostDistance(r, (int)cycle, r->count - 1));
    tiohbChWriteString(tioGetHandle(), 0x4077, buf);
    sprintf(buf, "Cycle NMB=%d, x=%f;y=%f;z=%f", cycle & 0xffff, (double)cyc[1], (double)cyc[2], (double)cyc[3]);
    tiohbChWriteString(tioGetHandle(), 0x4078, buf);
    tiohbChWriteWord(tioGetHandle(), 0x2070, (unsigned)parts->booster & 0xffff);
    tiohbChWriteWord(tioGetHandle(), 0x2071, (unsigned)parts->reson & 0xffff);
    tiohbChWriteWord(tioGetHandle(), 0x2072, (unsigned)parts->tires & 0xffff);
    tiohbChWriteWord(tioGetHandle(), 0x2073, (unsigned)parts->paint & 0xffff);
    r->booster = parts->booster;
    r->reson = parts->reson;
    r->tires = parts->tires;
    tiohbChWriteWord(tioGetHandle(), 0x2066, 0x24);
    tiohbChWriteWord(tioGetHandle(), 0x2067, 0x88);
    tiohbChWriteWord(tioGetHandle(), 0x2068, 0xc);
    tiohbUpdateChunk(tioGetHandle(), &info);
    tiohbWriteChunk(tioGetHandle(), &part, 0x263, 0xffffffffu);
    img[0] = (unsigned)r->frame;
    memcpy(&img[1], &r->time, 4);
    img[2] = (unsigned)r->booster;
    img[3] = (unsigned)r->reson;
    img[4] = (unsigned)r->tires;
    img[5] = (unsigned)r->count;
    img[6] = (unsigned)(size_t)r->frames;
    img[7] = (unsigned)r->nTable;
    img[8] = (unsigned)(size_t)r->table;
    tiohbWrite(tioGetHandle(), img, 0x24, 1);
    tiohbUpdateChunk(tioGetHandle(), &part);
    tiohbWriteChunk(tioGetHandle(), &part, 0x264, 0xffffffffu);
    tiohbWrite(tioGetHandle(), r->frames, 0x88, r->count);
    tiohbUpdateChunk(tioGetHandle(), &part);
    tiohbWriteChunk(tioGetHandle(), &part, 0x265, 0xffffffffu);
    tiohbWrite(tioGetHandle(), r->table, 0xc, r->nTable);
    tiohbUpdateChunk(tioGetHandle(), &part);
    tiohbUpdateChunk(tioGetHandle(), &top);
    return 1;
}

static unsigned rdWord(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static unsigned rdDword(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

/* @ 0x502550 / 0x5025f0 / 0x502840  a path file into the record: the chunks 0x2250 / 0x260 (0x2061 the cycle start
 * into car data + 0x43b8, 0x2073 the paint for a car that is not the player's, 0x2066 the record's size 0x24 or the
 * older 0x28, 0x2067 / 0x2068 the frame / contact sizes; other chunks skipped), the record 0x263, its frames 0x264
 * and contact records 0x265; then the record's frame and time 0.
 * Interim: read from the whole file (tioLoadFile) instead of tio's chunk stream; a wrong size chunk or a missing
 * chunk fails without tio's error message; the 0x2069 warning (a path of another car type) is not given. */
int ghostLoad(const char *path, CARREC *r, int *loop, int *paint)
{
    unsigned size = 0, off, end, o, hsz = 0x24;
    unsigned char *buf = (unsigned char *)tioLoadFile(path, &size);
    unsigned img[9];
    int ok = 0;
    memset(r, 0, sizeof(*r));
    if (!buf)
        return 0;
    if (size < 14 || rdWord(buf) != 0x2250)
        goto done;
    off = 8;                                    /* 0x2250's header and its word */
    if (rdWord(buf + off) != 0x260)
        goto done;
    end = rdDword(buf + off + 2);
    if (end > size || end <= off)
        goto done;
    for (o = off + 6; o + 6 <= end;) {          /* 0x502840 */
        unsigned tag = rdWord(buf + o), next = rdDword(buf + o + 2);
        if (next <= o || next > end)
            goto done;
        if (o + 8 <= next) {
            unsigned v = rdWord(buf + o + 6);
            if (tag == 0x2061 && loop)
                *loop = (int)v;
            else if (tag == 0x2073 && paint)
                *paint = (int)v;
            else if (tag == 0x2066) {
                if (v == 0x28)
                    hsz = 0x28;
                else if (v != 0x24)
                    goto done;
            } else if ((tag == 0x2067 && v != 0x88) || (tag == 0x2068 && v != 0xc))
                goto done;
        }
        o = next;
    }
    off = end;
    if (off + 6 + hsz > size || rdWord(buf + off) != 0x263)
        goto done;
    if (hsz == 0x24)
        memcpy(img, buf + off + 6, 0x24);
    else {                                      /* the older record: 0x14 bytes, 4 skipped, then 0x10 */
        memcpy(img, buf + off + 6, 0x14);
        memcpy(&img[5], buf + off + 6 + 0x18, 0x10);
    }
    r->booster = (int)img[2];
    r->reson = (int)img[3];
    r->tires = (int)img[4];
    r->count = (int)img[5];
    r->nTable = (int)img[7];
    off = rdDword(buf + off + 2);
    if (r->count < 0 || r->nTable < 0 || r->count > GHOST_CAPACITY * 4 || r->nTable > GHOST_CAPACITY * 4 ||
        off + 6 > size || rdWord(buf + off) != 0x264 || off + 6 + (unsigned)r->count * 0x88 > size)
        goto done;
    r->frames = (float *)memCalloc(1, (size_t)r->count * 0x88 + 1);
    r->table = (float *)memCalloc(1, (size_t)r->nTable * 0xc + 1);
    if (!r->frames || !r->table) {
        logErr("Car: can't alocate memory to read path");
        goto done;
    }
    memcpy(r->frames, buf + off + 6, (size_t)r->count * 0x88);
    off = rdDword(buf + off + 2);
    if (off + 6 > size || rdWord(buf + off) != 0x265 || off + 6 + (unsigned)r->nTable * 0xc > size)
        goto done;
    memcpy(r->table, buf + off + 6, (size_t)r->nTable * 0xc);
    ok = 1;
done:
    memFree(buf);
    if (!ok) {
        ghostRecFree(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    r->frame = 0;                               /* 0x502550 */
    r->time = 0.0f;
    return 1;
}
