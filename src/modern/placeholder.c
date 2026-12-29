/* Placeholders for files that exist nowhere (rebuild only, not in the original; see include\placeholder.h).
 * Internal, keep secret: documented only in research\reimpl\compatibility_notes.md, never in the README, its
 * translations, docs\MODDING.md or the RcCarsRe.ini comments.
 *
 * The callers (tex.c, gmr.c, faces.c, snd.c, scene.c, gmload.c, racers.c, cockpit.c, gmrapv.c) ask for a stand-in
 * only after every lookup failed (a mod's file that fails already falls back to the game's own one in modfs.c);
 * when the file exists their path is the original's.
 *  - the texture: a blue / yellow checkerboard of our own (the user's pattern, 2026-11-20: blue 0 185 255, yellow
 *    255 243 0), 8 x 8 squares, the top left one blue (the pattern of res\easter\missing.png, made here at the size
 *    asked for, with every mip level);
 *  - the sound: res\easter\error.wav (RCDATA 301 of res\rccars.rc; our own: the user's recording, 2026-11-20);
 *  - the model: res\easter\error.obj (RCDATA 302; our own, made in Blender 2026-11-20 from its built-in font: z up,
 *    metres, read from the front (-y), 1892 triangles; the script is research\restored\make_error.py) parsed into one
 *    render object of the red letters "ERROR": the OBJ's x stays x, its z (height) becomes y, its y (depth) becomes
 *    -z (a rotation: the faces keep their winding), centred on x / z, standing on y = 0, scaled to the width asked
 *    for; every triangle has its own corners (flat faces) whose vertex colour is the shading of a fixed light, and
 *    one BAS1 layer of an 8 x 8 texture "?placeholder" in the OBJ's red (0.914 0.114 0.176, made in memory), so the
 *    drivers' textured pass draws red x shading, or red x the car light where the game lights the object, with the
 *    light map tint on top as for the game's objects.
 * Its level instances are game objects of the class "MissingModel" here: drawn in the views (0x68, unlit: the car
 * light's LIGHTING state is switched off for the draw and back), tinted once by the light map under them (lmtint.c,
 * as the Guard does), turned once about y towards the first camera that draws them. */
#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "mem.h"
#include "modern.h"
#include "rc_base.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "r3d_camera.h"
#include "rend.h"
#include "lmtint.h"
#include "lvlobj.h"
#include "tex.h"
#include "drv.h"
#include "placeholder.h"

int layerToRenderSlot(unsigned fourcc, int *slot);     /* 0x46fc20 (src\render\surface.c) */

#define RES_ERROR_WAV 301
#define RES_ERROR_OBJ 302
#define PH_PROTOS 64
#define PH_CLASS GMP_FOURCC('M', 'I', 'S', 'M')

int phOn(void)
{
    return !g_modern.noPlaceholders;
}

/* RCCARSRE_MISSING: a comma-separated list of names whose lookups fail (a test aid, default off) */
int phTestMissing(const char *name)
{
    static int read;
    static char list[1024];
    const char *p;
    size_t n;
    if (!read) {
        read = 1;
        if (!platGetEnv("RCCARSRE_MISSING", list, sizeof(list)))
            list[0] = 0;
        list[sizeof(list) - 1] = 0;
        if (list[0])
            logMsg("RCCARSRE_MISSING: %s", list);
    }
    if (!list[0] || !name || !*name)
        return 0;
    n = strlen(name);
    for (p = list; *p;) {
        const char *e = strchr(p, ',');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len == n && !_strnicmp(p, name, n))
            return 1;
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

/* ---- the texture ---- */

csiPICTURE *phTexturePicture(int w, int h)
{
    static const imPIXEL blue = {0.0f, 185.0f / 255.0f, 1.0f, 1.0f}, yellow = {1.0f, 243.0f / 255.0f, 0.0f, 1.0f},
                         mixed = {0.5f, 214.0f / 255.0f, 0.5f, 1.0f};
    csiHEADER hd;
    csiPICTURE *pic;
    int mips = 1, m, cx, cy;
    if (w < 8)
        w = 8;
    if (h < 8)
        h = 8;
    while (mips < CSI_MAX_MIPS && (w >> mips) >= 1 && (h >> mips) >= 1)
        mips++;
    memset(&hd, 0, sizeof(hd));
    hd.width = (unsigned)w;
    hd.height = (unsigned)h;
    hd.mips = (unsigned)mips;
    csiHeaderApplyFormat(&hd, CSI_RGB565);
    if (!(pic = csiCreateImage(&hd)))
        return NULL;
    for (m = 0; m < mips; m++) {
        int mw = w >> m, mh = h >> m;
        if (mw < 1)
            mw = 1;
        if (mh < 1)
            mh = 1;
        if (mw < 8 || mh < 8) {     /* the squares are smaller than a texel: their mean */
            csiFillRect(pic, m, 0, 0, mw, mh, &mixed);
            continue;
        }
        for (cy = 0; cy < 8; cy++)
            for (cx = 0; cx < 8; cx++) {
                int x0 = cx * mw / 8, x1 = (cx + 1) * mw / 8, y0 = cy * mh / 8, y1 = (cy + 1) * mh / 8;
                csiFillRect(pic, m, x0, y0, x1 - x0, y1 - y0, ((cx + cy) & 1) ? &yellow : &blue);
            }
    }
    return pic;
}

/* ---- the resources ---- */

static const unsigned char *resData(int id, unsigned *size)
{
    return platResource(id, size);  /* (the exe's RCDATA resource; Linux: generated arrays, tools\linux_res.py) */
}

const unsigned char *phSoundData(unsigned *size)
{
    return resData(RES_ERROR_WAV, size);
}

/* ---- the model ---- */

typedef struct PHMESH {             /* the OBJ, read once */
    int nV, nT;
    float (*v)[3];
    int (*t)[3];
} PHMESH;

static PHMESH s_mesh;
static int s_meshRead;

static int addTri(int *cap, int a, int b, int c)
{
    if (s_mesh.nT == *cap) {
        int (*g)[3] = (int (*)[3])memCalloc((size_t)(*cap + 512), sizeof(int[3]));
        if (!g)
            return 0;
        if (s_mesh.t)
            memcpy(g, s_mesh.t, (size_t)s_mesh.nT * sizeof(int[3]));
        memFree(s_mesh.t);
        s_mesh.t = g;
        *cap += 512;
    }
    s_mesh.t[s_mesh.nT][0] = a;
    s_mesh.t[s_mesh.nT][1] = b;
    s_mesh.t[s_mesh.nT][2] = c;
    s_mesh.nT++;
    return 1;
}

/* the "v x y z" and "f a b c ..." lines (a/b/c corners, negative = from the end; a polygon as a fan) */
static int readObj(void)
{
    unsigned size, i;
    const unsigned char *res;
    char *text, *line, *next;
    int capV = 0, capT = 0;
    if (s_meshRead)
        return s_mesh.nT > 0;
    s_meshRead = 1;
    if (!(res = resData(RES_ERROR_OBJ, &size)) || !size || !(text = (char *)memAlloc(size + 1)))
        return 0;
    memcpy(text, res, size);
    text[size] = 0;
    for (line = text; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        while (*line == ' ' || *line == '\t')
            line++;
        if (line[0] == 'v' && (line[1] == ' ' || line[1] == '\t')) {
            char *p = line + 1;
            if (s_mesh.nV == capV) {
                float (*g)[3] = (float (*)[3])memCalloc((size_t)(capV + 512), sizeof(float[3]));
                if (!g)
                    break;
                if (s_mesh.v)
                    memcpy(g, s_mesh.v, (size_t)s_mesh.nV * sizeof(float[3]));
                memFree(s_mesh.v);
                s_mesh.v = g;
                capV += 512;
            }
            for (i = 0; i < 3; i++)
                s_mesh.v[s_mesh.nV][i] = (float)strtod(p, &p);
            s_mesh.nV++;
        } else if (line[0] == 'f' && (line[1] == ' ' || line[1] == '\t')) {
            int idx[64], n = 0, k;
            char *p = line + 1;
            while (n < 64) {
                char *e;
                long v = strtol(p, &e, 10);
                if (e == p)
                    break;
                idx[n++] = v < 0 ? s_mesh.nV + (int)v : (int)v - 1;
                p = e;
                while (*p && *p != ' ' && *p != '\t')   /* the /uv/normal parts */
                    p++;
            }
            for (k = 2; k < n; k++)
                if (idx[0] >= 0 && idx[k - 1] >= 0 && idx[k] >= 0 && !addTri(&capT, idx[0], idx[k - 1], idx[k]))
                    break;
        }
    }
    memFree(text);
    for (i = 0; i < (unsigned)s_mesh.nT; i++)       /* (corners outside the vertex list: the triangle goes) */
        if (s_mesh.t[i][0] >= s_mesh.nV || s_mesh.t[i][1] >= s_mesh.nV || s_mesh.t[i][2] >= s_mesh.nV) {
            s_mesh.t[i][0] = s_mesh.t[i][1] = s_mesh.t[i][2] = 0;
        }
    logLevel(5, "placeholder model: %i vertices, %i triangles\n", s_mesh.nV, s_mesh.nT);
    return s_mesh.nT > 0;
}

/* the model's material: a texture of the OBJ's red (0.914 0.114 0.176), kept in memory (no file), so the drivers'
 * textured passes draw it: red x the vertex colour (the baked shading), or x the car light when lighting is on */
static TEXTURE *redTexture(void)
{
    static const imPIXEL red = {0.914f, 0.114f, 0.176f, 1.0f};
    TEXTURE *t = texFind("?placeholder");
    csiHEADER hd;
    csiPICTURE *pic;
    if (t)
        return t;
    memset(&hd, 0, sizeof(hd));
    hd.width = hd.height = 8;
    hd.mips = 1;
    csiHeaderApplyFormat(&hd, CSI_RGB888);
    if (!(pic = csiCreateImage(&hd)))
        return NULL;
    csiFillRect(pic, 0, 0, 0, 8, 8, &red);
    if ((t = texCreate("?placeholder", 0, TEXF_KEEP)) != NULL && texSetPicture(t, pic, 1))
        texLoad(t, NULL);           /* (when the driver is not on yet, texLoadAll uploads it) */
    csiDestroyImage(pic);
    return t;
}

R3DOBJ *phModelObject(float width)
{
    static const float light[3] = {-0.40f, 0.80f, 0.45f};      /* from the upper left front */
    float mn[3], mx[3], k, cx, cy, ln;
    R3DOBJ *o;
    TEXTURE *red;
    int i, c, nT, slot = 0;
    if (!readObj() || !(o = objCreate()))
        return NULL;
    red = redTexture();
    layerToRenderSlot(0x42415331u, &slot);      /* 'BAS1' */
    for (c = 0; c < 3; c++)
        mn[c] = mx[c] = s_mesh.v[0][c];
    for (i = 1; i < s_mesh.nV; i++)
        for (c = 0; c < 3; c++) {
            if (s_mesh.v[i][c] < mn[c])
                mn[c] = s_mesh.v[i][c];
            if (s_mesh.v[i][c] > mx[c])
                mx[c] = s_mesh.v[i][c];
        }
    if (!(width > 0.0f))
        width = 1.0f;
    k = mx[0] - mn[0] > 1e-6f ? width / (mx[0] - mn[0]) : 1.0f;
    cx = (mn[0] + mx[0]) * 0.5f;
    cy = (mn[1] + mx[1]) * 0.5f;
    ln = sqrtf(light[0] * light[0] + light[1] * light[1] + light[2] * light[2]);
    nT = s_mesh.nT;
    lstrcpynA(o->name, "placeholder", sizeof(o->name));
    o->nVerts = nT * 3;
    o->nFaces = nT;
    o->nIdx = nT * 3;
    o->verts = (float (*)[3])memCalloc((size_t)nT * 3, 12);
    o->vcolor = (int *)memCalloc((size_t)nT * 3 + 1, 4);
    o->faces = (R3DFACE *)memCalloc((size_t)nT, sizeof(R3DFACE));
    o->normals = (float (*)[3])memCalloc((size_t)nT, 12);
    o->idxPool = (unsigned short *)memCalloc((size_t)nT * 3, 2);
    if (red) {                      /* one BAS1 layer per face, every corner at the texture's middle */
        o->nUVs = 1;
        o->nUVIdx = nT * 3;
        o->nLayers = nT;
        o->uvs = (float (*)[2])memCalloc(1, 8);
        o->uvPool = (unsigned short *)memCalloc((size_t)nT * 3, 2);
        o->texPool = (TEXTURE **)memCalloc((size_t)nT, sizeof(TEXTURE *));
        o->slotPool = (int *)memCalloc((size_t)nT, sizeof(int));
        if (!o->uvs || !o->uvPool || !o->texPool || !o->slotPool) {
            objFree(o);
            return NULL;
        }
        o->uvs[0][0] = o->uvs[0][1] = 0.5f;
    }
    if (!o->verts || !o->vcolor || !o->faces || !o->normals || !o->idxPool) {
        objFree(o);
        return NULL;
    }
    for (i = 0; i < nT; i++) {
        R3DFACE *f = &o->faces[i];
        float *n = o->normals[i], e1[3], e2[3], len, sh;
        unsigned r, g, b;
        for (c = 0; c < 3; c++) {
            const float *s = s_mesh.v[s_mesh.t[i][c]];
            float *d = o->verts[i * 3 + c];
            d[0] = (s[0] - cx) * k;
            d[1] = (s[2] - mn[2]) * k;
            d[2] = -(s[1] - cy) * k;
        }
        for (c = 0; c < 3; c++) {
            e1[c] = o->verts[i * 3 + 1][c] - o->verts[i * 3][c];
            e2[c] = o->verts[i * 3 + 2][c] - o->verts[i * 3][c];
        }
        n[0] = e1[1] * e2[2] - e1[2] * e2[1];
        n[1] = e1[2] * e2[0] - e1[0] * e2[2];
        n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len > 1e-12f)
            n[0] /= len, n[1] /= len, n[2] /= len;
        sh = (n[0] * light[0] + n[1] * light[1] + n[2] * light[2]) / ln;
        sh = 0.45f + 0.55f * (sh > 0.0f ? sh : 0.0f);
        if (red)                    /* the texture is the red: the vertex colour the shading */
            r = g = b = (unsigned)(255.0f * sh + 0.5f);
        else {                      /* (no texture: the red in the vertex colour) */
            r = (unsigned)(233.0f * sh + 0.5f);     /* 0.914 0.114 0.176 */
            g = (unsigned)(29.0f * sh + 0.5f);
            b = (unsigned)(45.0f * sh + 0.5f);
        }
        f->n = 3;
        f->idx = o->idxPool + i * 3;
        f->shader = -1;
        if (red) {
            f->nLayers = f->nAll = 1;
            f->uv = o->uvPool + i * 3;
            f->tex = o->texPool + i;
            f->slot = o->slotPool + i;
            f->tex[0] = red;
            f->slot[0] = slot;
        }
        for (c = 0; c < 3; c++) {
            f->idx[c] = (unsigned short)(i * 3 + c);
            o->vcolor[i * 3 + c] = (int)(0xff000000u | r << 16 | g << 8 | b);
        }
    }
    o->bbox[0] = (mn[0] - cx) * k;
    o->bbox[1] = 0.0f;
    o->bbox[2] = -(mx[1] - cy) * k;
    o->bbox[3] = (mx[0] - cx) * k;
    o->bbox[4] = (mx[2] - mn[2]) * k;
    o->bbox[5] = -(mn[1] - cy) * k;
    o->prism.poly.count = 4;
    o->prism.poly.pt[0][0] = o->bbox[0], o->prism.poly.pt[0][1] = o->bbox[2];
    o->prism.poly.pt[1][0] = o->bbox[3], o->prism.poly.pt[1][1] = o->bbox[2];
    o->prism.poly.pt[2][0] = o->bbox[3], o->prism.poly.pt[2][1] = o->bbox[5];
    o->prism.poly.pt[3][0] = o->bbox[0], o->prism.poly.pt[3][1] = o->bbox[5];
    o->prism.y0 = o->bbox[1];
    o->prism.y1 = o->bbox[4];
    o->flags |= R3DF_PRISM;
    o->sphere[0] = (o->bbox[0] + o->bbox[3]) * 0.5f;
    o->sphere[1] = (o->bbox[1] + o->bbox[4]) * 0.5f;
    o->sphere[2] = (o->bbox[2] + o->bbox[5]) * 0.5f;
    o->sphere[3] = 0.5f * sqrtf((o->bbox[3] - o->bbox[0]) * (o->bbox[3] - o->bbox[0]) +
                                (o->bbox[4] - o->bbox[1]) * (o->bbox[4] - o->bbox[1]) +
                                (o->bbox[5] - o->bbox[2]) * (o->bbox[5] - o->bbox[2]));
    o->color = 0xffffffffu;
    if (!objBuildPackets(o, 0) || !objBuildShaderList(o)) {
        objFree(o);
        return NULL;
    }
    return o;
}

/* a prototype whose width a missing car model takes: its own LOD1 (loaded here when it is there), else any car model
 * Car1 .. Car3 that is loaded and not a placeholder; NULL: none (then 1) */
const R3DPROTO *phCarRef(int car)
{
    char name[0x20];
    const R3DPROTO *p;
    int i;
    _snprintf(name, sizeof(name), "Car%iLOD1", car + 1);
    name[sizeof(name) - 1] = 0;
    if (g_scene && (p = gmLoadProto(NULL, g_scene, name)) != NULL && !phIsProto(p))
        return p;
    for (i = 1; g_scene && i <= 3; i++) {
        _snprintf(name, sizeof(name), "Car%i", i);
        if ((p = sceneFindProto(g_scene, name)) != NULL && !phIsProto(p))
            return p;
    }
    return NULL;
}

static const R3DPROTO *s_protos[PH_PROTOS];

void phMarkProto(R3DPROTO *p)
{
    int i;
    for (i = 0; i < PH_PROTOS; i++)
        if (!s_protos[i] || s_protos[i] == p) {
            s_protos[i] = p;
            return;
        }
}

int phIsProto(const R3DPROTO *p)
{
    int i;
    for (i = 0; p && i < PH_PROTOS && s_protos[i]; i++)
        if (s_protos[i] == p)
            return 1;
    return 0;
}

/* ---- the level instances' class ---- */

typedef struct PHOBJ {
    int faced;                      /* turned towards a camera already */
    LMTINT tint;
} PHOBJ;

/* the instance turned about y so that its front (+z) looks at the camera, its place kept */
static void faceCamera(R3DINST *inst, const R3D_CAMERA *cam)
{
    float m[16], dx = cam->world[12] - inst->matrix[12], dz = cam->world[14] - inst->matrix[14],
          len = sqrtf(dx * dx + dz * dz);
    if (len < 1e-4f)
        return;
    dx /= len;
    dz /= len;
    memset(m, 0, sizeof(m));
    m[0] = dz, m[2] = -dx;          /* x = y cross z */
    m[5] = 1.0f;
    m[8] = dx, m[10] = dz;          /* z towards the camera */
    m[12] = inst->matrix[12], m[13] = inst->matrix[13], m[14] = inst->matrix[14];
    m[15] = 1.0f;
    instSetMatrix(inst, m, MTX_SET);
}

static int phModelProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    PHOBJ *d;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
        return 1;
    }
    if (!self || !inst)
        return 0;
    d = g_scene ? (PHOBJ *)inst->data : NULL;
    switch (msg) {
    case GMP_CREATE:
        inst->data = memCalloc(1, sizeof(PHOBJ));
        return inst->data != NULL;
    case GMP_DESTROY:
        if (g_scene && inst->magic && d) {
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_INIT:
        if (d) {                    /* the light map under it, once (as the Guard, 0x51ad20) */
            lmTintInit(&d->tint, 2);
            lmTintSet(&d->tint, 0.0f, 0.0f, -1.0f, NULL);
            lmTintUpdate(&d->tint, inst, NULL, -1.0f);
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TERM:
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:
        return 1;
    case 0x68:
        if (d && !d->faced && param) {
            d->faced = 1;
            faceCamera(inst, (const R3D_CAMERA *)param);
        }
        {   /* drawn unlit (its vertex colours are the shading; the cars drawn before may leave the car light's
             * LIGHTING on, which would leave only the ambient on vertices without normals), the state then back */
            int lit = g_drvLighting;
            if (lit)
                drvLightCtl(-1, 0);
            rendInstDraw(inst, NULL);
            if (lit)
                drvLightCtl(-1, 1);
        }
        return 1;
    }
    return 0;
}

int phModelClassRegister(void)
{
    return gmpRegisterClass(PH_CLASS, PH_MODEL_CLASS_NAME, phModelProc, 0x3f);
}
