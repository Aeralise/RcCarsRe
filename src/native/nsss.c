/* the native renderer (RC_NATIVE_RENDER), [Lighting] Subsurface=1: light that enters a surface and comes out elsewhere. Not in the
 * original. Added in the object's own pixel shader (nrd3d11.c genPS, PF_SSS), no pass of its own:
 *  - skin: the light wraps round the edge of the lit side, red the furthest (blood), a red seam in the edge of a cast
 *    shadow, and thin parts (ears, fingers, the rim) let the sun through from behind. Which texels are skin is told
 *    by their colour, so the cloth, hair and shoes in the same picture stay as they are;
 *  - fur: the rim against the light;
 *  - sheet: cloth and paper (parasols, flags, sails, tents, lanterns): the far side of a sunlit sheet glows in the
 *    sheet's own colour, most when the sun stands behind it;
 *  - canopy: a sheet, but only where it lies more flat than upright (a parasol, whose pole is in the same picture);
 *  - solid: balls, thin plastic, a cactus: a soft wrap in their own colour.
 * It only adds light: nothing gets darker. The leaves (Foliage) and the grass (Grass) have their own light through
 * them and are left out. Works with Materials=0 too: the table below; a mod's materials.ini adds or changes textures:
 *   scatter = 0 .. 1 (0: none)   scatterKind = sheet | canopy | skin | fur | solid   scatterColour = r g b (the default 1 1 1:
 *   the texture's own colour)   scatterArea = u0 v0 u1 v1 (only this part of the picture). */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "d8be.h"
#include "modern.h"
#include "material.h"
#include "weather.h"
#include "nsss.h"

enum { SK_NONE, SK_SKIN, SK_FUR, SK_SHEET, SK_SOLID, SK_CANOPY, SK_COUNT };
static const char *const s_kindName[SK_COUNT] = {"none", "skin", "fur", "sheet", "solid", "canopy"};

typedef struct SSSMAT { char pat[64]; int kind; float k; float col[3]; float area[4]; } SSSMAT;

/* the game's own textures (looked at in export\textures\Textures.1) */
static const SSSMAT s_own[] = {
    {"man1_1", SK_SKIN, 1.0f, {1, 1, 1}},        {"man2_2", SK_SKIN, 1.0f, {1, 1, 1}},
    {"man_?new", SK_SKIN, 1.0f, {1, 1, 1}},      {"woman_?new", SK_SKIN, 1.0f, {1, 1, 1}},
    {"military_man*", SK_SKIN, 1.0f, {1, 1, 1}},
    {"dog", SK_FUR, 0.8f, {1.0f, 0.85f, 0.7f}},  {"dog_1", SK_FUR, 0.8f, {1.0f, 0.9f, 0.8f}},
    {"vulture", SK_FUR, 0.5f, {1.0f, 0.85f, 0.7f}}, {"seagullsitting", SK_FUR, 0.6f, {1, 1, 1}},
    {"crab", SK_SOLID, 0.5f, {1.0f, 0.6f, 0.4f}},
    {"umbrella_t", SK_CANOPY, 0.9f, {1, 1, 1}},
    {"SAIL_G", SK_SHEET, 0.8f, {1, 1, 1}},
    {"palatka", SK_SHEET, 0.35f, {1, 1, 0.9f}},  {"palatka2", SK_SHEET, 0.35f, {1, 1, 0.9f}},
    {"chaise_long*", SK_SHEET, 0.5f, {1, 1, 1}},
    {"BALL", SK_SOLID, 0.5f, {1, 1, 1}},         {"BALL_2", SK_SOLID, 0.5f, {1, 1, 1}},
    {"KAKTUS", SK_SOLID, 0.4f, {0.9f, 1.0f, 0.6f}}, {"cactus2", SK_SOLID, 0.4f, {0.9f, 1.0f, 0.6f}},
};

static SSSMAT *s_mod;
static int s_nMod, s_capMod;
static ID3D11Buffer *s_cb;
static NSSSC s_up;
static int s_upSet;

int matGlob(const char *pat, const char *s);    /* material.c */

void nsssKeysReset(void)
{
    s_nMod = 0;
}

int nsssKey(const char *mod, const char *pat, const char *key, const char *val)
{
    SSSMAT *m;
    int i;
    if (_strnicmp(key, "scatter", 7))
        return 0;
    if (!s_nMod || strcmp(s_mod[s_nMod - 1].pat, pat)) {
        if (s_nMod == s_capMod) {
            int cap = s_capMod ? s_capMod * 2 : 32;
            SSSMAT *q = (SSSMAT *)realloc(s_mod, (size_t)cap * sizeof(SSSMAT));
            if (!q)
                return 1;
            s_mod = q;
            s_capMod = cap;
        }
        m = &s_mod[s_nMod++];
        memset(m, 0, sizeof(*m));
        lstrcpynA(m->pat, pat, sizeof(m->pat));
        m->kind = SK_SHEET;
        m->col[0] = m->col[1] = m->col[2] = 1.0f;
    }
    m = &s_mod[s_nMod - 1];
    if (!_stricmp(key, "scatter")) {
        m->k = (float)atof(val);
        m->k = m->k < 0.0f ? 0.0f : m->k > 1.0f ? 1.0f : m->k;
        return 1;
    }
    if (!_stricmp(key, "scatterKind")) {
        for (i = 0; i < SK_COUNT; i++)
            if (!_stricmp(val, s_kindName[i])) {
                m->kind = i;
                return 1;
            }
    } else if ((!_stricmp(key, "scatterColour") || !_stricmp(key, "scatterColor")) &&
               sscanf(val, "%f %f %f", &m->col[0], &m->col[1], &m->col[2]) == 3)
        return 1;
    else if (!_stricmp(key, "scatterArea") &&
             sscanf(val, "%f %f %f %f", &m->area[0], &m->area[1], &m->area[2], &m->area[3]) == 4)
        return 1;
    logMsg("materials: %s: [%s] %s=%s: scatter = 0 .. 1, scatterKind = sheet | canopy | skin | fur | solid, "
           "scatterColour = r g b, scatterArea = u0 v0 u1 v1", mod, pat, key, val);
    return 1;
}

static const SSSMAT *matOf(const char *name)
{
    int i;
    for (i = 0; i < s_nMod; i++)
        if (matGlob(s_mod[i].pat, name))
            return &s_mod[i];
    for (i = 0; i < (int)(sizeof(s_own) / sizeof(s_own[0])); i++)
        if (matGlob(s_own[i].pat, name))
            return &s_own[i];
    return NULL;
}

void nsssTexture(const TEXTURE *t, D8TEXTURE *hw)
{
    const SSSMAT *m;
    MATDEF md;
    if (!g_modern.subsurface || !t || !hw || (t->state & 0x10))
        return;
    matOfTexture(t, &md);           /* (the mods' files are read by now) */
    m = matOf(t->name);
    memset(hw->sss, 0, sizeof(hw->sss));
    if (!m || m->kind == SK_NONE || m->k <= 0.0f)
        return;
    hw->sss[0] = (float)m->kind;
    hw->sss[1] = m->k;
    memcpy(&hw->sss[2], m->col, sizeof(m->col));
    memcpy(&hw->sss[5], m->area, sizeof(m->area));
    logLevel(4, "subsurface: %s: %s %.2f\n", t->name, s_kindName[m->kind], (double)m->k);
}

/* test aid RCCARSRE_SSSSCAN=1 (rebuild only): once in a race, into the log, where the things of this effect stand */
static void scanTree(const R3DOBJ *o, const char *inst)
{
    const R3DOBJ *first = o;        /* (the siblings may be a ring) */
    for (; o; o = o->next == first ? NULL : o->next) {
        int i, k;
        const TEXTURE *last = NULL;
        for (i = 0; i < o->nFaces && o->faces; i++) {
            const R3DFACE *f = &o->faces[i];
            for (k = 0; f->tex && k < f->nLayers; k++)
                if (f->tex[k] && f->tex[k] != last && !(f->tex[k]->state & 0x10) && matOf(f->tex[k]->name) && o->verts) {
                    const float *v = o->verts[f->idx[0]], *m = o->world;
                    last = f->tex[k];
                    logMsg("sssscan: %s / %s: %s at %.2f %.2f %.2f", inst, o->name, last->name,
                           v[0] * m[0] + v[1] * m[4] + v[2] * m[8] + m[12], v[0] * m[1] + v[1] * m[5] + v[2] * m[9] + m[13],
                           v[0] * m[2] + v[1] * m[6] + v[2] * m[10] + m[14]);
                }
        }
        scanTree(o->child, inst);
    }
}

static void scanAid(void)
{
    static int on = -1, n;
    int i;
    if (on < 0)
        on = getenv("RCCARSRE_SSSSCAN") != NULL;
    if (!on || !g_scene || g_scene->nMeshes < 20 || ++n < 2000)      /* (some seconds into the race) */
        return;
    on = 0;
    logMsg("sssscan: %i meshes", (int)g_scene->nMeshes);
    for (i = 0; i < g_scene->nMeshes; i++) {
        const R3DOBJ *o = g_scene->meshes[i];
        R3DOBJ one;
        if (!o)
            continue;
        one = *o;
        one.next = one.child = NULL;
        scanTree(&one, "level");
    }
    for (i = 0; i < R3D_INSTANCES; i++)
        if (g_scene->instances[i].magic && g_scene->instances[i].root)
            scanTree(g_scene->instances[i].root, g_scene->instances[i].name);
}

int nsssNormals(const R3DOBJ *o)
{
    const R3DFACE *f;
    const SSSMAT *m;
    int k;
    if (!g_modern.subsurface || !o || !o->faces || o->nFaces < 1)
        return 0;
    f = &o->faces[0];
    for (k = 0; f->tex && k < f->nLayers; k++)
        if (f->tex[k] && !(f->tex[k]->state & 0x10) && (m = matOf(f->tex[k]->name)) != NULL)
            return m->k > 0.0f && (m->kind == SK_SKIN || m->kind == SK_FUR || m->kind == SK_SOLID);
    return 0;
}

/* the faces' normals (by area) summed at each vertex */
float (*nsssSmooth(const R3DOBJ *o))[3]
{
    static float (*s_n)[3];
    static int s_cap;
    int i, c, k;
    if (o->nVerts > s_cap) {
        float (*q)[3] = (float (*)[3])realloc(s_n, (size_t)o->nVerts * 12);
        if (!q)
            return NULL;
        s_n = q;
        s_cap = o->nVerts;
    }
    memset(s_n, 0, (size_t)o->nVerts * 12);
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *f = &o->faces[i];
        for (c = 1; c + 1 < f->n; c++) {
            const float *a = o->verts[f->idx[0]], *b = o->verts[f->idx[c]], *d = o->verts[f->idx[c + 1]];
            float u[3], v[3], n[3];
            for (k = 0; k < 3; k++)
                u[k] = b[k] - a[k], v[k] = d[k] - a[k];
            n[0] = u[1] * v[2] - u[2] * v[1], n[1] = u[2] * v[0] - u[0] * v[2], n[2] = u[0] * v[1] - u[1] * v[0];
            if (o->normals && n[0] * o->normals[i][0] + n[1] * o->normals[i][1] + n[2] * o->normals[i][2] < 0.0f)
                n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
            for (k = 0; k < 3; k++) {
                s_n[f->idx[0]][k] += n[k];
                s_n[f->idx[c]][k] += n[k];
                s_n[f->idx[c + 1]][k] += n[k];
            }
        }
    }
    for (i = 0; i < o->nVerts; i++) {
        float l = sqrtf(s_n[i][0] * s_n[i][0] + s_n[i][1] * s_n[i][1] + s_n[i][2] * s_n[i][2]);
        for (k = 0; k < 3; k++)
            s_n[i][k] = l > 1e-12f ? s_n[i][k] / l : 0.0f;
    }
    return s_n;
}

int nsssFx(D8TEXTURE *const *tex, int stages, int lit, const float *litDir, const float *litCol, NSSSC *c)
{
    int s, k;
    scanAid();
    for (s = 0; s < stages && !(tex[s] && tex[s]->sss[0] > 0.0f); s++)
        ;
    if (s == stages)
        return -1;
    memset(c, 0, sizeof(*c));
    c->k[0] = (float)s;
    c->k[1] = tex[s]->sss[0] == (float)SK_CANOPY ? (float)SK_SHEET : tex[s]->sss[0];
    c->k[2] = tex[s]->sss[1];
    c->k[3] = weatherNight() ? 0.35f : weatherOvercast() ? 0.3f : 1.0f;     /* (the night's own tint: the shader) */
    memcpy(c->col, &tex[s]->sss[2], 12);
    c->col[3] = tex[s]->sss[0] == (float)SK_CANOPY ? 1.0f : 0.0f;
    memcpy(c->area, &tex[s]->sss[5], 16);
    memcpy(c->dir, g_d8.tdSun, 12);
    c->sun[0] = 1.0f, c->sun[1] = 0.95f, c->sun[2] = 0.85f;
    if (lit) {                      /* (a lit draw: the light it is lit by, so that the wrap joins its own edge) */
        memcpy(c->dir, litDir, 12);
        c->dir[3] = 1.0f;
        for (k = 0; k < 3; k++)
            c->sun[k] = litCol[k];
    }
    if (c->dir[0] == 0.0f && c->dir[1] == 0.0f && c->dir[2] == 0.0f)
        c->dir[1] = 1.0f;
    return s;
}

void nsssBind(ID3D11Device *dev, ID3D11DeviceContext *ctx, const NSSSC *c)
{
    if (!s_cb) {
        D3D11_BUFFER_DESC bd;
        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(NSSSC);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb)))
            return;
        s_upSet = 0;
    }
    if (!s_upSet || memcmp(&s_up, c, sizeof(s_up))) {
        s_up = *c;
        s_upSet = 1;
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_up, 0, 0);
    }
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 13, 1, &s_cb);
}

void nsssRelease(void)
{
    if (s_cb)
        ID3D11Buffer_Release(s_cb);
    s_cb = NULL;
    s_upSet = 0;
}

const char g_nsssLib[] =
    "cbuffer CbSss : register(b13) { float4 sssK, sssCol, sssDir, sssSun, sssArea; };\n"
    /* how much of a texel is bare skin: hue between red and orange, not too grey, not too saturated, not dark */
    "float sssSkin(float3 c) {\n"
    "  float mx = max(c.r, max(c.g, c.b)), d = c.r - c.b, s = d / max(c.r, 1e-3), h = (c.g - c.b) / max(d, 1e-3);\n"
    "  return (c.r >= mx ? 1 : 0) * smoothstep(0.22, 0.32, s) * (1 - smoothstep(0.60, 0.72, s)) *\n"
    "         smoothstep(0.05, 0.15, h) * (1 - smoothstep(0.58, 0.72, h)) * smoothstep(0.30, 0.45, mx);\n"
    "}\n"
    /* light Ln on (n, V) through / round a surface of the kind; the share of the light that is added */
    "float3 sssLight(float3 n, float3 V, float3 Ln, float mask) {\n"
    "  float nl = dot(n, Ln), nv = saturate(abs(dot(n, V))), back = saturate(dot(-V, Ln)), rim = 1 - nv; uint kind = (uint)sssK.y;\n"
    "  if (kind == 1) {\n"
    "    const float3 w = float3(0.55, 0.20, 0.12);\n"
    "    float3 wrap = saturate((nl + w) / (1 + w)) - saturate(nl);\n"
    "    return mask * (1.0 * wrap + float3(1.1, 0.36, 0.20) * (back * back * rim * rim * rim));\n"
    "  }\n"
    "  if (kind == 2) return mask * (0.9 * back * back * pow(rim, 3) + 0.12 * (saturate((nl + 0.3) / 1.3) - saturate(nl)));\n"
    "  if (kind == 3) {\n"
    "    float far = saturate((dot(n, V) < 0 ? nl : -nl) * 1.8);\n"
    "    return mask * far * (0.70 + 0.6 * back * back * back);\n"
    "  }\n"
    "  return mask * (0.55 * (saturate((nl + 0.35) / 1.35) - saturate(nl)) + 0.35 * back * back * rim * rim);\n"
    "}\n"
    /* whether the sun reaches the surface's far side: the maps with a bias that skips the thing itself */
    "float sssReach(float3 ls) {\n"
    "#ifdef SH_ARRAY\n"
    "  uint n = (uint)shMisc.x;\n"
    "  [loop] for (uint c = 0; c < n; c++) {\n"
    "    float4 cc = shCasc[c]; float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z), m = min(uv, 1 - uv);\n"
    "    float z = (ls.z - cc.w) * shMisc.y;\n"
    "    if (min(m.x, m.y) < shCascB[c].z || z <= 0 || z >= 1) continue;\n"
    "    float s = shadowMap.SampleCmpLevelZero(shadowSmp, float3(uv, c), z - 0.35 * shMisc.y);\n"
    "    if (shStat.x > 0) s = min(s, 0.25 + 0.75 * staticMap.SampleCmpLevelZero(shadowSmp, float3(uv, c), z - 0.6 * shMisc.y));\n"
    "    return s;\n"
    "  }\n"
    "#endif\n"
    "  return 1;\n"
    "}\n";

/* sssB: the picture's texel of the stage (genPS); shLit: the realtime shadow's lit share (1 without it) */
const char g_nsssPs[] =
    "  {\n"
    "    float mask = (uint)sssK.y == 1 ? sssSkin(sssB) : 1;\n"
    "    if (sssArea.z > sssArea.x) { float2 q = frac(sssT); mask *= all(q >= sssArea.xy) && all(q <= sssArea.zw) ? 1 : 0; }\n"
    "    [branch] if (mask * cur.a > 0.01) {\n"
    "      float3 V = normalize(i.wv), fn = cross(ddx(i.wpos.xyz), ddy(i.wpos.xyz)), n = i.wn;\n"
    "      float fl = dot(fn, fn), nl2 = dot(n, n); fn = fl > 1e-20 ? fn * rsqrt(fl) : V; if (dot(fn, V) < 0) fn = -fn;\n"
    "      n = nl2 > 1e-12 ? n * rsqrt(nl2) : fn; if ((uint)sssK.y == 3) n = fn;\n"
    "      if (sssCol.w > 0) mask *= smoothstep(0.2, 0.45, abs(fn.y));\n"
    "      float3 E = sssSun.rgb * sssK.w, L = sssDir.xyz;\n"
    "#ifdef SSS_PL\n"
    "      if (plCtl.x && plAmb.w > 0) E *= plAmb.rgb;\n"
    "#endif\n"
    "      float lit = SSS_LIT, reach = lit * sssReach(i.spos.xyz);\n"
    "      float3 add = E * sssLight(n, V, L, mask) * reach;\n"
    /* the edge of a shadow on skin: the light seeps a little way in, red */
    "      if ((uint)sssK.y == 1) add += E * float3(0.30, 0.055, 0.02) * (mask * 4 * lit * (1 - lit) * saturate(dot(n, L) * 3));\n"
    "#ifdef SSS_PL\n"
    "      if (plCtl.x) [loop] for (uint k = 0; k < plCtl.y; k++) {\n"
    "        if (!(plCtl.z & (1u << k))) continue;\n"
    "        float3 T = plPos[k].xyz - i.wpos.xyz; float d2 = dot(T, T), r2 = plPos[k].w * plPos[k].w; if (d2 >= r2) continue;\n"
    "        float t = 1 - d2 / r2, sp = 1; T *= rsqrt(max(d2, 1e-8));\n"
    "        if (dot(plDir[k].xyz, plDir[k].xyz) > 0) { sp = smoothstep(plDir[k].w, lerp(plDir[k].w, 1, 0.3), dot(-T, plDir[k].xyz)); if (dot(plDir[k].xyz, plDir[k].xyz) < 0.9) sp *= sp; }\n"
    "        if (plCol[k].w > 0.5 && sp > 0) sp *= lampShadow((uint)(plCol[k].w - 0.5), i.wpos.xyz + T * 0.12, T, sqrt(d2));\n"
    "        add += min(plCol[k].rgb * (t * t * sp * plDraw.x), 1.5) * sssLight(n, V, T, mask);\n"
    "      }\n"
    "#endif\n"
    "      add *= sssB * sssCol.rgb * sssK.z;\n"
    /* a sheet that is drawn bright already (unlit cloth, a light vertex colour) only gets what it lacks; the light's way
     * through the dye deepens its colour */
    "      if ((uint)sssK.y == 3) {\n"
    "        float lb = max(dot(sssB, 1.0 / 3.0), 0.04);\n"
    "        add *= lerp(1, sssB / lb, 0.45) * saturate(1.25 - dot(cur.rgb, 1.0 / 3.0) / lb);\n"
    "      }\n"
    "      cur.rgb += add * saturate(1.15 - cur.rgb);\n"
    "    }\n"
    "  }\n";
#endif
