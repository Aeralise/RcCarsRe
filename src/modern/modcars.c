/* Cars, bodies and skins added by mods (modern, not in the original game: the user's wishes 2026-11-18; Lua API
 * 1.6). include\modcars.h has the overview. This file keeps the three registries (rc.registerCar / registerBody /
 * registerSkin in a mod's onLoad), the Quick race's choice (a look and a skin), the models' names and the paint.
 * The hooks, each marked in its file:
 *  - mod.c / scene.c gmLoadModel: a model name the game's database does not know is looked for in the mods'
 *    database files (modExtraModel);
 *  - racers.c createCar / createLods: the local player's car is made from the look's models, then painted here;
 *    everything else of the race (physics, sounds, upgrades' numbers, antenna) is the base car's;
 *  - menuracesum.c: the Quick race's car chooser lists the looks and shows their preview; its Skin row;
 *  - (API 1.15) menugarage.c: the garage sells, tunes and paints the looks registered with a price; menuquick.c,
 *    race.c, menuracesum.c ask modGarageCarOwned whether the chosen one is owned; players.c resets / deletes a
 *    profile's purchases with it; racers.c createCar takes the parts from modGarageRacerParts.
 * Not covered: the network modes and the split screen (they use the game's cars); the championship drives an added
 * car / body only when it was bought in the garage. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "tex.h"
#include "mod.h"
#include "players.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "luamod.h"
#include "gmload.h"
#include "rend.h"
#include "modcars.h"
#include "carset.h"
#include "carsetup.h"
#include "garage.h"
#include "saves.h"
#include "modern.h"
#ifdef RC_NATIVE_RENDER
#include "menu3d.h"
#endif

static MODCAR s_car[MODCAR_MAX];
static int s_n;
static MODCAR s_body[MODBODY_MAX];
static int s_nBody;
static MODSKIN s_skin[MODSKIN_MAX];
static int s_nSkin;
static int s_look;                  /* the chosen look (0 .. 2: one of the game's cars) */
static int s_skinSel = -1;          /* the chosen skin of the look, -1 the profile's paint */
static R3DINST *s_preview[MODCAR_MAX + MODBODY_MAX];
static int s_freeLook = -1;         /* (API 1.15) a script's race drives this look whether it was bought or not */

/* ---- the registries ---- */

static void extras(const MODCAR *c)
{
    static const char *const suffix[5] = {"", "LOD1", "LOD2", "LOD3", "Antenna"};
    char name[64];
    int i;
    for (i = 0; i < 5; i++) {
        _snprintf(name, sizeof(name) - 1, "%s%s", c->model, suffix[i]);
        name[sizeof(name) - 1] = 0;
        modExtraModel(name, c->file);
    }
}

static int addTo(MODCAR *tab, int *n, int max, const MODCAR *c, const char *what)
{
    int i;
    for (i = 0; i < *n; i++)
        if (!_stricmp(tab[i].id, c->id)) {
            tab[i] = *c;
            extras(c);
            return 1;
        }
    if (*n >= max)
        return 0;
    tab[(*n)++] = *c;
    extras(c);
    logMsg("Added cars: the %s \"%s\" registered by the mod %s: model %s of %s, %i paint(s)", what, c->id, c->owner,
           c->model, c->file, c->paints);
    if (c->price >= 0)                  /* (API 1.15) */
        logMsg("Added cars: \"%s\" is sold in the garage for %i; levels booster %i, engine %i, tires %i", c->id,
               c->price, c->levels[0], c->levels[1], c->levels[2]);
    return 1;
}

int modCarRegister(const MODCAR *c)
{
    return addTo(s_car, &s_n, MODCAR_MAX, c, "car");
}

int modBodyRegister(const MODCAR *b)
{
    return addTo(s_body, &s_nBody, MODBODY_MAX, b, "body");
}

int modSkinRegister(const MODSKIN *s)
{
    if (s_nSkin >= MODSKIN_MAX)
        return 0;
    s_skin[s_nSkin++] = *s;
    logLevel(5, "Added cars: a skin (%s%s%s) for car %s%s%s registered by the mod %s\n", s->tex[0],
             s->tex[1][0] ? ", " : "", s->tex[1], s->car, s->body[0] ? ", body " : "", s->body, s->owner);
    return 1;
}

void modCarUnregisterOwner(const char *owner, int zip)
{
    int i, k;
    modCarPreviewFree();
    for (i = k = 0; i < s_n; i++)
        if (s_car[i].ownerZip != zip || _stricmp(s_car[i].owner, owner))
            s_car[k++] = s_car[i];
    s_n = k;
    for (i = k = 0; i < s_nBody; i++)
        if (s_body[i].ownerZip != zip || _stricmp(s_body[i].owner, owner))
            s_body[k++] = s_body[i];
    s_nBody = k;
    for (i = k = 0; i < s_nSkin; i++)
        if (s_skin[i].ownerZip != zip || _stricmp(s_skin[i].owner, owner))
            s_skin[k++] = s_skin[i];
    s_nSkin = k;
    if (s_look > 2)                     /* (the numbers moved: back to the game's car) */
        s_look = gsGetCar();
    s_skinSel = -1;
    s_freeLook = -1;
}

int modCarCount(void)
{
    return s_n + s_nBody + s_nSkin;
}

const MODCAR *modCarGet(int i)
{
    return i >= 0 && i < s_n ? &s_car[i] : NULL;
}

int modCarFind(const char *id)
{
    int i;
    for (i = 0; id && i < s_n; i++)
        if (!_stricmp(s_car[i].id, id))
            return i;
    return -1;
}

static int bodyFind(const char *id)
{
    int i;
    for (i = 0; id && i < s_nBody; i++)
        if (!_stricmp(s_body[i].id, id))
            return i;
    return -1;
}

/* ---- the looks ---- */

static const MODCAR *lookRec(int look)
{
    if (look >= LOOK_BODY && look - LOOK_BODY < s_nBody)
        return &s_body[look - LOOK_BODY];
    if (look >= LOOK_CAR && look - LOOK_CAR < s_n)
        return &s_car[look - LOOK_CAR];
    return NULL;
}

/* the car a body belongs to as a look: 0 .. 2, 100 + n, -1 unknown */
static int bodyCar(const MODCAR *b)
{
    int i;
    if (b->car[0] >= '1' && b->car[0] <= '3' && !b->car[1])
        return b->car[0] - '1';
    i = modCarFind(b->car);
    return i >= 0 ? LOOK_CAR + i : -1;
}

int modLookBase(int look)
{
    const MODCAR *c = lookRec(look);
    if (look >= 0 && look <= 2)
        return look;
    if (!c)
        return -1;
    if (look >= LOOK_BODY) {
        int car = bodyCar(c);
        return car < 0 ? -1 : modLookBase(car);
    }
    return c->base;
}

int modLookFind(const char *id)
{
    int i = modCarFind(id), b = bodyFind(id);
    return i >= 0 ? LOOK_CAR + i : b >= 0 ? LOOK_BODY + b : -1;
}

int modLookList(int *looks, int max)
{
    /* (the game's own order of its three cars in the chooser: 0, 2, 1) */
    static const int own[3] = {0, 2, 1};
    int n = 0, i, k;
    for (i = 0; i < 3 + s_n; i++) {
        int car = i < 3 ? own[i] : LOOK_CAR + i - 3;
        if (n < max)
            looks[n++] = car;
        for (k = 0; k < s_nBody; k++)
            if (bodyCar(&s_body[k]) == car && n < max)
                looks[n++] = LOOK_BODY + k;
    }
    return n;
}

static void textForGame(const char (*t)[64], const char *fallback, char *out, int size)
{
    int l = luaLangIndex(), i;
    const char *s = t[l][0] ? t[l] : t[0];
    for (i = 0; !s[0] && i < 4; i++)
        s = t[i];
    luaTextToGame(s[0] ? s : fallback, out, size);
}

void modLookName(int look, char *out, int size)
{
    const MODCAR *c = lookRec(look);
    out[0] = 0;
    if (c)
        textForGame(c->name, c->id, out, size);
}

const char *modLookId(int look)
{
    const MODCAR *c = look > 2 ? lookRec(look) : NULL;
    return c ? c->id : "";
}

int modLookNetOk(int look)
{
    PLAYERCAR *c;
    if (look >= 0 && look <= 2)
        return 1;
    if (!lookRec(look) || modLookBase(look) < 0)
        return 0;
    return !modGarageSold(look) || ((c = modGarageRec(plrGetCurrent(), look)) != NULL && c->owned);
}

int modCarForNet(const char *id, int car)
{
    int look = id && id[0] ? modLookFind(id) : -1;
    return look > 2 && modLookBase(look) == car ? look : -1;
}

int modLookSelected(void)
{
    return modLookBase(s_look) >= 0 ? s_look : 0;
}

void modLookSelect(int look)
{
    if (modLookBase(look) < 0)
        look = 0;
    if (look != s_look)
        s_skinSel = -1;
    if (look != s_freeLook)
        s_freeLook = -1;
    s_look = look;
}

/* ---- the skins of a look ---- */

/* the registered skins of the look: its n-th, NULL past the end */
static const MODSKIN *extraSkin(int look, int n)
{
    const MODCAR *c = lookRec(look);
    int i;
    for (i = 0; i < s_nSkin; i++) {
        const MODSKIN *s = &s_skin[i];
        int hit;
        if (look >= LOOK_BODY)
            hit = !_stricmp(s->body, c->id);
        else if (look >= LOOK_CAR)
            hit = !s->body[0] && !_stricmp(s->car, c->id);
        else
            hit = !s->body[0] && s->car[0] == '1' + look && !s->car[1];
        if (hit && n-- == 0)
            return s;
    }
    return NULL;
}

static int ownSkins(int look)
{
    const MODCAR *c = lookRec(look);
    return c ? (c->skin[0] ? c->paints : 0) : 4;
}

int modSkinCount(int look)
{
    int n = 0;
    while (extraSkin(look, n))
        n++;
    return ownSkins(look) + n;
}

void modSkinName(int look, int skin, char *out, int size)
{
    int own = ownSkins(look);
    const MODSKIN *s = skin >= own ? extraSkin(look, skin - own) : NULL;
    if (s && (s->name[0][0] || s->name[1][0] || s->name[2][0] || s->name[3][0]))
        textForGame(s->name, "", out, size);
    else
        _snprintf(out, (size_t)size, "%d", skin + 1);
    out[size - 1] = 0;
}

int modSkinSelected(void)
{
    return s_skinSel >= 0 && s_skinSel < modSkinCount(modLookSelected()) ? s_skinSel : -1;
}

void modSkinSelect(int skin)
{
    s_skinSel = skin;
}

/* ---- the race ---- */

int modCarForRacer(int kind, int car)
{
    const char *force = getenv("RCCARSRE_MODCAR"), *fs = getenv("RCCARSRE_MODSKIN");
    int mode = gsGetMode(), look = modLookSelected(), champ = mode == 4 || mode == 5;
    int ghost = kind == 2 && (mode == 2 || mode == 3);
    if (!modCarCount() || (kind != 0 && !ghost) || (mode != 1 && mode != 2 && mode != 3 && !champ))
        return -1;
    if (ghost)                          /* (2026-12-10) a ghost race's ghost of the player's car type drives the
                                         * player's look (its laps are the player's); the other ghosts the game's
                                         * cars. The choice is not changed here. */
        return modLookBase(look) == car && car == gsGetCar() ? look : -1;
    if (force && *force) {          /* rebuild only, test aids (default off): RCCARSRE_MODCAR=<id> gives the player
                                     * that added car or body, RCCARSRE_MODSKIN=<n> its skin n (1 ..), whatever
                                     * the page chose (the race's car must be the look's base) */
        static int logged;
        look = modLookFind(force) >= 0 ? modLookFind(force) : car;
        if (!logged++)
            logMsg("Added cars: RCCARSRE_MODCAR=%s: %s", force, look != car ? "chosen" : "no such car or body");
        modLookSelect(look);
    }
    if (look <= 2)                      /* (one of the game's cars: the race's, with its chosen skin) */
        modLookSelect(look = car);
    if (champ && !(modLookBase(look) == car && modGarageSold(look) &&
                   (look == s_freeLook || modGarageCarOwned(plrGetCurrent(), car))))
        return -1;                      /* (API 1.15: the championship drives an added look only when it was bought in
                                         * the garage; the game's cars as before, without the added skins) */
    if (fs && *fs)
        s_skinSel = atoi(fs) - 1;
    return modLookBase(look) == car ? look : -1;
}

int modCarProfile(int look)
{
    const MODCAR *c = lookRec(look);
    int i, p;
    if (c && look >= LOOK_BODY) {       /* (a body drives as its car) */
        look = bodyCar(c);
        c = lookRec(look);
    }
    if (!c || look < LOOK_CAR || look >= LOOK_BODY || c->nPhys < 1)
        return 0;
    p = 3 + look - LOOK_CAR;
    if (!carProfileCopy(p, c->base))
        return 0;
    for (i = 0; i < c->nPhys; i++)
        if (!carProfileSet(p, c->phys[i].key, c->phys[i].index, c->phys[i].value))
            logLevel(5, "Added cars: %s: the physics value %s[%i] is not known\n", c->id, c->phys[i].key,
                     c->phys[i].index);
    logLevel(5, "Added cars: %s drives with its own physics settings (%i value(s) over car %i's)\n", c->id, c->nPhys,
             c->base + 1);
    return p;
}

/* the record whose sound settings a look uses: its own, or (a body without any) its added car's */
static const MODCAR *soundRec(int look)
{
    const MODCAR *c = lookRec(look);
    if (c && look >= LOOK_BODY && !c->soundCar && !c->nSounds)
        c = lookRec(bodyCar(c));
    return c;
}

int modCarSoundModel(int look, int model)
{
    const MODCAR *c = soundRec(look);
    return c && c->soundCar >= 1 && c->soundCar <= 3 ? c->soundCar - 1 : model;
}

/* a game sound's name without its car: motor_b_accel1 / Motor_h_flying2 -> motor_accel1 / Motor_flying2 */
static void soundGeneric(const char *name, char *out, int size)
{
    lstrcpynA(out, name, size);
    if (!_strnicmp(out, "motor_", 6) && (out[6] == 'b' || out[6] == 'h' || out[6] == 'B' || out[6] == 'H') &&
        out[7] == '_')
        memmove(out + 5, out + 7, strlen(out + 7) + 1);
}

const char *modCarSoundName(int look, const char *name)
{
    const MODCAR *c = soundRec(look);
    char g[64];
    int i;
    if (!c || !name)
        return NULL;
    for (i = 0; i < c->nSounds; i++)
        if (!_stricmp(c->sounds[i].from, name))
            return c->sounds[i].to;
    soundGeneric(name, g, sizeof(g));
    for (i = 0; i < c->nSounds; i++)
        if (!_stricmp(c->sounds[i].from, g))
            return c->sounds[i].to;
    return NULL;
}

void modCarProtoName(int look, int car, int part, char *out, int size)
{
    static const char *const suffix[5] = {"", "LOD1", "LOD2", "LOD3", "Antenna"};
    const MODCAR *c = lookRec(look);
    if (part < 0 || part > 4)
        part = 0;
    if (c)
        _snprintf(out, (size_t)size - 1, "%s%s", c->model, suffix[part]);
    else
        _snprintf(out, (size_t)size - 1, "Car%i%s", car + 1, suffix[part]);
    out[size - 1] = 0;
}

/* the textures on an object tree's faces onto the hardware (the menus load no model textures by themselves; a race
 * loads them all with its level) */
static void loadOne(TEXTURE *t)
{
    if (t && t->name[0] && !(t->state & TEXS_UPLOADED)) {
        t->flags &= ~TEXF_MANUAL;
        if (!texLoad(t, gmTexCheck))
            logLevel(5, "Added cars: the texture %s can't be loaded\n", t->name);
    }
}

static int loadTextures(R3DOBJ *o, void *param)
{
    int i, k;
    for (i = 0; i < o->nFaces; i++)
        for (k = 0; k < o->faces[i].nLayers; k++)
            loadOne(o->faces[i].tex[k]);
    return objForAllChild(o, loadTextures, param);
}

/* a skin's texture by its name: found, or made from its file (a registered skin is in no model's list) */
static TEXTURE *skinTex(const char *name)
{
    TEXTURE *t = name[0] ? texFind(name) : NULL;
    if (!t && name[0])
        t = texCreate(name, 0, TEXF_FIND);
    loadOne(t);
    return t;
}

typedef struct SWAP {
    TEXTURE *from[2][MODSKIN_LOOK_MAX];     /* every texture a skin of the look may have put there (A, B); 16 until
                                             * 2026-12-10: from the 17th skin on, the one on the model was not
                                             * known any more and the preview kept it (Aeralise's report) */
    int nFrom[2];
    TEXTURE *to[2];
} SWAP;

static int swapFaces(R3DOBJ *o, void *param)
{
    SWAP *s = (SWAP *)param;
    int i, k, j, ab, hit = 0;
    for (i = 0; i < o->nFaces; i++)
        for (k = 0; k < o->faces[i].nLayers; k++)
            for (ab = 0; ab < 2; ab++)
                for (j = 0; s->to[ab] && j < s->nFrom[ab]; j++)
                    if (o->faces[i].tex[k] == s->from[ab][j] && o->faces[i].tex[k] != s->to[ab]) {
                        o->faces[i].tex[k] = s->to[ab];
                        hit = 1;
                    }
    if (hit)
        rendObjMark(o, 0x40000000u);
    return objForAllChild(o, swapFaces, param);
}

/* the skin's texture names: the look's own paint n (the game's car_askin / car_bskin, a body's <skin><n>) or a
 * registered one */
static void skinNames(int look, int car, int skin, char a[40], char b[40])
{
    const MODCAR *c = lookRec(look);
    int own = ownSkins(look);
    a[0] = b[0] = 0;
    if (skin >= own) {
        const MODSKIN *s = extraSkin(look, skin - own);
        if (s) {
            lstrcpynA(a, s->tex[0], 40);
            lstrcpynA(b, s->tex[1], 40);
        }
    } else if (c)
        _snprintf(a, 39, "%s%i", c->skin, skin + 1);
    else {
        _snprintf(a, 39, "car_askin%i%i", car + 1, skin + 1);
        if (car != 0)
            _snprintf(b, 39, "car_bskin%i%i", car + 1, skin + 1);
    }
    a[39] = b[39] = 0;
}

static void paintSel(int look, R3DINST *inst, int sel);

static void paintLook(int look, R3DINST *inst, int paint, int useChoice)
{
    int car = modLookBase(look), n = modSkinCount(look), own = ownSkins(look), sel = modSkinSelected();
    if (!inst || car < 0 || n < 1)
        return;
    if (look != modLookSelected() || !useChoice)
        sel = -1;
    if (sel < 0) {                      /* the profile's paint: one of the look's own paints */
        if (look <= 2 && !modSkinCount(look))
            return;
        sel = own > 0 ? (paint < 0 ? 0 : paint) % own : 0;
    }
    paintSel(look, inst, sel);
}

/* skin `sel` of the look's list on the instance */
static void paintSel(int look, R3DINST *inst, int sel)
{
    SWAP s;
    char a[40], b[40];
    int car = modLookBase(look), n = modSkinCount(look), i;
    if (!inst || car < 0 || sel < 0 || sel >= n)
        return;
    memset(&s, 0, sizeof(s));
    for (i = 0; i < n && i < MODSKIN_LOOK_MAX; i++) {   /* whatever skin is on the model now gives way to the
                                                         * chosen one (only a texture made already can be on it:
                                                         * texFind, so the other skins are not loaded for this) */
        skinNames(look, car, i, a, b);
        if (a[0] && (s.from[0][s.nFrom[0]] = texFind(a)) != NULL)
            s.nFrom[0]++;
        if (b[0] && (s.from[1][s.nFrom[1]] = texFind(b)) != NULL)
            s.nFrom[1]++;
    }
    skinNames(look, car, sel, a, b);
    s.to[0] = skinTex(a);
    s.to[1] = b[0] ? skinTex(b) : NULL;
    if (!s.to[0]) {
        logLevel(5, "Added cars: the skin's texture %s is missing\n", a);
        return;
    }
    objForAllChild(inst->root, swapFaces, &s);
}

void modCarPaint(int look, R3DINST *inst, int paint)
{
    paintLook(look, inst, paint, 1);
}

/* (API 1.15, the garage) the profile's own paint, whatever the Quick race's Skin row chose */
void modCarPaintOwn(int look, R3DINST *inst, int paint)
{
    paintLook(look, inst, paint, 0);
}

int modSkinNetId(int look, int skin, char *id)
{
    int own = ownSkins(look);
    const MODSKIN *s = skin >= own ? extraSkin(look, skin - own) : NULL;
    memset(id, 0, MODSKIN_NETID);
    if (!s)
        return 0;
    lstrcpynA(id, s->tex[0], 40);
    lstrcpynA(id + 40, s->tex[1], 40);
    return 1;
}

int modSkinNetFind(int look, const char *id)
{
    char a[40], b[40];
    int own = ownSkins(look), n = modSkinCount(look), i;
    const MODSKIN *s;
    if (!id || !id[0] || modLookBase(look) < 0)
        return -1;
    lstrcpynA(a, id, 40);
    lstrcpynA(b, id + 40, 40);
    for (i = own; i < n; i++)
        if ((s = extraSkin(look, i - own)) != NULL && !_stricmp(s->tex[0], a) && !_stricmp(s->tex[1], b))
            return i;
    return -1;
}

void modCarPaintSkin(int look, R3DINST *inst, int skin)
{
    paintSel(look, inst, skin);
}


/* ---- the tyres' texture of an added car by its tyre upgrade (modern, Lua API 1.19 rc.carTires) ----
 * The game's cars swap their tyre texture by the tyres bought (carsetup.c: tire3 -> tire3_<n>); an added car's
 * model has a tyre texture of its own name, so the swap found nothing and every level looked the same (2026-12-04,
 * the user: are the right upgrade parts drawn on the PS2 cars? - the PS2 Half has four tyre textures,
 * hb_trs_u1 .. u4). rc.carTires(model, texture): level 1 is <texture> itself, levels 2 .. 4 are <texture>_2 ..
 * <texture>_4 when the mod has them (a missing one: the highest below it). The model is matched by the beginning
 * of the instance's / its root's name, so its LOD models (<model>LOD1 ..) follow. */
#define MODTIRES_MAX 32
static struct {
    char model[0x40], tex[36];
} s_tires[MODTIRES_MAX];
static int s_nTires;

int modCarTiresSet(const char *model, const char *tex)
{
    int i;
    if (!model || !model[0] || !tex || !tex[0] || strlen(model) >= sizeof(s_tires[0].model) ||
        strlen(tex) >= sizeof(s_tires[0].tex))
        return 0;
    for (i = 0; i < s_nTires; i++)
        if (!_stricmp(s_tires[i].model, model))
            break;
    if (i >= MODTIRES_MAX)
        return 0;
    if (i == s_nTires)
        s_nTires++;
    strcpy(s_tires[i].model, model);
    strcpy(s_tires[i].tex, tex);
    logLevel(5, "Added cars: the tyres of %s: %s, %s_2 .. %s_4 by the tyre upgrade\n", model, tex, tex, tex);
    return 1;
}

void modCarTiresApply(R3DINST *inst, int tire)
{
    SWAP s;
    char name[40];
    int i, k;
    if (!s_nTires || !inst || !inst->root || tire < 0 || tire > 3)
        return;
    for (i = 0; i < s_nTires; i++) {
        size_t n = strlen(s_tires[i].model);
        if (_strnicmp(s_tires[i].model, inst->name, n) && _strnicmp(s_tires[i].model, inst->root->name, n))
            continue;
        memset(&s, 0, sizeof(s));
        for (k = 0; k < 4; k++) {       /* whatever level is on the model now gives way to the chosen one */
            TEXTURE *t;
            if (k)
                _snprintf(name, sizeof(name) - 1, "%s_%i", s_tires[i].tex, k + 1), name[sizeof(name) - 1] = 0;
            else
                strcpy(name, s_tires[i].tex);
            t = k ? skinTex(name) : texFind(name);
            if (!t)
                continue;
            s.from[0][s.nFrom[0]++] = t;
            if (k <= tire)
                s.to[0] = t;
        }
        if (s.to[0] && s.nFrom[0] > 1)
            objForAllChild(inst->root, swapFaces, &s);
        return;
    }
}

int modLookPaints(int look)
{
    return look >= 0 && look <= 2 ? 4 : ownSkins(look);
}

/* a text of the four languages (stride bytes apart): the game language's, else the English, else the first there is */
static const char *pickLang(const char *t, int stride)
{
    const char *s = t + luaLangIndex() * stride;
    int i;
    if (!s[0])
        s = t;
    for (i = 0; !s[0] && i < 4; i++)
        s = t + i * stride;
    return s;
}

/* every '%' doubled (the menus' static texts are printf formats: "+10%" would lose its sign) */
static void pctEscape(char *s, int size)
{
    int n = (int)strlen(s), i;
    for (i = 0; s[i]; i++)
        if (s[i] == '%') {
            if (n + 1 >= size) {
                s[i] = ' ';
                continue;
            }
            memmove(s + i + 1, s + i, (size_t)(n - i + 1));
            n++;
            i++;
        }
}

void modLookDesc(int look, char *out, int size)
{
    const MODCAR *c = lookRec(look);
    out[0] = 0;
    if (c) {
        luaTextToGame(pickLang(c->desc[0], sizeof(c->desc[0])), out, size);
        pctEscape(out, size);
    }
}

R3DINST *modCarPreview(int look)
{
    const MODCAR *c = lookRec(look);
    int slot = look >= LOOK_BODY ? MODCAR_MAX + look - LOOK_BODY : look - LOOK_CAR;
    R3DPROTO *p;
    R3DINST *inst;
    if (!c || !g_scene)
        return NULL;
    if (!(inst = s_preview[slot])) {
        if (!(p = gmLoadProto(NULL, g_scene, c->model)) || !(inst = instCreate(g_scene, p, NULL))) {
            logErr("Added cars: %s: no model %s in %s", c->id, c->model, c->file);
            return NULL;
        }
        objForAllChild(inst->root, loadTextures, NULL);
        objAllocVertNormals(inst->root, NULL);
        instUpdate(inst, 5);
        objCalcVertNormals(inst->root, NULL);
        s_preview[slot] = inst;
    }
    return inst;
}

void modCarPreviewFree(void)
{
    int i;
#ifdef RC_NATIVE_RENDER
    menu3dCarsGone();                   /* (native renderer: the 3D menu scene's turntable may have one of them) */
#endif
    for (i = 0; i < MODCAR_MAX + MODBODY_MAX; i++) {
        if (s_preview[i] && g_scene)
            instDestroy(g_scene, s_preview[i]);
        s_preview[i] = NULL;
    }
}

/* ================= the garage (Lua API 1.15, the user's wish 2026-11-21) =================
 * A look registered with a price is sold in the garage (src\game\menugarage.c). What a profile bought of them is
 * one record a look, the .scp's PLAYERCAR (owned, booster, engine, tires, paint), in a file of its own:
 *   <Saves>\ModCars\<the .scp's name>.ini     [<look id>] owned= booster= engine= tires= paint=
 * so the .scp keeps the original's format (the original game can still read it; only its cash changes, as with the
 * game's own purchases). The file is read once a profile (every section, also of mods not loaded now, so a mod
 * switched off loses nothing) and written whole at every change, through <file>.tmp; a purchase counts only when
 * that write succeeded. savesMayWrite guards it like every writer of the Saves folder. */

#define MODGARAGE_MAX 128

typedef struct MGENTRY {
    char id[32];
    PLAYERCAR c;
} MGENTRY;

static const PLAYER *s_mgPlr;       /* the profile whose records are loaded, and its .scp path */
static char s_mgKey[MAX_PATH];
static MGENTRY s_mg[MODGARAGE_MAX];
static int s_nMg;

int modGarageOn(void)
{
    int i;
    if (!g_modern.modGarage)
        return 0;
    for (i = 0; i < s_n; i++)
        if (s_car[i].price >= 0)
            return 1;
    for (i = 0; i < s_nBody; i++)
        if (s_body[i].price >= 0)
            return 1;
    return 0;
}

int modGarageSold(int look)
{
    const MODCAR *c = look > 2 ? lookRec(look) : NULL;
    return c && g_modern.modGarage && c->price >= 0;
}

int modGarageList(int *looks, int max)
{
    int all[3 + MODCAR_MAX + MODBODY_MAX], n = modLookList(all, 3 + MODCAR_MAX + MODBODY_MAX), i, k = 0;
    for (i = 0; i < n; i++)
        if ((all[i] <= 2 || modGarageSold(all[i])) && k < max)
            looks[k++] = all[i];
    return k;
}

/* <Saves>\ModCars\<the .scp's name without its extension>.ini (the profile's name when it has no file yet) */
static int mgPath(const PLAYER *p, char *out, int size)
{
    char base[MAX_PATH], *dot;
    const char *s = strrchr(p->path, '\\'), *s2 = strrchr(p->path, '/');
    if (s2 > s)
        s = s2;
    lstrcpynA(base, s ? s + 1 : p->path, sizeof(base));
    if ((dot = strrchr(base, '.')) != NULL)
        *dot = 0;
    if (!base[0])
        lstrcpynA(base, p->name, sizeof(base));
    if (!base[0] || strchr(base, ':'))
        return 0;
    _snprintf(out, (size_t)size - 1, "%s\\ModCars\\%s.ini", savesDir(), base);
    out[size - 1] = 0;
    return 1;
}

static MGENTRY *mgFind(const char *id, int create)
{
    int i;
    for (i = 0; i < s_nMg; i++)
        if (!_stricmp(s_mg[i].id, id))
            return &s_mg[i];
    if (!create || s_nMg >= MODGARAGE_MAX || strlen(id) >= sizeof(s_mg[0].id))
        return NULL;
    memset(&s_mg[s_nMg], 0, sizeof(s_mg[0]));
    lstrcpynA(s_mg[s_nMg].id, id, sizeof(s_mg[0].id));
    return &s_mg[s_nMg++];
}

static int idOk(const char *s)
{
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' ||
              *s == '.' || *s == '-'))
            return 0;
    return 1;
}

static int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void mgLoad(const PLAYER *p)
{
    char path[MAX_PATH], line[256];
    MGENTRY *e = NULL;
    FILE *f;
    int n = 0;
    if (p == s_mgPlr && !_stricmp(s_mgKey, p->path))
        return;
    s_mgPlr = p;
    lstrcpynA(s_mgKey, p->path, sizeof(s_mgKey));
    s_nMg = 0;
    if (!mgPath(p, path, sizeof(path)) || platFileAttr(path) == PLAT_ATTR_NONE || !(f = platFopen(path, "r")))
        return;
    while (fgets(line, sizeof(line), f)) {
        char *s = line, *end, *eq;
        while (*s == ' ' || *s == '\t')
            s++;
        end = s + strlen(s);
        while (end > s && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))
            *--end = 0;
        if (!*s || *s == ';' || *s == '#')
            continue;
        if (*s == '[') {
            char *close = strchr(s, ']');
            e = NULL;
            if (close && close > s + 1 && close - s - 1 < (int)sizeof(s_mg[0].id)) {
                *close = 0;
                if (idOk(s + 1) && (e = mgFind(s + 1, 1)) != NULL)
                    n++;
            }
            continue;
        }
        if (!e || !(eq = strchr(s, '=')))
            continue;
        *eq = 0;
        if (!_stricmp(s, "owned"))
            e->c.owned = atoi(eq + 1) != 0;
        else if (!_stricmp(s, "booster"))
            e->c.value[0] = clampInt(atoi(eq + 1), 0, 3);
        else if (!_stricmp(s, "engine"))
            e->c.value[1] = clampInt(atoi(eq + 1), 0, 3);
        else if (!_stricmp(s, "tires"))
            e->c.value[2] = clampInt(atoi(eq + 1), 0, 3);
        else if (!_stricmp(s, "paint"))
            e->c.value[3] = clampInt(atoi(eq + 1), 0, 63);
    }
    fclose(f);
    logLevel(5, "Added cars: garage: %i record(s) of the profile %s read from %s\n", n, p->name, path);
}

/* the whole file again (<file>.tmp, then moved over it); with nothing bought the file goes */
static int mgWrite(const PLAYER *p)
{
    char path[MAX_PATH], tmp[MAX_PATH + 8], dir[MAX_PATH];
    FILE *f;
    int i, n = 0, ok;
    if (!mgPath(p, path, sizeof(path)) || !savesMayWrite(path)) {
        logErr("Added cars: garage: the profile %s's purchases can't be written (outside the Saves folder)", p->name);
        return 0;
    }
    for (i = 0; i < s_nMg; i++)
        if (s_mg[i].c.owned || s_mg[i].c.value[0] || s_mg[i].c.value[1] || s_mg[i].c.value[2] || s_mg[i].c.value[3])
            n++;
    if (!n) {
        if (platFileAttr(path) != PLAT_ATTR_NONE && !platDeleteFile(path))
            return 0;
        return 1;
    }
    _snprintf(dir, sizeof(dir) - 1, "%s\\ModCars", savesDir());
    dir[sizeof(dir) - 1] = 0;
    if (platFileAttr(dir) == PLAT_ATTR_NONE)
        platMkdir(dir);
    _snprintf(tmp, sizeof(tmp) - 1, "%s.tmp", path);
    tmp[sizeof(tmp) - 1] = 0;
    if (!(f = platFopen(tmp, "w"))) {
        logErr("Added cars: garage: %s can't be written", tmp);
        return 0;
    }
    fprintf(f, "; RcCarsRe: the cars and bodies of mods that the profile %s bought in the garage (Lua API 1.15).\n"
               "; Kept apart from its Players\\*.scp, which holds only the game's own three cars.\n", p->name);
    for (i = 0; i < s_nMg; i++) {
        const PLAYERCAR *c = &s_mg[i].c;
        if (c->owned || c->value[0] || c->value[1] || c->value[2] || c->value[3])
            fprintf(f, "\n[%s]\nowned=%d\nbooster=%d\nengine=%d\ntires=%d\npaint=%d\n", s_mg[i].id, c->owned ? 1 : 0,
                    c->value[0], c->value[1], c->value[2], c->value[3]);
    }
    ok = !ferror(f);
    if (fclose(f))
        ok = 0;
    if (!ok || !platMoveReplace(tmp, path)) {
        platDeleteFile(tmp);
        logErr("Added cars: garage: %s can't be written", path);
        return 0;
    }
    logLevel(5, "Added cars: garage: %i record(s) of the profile %s written to %s\n", n, p->name, path);
    return 1;
}

PLAYERCAR *modGarageRec(PLAYER *p, int look)
{
    const MODCAR *c;
    MGENTRY *e;
    if (!p)
        return NULL;
    if (look >= 0 && look <= 2)
        return &p->cars[look];
    if (!modGarageSold(look) || !(c = lookRec(look)))
        return NULL;
    mgLoad(p);
    e = mgFind(c->id, 1);
    return e ? &e->c : NULL;
}

int modGarageSave(PLAYER *p)
{
    if (!p)
        return 0;
    mgLoad(p);
    return mgWrite(p);
}

void modGarageReset(PLAYER *p)
{
    char path[MAX_PATH];
    if (!p)
        return;
    mgLoad(p);
    if (!s_nMg && (!mgPath(p, path, sizeof(path)) || platFileAttr(path) == PLAT_ATTR_NONE))
        return;
    s_nMg = 0;
    mgWrite(p);
    logLevel(5, "Added cars: garage: the profile %s's purchases of added cars forgotten\n", p->name);
}

void modGarageDelete(PLAYER *p)
{
    char path[MAX_PATH];
    if (!p)
        return;
    if (mgPath(p, path, sizeof(path)) && platFileAttr(path) != PLAT_ATTR_NONE && savesMayWrite(path) &&
        platDeleteFile(path))
        logLevel(5, "Added cars: garage: %s deleted with its profile\n", path);
    if (s_mgPlr == p) {
        s_mgPlr = NULL;
        s_mgKey[0] = 0;
        s_nMg = 0;
    }
}

int modGarageLevels(int look, int part)
{
    const MODCAR *c;
    if (part < 0 || part > 2)
        return 0;
    if (look >= 0 && look <= 2)
        return 3;
    c = lookRec(look);
    return c && c->price >= 0 ? c->levels[part] : 3;
}

/* the sale: the price times 0.9f, fild / fmul / __ftol as 0x49fd30 */
static int sellOf(int price)
{
    return (int)((double)price * (double)0.9f);
}

int modGarageCarPrice(int look, int *out)
{
    const MODCAR *c;
    if (look >= 0 && look <= 2)
        return garageCarPrice(look, out);
    if (!(c = lookRec(look)) || c->price < 0)
        return 0;
    *out = c->price;
    return 1;
}

int modGarageCarSellPrice(int look, int *out)
{
    if (look >= 0 && look <= 2)
        return garageCarSellPrice(look, out);
    *out = 0;
    if (!modGarageCarPrice(look, out))
        return 0;
    *out = sellOf(*out);
    return 1;
}

int modGaragePartPrice(int look, int part, int level, int *out)
{
    const MODCAR *c;
    int base = modLookBase(look);
    if (look >= 0 && look <= 2)         /* (the game's: the engine's and the tires' pages both the resonator's table) */
        return part == 0 ? garageBoosterPrice(look, level, out) : garageEnginePrice(look, level, out);
    c = lookRec(look);
    if (!c || base < 0 || part < 0 || part > 2 || level < 0 || level >= c->levels[part])
        return 0;
    if (c->levelPrice[part][level] >= 0) {
        *out = c->levelPrice[part][level];
        return 1;
    }
    /* none of its own: the base car's, as the game's garage shows them (the tires at the resonator's) */
    return part == 0 ? garageBoosterPrice(base, level, out) : garageEnginePrice(base, level, out);
}

int modGaragePartSellPrice(int look, int part, int level, int *out)
{
    if (look >= 0 && look <= 2)
        return part == 0 ? garageBoosterSellPrice(look, level, out) : garageEngineSellPrice(look, level, out);
    *out = 0;
    if (!modGaragePartPrice(look, part, level, out))
        return 0;
    *out = sellOf(*out);
    return 1;
}

int modGarageSellValue(PLAYER *p, int look)
{
    PLAYERCAR *c;
    int sum = 0, part, i, k;
    if (look >= 0 && look <= 2)
        return garageSellValue(p, look);
    if (!(c = modGarageRec(p, look)))
        return 0;
    modGarageCarSellPrice(look, &sum);
    for (k = 0; k < 3; k++)
        for (i = 0; i < c->value[k]; i++) {
            part = 0;
            modGaragePartSellPrice(look, k, i, &part);
            sum += part;
        }
    return sum;
}

/* a change of a sold look's record and the cash, kept only when the file took it */
static int mgCommit(PLAYER *p, PLAYERCAR *c, const PLAYERCAR *old, int cash, const char *what, int look)
{
    if (mgWrite(p)) {
        logMsg("Added cars: garage: %s %s (cash %i -> %i)", what, lookRec(look)->id, cash, p->points);
        return 1;
    }
    *c = *old;
    p->points = cash;
    return 0;
}

int modGarageBuy(PLAYER *p, int look)
{
    PLAYERCAR *c = look > 2 ? modGarageRec(p, look) : NULL, old;
    int price = 0, cash;
    if (!c || c->owned || !modGarageCarPrice(look, &price) || p->points < price)
        return 0;
    old = *c;
    cash = p->points;
    p->points -= price;
    c->owned = 1;
    return mgCommit(p, c, &old, cash, "bought", look);
}

int modGarageSell(PLAYER *p, int look)
{
    PLAYERCAR *c = look > 2 ? modGarageRec(p, look) : NULL, old;
    int cash;
    if (!c || !c->owned)
        return 0;
    old = *c;
    cash = p->points;
    p->points += modGarageSellValue(p, look);
    c->owned = 0;
    c->value[0] = c->value[1] = c->value[2] = 0;    /* (the paint stays, as 0x4d6220's) */
    return mgCommit(p, c, &old, cash, "sold", look);
}

int modGarageUpgradeBuy(PLAYER *p, int look, int part, int level)
{
    PLAYERCAR *c = look > 2 ? modGarageRec(p, look) : NULL, old;
    int price = 0, cash;
    if (!c || !c->owned || part < 0 || part > 2 || level != c->value[part] || level >= modGarageLevels(look, part))
        return 0;
    modGaragePartPrice(look, part, level, &price);
    if (p->points < price)
        return 0;
    old = *c;
    cash = p->points;
    p->points -= price;
    c->value[part]++;
    return mgCommit(p, c, &old, cash, part == 0 ? "booster level bought for" : part == 1 ? "engine level bought for"
                                                                              : "tires level bought for", look);
}

int modGarageUpgradeSell(PLAYER *p, int look, int part)
{
    PLAYERCAR *c = look > 2 ? modGarageRec(p, look) : NULL, old;
    int price = 0, cash;
    if (!c || !c->owned || part < 0 || part > 2 || c->value[part] <= 0)
        return 0;
    modGaragePartSellPrice(look, part, c->value[part] - 1, &price);
    old = *c;
    cash = p->points;
    p->points += price;
    c->value[part]--;
    return mgCommit(p, c, &old, cash, part == 0 ? "booster level sold of" : part == 1 ? "engine level sold of"
                                                                            : "tires level sold of", look);
}

int modGarageOwnsOther(PLAYER *p, int look)
{
    const MODCAR *c = look > 2 ? lookRec(look) : NULL;
    int i, other;
    if (!p || !modGarageOn())
        return 0;
    mgLoad(p);
    for (i = 0; i < s_nMg; i++)
        if (s_mg[i].c.owned && (!c || _stricmp(s_mg[i].id, c->id)) && (other = modLookFind(s_mg[i].id)) >= 0 &&
            modGarageSold(other))
            return 1;
    return 0;
}

int modGaragePartText(int look, int part, int level, char *out, int size)
{
    const MODCAR *c = look > 2 ? lookRec(look) : NULL;
    const char *s;
    if (!c || c->price < 0 || part < 0 || part > 2 || level < 0 || level > 2)
        return 0;
    s = pickLang(c->upText[part][level][0], MODCAR_UPTEXT);
    if (!s[0])
        return 0;
    luaTextToGame(s, out, size);
    pctEscape(out, size);
    return 1;
}

R3DINST *modGaragePreview(int look, const PLAYERCAR *c)
{
    R3DINST *v = modCarPreview(look);
    int car = modLookBase(look), on = c && c->owned;
    if (!v || car < 0)
        return v;
    /* (as the Quick race's preview of an added look: the chosen parts only, no tire scaling, then its own paint) */
    carSetup(0, -1, v, v, car, on ? (unsigned)c->value[1] & 3 : 0, on ? (unsigned)c->value[0] & 3 : 0,
             on ? (unsigned)c->value[2] & 3 : 0, 0);
    modCarPaintOwn(look, v, c ? c->value[3] : 0);
    objSetDirty(v->root, 0xffffffffu);
    return v;
}

int modGarageCarOwned(PLAYER *p, int car)
{
    int look = modLookSelected(), mode = gsGetMode();
    PLAYERCAR *c;
    if (!p || car < 0 || car > 2)
        return 0;
    if ((mode == 1 || mode == 4 || mode == 5) && look > 2 && look != s_freeLook && modLookBase(look) == car &&
        modGarageSold(look))
        return (c = modGarageRec(p, look)) != NULL && c->owned;
    return p->cars[car].owned;
}

void modGarageRacerParts(int look, int *booster, int *reson, int *tires, int *paint)
{
    const MODCAR *m = lookRec(look);
    PLAYERCAR *c;
    if (!m || !modGarageSold(look))
        return;
    c = modGarageRec(plrGetCurrent(), look);
    if (!c || !c->owned) {              /* (a script's race of a look not bought: the bare car) */
        *booster = *reson = *tires = 0;
        *paint = c ? c->value[3] : 0;
        return;
    }
    *booster = clampInt(c->value[0], 0, m->levels[0]);
    *reson = clampInt(c->value[1], 0, m->levels[1]);
    *tires = clampInt(c->value[2], 0, m->levels[2]);
    *paint = c->value[3];
    logLevel(5, "Added cars: garage: %s races with booster %i, engine %i, tires %i, paint %i\n", m->id, *booster,
             *reson, *tires, *paint);
}

void modGarageFreeLook(int look)
{
    s_freeLook = look;
}

const char *modGarageText(int which)
{
    /* the PS2 game's text 3686 ("This upgrade can't be installed on the current car.", LANGUAGE\ENGLISH.TBL), ours
     * in the other languages */
    static const char *const cant[4] = {"This upgrade can't be installed on this car.",
                                        "Ez a fejleszt\xc3\xa9s nem szerelhet\xc5\x91 fel erre az aut\xc3\xb3ra.",
                                        "\xd0\xad\xd1\x82\xd0\xbe \xd1\x83\xd0\xbb\xd1\x83\xd1\x87\xd1\x88\xd0\xb5\xd0"
                                        "\xbd\xd0\xb8\xd0\xb5 \xd0\xbd\xd0\xb5\xd0\xbb\xd1\x8c\xd0\xb7\xd1\x8f \xd1\x83"
                                        "\xd1\x81\xd1\x82\xd0\xb0\xd0\xbd\xd0\xbe\xd0\xb2\xd0\xb8\xd1\x82\xd1\x8c \xd0"
                                        "\xbd\xd0\xb0 \xd1\x8d\xd1\x82\xd1\x83 \xd0\xbc\xd0\xb0\xd1\x88\xd0\xb8\xd0"
                                        "\xbd\xd1\x83.",
                                        "Tego ulepszenia nie mo\xc5\xbcna zamontowa\xc4\x87 w tym aucie."};
    static char out[0x100];
    if (which != 0)
        return "";
    luaTextToGame(cant[luaLangIndex() & 3], out, sizeof(out));
    return out;
}
