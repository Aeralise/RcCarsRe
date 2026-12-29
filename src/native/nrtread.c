/* the native renderer (RC_NATIVE_RENDER, [Surfaces] DepthTracks): the tyre behind a rut (2026-12-28, the user: "the tread and
 * the tyre's size do not match the track"; new code, not in the original, whose flat tracks have four fixed pictures
 * t_halfdry_tire2_1 .. 4 and the widths 0.95 .. 1.35 of 0x573c20).
 * From the car's own model: the wheel node (WHEEL_FRONT_LEFT ..., as carpose.c finds them; its z axis is the axle), the
 * mesh under it with the largest radius, that mesh's tread faces (every corner near the largest radius). The faces
 * unrolled over the axis (x) and once around the wheel (y) give, through their own texture coordinates, a height strip
 * of the very height map that gives the tyre its relief under Materials (texdepth.c texMatHeight: the picture's fine
 * detail without the painted light, a mod's _h picture, heightInvert): the rut's shader presses its negative. Only
 * the tread faces are read, so a side wall's lettering never gets in.
 * CPU meshes and the picture's file only: whatever the renderer draws (rounded tyres), the measure is the same. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "carphys.h"
#include "texdepth.h"
#include "nrtread.h"

typedef struct STRIP {
    const void *verts;
    int nVerts, nFaces;
    char tex[0x40];
    unsigned char *h;
} STRIP;

static STRIP s_strip[TREAD_SLICES];
static int s_n;

const unsigned char *treadStrip(int slice)
{
    return slice >= 0 && slice < s_n ? s_strip[slice].h : NULL;
}

int treadCount(void)
{
    return s_n;
}

typedef struct FIND {
    const float *c, *a;             /* the wheel's centre and axis */
    R3DOBJ *best;
    float r;
} FIND;

static float radial(const FIND *f, const R3DOBJ *o, int v, float *ax, float *p)
{
    const float *m = o->world, *q = o->verts[v];
    float d[3], z = 0.0f;
    int j;
    for (j = 0; j < 3; j++) {
        d[j] = m[j] * q[0] + m[4 + j] * q[1] + m[8 + j] * q[2] + m[12 + j] - f->c[j];
        z += d[j] * f->a[j];
    }
    for (j = 0; j < 3; j++)
        d[j] -= z * f->a[j];
    if (ax)
        *ax = z;
    if (p)
        memcpy(p, d, sizeof(d));
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

/* the mesh of the largest radius under the wheel node (the tyre; the rim is inside it) */
static void findTyre(R3DOBJ *o, FIND *f)
{
    R3DOBJ *ch;
    int i;
    if (o->nFaces > 0 && o->verts && !(o->flags & R3DF_HIDDEN)) {
        float r = 0.0f;
        for (i = 0; i < o->nVerts; i++) {
            float q = radial(f, o, i, NULL, NULL);
            r = q > r ? q : r;
        }
        if (r > f->r * 1.01f) {
            f->r = r;
            f->best = o;
        }
    }
    if ((ch = o->child) != NULL)    /* (the siblings are a ring) */
        do {
            findTyre(ch, f);
            ch = ch->next;
        } while (ch && ch != o->child);
}

static R3DOBJ *findNode(R3DOBJ *o, const char *name, size_t len)
{
    R3DOBJ *ch, *r;
    if (!strncmp(o->name, name, len))
        return o;
    if ((ch = o->child) != NULL)
        do {
            if ((r = findNode(ch, name, len)) != NULL)
                return r;
            ch = ch->next;
        } while (ch && ch != o->child);
    return NULL;
}

/* the first layer with a picture of its own */
static int faceLayer(const R3DFACE *f)
{
    int l;
    for (l = 0; f->tex && l < f->nLayers; l++)
        if (f->tex[l] && !(f->tex[l]->state & 0x10))
            return l;
    return -1;
}

static int isTread(const FIND *f, const R3DOBJ *o, const R3DFACE *fc, float r)
{
    int k;
    for (k = 0; k < fc->n; k++)
        if (radial(f, o, fc->idx[k], NULL, NULL) < 0.85f * r)
            return 0;
    return fc->n >= 3;
}

/* the height strip: every tread triangle drawn into (axis, angle) with its texture coordinates */
static int makeStrip(const FIND *f, const R3DOBJ *o, float z0, float z1)
{
    float e1[3], e2[3];
    TEXTURE *tex = NULL;
    unsigned char *pic, *has, *out;
    int i, k, x, y, w, h, filled = 0, j;
    STRIP *s;
    for (i = 0; i < o->nFaces && !tex; i++)
        if (isTread(f, o, &o->faces[i], f->r) && (k = faceLayer(&o->faces[i])) >= 0)
            tex = o->faces[i].tex[k];
    if (!tex)
        return -1;
    for (i = 0; i < s_n; i++)
        if (s_strip[i].verts == (const void *)o->verts && s_strip[i].nVerts == o->nVerts &&
            s_strip[i].nFaces == o->nFaces && !_stricmp(s_strip[i].tex, tex->name))
            return s_strip[i].h ? i : -1;
    if (s_n >= TREAD_SLICES) {      /* (the oldest race's strips go: the table is filled again) */
        for (i = 0; i < s_n; i++)
            memFree(s_strip[i].h);
        memset(s_strip, 0, sizeof(s_strip));
        s_n = 0;
    }
    s = &s_strip[s_n++];
    s->verts = o->verts, s->nVerts = o->nVerts, s->nFaces = o->nFaces;
    lstrcpynA(s->tex, tex->name, sizeof(s->tex));
    pic = texMatHeight(tex, &w, &h);
    out = (unsigned char *)memAlloc(TREAD_W * TREAD_H);
    has = (unsigned char *)memCalloc(1, TREAD_W * TREAD_H);
    if (!pic || !out || !has) {
        logMsg("DepthTracks: tyre %s: no picture %s", o->name, tex->name);
        goto fail;
    }
    /* the frame about the axis, bound to the mesh (its first tread corner), so the strip turns with the wheel */
    radial(f, o, 0, NULL, e1);
    {
        float l = sqrtf(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
        for (j = 0; j < 3; j++)
            e1[j] /= l > 1e-6f ? l : 1.0f;
        e2[0] = f->a[1] * e1[2] - f->a[2] * e1[1];
        e2[1] = f->a[2] * e1[0] - f->a[0] * e1[2];
        e2[2] = f->a[0] * e1[1] - f->a[1] * e1[0];
    }
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *fc = &o->faces[i];
        int l = faceLayer(fc), t;
        if (l < 0 || fc->tex[l] != tex || !fc->uv || !isTread(f, o, fc, f->r))
            continue;
        for (t = 0; t + 2 < fc->n; t++) {
            int c[3];
            float px[3], py[3], uu[3], vv[3], det;
            int x0, x1, y0, y1;
            c[0] = 0, c[1] = t + 1, c[2] = t + 2;
            for (k = 0; k < 3; k++) {
                float ax, d[3], a;
                const float *uv = o->uvs[fc->uv[c[k] * fc->nAll + l]];
                radial(f, o, fc->idx[c[k]], &ax, d);
                a = atan2f(d[0] * e2[0] + d[1] * e2[1] + d[2] * e2[2], d[0] * e1[0] + d[1] * e1[1] + d[2] * e1[2]) /
                    6.2831853f;
                if (k) {            /* (across the seam) */
                    float a0 = py[0] / TREAD_H;
                    a += a - a0 > 0.5f ? -1.0f : a - a0 < -0.5f ? 1.0f : 0.0f;
                }
                px[k] = (ax - z0) / (z1 - z0) * TREAD_W;
                py[k] = a * TREAD_H;
                uu[k] = uv[0], vv[k] = uv[1];
            }
            det = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
            if (fabsf(det) < 1e-6f)
                continue;
            x0 = (int)floorf(fminf(px[0], fminf(px[1], px[2]))), x1 = (int)ceilf(fmaxf(px[0], fmaxf(px[1], px[2])));
            y0 = (int)floorf(fminf(py[0], fminf(py[1], py[2]))), y1 = (int)ceilf(fmaxf(py[0], fmaxf(py[1], py[2])));
            x0 = x0 < 0 ? 0 : x0, x1 = x1 > TREAD_W ? TREAD_W : x1;
            for (y = y0; y < y1; y++)
                for (x = x0; x < x1; x++) {
                    float qx = (float)x + 0.5f, qy = (float)y + 0.5f;
                    float b1 = ((qx - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (qy - py[0])) / det;
                    float b2 = ((px[1] - px[0]) * (qy - py[0]) - (qx - px[0]) * (py[1] - py[0])) / det, b0 = 1.0f - b1 - b2;
                    float u, v;
                    int tx, ty, at;
                    if (b0 < -0.001f || b1 < -0.001f || b2 < -0.001f)
                        continue;
                    u = b0 * uu[0] + b1 * uu[1] + b2 * uu[2], v = b0 * vv[0] + b1 * vv[1] + b2 * vv[2];
                    tx = (int)floorf((u - floorf(u)) * (float)w), ty = (int)floorf((v - floorf(v)) * (float)h);
                    at = (((y % TREAD_H) + TREAD_H) % TREAD_H) * TREAD_W + x;
                    out[at] = pic[(ty >= h ? h - 1 : ty) * w + (tx >= w ? w - 1 : tx)];
                    filled += !has[at];
                    has[at] = 1;
                }
        }
    }
    if (filled < TREAD_W * TREAD_H / 2) {
        logMsg("DepthTracks: tyre %s (%s): only %i%% of the tread found, a plain groove", o->name, tex->name,
               filled * 100 / (TREAD_W * TREAD_H));
        goto fail;
    }
    for (i = 0; i < TREAD_W * TREAD_H; i++)
        if (!has[i])
            out[i] = 128;
    memFree(pic);
    memFree(has);
    s->h = out;
    logMsg("DepthTracks: tyre %s: the tread of %s (%ix%i), radius %.4f m, width %.4f m, strip %i, %i%% of it found",
           o->name, tex->name, w, h, (double)f->r, (double)(z1 - z0), s_n - 1, filled * 100 / (TREAD_W * TREAD_H));
    return s_n - 1;
fail:
    memFree(pic);
    memFree(has);
    memFree(out);
    return -1;                      /* (the entry stays with h NULL: not tried again) */
}

int treadMeasure(const CARPHYS *c, int wheel, TREAD *t)
{
    static const char *const names[6] = {"WHEEL_FRONT_LEFT", "WHEEL_FRONT_RIGHT", "WHEEL_REAR_LEFT",
                                         "WHEEL_REAR_RIGHT", "WHEEL_MIDDLE_LEFT", "WHEEL_MIDDLE_RIGHT"};
    R3DOBJ *n;
    FIND f;
    float z0 = 1e30f, z1 = -1e30f, l = 0.0f, rs = 0.0f;
    int i, j, k, cnt = 0;
    memset(t, 0, sizeof(*t));
    t->slice = -1;
    if (!c || !c->inst || !c->inst->root || wheel < 0 || wheel > 5 ||
        !(n = findNode(c->inst->root, names[wheel], strlen(names[wheel]))))
        return 0;
    for (j = 0; j < 3; j++)
        l += n->world[8 + j] * n->world[8 + j];
    if (l < 1e-12f)
        return 0;
    l = 1.0f / sqrtf(l);
    for (j = 0; j < 3; j++)
        t->axis[j] = n->world[8 + j] * l;
    f.c = &n->world[12], f.a = t->axis, f.best = NULL, f.r = 0.0f;
    findTyre(n, &f);
    if (!f.best || f.r < 1e-3f)
        return 0;
    for (i = 0; i < f.best->nFaces; i++) {
        const R3DFACE *fc = &f.best->faces[i];
        if (!isTread(&f, f.best, fc, f.r))
            continue;
        for (k = 0; k < fc->n; k++) {
            float ax, r = radial(&f, f.best, fc->idx[k], &ax, NULL);
            z0 = ax < z0 ? ax : z0, z1 = ax > z1 ? ax : z1;
            rs += r, cnt++;
        }
    }
    if (!cnt || z1 - z0 < 1e-3f)
        return 0;
    t->half = 0.5f * (z1 - z0);
    for (j = 0; j < 3; j++)
        t->centre[j] = f.c[j] + t->axis[j] * 0.5f * (z1 + z0);
    t->radius = rs / (float)cnt;
    t->slice = makeStrip(&f, f.best, z0, z1);
    t->ok = 1;
    return 1;
}
