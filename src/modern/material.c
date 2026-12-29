/* The material system (include\material.h; native renderer only: the whole file is RC_NATIVE_RENDER, the Vulkan build keeps
 * the old texture depth). New code, not in the original. research\reimpl\material_system.md has the design,
 * research\reimpl\material_texture_suggestions.md the reasons for the curated values below, and
 * docs\modding\MATERIALS.en.md the mods' file format. */
#ifdef RC_NATIVE_RENDER
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "gm.h"
#include "plat.h"
#include "r3dscene.h"
#include "mem.h"
#include "tex.h"
#include "modfs.h"
#include "r3dobj.h"
#include "material.h"
#include "../native/nwin.h"
#include "../native/ngrid.h"
#include "../native/nsss.h"
#include "../native/ndirt.h"
#include "../native/nfur.h"

/* a glob (case-insensitive; '*' any run, '?' one character) */
static int globMatch(const char *pat, const char *s)
{
    for (; *pat; pat++, s++) {
        if (*pat == '*') {
            while (pat[1] == '*')
                pat++;
            if (!pat[1])
                return 1;
            for (; *s; s++)
                if (globMatch(pat + 1, s))
                    return 1;
            return 0;
        }
        if (!*s || (*pat != '?' && tolower((unsigned char)*pat) != tolower((unsigned char)*s)))
            return 0;
    }
    return !*s;
}

int matGlob(const char *pat, const char *s)     /* (nwin.c) */
{
    return globMatch(pat, s);
}

/* ---- the kinds' defaults ---- */

enum { K_NONE, K_SAND, K_WETSAND, K_DUNE, K_GRAVEL, K_PEBBLES, K_STONEWALL, K_FLAGSTONE, K_ROCK, K_HILL, K_PLANKS,
       K_SHINGLES, K_POSTS, K_RUST, K_ASPHALT, K_CONCRETE, K_METAL, K_TYRE, K_MUD, K_GRASS, K_HAY, K_FOLIAGE,
       K_FLAT, K_CUTOUT };

static void kindDefaults(int k, MATDEF *m)
{
    memset(m, 0, sizeof(*m));
    m->rough = 0.85f;
    m->detailScale = 8.0f;
    m->grassHeight = 0.12f;
    m->wind = 1.0f;
    switch (k) {
    case K_SAND:        /* the main beach ground: grains, ripples; ruts */
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND;
        m->normal = 0.8f, m->depth = 0.012f, m->rough = 0.92f;
        m->detailKind = MATD_SAND, m->detail = 0.9f, m->detailScale = 3.0f, m->deform = 0.013f;
        break;
    case K_WETSAND:
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND | MATF_WET;
        m->normal = 0.6f, m->depth = 0.008f, m->rough = 0.32f;
        m->detailKind = MATD_WETSAND, m->detail = 0.4f, m->detailScale = 3.0f, m->deform = 0.011f;
        break;
    case K_DUNE:
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND;
        m->normal = 0.9f, m->depth = 0.02f, m->rough = 0.95f;
        m->detailKind = MATD_SAND, m->detail = 1.0f, m->detailScale = 2.5f, m->deform = 0.018f;
        break;
    case K_GRAVEL:
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND;
        m->normal = 1.1f, m->depth = 0.015f, m->rough = 0.88f;
        m->detailKind = MATD_GRAVEL, m->detail = 1.0f, m->detailScale = 2.5f;
        break;
    case K_PEBBLES:     /* large stone chunks */
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND;
        m->normal = 1.3f, m->depth = 0.03f, m->rough = 0.85f;
        m->detailKind = MATD_GRAVEL, m->detail = 0.9f, m->detailScale = 2.0f;
        break;
    case K_STONEWALL:
        m->flags = MATF_DEPTH | MATF_PARALLAX;
        m->normal = 1.2f, m->depth = 0.02f, m->rough = 0.8f;
        m->detailKind = MATD_ROCK, m->detail = 0.5f, m->detailScale = 3.0f;
        break;
    case K_FLAGSTONE:
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND;
        m->normal = 1.1f, m->depth = 0.012f, m->rough = 0.75f;
        m->detailKind = MATD_ROCK, m->detail = 0.4f, m->detailScale = 3.0f;
        break;
    case K_ROCK:        /* cliffs: relief only, parallax swims on the big vertical faces */
        m->flags = MATF_DEPTH;
        m->normal = 0.7f, m->rough = 0.85f;
        m->detailKind = MATD_ROCK, m->detail = 0.35f, m->detailScale = 2.0f;
        break;
    case K_HILL:
        m->flags = MATF_DEPTH;
        m->normal = 0.6f, m->rough = 0.9f;
        m->detailKind = MATD_ROCK, m->detail = 0.3f, m->detailScale = 2.0f;
        break;
    case K_PLANKS:
        m->flags = MATF_DEPTH | MATF_PARALLAX;
        m->normal = 1.0f, m->depth = 0.006f, m->rough = 0.75f;
        break;
    case K_SHINGLES:
        m->flags = MATF_DEPTH | MATF_PARALLAX;
        m->normal = 1.1f, m->depth = 0.01f, m->rough = 0.8f;
        break;
    case K_POSTS:
        m->flags = MATF_DEPTH;
        m->normal = 1.0f, m->rough = 0.8f;
        break;
    case K_RUST:
        m->flags = MATF_DEPTH;
        m->normal = 0.8f, m->rough = 0.7f, m->metal = 0.5f;
        break;
    case K_ASPHALT:     /* a fine aggregate only: the painted lines stay flat */
        m->flags = MATF_DEPTH | MATF_GROUND;
        m->normal = 0.3f, m->rough = 0.8f;
        m->detailKind = MATD_ASPHALT, m->detail = 0.9f, m->detailScale = 4.0f;
        break;
    case K_CONCRETE:
        m->flags = MATF_DEPTH;
        m->normal = 0.12f, m->rough = 0.85f;    /* (its picture's spots are stains, not bumps) */
        m->detailKind = MATD_CONCRETE, m->detail = 0.4f, m->detailScale = 2.0f;
        break;
    case K_METAL:
        m->flags = MATF_DEPTH;
        m->normal = 0.5f, m->rough = 0.55f, m->metal = 0.7f;
        break;
    case K_TYRE:
        m->flags = MATF_DEPTH | MATF_TYRE;
        m->normal = 1.0f, m->rough = 0.75f;
        break;
    case K_MUD:
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND;
        m->normal = 1.1f, m->depth = 0.02f, m->rough = 0.85f;
        m->detailKind = MATD_MUD, m->detail = 0.8f, m->detailScale = 2.0f;
        m->deform = 0.024f;     /* (the user, 2026-12-28: mud takes 3D ruts, gravel does not) */
        break;
    case K_GRASS:
        m->flags = MATF_DEPTH | MATF_GROUND;
        m->normal = 0.6f, m->rough = 0.95f;
        m->grass = 40.0f, m->grassHeight = 0.14f;
        break;
    case K_HAY:
        m->flags = MATF_DEPTH | MATF_PARALLAX | MATF_GROUND | MATF_HAY;
        /* (the pictures' stalks are one or two texels wide, centimetres on the ground: a relief of them looks like
         * thick worms, so almost none; the detail layer draws thin stalks) */
        m->normal = 0.12f, m->depth = 0.003f, m->rough = 1.0f;
        m->detailKind = MATD_STRAW, m->detail = 0.9f, m->detailScale = 2.4f;
        m->deform = 0.012f;      /* (the user, 2026-12-28: straw is pressed flat along the wheels) */
        m->grass = 25.0f, m->grassHeight = 0.08f;
        break;
    case K_FOLIAGE:
        m->flags = MATF_FOLIAGE;
        m->rough = 0.7f, m->wind = 1.0f;
        break;
    case K_CUTOUT:      /* a fence / net: its mips keep their coverage (Foliage) */
        m->flags = MATF_COVERAGE;
        break;
    case K_FLAT:        /* a gloss only, no relief (car paint) */
        m->flags = 0;
        m->rough = 0.35f;
        break;
    }
}

/* ---- the curated table (material_texture_suggestions.md) ---- */

typedef struct CURATED {
    const char *pat;
    int kind;
    float grass;            /* (> 0: the grass density instead of the kind's; < 0: no grass) */
} CURATED;

static const CURATED s_curated[] = {
    /* not to get depth: first, so a broad pattern below cannot take them */
    {"sky*", K_NONE}, {"*_sky*", K_NONE}, {"*cloud*", K_NONE}, {"stars", K_NONE}, {"*flar*", K_NONE},
    {"sea", K_NONE}, {"wt_wetsand", K_NONE}, {"coast*", K_NONE}, {"stream", K_NONE}, {"icon_*", K_NONE},
    {"signs", K_NONE}, {"tablets", K_NONE}, {"text_2", K_NONE}, {"pictures_3", K_NONE},
    {"glass*", K_NONE}, {"rubbish_a", K_NONE}, {"t_halfdry_tire*", K_NONE},
    {"car_?skin*", K_FLAT}, {"*turbo_*", K_NONE}, {"dust", K_NONE}, {"particle", K_NONE},
    /* foliage (the Foliage pass) */
    {"*trellis*", K_CUTOUT}, {"met_net", K_CUTOUT}, {"wire1", K_CUTOUT}, {"*_net*", K_CUTOUT}, {"net_?", K_CUTOUT},
    {"trees_2", K_FOLIAGE}, {"flora_7", K_FOLIAGE}, {"palm2_leaf2", K_FOLIAGE}, {"list_test", K_FOLIAGE},
    /* the ground */
    {"sand_halfdry_c4", K_GRAVEL}, {"sand_halfdry", K_SAND}, {"sand_wet", K_WETSAND},
    {"rubbish_sand_wet", K_WETSAND}, {"sand_trample", K_DUNE}, {"broken_stone", K_PEBBLES},
    {"sand_gravel*", K_GRAVEL}, {"path_?", K_GRAVEL}, {"gravel_01_re", K_GRAVEL}, {"cobble*", K_ROCK},
    {"road_2", K_ASPHALT}, {"asphalt", K_ASPHALT}, {"striae", K_ASPHALT}, {"border", K_CONCRETE},
    /* grass */
    {"grass", K_GRASS}, {"mont_grass*", K_HILL, 12.0f}, {"rock_05re_grass*", K_ROCK, 6.0f}, {"seno", K_HAY},
    /* stone */
    {"concret_02", K_STONEWALL}, {"floor_2", K_FLAGSTONE}, {"stone", K_STONEWALL}, {"stones_3", K_STONEWALL},
    {"wall", K_STONEWALL}, {"rock_*", K_ROCK}, {"montains*", K_HILL}, {"trasition*", K_ROCK},
    {"transition_*", K_ROCK}, {"cave", K_ROCK}, {"mine", K_ROCK},
    {"beton*", K_CONCRETE}, {"wall_*", K_CONCRETE}, {"basa", K_CONCRETE}, {"baza", K_CONCRETE},
    {"bunker*", K_CONCRETE}, {"fence", K_CONCRETE}, {"column_beton", K_CONCRETE},
    /* wood */
    {"floor", K_PLANKS}, {"wood_0*", K_PLANKS}, {"wood_1*", K_PLANKS}, {"wood_board", K_PLANKS},
    {"roof_01*", K_SHINGLES}, {"tile", K_SHINGLES}, {"ruberoid_tile", K_SHINGLES}, {"pile*", K_POSTS}, {"column_square*", K_POSTS}, {"drova", K_POSTS},
    /* metal */
    {"rust*", K_RUST}, {"konteyner", K_METAL}, {"hangar*", K_METAL}, {"door*", K_METAL}, {"window", K_METAL},
    {"bochkaa*", K_RUST}, {"floor_met", K_METAL}, {"metal_gofr_01", K_RUST},
    {"tin", K_METAL}, {"jaluzi2", K_METAL}, {"platform_bz", K_METAL}, {"kooler", K_METAL}, {"ang_dor", K_METAL}, {"metall", K_CONCRETE},
    /* the cars' tyres */
    {"tire*", K_TYRE}, {"*tyre*", K_TYRE}, {"shina", K_TYRE}, {"whell", K_TYRE}, {"*wheel*", K_TYRE},
    {"koleso*", K_TYRE},
};

/* ---- the mods' materials.ini ---- */

typedef struct MODMAT {
    char pat[64];
    MATDEF m;
    int base;               /* (a kind= named the defaults it starts from) */
} MODMAT;

static MODMAT *s_mod;
static int s_nMod, s_capMod, s_loaded;

static const struct { const char *name; int kind; } s_kindNames[] = {
    {"none", K_NONE}, {"sand", K_SAND}, {"wetsand", K_WETSAND}, {"dunesand", K_DUNE}, {"gravel", K_GRAVEL},
    {"pebbles", K_PEBBLES}, {"stonewall", K_STONEWALL}, {"flagstone", K_FLAGSTONE}, {"rock", K_ROCK},
    {"hill", K_HILL}, {"planks", K_PLANKS}, {"shingles", K_SHINGLES}, {"posts", K_POSTS}, {"rust", K_RUST},
    {"asphalt", K_ASPHALT}, {"concrete", K_CONCRETE}, {"metal", K_METAL}, {"tyre", K_TYRE}, {"mud", K_MUD},
    {"grass", K_GRASS}, {"hay", K_HAY}, {"foliage", K_FOLIAGE}, {"flat", K_FLAT},
    {"cutout", K_CUTOUT},
};
static const char *const s_detailNames[MATD_COUNT] = {"none", "gravel", "sand", "wetsand", "asphalt", "rock", "mud", "concrete",
                                                       "straw"};

const char *matDetailName(int kind)
{
    return kind >= 0 && kind < MATD_COUNT ? s_detailNames[kind] : "?";
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void setFlag(MATDEF *m, unsigned f, int on)
{
    if (on)
        m->flags |= f;
    else
        m->flags &= ~f;
}

/* one key of a [section] */
static void modKey(MODMAT *e, const char *key, const char *val, const char *mod)
{
    float f = (float)atof(val);
    int on = atoi(val) != 0 || !_stricmp(val, "yes") || !_stricmp(val, "on") || !_stricmp(val, "true");
    MATDEF *m = &e->m;
    size_t i;
    if (!_stricmp(key, "kind")) {
        for (i = 0; i < sizeof(s_kindNames) / sizeof(s_kindNames[0]); i++)
            if (!_stricmp(val, s_kindNames[i].name)) {
                kindDefaults(s_kindNames[i].kind, m);
                return;
            }
        logMsg("materials: %s: [%s] kind=%s is not a kind", mod, e->pat, val);
    } else if (!_stricmp(key, "none"))
        m->flags = on ? m->flags & (unsigned)(MATF_LAMP | MATF_LAMPDARK | MATF_LAMPNIGHT) : m->flags | MATF_DEPTH;
    else if (!_stricmp(key, "normal"))
        m->normal = clampf(f, 0.0f, 4.0f), m->flags |= MATF_DEPTH;
    else if (!_stricmp(key, "depth"))
        m->depth = clampf(f, 0.0f, 0.1f), m->flags |= MATF_DEPTH;
    else if (!_stricmp(key, "parallax"))
        setFlag(m, MATF_PARALLAX, on);
    else if (!_stricmp(key, "roughness"))
        m->rough = clampf(f, 0.02f, 1.0f);
    else if (!_stricmp(key, "metalness"))
        m->metal = clampf(f, 0.0f, 1.0f);
    else if (!_stricmp(key, "wet"))
        setFlag(m, MATF_WET, on);
    else if (!_stricmp(key, "ground"))
        setFlag(m, MATF_GROUND, on);
    else if (!_stricmp(key, "tyre"))
        setFlag(m, MATF_TYRE, on);
    else if (!_stricmp(key, "heightInvert"))
        setFlag(m, MATF_INVHEIGHT, on);
    else if (!_stricmp(key, "foliage"))
        setFlag(m, MATF_FOLIAGE, on);
    else if (ngridKey(mod, e->pat, key, val))       /* (DepthGrids: lattices, wire, grates, ngrid.c) */
        ;
    else if (nwinKey(mod, e->pat, key, val))        /* (LampLights: the windows of a house, nwin.c) */
        ;
    else if (nfurKey(mod, e->pat, key, val))        /* (Fur3D: the hair, nfur.c) */
        ;
    else if (nsssKey(mod, e->pat, key, val))        /* (Subsurface: the scatter keys, nsss.c) */
        ;
    else if (ndirtKey(mod, e->pat, key, val))       /* (DepthDirt: the glass of a car's skin, ndirt.c) */
        ;
    else if (!_stricmp(key, "lamp"))
        setFlag(m, MATF_LAMP, on);
    else if (!_stricmp(key, "lampLight"))
        setFlag(m, MATF_LAMPDARK, !on);
    else if (!_stricmp(key, "lampDay"))
        setFlag(m, MATF_LAMPNIGHT, !on);
    else if (!_stricmp(key, "lampGlass")) {
        if (sscanf(val, "%f %f %f %f", &m->lampGlass[0], &m->lampGlass[1], &m->lampGlass[2], &m->lampGlass[3]) != 4) {
            logMsg("materials: %s: [%s] lampGlass=%s: four numbers 0 .. 1 (u0 v0 u1 v1)", mod, e->pat, val);
            memset(m->lampGlass, 0, sizeof(m->lampGlass));
        }
    } else if (!_stricmp(key, "lampGlow"))
        m->lampDim = 1.0f - clampf(f, 0.0f, 1.0f);
    else if (!_stricmp(key, "lampRange"))
        m->lampRange = clampf(f, 0.0f, 40.0f);
    else if (!_stricmp(key, "lampColour") || !_stricmp(key, "lampColor")) {
        if (!_stricmp(val, "texture"))
            m->lampCol[0] = -1.0f;
        else if (sscanf(val, "%f %f %f", &m->lampCol[0], &m->lampCol[1], &m->lampCol[2]) != 3)
            logMsg("materials: %s: [%s] lampColour=%s: three numbers 0 .. 1 or texture", mod, e->pat, val);
        else
            for (i = 0; i < 3; i++)
                m->lampCol[i] = clampf(m->lampCol[i], 0.0f, 2.0f);
    }
    else if (!_stricmp(key, "wind"))
        m->wind = clampf(f, 0.0f, 4.0f);
    else if (!_stricmp(key, "detail")) {
        for (i = 0; i < MATD_COUNT; i++)
            if (!_stricmp(val, s_detailNames[i])) {
                m->detailKind = (int)i;
                if (m->detail <= 0.0f && i)
                    m->detail = 0.6f;
                return;
            }
        logMsg("materials: %s: [%s] detail=%s is not a detail kind", mod, e->pat, val);
    } else if (!_stricmp(key, "detailStrength"))
        m->detail = clampf(f, 0.0f, 1.0f);
    else if (!_stricmp(key, "detailScale"))
        m->detailScale = clampf(f, 0.25f, 64.0f);
    else if (!_stricmp(key, "deform"))
        m->deform = clampf(f, 0.0f, 0.08f);
    else if (!_stricmp(key, "grass"))
        m->grass = clampf(f, 0.0f, 200.0f);
    else if (!_stricmp(key, "grassHeight"))
        m->grassHeight = clampf(f, 0.02f, 1.0f);
    else
        logMsg("materials: %s: [%s] unknown key %s", mod, e->pat, key);
}

/* a mod's file: [glob] sections, key = value lines, ';' / '#' comments */
static void modParse(const char *text, const char *mod)
{
    MODMAT *cur = NULL;
    const char *p = text;
    int n = 0;
    while (*p) {
        char line[256], *s, *e;
        size_t k = 0;
        while (*p && *p != '\n' && k < sizeof(line) - 1)
            line[k++] = *p++;
        while (*p && *p != '\n')
            p++;
        if (*p)
            p++;
        line[k] = 0;
        for (s = line; *s == ' ' || *s == '\t' || *s == '\r'; s++)
            ;
        e = s + strlen(s);
        while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
            *--e = 0;
        if (!*s || *s == ';' || *s == '#')
            continue;
        if (*s == '[') {
            char *close = strchr(s, ']');
            if (!close)
                continue;
            *close = 0;
            if (s_nMod == s_capMod) {
                int cap = s_capMod ? s_capMod * 2 : 32;
                MODMAT *q = (MODMAT *)realloc(s_mod, (size_t)cap * sizeof(MODMAT));
                if (!q)
                    return;
                s_mod = q;
                s_capMod = cap;
            }
            cur = &s_mod[s_nMod++];
            memset(cur, 0, sizeof(*cur));
            lstrcpynA(cur->pat, s + 1, sizeof(cur->pat));
            kindDefaults(K_NONE, &cur->m);
            cur->m.flags = MATF_DEPTH | MATF_MOD;
            cur->m.normal = 1.0f;
            n++;
            continue;
        }
        if (cur) {
            char *eq = strchr(s, '='), *v;
            if (!eq)
                continue;
            *eq = 0;
            for (v = eq + 1; *v == ' ' || *v == '\t'; v++)
                ;
            for (e = eq; e > s && (e[-1] == ' ' || e[-1] == '\t'); e--)
                e[-1] = 0;
            modKey(cur, s, v, mod);
            cur->m.flags |= MATF_MOD;
        }
    }
    logMsg("materials: %s: materials.ini, %i section(s)", mod, n);
}

static void modLoad(void)
{
    int i, n;
    s_loaded = 1;
    s_nMod = 0;
    nwinReset();
    ngridReset();
    nsssKeysReset();
    nfurKeysReset();
    ndirtKeysReset();
    n = modsOn() ? modsOwnCount() : 0;
    for (i = n - 1; i >= 0; i--) {          /* the highest priority first: its sections are found first */
        char name[260], path[260];
        int zip;
        unsigned size;
        char *text = (char *)modsOwnRead(i, "materials.ini", &size);
        if (!text)
            continue;
        if (!modsOwnInfo(i, name, sizeof(name), &zip, path, sizeof(path)))
            lstrcpyA(name, "?");
        modParse(text, name);
        memFree(text);
    }
}

static int s_mfN;                    /* (matFind's kept answers; 0: none) */

void matReload(void)
{
    s_loaded = 0;
    s_mfN = 0;
}

/* ---- the lookup ---- */

/* the answers kept by name (2026-12-29: a level's walks ask for the same few hundred names for every face, and each
 * question went through all the patterns). The main thread only. */
#define MF_SLOTS 2048
typedef struct MFENT {
    char name[0x40];
    unsigned surface;
    int used, res, wrote;           /* wrote: the material was filled in (also with the answer 0) */
    MATDEF md;
} MFENT;
static MFENT *s_mf;

static int matFindNew(const char *name, unsigned surface, MATDEF *out);

int matFind(const char *name, unsigned surface, MATDEF *out)
{
    unsigned h = surface * 2654435761u;
    const char *p;
    MFENT *e;
    MATDEF md;
    if (!name || !name[0])
        return 0;
    if (!s_loaded)
        modLoad();
    if (strlen(name) >= sizeof(e->name) || (!s_mf && !(s_mf = (MFENT *)memCalloc(MF_SLOTS, sizeof(MFENT)))))
        return matFindNew(name, surface, out);
    if (!s_mfN || s_mfN > MF_SLOTS / 2) {       /* (matReload sets it to 0) */
        memset(s_mf, 0, MF_SLOTS * sizeof(MFENT));
        s_mfN = 1;
    }
    for (p = name; *p; p++)
        h = (h ^ (unsigned char)*p) * 16777619u;
    for (h &= MF_SLOTS - 1; (e = &s_mf[h])->used; h = (h + 1) & (MF_SLOTS - 1))
        if (e->surface == surface && !strcmp(e->name, name)) {
            if (e->wrote)
                *out = e->md;
            return e->res;
        }
    memset(&md, 0, sizeof(md));
    md.flags = 0xffffffffu;         /* (no material has it: left alone by an answer without one) */
    e->res = matFindNew(name, surface, &md);
    e->wrote = md.flags != 0xffffffffu;
    e->md = md;
    e->surface = surface;
    e->used = 1;
    strcpy(e->name, name);
    s_mfN++;
    if (e->wrote)
        *out = md;
    return e->res;
}

static int matFindNew(const char *name, unsigned surface, MATDEF *out)
{
    size_t i;
    int k;
    if (!name || !name[0])
        return 0;
    if (!s_loaded)
        modLoad();
    for (k = 0; k < s_nMod; k++)
        if (globMatch(s_mod[k].pat, name)) {
            *out = s_mod[k].m;
            return (out->flags & (MATF_DEPTH | MATF_FOLIAGE | MATF_COVERAGE | MATF_LAMP)) || out->grass > 0.0f ||
                   out->deform > 0.0f;
        }
    for (i = 0; i < sizeof(s_curated) / sizeof(s_curated[0]); i++)
        if (globMatch(s_curated[i].pat, name)) {
            kindDefaults(s_curated[i].kind, out);
            if (s_curated[i].grass > 0.0f)
                out->grass = s_curated[i].grass;
            out->flags |= MATF_CURATED;
            return (out->flags & (MATF_DEPTH | MATF_FOLIAGE | MATF_COVERAGE)) || out->grass > 0.0f;
        }
    /* the fallback: only the kinds of ground the physics knows, and gently (no parallax, no ruts) */
    k = K_NONE;
    if (surface & 0x1)
        k = K_WETSAND;
    else if (surface & 0x6)
        k = K_SAND;
    else if (surface & 0x20)
        k = K_GRAVEL;
    else if (surface & 0x180)
        k = K_CONCRETE;
    else if (surface & 0x8)
        k = K_POSTS;
    if (k == K_NONE)
        return 0;
    kindDefaults(k, out);
    out->flags = (out->flags & ~(unsigned)MATF_PARALLAX) | MATF_FALLBACK;
    out->normal *= 0.6f;
    out->depth = 0.0f;
    out->deform = 0.0f;
    out->detail *= 0.6f;
    return 1;
}

int matOfTexture(const TEXTURE *t, MATDEF *out)
{
    if (!t)
        return 0;
    return matFind(t->name, t->surface, out);
}

/* ([Surfaces] DepthTracks) as matOfFace, but of a two-layer ground's textures the one that takes ruts: the shader shows
 * them by that layer's weight, so a print does not end where the sand only lies on top */
int matOfFaceRuts(const struct R3DOBJ *o, int face, MATDEF *out)
{
    const R3DFACE *f;
    int l;
    if (!o || !o->faces || face < 0 || face >= o->nFaces)
        return 0;
    f = &o->faces[face];
    for (l = 0; f->tex && l < f->nLayers; l++) {
        const TEXTURE *t = f->tex[l];
        if (t && !(t->state & 0x10) && matOfTexture(t, out) && out->deform > 0.0f)
            return 1;
    }
    return 0;
}

int matOfFace(const struct R3DOBJ *o, int face, MATDEF *out)
{
    const R3DFACE *f;
    int l;
    if (!o || !o->faces || face < 0 || face >= o->nFaces)
        return 0;
    f = &o->faces[face];
    for (l = 0; f->tex && l < f->nLayers; l++) {
        const TEXTURE *t = f->tex[l];
        if (t && !(t->state & 0x10))
            return matOfTexture(t, out);
    }
    return 0;
}

/* (DepthTracks, not in the original) the straw of a level that is laid as a thin mesh over another ground (ps2_yellow's
 * hay over its grass): its triangles, listed at the race's start (cartrace.c traceInit). A wheel's hit names the ground
 * below, so the track asks here too. */
typedef struct STRAWTRI {
    float v[3][3];
    const TEXTURE *t;
} STRAWTRI;
static STRAWTRI *s_straw;
static int s_nStraw, s_capStraw;

void matStrawScan(void)
{
    int m, i, j, k;
    MATDEF md;
    s_nStraw = 0;
    if (!g_scene || !g_scene->meshes)
        return;
    for (m = 0; m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (!o || !o->faces || !o->verts || o->inst)
            continue;
        for (i = 0; i < o->nFaces; i++) {
            const R3DFACE *f = &o->faces[i];
            const TEXTURE *t = NULL;
            for (k = 0; f->tex && k < f->nLayers && !t; k++)
                if (f->tex[k] && !(f->tex[k]->state & 0x10))
                    t = f->tex[k];
            if (!t || !matOfTexture(t, &md) || !(md.flags & MATF_HAY) || md.deform <= 0.0f)
                continue;
            for (j = 1; j + 1 < f->n; j++) {
                if (s_nStraw == s_capStraw) {
                    int cap = s_capStraw ? s_capStraw * 2 : 256;
                    STRAWTRI *p = (STRAWTRI *)memAlloc((size_t)cap * sizeof(*p));
                    if (!p)
                        return;
                    if (s_straw)
                        memcpy(p, s_straw, (size_t)s_nStraw * sizeof(*p));
                    if (s_straw)
                        memFree(s_straw);
                    s_straw = p, s_capStraw = cap;
                }
                memcpy(s_straw[s_nStraw].v[0], o->verts[f->idx[0]], 12);
                memcpy(s_straw[s_nStraw].v[1], o->verts[f->idx[j]], 12);
                memcpy(s_straw[s_nStraw].v[2], o->verts[f->idx[j + 1]], 12);
                s_straw[s_nStraw++].t = t;
            }
        }
    }
    logLevel(5, "DepthTracks: %i triangles of straw\n", s_nStraw);
}

int matStrawOver(const float *p, MATDEF *out)
{
    int i;
    for (i = 0; i < s_nStraw; i++) {
        const float *a = s_straw[i].v[0], *b = s_straw[i].v[1], *c = s_straw[i].v[2];
        float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]), u, v;
        if (fabsf(d) < 1e-9f)
            continue;
        u = ((b[2] - c[2]) * (p[0] - c[0]) + (c[0] - b[0]) * (p[2] - c[2])) / d;
        v = ((c[2] - a[2]) * (p[0] - c[0]) + (a[0] - c[0]) * (p[2] - c[2])) / d;
        if (u < 0.0f || v < 0.0f || u + v > 1.0f || fabsf(u * a[1] + v * b[1] + (1.0f - u - v) * c[1] - p[1]) > 0.06f)
            continue;
        return matOfTexture(s_straw[i].t, out);
    }
    return 0;
}

/* test aid RCCARSRE_MATSCAN=<texture glob>: at the race's start the level's level ground with that texture, in 3 m
 * cells, the largest first, into the log (where to drive for a picture of a surface) */
void matScanLevel(void)
{
    static struct { int x, z; float area, y; } cell[4096];
    char pat[64];
    int m, i, j, k, n = 0;
    if (!platGetEnv("RCCARSRE_MATSCAN", pat, sizeof(pat)) || !g_scene || !g_scene->meshes)
        return;
    for (m = 0; m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (!o || !o->faces || !o->verts || (o->flags & 6))
            continue;
        for (i = 0; i < o->nFaces; i++) {
            const R3DFACE *f = &o->faces[i];
            const TEXTURE *t = NULL;
            for (k = 0; f->tex && k < f->nLayers && !t; k++)
                if (f->tex[k] && !(f->tex[k]->state & 0x10))
                    t = f->tex[k];
            if (!t || !globMatch(pat, t->name))
                continue;
            for (j = 1; j + 1 < f->n; j++) {
                const float *a = o->verts[f->idx[0]], *b = o->verts[f->idx[j]], *c = o->verts[f->idx[j + 1]];
                float u[3], v[3], nx, ny, nz, l, cx, cy, cz;
                for (k = 0; k < 3; k++)
                    u[k] = b[k] - a[k], v[k] = c[k] - a[k];
                nx = u[1] * v[2] - u[2] * v[1], ny = u[2] * v[0] - u[0] * v[2], nz = u[0] * v[1] - u[1] * v[0];
                l = sqrtf(nx * nx + ny * ny + nz * nz);
                if (l < 1e-6f || fabsf(ny) < 0.95f * l)
                    continue;
                cx = (a[0] + b[0] + c[0]) / 3.0f, cy = (a[1] + b[1] + c[1]) / 3.0f, cz = (a[2] + b[2] + c[2]) / 3.0f;
                for (k = 0; k < n; k++)
                    if (cell[k].x == (int)floorf(cx / 3.0f) && cell[k].z == (int)floorf(cz / 3.0f))
                        break;
                if (k == n) {
                    if (n == 4096)
                        continue;
                    n++;
                    cell[k].x = (int)floorf(cx / 3.0f), cell[k].z = (int)floorf(cz / 3.0f), cell[k].area = 0.0f;
                }
                cell[k].area += 0.5f * l;
                cell[k].y = cy;
            }
        }
    }
    for (i = 0; i < 12 && i < n; i++) {
        int best = i;
        for (k = i + 1; k < n; k++)
            if (cell[k].area > cell[best].area)
                best = k;
        k = best;
        logMsg("matscan: %s at %.1f %.2f %.1f (%.1f m2)", pat, (cell[k].x + 0.5f) * 3.0f, cell[k].y,
               (cell[k].z + 0.5f) * 3.0f, cell[k].area);
        cell[k] = cell[i];
    }
}

/* the share of texels with alpha above 127 after the alpha is scaled by k */
static float coverage(const unsigned char *p, size_t n, float k)
{
    size_t i, c = 0;
    for (i = 0; i < n; i++)
        c += p[i * 4 + 3] * k > 127.5f;
    return n ? (float)c / (float)n : 0.0f;
}

void matCoverageMips(unsigned char *const *levels, int width, int height, int mips)
{
    int i;
    float c0;
    if (!levels || !levels[0] || mips < 2)
        return;
    c0 = coverage(levels[0], (size_t)width * height, 1.0f);
    for (i = 1; i < mips && levels[i]; i++) {
        int w = width >> i, h = height >> i, it;
        size_t n, k;
        float lo = 0.5f, hi = 8.0f, s;
        w = w < 1 ? 1 : w;
        h = h < 1 ? 1 : h;
        n = (size_t)w * h;
        if (coverage(levels[i], n, 1.0f) >= c0)
            continue;
        for (it = 0; it < 12; it++) {       /* (the coverage grows with the scale: a bisection) */
            s = 0.5f * (lo + hi);
            if (coverage(levels[i], n, s) < c0)
                lo = s;
            else
                hi = s;
        }
        for (k = 0; k < n; k++) {
            float a = levels[i][k * 4 + 3] * hi;
            levels[i][k * 4 + 3] = (unsigned char)(a > 255.0f ? 255.0f : a + 0.5f);
        }
    }
}

#else
typedef int material_c_unused;      /* (the Vulkan build: nothing here) */
#endif
