/* The dirt on a player's car (config Video / Video_DirtCarEff; research\reimpl\car_effects.md section 6). The
 * dirt level (the effects' record + 0x10, 0 .. 3000; raised by the dust, washed off by water: cardust.c) picks
 * two neighbours of the model's dirt textures and a blend between them (0x531d90 -> 0x507f30); at the end of the
 * car's draw (0x507640 -> 0x508060) the body object is drawn once more with the driver's draw procedure replaced
 * (0x456e50) by 0x5081a0, which calls the driver's 0x4670e0 (drv3d.c drvObjDrawDirt): the two dirt textures
 * blended by the texture factor, alpha-blended over the faces whose texture is the car's skin (car_askin.., then
 * car_bskin.. with the B pair). Ported from the disassembly (0x531500, 0x531d90, 0x507f30, 0x508060, 0x5081a0,
 * 0x4670e0, 0x532600).
 *
 * The textures (0x531500, table 0x165cac8 + model x 0x54 = {count, A[10], B[10]}): entry 0 is `car_dirted_hw0`
 * (loaded at once, without its "manual" flag), entry k >= 1 `dirt_car1_<k>` (model 0, no B), `dirt_car2_<k>a` /
 * `<k>b`, `dirt_car3_<k>a` / `<k>b`; the chain ends at the first missing A name. Shipped: k = 1, 2, so count 3.
 *
 * Interim:
 *  - the config switch Video / Video_DirtCarEff counts as on when the variable is missing (the original needs it
 *    present and not 0 in 0x531d90 and 0x508060; the rebuild's config store has no registered defaults);
 *  - the console commands dt0 .. dt5 / dtx (registered by 0x531500 in -dev mode, 0x47a660) are not registered:
 *    the rebuild has no console; their handler 0x532600 is carDirtForce;
 *  - the software path (0x57207c == 0: texture `lmBLEND`, 0x46c2a0) is dead code in the original (0x57207c is the
 *    constant 1) and left out, with the write of that texture into the body's first texture (+ 0x9c);
 *  - "a player's car" is the rebuild's racers'. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "tex.h"
#include "rend.h"
#include "drv.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "carphys.h"
#include "carsetup.h"
#include "carsfx.h"
#ifdef RC_NATIVE_RENDER
#include "nsnow.h"
#include "modern.h"
#endif

typedef struct DIRTTAB {            /* 0x54 bytes, 0x165cac8 + model x 0x54 */
    int count;                      /* +0x00 */
    TEXTURE *a[10];                 /* +0x04 */
    TEXTURE *b[10];                 /* +0x2c */
} DIRTTAB;

static DIRTTAB s_tab[3];            /* 0x165cac8 */
static int s_forced;                /* 0x165cbc4 a console command forces the index */
static int s_forcedIdx;             /* 0x165cbc8 */
static const char *const s_fmt[3][2] = {    /* 0x576614 */
    {"dirt_car1_%d", NULL},
    {"dirt_car2_%da", "dirt_car2_%db"},
    {"dirt_car3_%da", "dirt_car3_%db"},
};
static int s_loggedPass, s_loggedLevel = -1;

/* @ 0x531500 (the textures' part; its end, the cars' light settings 0x532510, is carLmLoadSettings)  0 when a
 * model has no dirt_car<n>_1 at all: the models after it are left without textures */
int carDirtInitAll(void)
{
    char name[0x80];
    const char *force = getenv("RCCARSRE_DIRT");
    int model;
    memset(s_tab, 0, sizeof(s_tab));
    if (force && ((force[0] >= '0' && force[0] <= '5') || force[0] == 'x')) {
        /* rebuild only, a test aid in place of the console: RCCARSRE_DIRT=<0 .. 5> is the command dt<n> */
        char cmd[4] = {'d', 't', 0, 0};
        cmd[2] = force[0];
        carDirtForce(cmd);
        logLevel(5, "DIRT: RCCARSRE_DIRT: the console command %s\n", cmd);
    }
    for (model = 0; model < 3; model++) {
        DIRTTAB *t = &s_tab[model];
        logLevel(9, "carSFXInitAll: Process model #%d\n", model);
        t->count = 0;
        sprintf(name, s_fmt[model][0], 1);
        if (!texFind(name)) {
            logLevel(5, "carSFXInitAll: WARNING: missing dirt texture for model 'Car%d'\n", model + 1);
            return 0;
        }
        logLevel(9, "carSFXInitAll: load all dirted textures\n");
        for (;;) {
            TEXTURE *a, *b = NULL;
            if (t->count == 0)
                strcpy(name, "car_dirted_hw0");
            else
                sprintf(name, s_fmt[model][0], t->count);
            a = texFind(name);
            if (!a) {
                logLevel(5, "carSFXInitAll: WARNING: model Car%d has %d dirted textures\n", model + 1, t->count);
                break;
            }
            if (s_fmt[model][1]) {
                if (t->count == 0)
                    strcpy(name, "car_dirted_hw0");
                else
                    sprintf(name, s_fmt[model][1], t->count);
                b = texFind(name);
                if (!b)
                    logLevel(5, "carSFXInitAll: WARNING: model Car%d has no _B texture for appropriate _A "
                             "textures\n", model + 1);
            }
            if (t->count == 0) {
                logLevel(9, "carSFXInitAll: txmLoadTexture to default HW dirt texture\n");
                a->flags &= ~(unsigned)TEXF_MANUAL;
                if (!texLoad(a, NULL)) {
                    logErr("carSFXInitAll: ERROR: Can't load always downlodable dirted texture %s", name);
                    t->count = 0;
                    break;
                }
            }
            if (t->count == 10) {
                logErr("carSFXInitAll: ERROR: too many dirted textures are found");
                break;
            }
            t->a[t->count] = a;
            t->b[t->count] = b;
            t->count++;
        }
    }
    return 1;
}

/* @ 0x532600  the console commands "dt0" .. "dt5" force the texture index, "dtx" ends that */
void carDirtForce(const char *cmd)
{
    if (cmd[2] == 'x') {
        s_forced = 0;
        s_forcedIdx = 0;
        return;
    }
    s_forced = 1;
    s_forcedIdx = cmd[2] - '0';
}

typedef struct NAMEFIND {
    const char *name;
    R3DOBJ *found;
} NAMEFIND;

static int findName(R3DOBJ *o, void *param)     /* 0x451460 */
{
    NAMEFIND *f = (NAMEFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findName, param);
}

static R3DOBJ *findObj(R3DOBJ *root, const char *name)     /* 0x4513e0 */
{
    NAMEFIND f;
    f.name = name;
    f.found = NULL;
    if (root)
        findName(root, &f);
    return f.found;
}

/* what the dirt pass reads of the car's data: the body objects (0x5072a0: car data + 0x5d08 = ENVIR_CAR_BODY_body,
 * else ENVIR_CAR_BODY, of the main model; + 0x5d0c + lod * 4 the same of each LOD model) and the paint's skins
 * (0x50c100: + 0x5cc8 / + 0x5cd4, the same for every model) */
/* Modern (2026-12-06, a player via the user: "car body doesn't get dirty" - on the PS2 cars the PC model's dirt
 * textures, made for the PC skin's UV layout, came out as a pale wash; the user: fix only the PS2 cars): an added
 * car whose model has dirt textures of its own in a mod, <model>_dirt1, <model>_dirt2 .. (up to 3, e.g. the
 * extension's ps2half1_dirt1.png, research\ps2\build_ps2_dirt.py: its own skin's UV layout), gets them in place of
 * its PC model's dirt_car<n>_<k> (after the clean car_dirted_hw0, without the B pair). The PC cars have none. */
/* (modern) the skin the dirt goes over on an added car: the PC model's car_askin<car><paint> while the body's faces
 * still carry it, else the texture most of the body's faces carry (an added car's own skin, put there by
 * modcars.c in place of the PC one, e.g. ps2half1_sk1; the pass draws only over the faces of that texture) */
static TEXTURE *bodySkin(const R3DOBJ *body, TEXTURE *pc)
{
    TEXTURE *seen[16];
    int count[16], n = 0, i, j, best = -1;
    for (i = 0; i < body->nFaces; i++) {
        TEXTURE *t;
        if (body->faces[i].nLayers < 1 || !body->faces[i].tex || !(t = body->faces[i].tex[0]))
            continue;
        if (t == pc)
            return pc;
        for (j = 0; j < n && seen[j] != t; j++)
            ;
        if (j == n) {
            if (n == 16)
                continue;
            seen[n] = t, count[n++] = 0;
        }
        count[j]++;
    }
    for (j = 0; j < n; j++)
        if (best < 0 || count[j] > count[best])
            best = j;
    return best >= 0 ? seen[best] : pc;
}

static void ownDirt(CARPHYS *c, CARDIRT *d)
{
    char name[0x80];
    int k;
    d->ownCount = 0;
    if (!c->inst || !c->inst->name[0] || c->model < 0 || c->model > 2 || s_tab[c->model].count < 1)
        return;
    d->own[0] = s_tab[c->model].a[0];
    for (k = 1; k < 4; k++) {
        TEXTURE *t;
        _snprintf(name, sizeof(name), "%s_dirt%d", c->inst->name, k);
        name[sizeof(name) - 1] = 0;
        if (!(t = texFind(name)) && !(texFindFile(name, NULL) && (t = texCreate(name, 0, TEXF_FIND)) != NULL))
            break;
        if (!(t->state & TEXS_UPLOADED)) {  /* (as the clean one above: loaded now, not on demand) */
            t->flags &= ~(unsigned)TEXF_MANUAL;
            if (!texLoad(t, NULL))
                break;
        }
        d->own[k] = t;
        logLevel(6, "DIRT: %s: %dx%d, flags 0x%x, state 0x%x, picture %s\n", t->name, t->width, t->height, t->flags,
                 t->state, t->pic ? "yes" : "no");
    }
    if (k >= 3)                         /* (at least two levels: the blend needs a pair above the clean one) */
        d->ownCount = k;
    logLevel(5, "DIRT: %s: %s\n", c->inst->name, d->ownCount ? "its own dirt textures" : "the PC model's dirt");
}

void carDirtSetup(CARPHYS *c, int paint, R3DOBJ *const *lodRoots)
{
    CARDIRT *d;
    int i;
    if (!c->sfx || !c->inst)
        return;
    d = &c->sfx->dirtPass;
    d->body = findObj(c->inst->root, "ENVIR_CAR_BODY_body");
    if (!d->body)
        d->body = findObj(c->inst->root, "ENVIR_CAR_BODY");
    for (i = 0; i < 3; i++) {
        d->lodBody[i] = lodRoots ? findObj(lodRoots[i], "ENVIR_CAR_BODY_body") : NULL;
        if (!d->lodBody[i] && lodRoots)
            d->lodBody[i] = findObj(lodRoots[i], "ENVIR_CAR_BODY");
    }
    carSetupSkins(c->model, paint, &d->baseA, &d->baseB);
    ownDirt(c, d);
}

#ifdef RC_NATIVE_RENDER
/* (native renderer [Surfaces] DepthDirt, not in the original: ndirt.c) the dirt level 0 .. 3000 as the pass would show it (a console
 * command's index counts) */
float carDirtLevel(const CARPHYS *c)
{
    int n = c->model >= 0 && c->model < 3 ? s_tab[c->model].count : 0;
    if (s_forced && n > 1)
        return 3000.0f * (float)(s_forcedIdx < n - 1 ? s_forcedIdx : n - 1) / (float)(n - 1);
    return c->sfx ? c->sfx->dirt : 0.0f;
}

/* ... the car's two skins and the dirtiest picture for each (NULL: none; loaded now, not on demand) */
void carDirtSkins(CARPHYS *c, TEXTURE **skin, TEXTURE **art)
{
    const CARDIRT *d = &c->sfx->dirtPass;
    const DIRTTAB *t = c->model >= 0 && c->model < 3 ? &s_tab[c->model] : NULL;
    int k;
    skin[0] = d->body ? bodySkin(d->body, d->baseA) : d->baseA;
    skin[1] = d->baseB;
    art[0] = d->ownCount ? d->own[d->ownCount - 1] : t && t->count > 1 && skin[0] == d->baseA ? t->a[t->count - 1] : NULL;
    art[1] = !d->ownCount && t && t->count > 1 ? t->b[t->count - 1] : NULL;
    for (k = 0; k < 2; k++)
        if (art[k] && !(art[k]->state & TEXS_UPLOADED)) {
            art[k]->flags &= ~(unsigned)TEXF_MANUAL;
            if (!texLoad(art[k], NULL))
                art[k] = NULL;
        }
}
#endif

/* @ 0x507f30  the pass's textures and factor into the car's data, when all three A textures exist and something
 * changed (then + 0x5cc0 = 1) */
static void dirtStore(CARDIRT *d, TEXTURE *baseA, TEXTURE *a0, TEXTURE *a1, TEXTURE *baseB, TEXTURE *b0,
                      TEXTURE *b1, float blend)
{
    float f;
    if (!baseA || !a0 || !a1)
        return;
    f = dirtFactor(blend);
    if (f == d->factor && d->a0 == a0 && d->a1 == a1 && d->b0 == b0 && d->b1 == b1 && d->baseA == baseA &&
        d->baseB == baseB)
        return;
    d->factor = f;
    d->baseA = baseA;
    d->a0 = a0;
    d->a1 = a1;
    d->baseB = baseB;
    d->b0 = b0;
    d->b1 = b1;
    d->changed = 1;
}

/* @ 0x531d90  a player's car, once a frame (0x531b90): the dirt level's two textures and their blend */
void carDirtUpdate(CARPHYS *c, int player)
{
    const DIRTTAB *t;
    CARDIRT *d;
    float blend;
    int v, idx;
    if (!player || !c->sfx)
        return;
    if (cfgGetInt("Video", "Video_DirtCarEff", &v) && !v)
        return;
    if (c->model < 0 || c->model > 2)       /* (rebuild only: the table's bounds) */
        return;
    t = &s_tab[c->model];
    if (t->count < 1)
        return;
    d = &c->sfx->dirtPass;
    if (d->ownCount) {                      /* (modern: an added car's own dirt textures, ownDirt) */
        idx = dirtIndex(c->sfx->dirt, d->ownCount, s_forced, s_forcedIdx, &blend);
        if (idx < 0 || idx + 1 >= d->ownCount)
            return;
        dirtStore(d, d->body ? bodySkin(d->body, d->baseA) : d->baseA, d->own[idx], d->own[idx + 1], d->baseB,
                  NULL, NULL, blend);
    } else {
        idx = dirtIndex(c->sfx->dirt, t->count, s_forced, s_forcedIdx, &blend);
        if (idx < 0 || idx > 8)             /* (rebuild only: a forced index with one texture gives -1) */
            return;
        dirtStore(d, d->baseA, t->a[idx], t->a[idx + 1], d->baseB, t->b[idx], t->b[idx + 1], blend);
    }
    v = (int)(c->sfx->dirt / 500.0f);       /* rebuild only: the log, one line per 500 of the level */
    if (v != s_loggedLevel) {
        s_loggedLevel = v;
        logLevel(5, "DIRT: level %.0f of 3000: textures %i -> %i of %i, blend %.2f (factor %.0f)\n", c->sfx->dirt,
                 idx, idx + 1, t->count, blend, d->factor);
    }
}

static CARDIRT *s_passDirt;         /* (the original's callback finds the car through the object's instance, obj
                                     * + 0x208 -> + 0xe8; here the pass keeps its record) */

/* @ 0x5081a0  the draw procedure of the dirt pass: the A pair over the faces of the car_askin skin, then, when
 * the car has B textures, the B pair over those of car_bskin */
static int dirtObjDraw(R3DOBJ *o, int cull, int first, int count)
{
    CARDIRT *d = s_passDirt;
    (void)cull, (void)first, (void)count;
#ifdef RC_NATIVE_RENDER                 /* (native renderer, not in the original: while it snows the car takes snow, not sand) */
    if (nsnowTex(d->a0, 1) != d->a0) {
        if (g_modern.snow3d)            /* (its own thin dust, low on the sides: nsnowcar.h) */
            return 0;
        if (drvObjDrawDirt(o, d->baseA, nsnowTex(d->a0, 1), nsnowTex(d->a1, 1), d->factor) == 0 && d->b0)
            drvObjDrawDirt(o, d->baseB, nsnowTex(d->b0, 1), nsnowTex(d->b1, 1), d->factor);
        return 0;
    }
#endif
    if (drvObjDrawDirt(o, d->baseA, d->a0, d->a1, d->factor) == 0 && d->b0)
        drvObjDrawDirt(o, d->baseB, d->b0, d->b1, d->factor);
    return 0;
}

/* @ 0x508060  the dirt pass of a car in a view, at the very end of the car's draw (0x507640): only for an
 * instance drawn in this view (flag 0x8000000) with both A textures and its body object; the renderer's driver
 * table is saved (0x456be0), its object draw replaced (0x456e50), the body drawn by itself (0x4575b0) and the
 * table restored (0x456cf0). 1 when the pass ran. The flag tested is the main instance's (0x5080bb: obj + 4), which
 * only the main model's draw sets, so a view that draws a LOD model gets no dirt; the LOD's body (lod >= 0, car
 * data + 0x5d0c[lod]) is chosen after that test as the original does. */
int carDirtDraw(R3D_CAMERA *view, CARPHYS *c, int lod)
{
    RENDDRIVER saved;
    CARDIRT *d;
    R3DOBJ *body;
    int v, cull = 0;
    (void)view;
    if (cfgGetInt("Video", "Video_DirtCarEff", &v) && !v)
        return 0;
    if (!c->sfx || !c->inst || !(c->inst->flags & 0x8000000))
        return 0;
    d = &c->sfx->dirtPass;         /* (0x5080d8: the software path's refresh of + 0x5cc0 is dead) */
    if (!d->a0 || !d->a1)
        return 0;
    body = lod < 0 ? d->body : lod < 3 ? d->lodBody[lod] : NULL;   /* 0x50812c: car data + 0x58 + view x 4 */
    if (!body)
        return 0;
    body->unk304 = -1;
    saved = g_rendDrv;
    g_rendDrv.objDraw = dirtObjDraw;
    s_passDirt = d;
    rendObjDrawCulled(body, &cull);
    g_rendDrv = saved;
    if (!s_loggedPass) {            /* rebuild only */
        s_loggedPass = 1;
        logLevel(5, "DIRT: pass drawn over %s (%i shader entries): skin %s, dirt %s -> %s, factor %.0f%s\n",
                 body->name, body->nShaders, d->baseA ? d->baseA->name : "-", d->a0->name, d->a1->name, d->factor,
                 d->b0 ? ", with the B pair" : "");
    }
    return 1;
}
