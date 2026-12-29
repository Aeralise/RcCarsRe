/* Cars, bodies and skins added by mods (modern, not in the original game: the user's wishes 2026-11-18; Lua API 1.6:
 * rc.registerCar, rc.registerBody, rc.registerSkin; docs\modding\LUA_SCRIPTING.en.md "Added cars, bodies and
 * skins"). src\modern\modcars.c.
 *
 *  - An added CAR has a chassis of its own on one of the game's three cars: it has that base car's physics,
 *    sounds, upgrades and place in the player's profile (nothing new is saved; unless it is sold in the garage,
 *    see below), and its own models.
 *  - A BODY is another body for one of the game's cars or for an added car: the same chassis, physics and
 *    upgrades, another look. Like a car it is a set of models in a database file of the mod (<model>,
 *    <model>LOD1 .. 3), so the game's own files are not replaced.
 *  - A SKIN is one more paint for a car's own body or for an added body: one texture (two for the game's Buggy and
 *    Warhammer, whose bodies have an A and a B texture).
 * The Quick race's car chooser lists the game's cars, each followed by its added bodies, then the added cars with
 * theirs; a Skin row picks the paint. The choices are kept in memory only. With nothing registered every hook
 * returns at once and the game behaves as without it.
 *
 * The garage (Lua API 1.15, the user's wish 2026-11-21): a car or body registered with a price is SOLD in the
 * garage like the game's cars: it is bought for the profile's cash, its booster / engine / tires levels (as many as
 * the mod gives, at most the game's three; prices and descriptions of its own) are bought and fitted there, and it
 * must be owned to race it in the Quick race and the championship (a script's rc.startRace may still drive it).
 * What a profile bought of them is kept apart from its .scp, in <Saves>\ModCars\<profile>.ini (the .scp format
 * stays the original's; its cash is the only value of the .scp that changes, as with the game's own purchases).
 * [Mods] ModGarage=0 switches it off: then every look is free with its car, as before 1.15. */
#ifndef MODCARS_H
#define MODCARS_H

struct R3DINST;
struct PLAYER;
struct PLAYERCAR;

#define MODCAR_MAX 16
#define MODBODY_MAX 48
#define MODSKIN_MAX 1024            /* (96 until 2026-12-10: Aeralise's 20 cars with alt colours ran out) */
#define MODSKIN_LOOK_MAX 256        /* the skins one look lists (its own paints + the registered ones) */

#define MODCAR_SOUNDS 48
#define MODCAR_UPTEXT 160           /* an upgrade level's description (UTF-8) */

typedef struct MODCAR {             /* an added car, and (isBody) an added body: the same record */
    char id[32];
    char name[4][64];               /* UTF-8 by language (en, hu, ru, pl); "" missing */
    char desc[4][256];
    int base;                       /* a car: 0 .. 2, the game's car whose physics, sounds and upgrades it has */
    char car[32];                   /* a body: the car it belongs to: "1" .. "3" (the game's) or an added car's id */
    char file[128];                 /* the mod's database, from the game folder ("RCCarsDB\\mycar.sb") */
    char model[24];                 /* the models' name in it */
    char skin[40];                  /* the paints' textures: <skin>1 .. <skin><paints> ("" none) */
    int paints;                     /* 0 .. 8 */
    char owner[260];                /* the mod (modfs's name) and whether it is a zip */
    int ownerZip;
    int nPhys;                      /* a car: its own physics settings over the base car's (physics = {..}) */
    struct {
        char key[20];               /* carset.c carProfileSet's names */
        short index;
        float value;
    } phys[96];
    int soundCar;                   /* 0 the base car's sound set; 1 .. 3: that game car's (sound = ..) */
    int nSounds;                    /* single sounds played from other files (sounds = {..}) */
    struct {
        char from[40];              /* the game's sound name (the car's own, or the Overkill's for any car) */
        char to[40];                /* the file's name in Sound\ (without extension) */
    } sounds[MODCAR_SOUNDS];
    /* (API 1.15) the garage; the parts in the profile's order: 0 booster, 1 engine (resonator), 2 tires */
    int price;                      /* the garage's price; -1 not sold (free with its car, as before 1.15) */
    int levels[3];                  /* how many levels of the part the garage sells (0 .. 3) */
    int levelPrice[3][3];           /* their prices; -1 the base car's (championship.ini, as the game's garage) */
    char upText[3][3][4][MODCAR_UPTEXT];    /* their descriptions by language; "" the game's own part text */
} MODCAR;

typedef struct MODSKIN {
    char name[4][64];
    char car[32];                   /* "1" .. "3" or an added car's id; with body "" its own body */
    char body[32];                  /* an added body's id, "" none */
    char tex[2][40];                /* the texture (A), and the B texture of the game's Buggy / Warhammer */
    char owner[260];
    int ownerZip;
} MODSKIN;

/* a look: what the chooser picks. -1 .. -3 never used; 0 .. 2 the game's cars, 100 + n the added car n,
 * 200 + n the added body n */
#define LOOK_CAR 100
#define LOOK_BODY 200

int modCarRegister(const MODCAR *c);                /* 1 ok (a car of the same id is replaced) */
int modBodyRegister(const MODCAR *b);
int modSkinRegister(const MODSKIN *s);
void modCarUnregisterOwner(const char *owner, int zip);    /* the mod's cars, bodies and skins */
int modCarCount(void);                              /* added cars + bodies + skins: 0 = nothing to do */
const MODCAR *modCarGet(int i);
int modCarFind(const char *id);

/* the chooser: the looks in its order (the game's cars each with its bodies, then the added cars with theirs) */
int modLookList(int *looks, int max);
int modLookFind(const char *id);                    /* an added car's or body's id as its look, -1 none */
int modLookBase(int look);                          /* the game's car 0 .. 2 it drives as, -1 no such look */
void modLookName(int look, char *out, int size);    /* an added car's / body's name, the game's code page; "" for
                                                     * the game's cars (they have their own texts) */
int modLookSelected(void);                          /* the chosen look (0 .. 2 after a game car was chosen) */
void modLookSelect(int look);
/* the skins of a look: the count (the game's four paints / the body's own, then the registered ones), a skin's
 * name, the choice (-1: the profile's paint) */
int modSkinCount(int look);
void modSkinName(int look, int skin, char *out, int size);
int modSkinSelected(void);
void modSkinSelect(int skin);

/* the race: the look of a racer of this kind and car, -1 the game's own with nothing to change: the local
 * player's car in the single player modes when the chosen look drives as that car (test aids RCCARSRE_MODCAR=<id
 * of a car or body>, RCCARSRE_MODSKIN=<n>) */
int modCarForRacer(int kind, int car);
/* the prototype's name: part 0 the car, 1 .. 3 its LOD models, 4 its antenna; the game's ("Car2LOD1") for look
 * -1 / 0 .. 2 */
void modCarProtoName(int look, int car, int part, char *out, int size);
/* the physics settings' profile of the look (carset.h; made from the base car's and the car's own values at every
 * call), 0: the base car's own */
int modCarProfile(int look);
/* the sounds of a look (a body without sound settings of its own sounds as its added car): which game car's
 * channels (model: the car's own), and the file name a sound of those channels is played from (NULL: its own) */
int modCarSoundModel(int look, int model);
const char *modCarSoundName(int look, const char *name);
/* the chosen skin (else the paint `paint`) on an instance of the look */
void modCarPaint(int look, struct R3DINST *inst, int paint);
/* the menus' preview instance of an added car / body (made at the first call, kept until modCarPreviewFree);
 * NULL for the game's cars */
struct R3DINST *modCarPreview(int look);
void modCarPreviewFree(void);
/* the look's paint `paint` (one of its own paints) on an instance, whatever the Quick race's Skin row chose */
void modCarPaintOwn(int look, struct R3DINST *inst, int paint);
/* (API 1.19) an added car model's tyre texture by the tyre upgrade: <tex>, <tex>_2 .. <tex>_4 */
int modCarTiresSet(const char *model, const char *tex);
void modCarTiresApply(struct R3DINST *inst, int tire);  /* after carSetup: tire 0 .. 3 */
int modLookPaints(int look);                        /* its own paints (the game's cars: 4) */
void modLookDesc(int look, char *out, int size);    /* an added car's / body's description, the game's code page */
/* ---- the network races (2026-12-04, the user: multiplayer with the extension mod) ----
 * a look travels as its id (the player's 'LOOK' in gmnet.c): the id of an added car / body ("" for the game's
 * cars), whether the local profile may drive it in the lobby (a look sold in the garage only when bought), and a
 * racer's look from a record's id: the look when this machine has it and it drives as `car`, else -1 (the game's
 * own car: a player without the mod sees the base car) */
const char *modLookId(int look);
int modLookNetOk(int look);
int modCarForNet(const char *id, int car);
/* (2026-12-10, the user: a skin pack the others have too is synced in multiplayer) a registered skin travels as its
 * two texture names (the player's 'MSKN', MODSKIN_NETID bytes: A at 0, B at 40): skin n of the look's list (own
 * paints first) gives its id (0: one of the look's own paints, no id); a look's skin with that id here, -1 none;
 * skin n of the look's list on an instance */
#define MODSKIN_NETID 80
int modSkinNetId(int look, int skin, char *id);
int modSkinNetFind(int look, const char *id);
void modCarPaintSkin(int look, struct R3DINST *inst, int skin);

/* ---- the garage (API 1.15) ---- */
int modGarageOn(void);                              /* [Mods] ModGarage and a look with a price registered */
int modGarageSold(int look);                        /* the added car / body is sold in the garage */
/* the garage's car list: the game's cars (0, 2, 1) each followed by its sold bodies, then the sold added cars with
 * theirs */
int modGarageList(int *looks, int max);
/* a look's record in profile p (owned, booster, engine, tires, paint as the .scp's PLAYERCAR): the game's cars
 * p->cars[look], a sold look its own of <Saves>\ModCars (an empty one until bought); NULL for other looks */
struct PLAYERCAR *modGarageRec(struct PLAYER *p, int look);
int modGarageSave(struct PLAYER *p);                /* the profile's ModCars file written (1 ok; game cars: 1) */
void modGarageReset(struct PLAYER *p);              /* every sold look of p forgotten (a new profile, New championship) */
void modGarageDelete(struct PLAYER *p);             /* the profile is deleted: its ModCars file too */
int modGarageLevels(int look, int part);            /* the levels the garage sells of part 0 .. 2 (game cars 3) */
int modGarageCarPrice(int look, int *out);          /* the price (0x49fce0 for the game's cars) */
int modGarageCarSellPrice(int look, int *out);      /* the bare car's sale (price * 0.9 truncated, as 0x49fd30) */
int modGaragePartPrice(int look, int part, int level, int *out);        /* level 0 .. 2: the price of level + 1 */
int modGaragePartSellPrice(int look, int part, int level, int *out);
int modGarageSellValue(struct PLAYER *p, int look); /* the car with its upgrades sold (0x4d64f0's sum) */
/* a sold look's purchases (the game's cars: garageprice.c); 1 done. The purchase is written to the ModCars file
 * before it counts: when that fails nothing changes (0). The caller saves the profile (its cash) afterwards. */
int modGarageBuy(struct PLAYER *p, int look);
int modGarageSell(struct PLAYER *p, int look);
int modGarageUpgradeBuy(struct PLAYER *p, int look, int part, int level);
int modGarageUpgradeSell(struct PLAYER *p, int look, int part);
int modGarageOwnsOther(struct PLAYER *p, int look); /* the profile owns a sold look other than `look` */
/* the level's description of the look's own (1), else 0 (the game's part text stays) */
int modGaragePartText(int look, int part, int level, char *out, int size);
/* the garage's preview of a sold look with the parts and paint of record c (NULL: none) */
struct R3DINST *modGaragePreview(int look, const struct PLAYERCAR *c);
/* the race's car `car` (0 .. 2) of the current profile owned: the chosen look's own record when it is sold (and
 * the race is not a script's), else the game's car's */
int modGarageCarOwned(struct PLAYER *p, int car);
/* the local player's racer of look `look`: its parts and paint from the look's record when it is sold */
void modGarageRacerParts(int look, int *booster, int *reson, int *tires, int *paint);
void modGarageFreeLook(int look);                   /* a script's race: this look is driven whether owned or not */
const char *modGarageText(int which);               /* the garage's own texts (the game's code page): 0 "can't be
                                                     * installed on this car" */

#endif
