/* The sequences of a scene instance (0x44b2f0 - 0x44c2f0): the model's named animations (ASEQ / ANIM / SPLN of the
 * database, converted into the prototype's sequence table by mod2ConvertProto, scene.c). An instance plays one
 * sequence: its time runs between a start and an end (instAdvance, looping or once), the evaluation writes every
 * node's local matrix from the node's track (rest transform, nine channel splines, a visibility spline), and a
 * change of sequence may blend from the pose of the moment to the new one (instBlendTo). The evaluation is called
 * by instUpdate (0x448d50, scene.c) for the update bits 0x18, before the world matrices and the skinning.
 * Like the original, the blend poses live in the prototype's node tracks: two instances of one model blending in
 * the same frames share them.
 *
 * Interim:
 *  - the per-sequence bounding volumes (0x44ab80 / 0x44b030, instance + 0x78 -> + 0x178) are not rebuilt: the
 *    instance's seqState stays NULL and 0x44b480 skips their copy, as the original does without them;
 *  - the x64 game computes the channel values in double (the original: x87 extended, rounded to float per
 *    channel); the 32-bit harness compares the evaluators bit for bit. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "r3dobj.h"
#include "r3dscene.h"

void mtxGetPos(const float *m, float *out);                     /* 0x40cbb0 */
void vecCopy(const float *src, float *dst);                     /* 0x406640 */
double vecAngle(const float *a, const float *b);                /* 0x410130 */
int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz,
               float *out);                                     /* 0x4089b0 */

static float s_blendNeed;           /* 0x713e14 */

/* the instance's current sequence (NULL: none) */
static R3DSEQ *curSeq(const R3DINST *i)
{
    return i->seqCur == -1 ? NULL : &i->seq[i->seqCur];
}

/* the node's track in the current sequence: only named nodes (mesh id >= 0) that are not the root or the scale
 * node (flag 0x20) have one */
static SEQNODE *nodeTrack(const R3DOBJ *node, const R3DINST *i)
{
    R3DSEQ *s;
    if (node->meshId < 0 || (node->flags & 0x20) || !(s = curSeq(i)))
        return NULL;
    return &s->nodes[node->meshId];
}

/* @ 0x44b2f0  a sequence by its name (case sensitive); -1 */
int instFindSeq(R3DINST *i, const char *name)
{
    int k;
    if (!i || !name)
        return -1;
    for (k = 0; k < i->nSeq; k++)
        if (!strcmp(i->seq[k].name, name))
            return k;
    return -1;
}

/* @ 0x44b480  the sequence becomes the current one: played between start and end from start + t0. A running
 * transition is dropped. */
static void setSeqCore(R3DINST *i, int seq, float length, float start, float end, float t0)
{
    if (seq < -1 || seq >= i->nSeq)
        seq = -1;
    i->blending = 0;
    if (seq == -1)
        instUpdate(i, 0xc);
    else
        instMark(i, 0x18);
    t0 = start + t0;
    i->seqCur = (short)seq;
    i->seqStart = start;
    i->seqTime = t0;
    i->seqEnd = end;
    if (seq == -1)
        return;
    if (i->seq[seq].type == 2) {
        if (length < t0)
            i->seqTime = t0 - length;
    } else if (end < t0) {
        i->seqTime = end;
    }
    /* (instance + 0x78: the per-sequence volume would be copied to + 0x178 and 0x200 marked; see the header) */
}

/* @ 0x44b390  by the sequence's type: plain = its whole length, ranged = its sub-range; a / b move the ends */
static void setSeqTyped(R3DINST *i, int seq, float a, float b, float t0)
{
    R3DSEQ *s;
    if (seq == -1) {
        setSeqCore(i, -1, 0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    s = &i->seq[seq];
    switch (s->type) {
    case 0:
        i->seqType = 0;
        setSeqCore(i, seq, s->length, a, s->length + b, t0);
        break;
    case 1:
        i->seqType = 1;
        setSeqCore(i, seq, s->length, a + s->rangeStart, b + s->rangeEnd, t0);
        break;
    case 2:
        i->seqType = 2;
        setSeqCore(i, seq, s->length, a + s->rangeStart, b + s->rangeEnd, t0);
        break;
    }
}

/* @ 0x44b370  play the sequence from t0 (-1: none). (The original indexes the table with any other number
 * unchecked; here a number outside it counts as -1.) */
void instSetSeq(R3DINST *i, int seq, float t0)
{
    if (seq < -1 || seq >= i->nSeq)
        seq = -1;
    setSeqTyped(i, seq, 0.0f, 0.0f, t0);
}

/* @ 0x44b570  play the part [a, b] of the sequence from a + t0 */
void instSetSeqRange(R3DINST *i, int seq, float a, float b, float t0)
{
    if (seq < -1 || seq >= i->nSeq)     /* (see instSetSeq) */
        seq = -1;
    if (seq != -1)
        setSeqTyped(i, seq, a, b - i->seq[seq].length, t0);
    else
        setSeqTyped(i, -1, 0.0f, 0.0f, 0.0f);
}

/* @ 0x44c120 / 0x44c1a0  every node's local matrix into its track's blendFrom (to = 0) / blendTo (to = 1) */
static int storeFrom(R3DOBJ *node, void *param)
{
    SEQNODE *r = nodeTrack(node, (R3DINST *)param);
    if (r)
        memcpy(r->blendFrom, node->local, sizeof(r->blendFrom));
    objForAll(node, storeFrom, param);
    return 1;
}

static int storeTo(R3DOBJ *node, void *param)
{
    SEQNODE *r = nodeTrack(node, (R3DINST *)param);
    if (r)
        memcpy(r->blendTo, node->local, sizeof(r->blendTo));
    objForAll(node, storeTo, param);
    return 1;
}

/* @ 0x44c220  how long a transition is worth: the largest of the nodes' moves * 0.05 and of the angles between
 * their x axes / 180 */
static int blendNeed(R3DOBJ *node, void *param)
{
    SEQNODE *r = nodeTrack(node, (R3DINST *)param);
    if (r) {
        float p0[3], p1[3], x0[3], x1[3], d;
        double a;
        mtxGetPos(r->blendFrom, p0);
        mtxGetPos(r->blendTo, p1);
        d = (float)(sqrt((double)(p0[0] - p1[0]) * (p0[0] - p1[0]) + (double)(p0[1] - p1[1]) * (p0[1] - p1[1]) +
                         (double)(p0[2] - p1[2]) * (p0[2] - p1[2])) * 0.05f);
        vecCopy(r->blendFrom, x0);
        vecCopy(r->blendTo, x1);
        a = vecAngle(x0, x1);
        if (s_blendNeed < d)
            s_blendNeed = d;
        if (s_blendNeed < a * 0.0055555557f)
            s_blendNeed = (float)(a * 0.0055555557f);
    }
    objForAll(node, blendNeed, param);
    return 1;
}

/* @ 0x44ba60  a node's local matrix from its track at the sequence's time; 1 when the visibility track hides it
 * (its subtree is then skipped) */
static int evalNode(R3DOBJ *node, R3DINST *i)
{
    SEQNODE *r = nodeTrack(node, i);
    if (!r || (r->flags & 1))
        return 0;
    memcpy(node->local, r->matrix, sizeof(node->local));
    if (!(r->flags & 2)) {
        float v[9];
        int c;
        for (c = 0; c < 9; c++) {
            v[c] = r->rest[c];
            if (r->channel[c])
                v[c] = splEval(r->channel[c], i->seqTime, NULL);
        }
        mtxFromTRS(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], node->local);
    }
    if (r->visibility && fabs(splEvalD(r->visibility, i->seqTime, NULL)) < 1e-06f) {
        node->flags |= 1;
        return 1;
    }
    node->flags &= ~1u;
    return 0;
}

/* @ 0x44bff0  a node's local matrix while a transition runs: between blendFrom and blendTo */
static void blendNode(R3DINST *i, R3DOBJ *node)
{
    SEQNODE *r = nodeTrack(node, i);
    float from[16], to[16], k = 1.0f;
    if (node->meshId < 0 || (node->flags & 0x20))
        return;
    if (!r)                         /* (the original has a current sequence whenever it blends) */
        return;
    memcpy(from, r->blendFrom, sizeof(from));
    memcpy(to, r->blendTo, sizeof(to));
    if (1e-06f < i->blendDur) {
        k = i->blendTime / i->blendDur;
        if (k < 0.0f)
            k = 0.0f;
        else if (!(k <= 1.0f))
            k = 1.0f;
    }
    mtxBlend(from, to, k, node->local);
}

/* @ 0x44ba10  the tree */
static int evalTree(R3DOBJ *node, void *param)
{
    R3DINST *i = (R3DINST *)param;
    if (!i->blending) {
        if (evalNode(node, i))
            return 1;
    } else {
        blendNode(i, node);
    }
    objForAll(node, evalTree, param);
    return 1;
}

/* @ 0x44b9a0  the current sequence's pose into the tree's local matrices (a sequence of no length only when it
 * was just set, update bit 0x10); asks for the world matrices and what hangs on them */
void instEvalSeq(R3DINST *i)
{
    if (i->seqCur == -1 || i->nSeq == 0)
        return;
    if (!(i->update & 0x10) && fabs(i->seq[i->seqCur].length) < 1e-06f)
        return;
    if (i->root)
        evalTree(i->root, i);
    i->update |= 0x27;
}

static int advanceCore(R3DINST *i, int blendCheck, float dt, int mode, float *over);

/* @ 0x44bf50  a running transition's step: 2 none runs, 1 it has just ended, 0 it goes on (the target sequence
 * keeps running in loop mode and its pose is taken again as blendTo) */
static int blendStep(R3DINST *i, float dt)
{
    if (!i->blending)
        return 2;
    i->blendTime = dt + i->blendTime;
    instMark(i, 8);
    if (i->blendDur < i->blendTime) {
        i->blending = 0;
        return 1;
    }
    advanceCore(i, 0, dt, 0, NULL);     /* 0x44b970 */
    i->blending = 0;
    instEvalSeq(i);
    if (i->root)
        storeTo(i->root, i);
    i->blending = 1;
    return 0;
}

/* @ 0x44b5f0  the sequence's time moved by dt * the sequence's speed. mode 0: loops inside [start, end]; 1: stops
 * at the end (*over: by how much it went past); other: the time is left where it got. Returns 1 when an end was
 * passed (also: no sequence, an empty range, a transition that has just ended). */
static int advanceCore(R3DINST *i, int blendCheck, float dt, int mode, float *over)
{
    R3DSEQ *s;
    float t;
    int ended = 0;
    if (over)
        *over = 0.0f;
    if (blendCheck) {
        int r = blendStep(i, dt);
        if (r == 1)
            return 1;
        if (r == 0)
            return 0;
    }
    if (i->seqCur == -1)
        return 1;
    s = &i->seq[i->seqCur];
    dt = dt * s->speed;
    if (fabs(dt) < 1e-06f)
        return 0;
    if ((unsigned)i->seqType < 2) {
        if (fabs(i->seqEnd - i->seqStart) < 1e-06f)
            return 1;
        t = dt + i->seqTime;
        i->seqTime = t;
        if (t <= i->seqEnd && i->seqStart <= t)
            goto mark;
        ended = 1;
        if (mode == 0) {
            if (i->seqEnd < t) {
                i->seqTime = (t - i->seqEnd) + i->seqStart;
                if (i->seqEnd < i->seqTime)
                    i->seqTime = i->seqEnd;
            }
            if (i->seqStart <= i->seqTime)
                goto mark;
            i->seqTime = (i->seqTime - i->seqStart) + i->seqEnd;
            if (i->seqStart <= i->seqTime)
                goto mark;
        } else {
            if (mode != 1)
                goto mark;
            if (i->seqStart <= t) {
                if (over)
                    *over = t - i->seqEnd;
                i->seqTime = i->seqEnd;
                instMark(i, 8);
                return 1;
            }
            if (over)
                *over = t - i->seqStart;
        }
    } else {
        if (i->seqType != 2)
            return 0;
        t = dt + i->seqTime;
        i->seqTime = t;
        if (t <= s->length) {
            if (t < 0.0f)
                i->seqTime = t + s->length;
        } else {
            i->seqTime = t - s->length;
        }
        if (dt <= 0.0f) {
            if (i->seqStart <= i->seqTime || i->seqTime - dt <= i->seqStart)
                goto mark;
        } else if (i->seqTime <= i->seqEnd || i->seqEnd <= i->seqTime - dt) {
            goto mark;
        }
        ended = 1;
        if (mode == 0) {
            if (0.0f < dt)
                i->seqTime = (i->seqTime - i->seqEnd) + i->seqStart;
            else
                i->seqTime = i->seqEnd - (i->seqStart - i->seqTime);
            instMark(i, 8);
            return 1;
        }
        if (mode != 1)
            goto mark;
        if (dt <= 0.0f) {
            if (over)
                *over = i->seqTime - i->seqEnd;
            i->seqTime = i->seqEnd;
            instMark(i, 8);
            return 1;
        }
        if (over)
            *over = i->seqTime - i->seqStart;
    }
    ended = 1;
    i->seqTime = i->seqStart;
mark:
    instMark(i, 8);
    return ended;
}

/* @ 0x44b5d0 */
int instAdvance(R3DINST *i, float dt, int mode, float *over)
{
    return advanceCore(i, 1, dt, mode, over);
}

/* @ 0x44be20  the new sequence becomes the current one at t0; when its pose is far enough from the pose of the
 * moment a transition starts: blendTime >= 0: at most that long, < 0: at most 0.1 s; nothing under 0.01 s */
static void blendStart(R3DINST *i, int snapshot, int seq, float t0, float blendTime)
{
    i->blending = 0;
    instSetSeq(i, seq, t0);
    if (seq < 0 || seq >= i->nSeq || !i->root)
        return;
    if (snapshot)
        storeFrom(i->root, i);
    instEvalSeq(i);
    storeTo(i->root, i);
    s_blendNeed = -1.0f;
    blendNeed(i->root, i);
    if (s_blendNeed < 0.0f)
        s_blendNeed = 0.0f;
    if (0.0f <= blendTime) {
        if (s_blendNeed <= blendTime)
            blendTime = s_blendNeed;
    } else if (0.1f < s_blendNeed) {
        blendTime = 0.1f;
        goto start;
    } else {
        blendTime = s_blendNeed;
    }
    if (blendTime <= 0.01f)
        return;
start:
    i->blendDur = blendTime;
    i->blending = 1;
    i->blendTime = 0.0f;
}

/* @ 0x44bdc0  change to another sequence with a transition */
void instBlendTo(R3DINST *i, int seq, float t0, float blendTime)
{
    i->blendPrevSeq = i->seqCur;
    i->blendPrevTime = i->seqTime;
    i->blendNewSeq = seq;
    i->blendNewStart = t0;
    blendStart(i, 1, seq, t0, blendTime);
    i->unk0c8 = t0;
    i->unk0cc = 0;
}
