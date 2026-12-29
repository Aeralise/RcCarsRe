/* The engine's database steps (0x48e120 - 0x48e9e0): _GM_INIT_DATABASE loads the first existing `Database` file of
 * config.gm (RCCars.sb) as the database root; _GM_INIT_DBTEX makes a texture of every GLTX object in it (the
 * pictures embedded in the database, like the fonts albet16 and cock_num, go with them; the others are loaded
 * from the texture folders later). */
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "tex.h"
#include "tio.h"
#include "modfs.h"
#include "mod.h"
#include "gmr.h"

/* @ 0x48e120  _GM_INIT_DATABASE; the original also links the user procedure 0x48e9e0 to the DESC class and adds
 * (the DESC user procedure 0x48e9e0 comes with the levels) */
int gmInitDatabase(void)
{
    const char *path;
    MODOBJ *root;
    int i;
    logLevel(3, "Initialize database...\n");
    for (i = 0;; i++) {
        path = pathGet("DB", i, 0);
        if (!path)
            return 0;
        if (platFileAttr(path) != PLAT_ATTR_NONE || modsExists(path))   /* modern: or a mod's */
            break;
    }
    if (!tioInitFile(path, 5)) {
        logErr("Can't open %s", path);
        return 0;
    }
    root = modbLoadFile(NULL, 0, NULL, NULL, NULL);
    tiohTermHandle(tioGetHandle());
    if (!root) {
        logErr("Can't load %s", path);
        return 0;
    }
    modSetDBRoot(root);
    {                                   /* the database's folder for the external files */
        char dir[MAX_PATH], *slash;
        lstrcpynA(dir, path, sizeof(dir));
        if ((slash = strrchr(dir, '\\')) != NULL)
            slash[1] = 0;
        else
            dir[0] = 0;
        modAddExtPath(dir);
    }
    return 1;
}

/* the shutdown of _GM_INIT_DATABASE (0x48e250) */
void gmTermDatabase(void)
{
    modSetDBRoot(NULL);
}

/* @ 0x48e8d0  texture state and flags from a GLTX object's header */
void gltxTexBits(const MODOBJ *o, unsigned *state, unsigned *flags)
{
    unsigned f = o->flags10;
    if (f & 0x2000)
        *flags |= TEXF_DB;
    if (o->flags & 0x1000)
        *flags |= TEXF_MANUAL;
    if (o->flags14 & 8)
        *flags |= TEXF_PRELOAD;
    if ((f & 0x8000) || ((const MODGLTX *)o)->pic)
        *flags |= TEXF_KEEP;
    if (o->parent && o->parent->cls == MOD_MODL && (o->parent->flags10 & 2))
        *flags |= TEXF_DB;
    if (f & 0x80000)
        *state |= 0x400;
    if (f & 4)
        *state |= 1;                /* clamp u */
    if (f & 8)
        *state |= 2;                /* clamp v */
    if (f & 0x1000) {               /* lightmap */
        *state |= 0x10;
        if (((const MODGLTX *)o)->pic) {
            *state |= 0x800;
            *flags |= TEXF_COPY;
        }
    }
    if (f & 0x10000)
        *state |= 0x40;
    if (f & 0x20000)
        *state |= TEXS_CUBE;
    if (f & 0x100000)
        *state |= 0x1000;
    if (f & 0x400000)
        *state |= 0x4000;
    if (f & 0x40000)
        *state |= 0x2000;
    if (f & 0x200000)
        *state |= 0x8000;
}

/* @ 0x4dfa20  the surface bits of a texture from its GLTX object */
int gltxSurfaceBits(const MODOBJ *o, TEXTURE *t)
{
    unsigned f = o->flags14, b = 0;
    if (f & 0x10)
        b |= 1;
    if (f & 0x20)
        b |= 2;
    if (f & 0x40)
        b |= 4;
    if (f & 0x80)
        b |= 8;
    if (f & 0x100)
        b |= 0x10;
    if (f & 0x200)
        b |= 0x20;
    if (f & 0x800)
        b |= 0x80;
    if (f & 0x400)
        b |= 0x100;
    t->surface = (f & 0x1000) ? b | 0x200 : b;
    return 1;
}

/* @ 0x48e430  param: {state, flags} every texture starts with */
int gmDbTexture(MODOBJ *o, int msg, void *param)
{
    const unsigned *base = (const unsigned *)param;
    (void)msg;
    if (o->cls == MOD_GLTX) {
        unsigned state = base[0], flags = base[1], f = o->flags10;
        TEXTURE *t;
        gltxTexBits(o, &state, &flags);
        t = texCreate(o->name, state, flags);
        if (!t) {                   /* (rebuild only: say which and why the map's load stops) */
            logErr("Textures: %s can't be made (%i of %i texture slots used)", o->name, texUsedCount(), texSlotCount());
            return 0;
        }
        texMarkModel(t);            /* (rebuild only: modern texture depth takes the models' textures) */
        if (f & 0x800000)
            t->detail = 1;
        else if (f & 0x1000000)
            t->detail = 2;
        else if (f & 0x2000000)
            t->detail = 3;
        else if (f & 0x4000000)
            t->detail = 4;
        else if (f & 0x8000000)
            t->detail = 5;
        else if (f & 0x10000000)
            t->detail = 6;
        if (!gltxSurfaceBits(o, t))
            return 0;
        if (flags & TEXF_COPY)
            cfgGetInt("Video", "VIDEO_LMBrightness", &t->lmBrightness);
        if (((const MODGLTX *)o)->pic)
            texSetPicture(t, ((const MODGLTX *)o)->pic, 1);
    }
    return modForAllChild(o, gmDbTexture, param);
}

/* _GM_INIT_DBTEX */
int gmInitDbTextures(void)
{
    unsigned base[2] = {0, TEXF_DB};
    return modForAllChild(modGetDBRoot(), gmDbTexture, base);
}
