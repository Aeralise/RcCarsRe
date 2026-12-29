/* Texture manager (0x46d290 - 0x46e330), see tex.h. Folder search: the folders added by texAddPath
 * (`<folder>\<name>.csi`), the preferred one first; tio decides whether a file is in a pack or on the disk. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "modfs.h"
#include "placeholder.h"
#include "weather.h"
#include "texpar.h"
#ifdef RC_NATIVE_RENDER
#include "texdepth.h"
#endif
#include "plat.h"
#include "tex.h"

#ifdef _M_IX86
typedef char texture_size_check[sizeof(TEXTURE) == 0xac ? 1 : -1];
#endif

#define TEX_PATHS 12

TEXTURE *g_texBlack;                /* 0x1476390 */
TEXTURE *g_texWhite;                /* 0x1476368 */
int g_texError;                     /* 0x147636c */

static TEXERRPROC s_onError;        /* 0x147635c */
static TEXTURE *s_tex;              /* 0x147639c */
static int s_count;                 /* 0x1476374 */
static int s_freeHint;              /* 0x1476508 */
static unsigned char *s_driverData; /* 0x1476380 */
static int s_driverDataSize;        /* 0x147638c */
static int s_driverOn;              /* 0x147637c */
static int s_inited;                /* 0x1476354 */
static void *s_driverP3, *s_driverP4; /* 0x1476358, 0x1476378 */
static int (*s_lock)(TEXTURE *, int, void *);   /* 0x1476394 */
static int (*s_use)(TEXTURE *);     /* 0x564538 */
static void *s_afterUse;            /* 0x1476398 */
static struct {
    int quality;                    /* 0x14763a8 */
    char *dir;                      /* 0x14763ac */
} s_paths[TEX_PATHS];
static int s_preferred = -1;        /* 0x56454c */
static char s_path[MAX_PATH];       /* 0x1476408 */
/* rebuild only (src\modern\placeholder.c): per texture entry, bit 0 while its picture is the placeholder (the
 * texture then wraps whatever its GLTX clamp bits say, drvTexAddress); bit 1 (modern texture depth, texMarkModel):
 * a 3D model's texture */
static unsigned char *s_ph;

/* rebuild only: the texture's picture is the placeholder of a file that exists nowhere */
int texIsPlaceholder(const TEXTURE *t)
{
    return t && s_ph && t->index >= 0 && t->index < s_count && (s_ph[t->index] & 1);
}

static void setPlaceholder(TEXTURE *t, int on)
{
    if (t && s_ph && t->index >= 0 && t->index < s_count)
        s_ph[t->index] = (unsigned char)((s_ph[t->index] & ~1u) | (on ? 1u : 0u));
}

/* rebuild only (modern texture depth, src\modern\texdepth.c): the texture is a 3D model's (gmDbTexture) */
void texMarkModel(TEXTURE *t)
{
    if (t && s_ph && t->index >= 0 && t->index < s_count)
        s_ph[t->index] |= 2;
}

int texIsModel(const TEXTURE *t)
{
    return t && s_ph && t->index >= 0 && t->index < s_count && (s_ph[t->index] & 2);
}

/* rebuild only: a caller that set the placeholder's picture itself (texSetPicture clears the mark) */
void texMarkPlaceholder(TEXTURE *t)
{
    setPlaceholder(t, 1);
}

/* rebuild only: the stand-in picture of a texture file found nowhere (NULL: placeholders off); logged once per
 * entry */
static csiPICTURE *placeholderPicture(TEXTURE *t, const char *name, int w, int h, int logAlways)
{
    csiPICTURE *pic;
    if (!phOn() || !(pic = phTexturePicture(w, h)))
        return NULL;
    if (logAlways || !texIsPlaceholder(t))
        logMsg("txm: texture %s not found, placeholder used", name);
    setPlaceholder(t, 1);
    return pic;
}

/* @ 0x5098d0  the null driver */
static int nullDriver(TEXTURE *tex, int op)
{
    (void)tex;
    (void)op;
    return 1;
}

static TEXPROC s_proc = nullDriver; /* 0x564534 */

/* @ 0x46d7e0 */
static int nullUse(TEXTURE *tex)
{
    (void)tex;
    return 0;
}

int texUse(TEXTURE *tex)
{
    return (s_use ? s_use : nullUse)(tex);
}

/* (rebuild only, for the log) the texture slots in use and their number */
int texUsedCount(void)
{
    int i, n = 0;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0])
            n++;
    return n;
}

int texSlotCount(void)
{
    return s_count;
}

/* @ 0x46d290  count entries, plus the 1 x 1 "black" and "white" textures */
int texInit(TEXERRPROC onError, int count)
{
    imPIXEL px = {0.0f, 0.0f, 0.0f, 0.0f};
    int i;
    s_onError = onError;
    s_count = count;
    s_tex = (TEXTURE *)memCalloc((size_t)count, sizeof(TEXTURE));
    if (!s_tex)
        return 0;
    s_ph = (unsigned char *)memCalloc((size_t)count, 1);    /* (rebuild only, see s_ph) */
    for (i = 0; i < count; i++)
        s_tex[i].index = i;
    g_texBlack = texCreateColor("black", 1, 1, 1, CSI_RGB565, 0x400, 9, &px);
    px.r = px.g = px.b = px.a = 1.0f;
    g_texWhite = texCreateColor("white", 1, 1, 1, CSI_RGB565, 0x400, 9, &px);
    return g_texBlack && g_texWhite;
}

/* @ 0x46d390 */
void texTerm(void)
{
    int i;
    texClearPaths();
    if (!s_tex)
        return;
    texDriverOff();
    texDestroyAll();
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0])
            texDestroy(&s_tex[i]);
    memFree(s_tex);
    s_tex = NULL;
    memFree(s_ph);
    s_ph = NULL;
    memFree(s_driverData);
    s_driverData = NULL;
    s_inited = 0;
}

/* @ 0x46d420  a driver: dataSize bytes of driver data per texture (the first pointer of it is the texture) */
void texSetDriver(int dataSize, TEXPROC proc, void *p3, void *p4, void *lockProc)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0]) {
            if (s_tex[i].state & TEXS_UPLOADED)
                s_proc(&s_tex[i], TEXOP_RELEASE);
            s_proc(&s_tex[i], TEXOP_DESTROY);
        }
    memFree(s_driverData);
    s_driverData = NULL;
    for (i = 0; i < s_count; i++)
        s_tex[i].driver = NULL;
    s_driverData = (unsigned char *)memCalloc((size_t)dataSize, (size_t)s_count);
    s_driverDataSize = dataSize;
    if (!s_driverData)
        return;
    for (i = 0; i < s_count; i++) {
        s_tex[i].driver = (void **)(s_driverData + (size_t)i * dataSize);
        s_tex[i].driver[0] = &s_tex[i];
    }
    s_proc = proc ? proc : nullDriver;
    s_driverP3 = p3;
    s_driverP4 = p4;
    s_lock = (int (*)(TEXTURE *, int, void *))lockProc;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0])
            s_proc(&s_tex[i], TEXOP_CREATE);
    s_inited = 1;
}

/* @ 0x46d5a0  empty an entry, keeping its index and driver data pointer (driver data cleared) */
static void texClear(TEXTURE *t)
{
    void **drv = t->driver;
    int index = t->index;
    setPlaceholder(t, 0);
    memset(t, 0, sizeof(*t));
    if (drv)
        memset(drv, 0, (size_t)s_driverDataSize);
    t->driver = drv;
    t->index = index;
}

/* @ 0x46d5e0 */
int texDriverOn(void)
{
    texDriverOff();
    if (!s_proc(NULL, TEXOP_ON))
        return 0;
    s_driverOn = 1;
    if (g_texWhite)
        texLoad(g_texWhite, NULL);
    if (g_texBlack)
        texLoad(g_texBlack, NULL);
    return 1;
}

/* @ 0x46d630 */
void texDriverOff(void)
{
    if (s_driverOn) {
        texUnloadAll();
        s_proc(NULL, TEXOP_OFF);
        s_driverOn = 0;
    }
}

/* @ 0x46d670 */
void texSetUseProcs(int (*use)(TEXTURE *), void *after)
{
    s_use = use ? use : nullUse;
    s_afterUse = after;
}

/* @ 0x46d780 */
void texFrameBegin(void)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0])
            s_tex[i].state &= ~TEXS_USED;
    s_proc(NULL, TEXOP_FRAME);
}

/* @ 0x46d7d0 */
void texFrameEnd(void)
{
    s_proc(NULL, TEXOP_FRAME_END);
}

/* @ 0x46d7f0  a texture folder with its quality id (the original also trims a trailing separator from a local
 * copy, then stores the untrimmed name) */
int texAddPath(const char *dir, int quality)
{
    int i;
    if (!dir || !*dir || !quality)
        return 0;
    for (i = 0; i < TEX_PATHS; i++)
        if (!s_paths[i].quality) {
            s_paths[i].dir = memStrdup(dir);
            if (!s_paths[i].dir)
                return 0;
            s_paths[i].quality = quality;
            return 1;
        }
    return 0;
}

/* @ 0x46d8b0 */
void texClearPaths(void)
{
    int i;
    for (i = 0; i < TEX_PATHS; i++) {
        memFree(s_paths[i].dir);
        s_paths[i].dir = NULL;
        s_paths[i].quality = 0;
    }
    s_preferred = -1;
}

/* @ 0x46d8f0  the first folder (the preferred one first) that has <name>.csi */
static const char *findFile(const char *name, int *quality)
{
    int i;
    if (!name)
        return NULL;
    if (phTestMissing(name))        /* (rebuild only: the test aid RCCARSRE_MISSING, src\modern\placeholder.c) */
        return NULL;
    if (modsOn()) {                 /* modern: a mod's texture wins in every folder, whatever the quality (modfs.c) */
        for (i = -1; i < TEX_PATHS; i++) {
            int k = i < 0 ? s_preferred : i;
            if (k < 0 || !s_paths[k].quality || (i >= 0 && k == s_preferred))
                continue;
            _snprintf(s_path, sizeof(s_path), "%s\\%s.csi", s_paths[k].dir, name);
            s_path[sizeof(s_path) - 1] = 0;
            if (modsExists(s_path)) {
                if (quality)
                    *quality = s_paths[k].quality;
                return s_path;
            }
        }
    }
    if (s_preferred != -1) {
        _snprintf(s_path, sizeof(s_path), "%s\\%s.csi", s_paths[s_preferred].dir, name);
        s_path[sizeof(s_path) - 1] = 0;
        if (tioFileExists(s_path)) {
            if (quality)
                *quality = s_paths[s_preferred].quality;
            return s_path;
        }
    }
    for (i = 0; i < TEX_PATHS; i++) {
        if (!s_paths[i].quality || i == s_preferred)
            continue;
        _snprintf(s_path, sizeof(s_path), "%s\\%s.csi", s_paths[i].dir, name);
        s_path[sizeof(s_path) - 1] = 0;
        if (tioFileExists(s_path)) {
            if (quality)
                *quality = s_paths[i].quality;
            return s_path;
        }
    }
    return NULL;
}

/* (modern Weather, src\modern\weather.c: in rain and storm a mod's "<name>_rain" stands in for the texture, the PS2
 * levels' rainy skies of the extension mod) */
const char *texFindFile(const char *name, int *quality)
{
    const char *alt = weatherTexAlt(name), *f;
    if (alt && modsOn() && (f = findFile(alt, quality)) != NULL)
        return f;
    return findFile(name, quality);
}

/* the picture of the file texFindFile gave for name. Modern (mods, modfs.c): when a mod's file can't be read or
 * decoded, modfs takes it out of the lookup and the search runs again, so the game's own file is read instead
 * (2026-11-15, the user's rule: a mod never leaves a texture missing) */
static csiPICTURE *loadPicture(const char *name, const char *path, int *quality)
{
    csiPICTURE *pic = texParTake(path);     /* (modern TexThreads: decoded ahead by texLoadAll's workers, texpar.c) */
    if (!pic)
        pic = csiLoadPicture(path);
    if (!pic && modsOn() && (path = texFindFile(name, quality)) != NULL) {
        pic = csiLoadPicture(path);
        logLevel(2, "txm: %s: the mod's file failed, %s %s\n", name, path, pic ? "read instead" : "can't be read either");
    }
    if (pic && path) {              /* (modern Weather: a dry sky made rainy, weather.c) */
        csiPICTURE *wet = weatherSkyPicture(name, path, pic);
        if (wet) {
            csiDestroyImage(pic);
            pic = wet;
        }
    }
    return pic;
}

/* @ 0x46da00  find or create the texture; flags & 6: the file must exist, & 4: load its picture now */
TEXTURE *texCreate(const char *name, unsigned state, unsigned flags)
{
    csiPICTURE *pic = NULL;
    TEXTURE *t;
    int quality, missing = 0;
    if (!name || !*name)
        return NULL;
    if (flags & (TEXF_FIND | TEXF_LOAD)) {
        const char *path = texFindFile(name, &quality);
        if (!path) {
            if (!phOn())
                return NULL;
            missing = 1;            /* (rebuild only: the texture is made, its picture the placeholder) */
        } else if ((flags & TEXF_LOAD) && !(pic = loadPicture(name, path, &quality)))
            return NULL;
    }
    if (!(flags & TEXF_FROM_END) && (t = texFind(name)) != NULL) {
        t->state |= state;
        t->flags |= flags;
        if (pic)
            texSetPicture(t, pic, 0);   /* the original keeps this copy too (it is not destroyed) */
        else if (missing && (flags & TEXF_LOAD) && !t->pic && (pic = placeholderPicture(t, name, 512, 512, 0))) {
            texSetPicture(t, pic, 0);
            csiDestroyImage(pic);
            setPlaceholder(t, 1);
        }
        return t;
    }
    t = texAlloc(name, flags);
    if (t) {
        t->state |= state;
        if (missing && (flags & TEXF_LOAD))
            pic = placeholderPicture(t, name, 512, 512, 0);
        if (pic) {
            texSetPicture(t, pic, (int)(flags >> 5 & 1));
            csiDestroyImage(pic);
            if (missing)
                setPlaceholder(t, 1);
        }
        return t;
    }
    csiDestroyImage(pic);
    return NULL;
}

/* @ 0x46dae0  a texture of one colour */
TEXTURE *texCreateColor(const char *name, int w, int h, int mips, int format, unsigned state, unsigned flags,
                        const imPIXEL *px)
{
    TEXTURE *t;
    csiHEADER hd;
    csiPICTURE *pic;
    if (!(flags & TEXF_FROM_END) && texFind(name))
        return NULL;
    t = texCreate(name, state, flags | TEXF_KEEP);
    if (!t)
        return NULL;
    memset(&hd, 0, sizeof(hd));
    hd.width = (unsigned)w;
    hd.height = (unsigned)h;
    hd.mips = (unsigned)mips;
    csiHeaderApplyFormat(&hd, format);
    pic = csiCreateImage(&hd);
    if (!pic) {
        texDestroy(t);
        return NULL;
    }
    if (px)
        csiFill(pic, 0, px);
    t->pic = pic;
    return t;
}

/* @ 0x46dbc0 */
int texDestroy(TEXTURE *t)
{
    int i;
    if (!t)
        return 0;
    if (t->state & TEXS_UPLOADED)
        s_proc(t, TEXOP_RELEASE);
    s_proc(t, TEXOP_DESTROY);
    csiDestroyImage(t->pic);
    t->pic = NULL;
    csiDestroyImage(t->copy);
    t->copy = NULL;
    csiDestroyImage(t->pic8c);
    t->pic8c = NULL;
    csiDestroyImage(t->pic90);
    t->pic90 = NULL;
    for (i = 0; i < 6; i++) {
        csiDestroyImage(t->faces[i]);
        t->faces[i] = NULL;
    }
    setPlaceholder(t, 0);
    if (s_ph && t->index >= 0 && t->index < s_count)
        s_ph[t->index] = 0;         /* (rebuild only: the model mark too) */
    memset(t->name, 0, sizeof(t->name));
    t->surface = 0;
    t->state = 0;
    t->flags = 0;
    t->source = 0;
    return 1;
}

/* @ 0x46dc80  the number that failed */
int texDestroyAll(void)
{
    int i, failed = 0;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0] && !texDestroy(&s_tex[i]))
            failed++;
    return failed;
}

/* @ 0x46dcd0  load the picture if needed and upload it; check (optional) may refuse the texture.
 * g_texError: 1 no file, 2 bad file, 3 no memory for the copy, 5 cube face missing, 8 refused, 0xc no texture,
 * 0xd upload failed */
int texLoad(TEXTURE *t, TEXPROC check)
{
    const char *path;
    int i, fmt;
    if (!t) {
        g_texError = 0xc;
        return 0;
    }
    g_texError = 0;
    if (t->state & TEXS_UPLOADED)
        return 1;
    if (t->flags & TEXF_MANUAL)
        return 0;
    if (!t->pic) {
        int ph = 0;
        path = texFindFile(t->name, &t->source);
        if (!path) {
            /* (rebuild only: a file found nowhere gets the placeholder, src\modern\placeholder.c) */
            if (!(t->pic = placeholderPicture(t, t->name, 512, 512, 0))) {
                g_texError = 1;
                return 0;
            }
            ph = 1;
        } else
            t->pic = loadPicture(t->name, path, &t->source);
        if (!t->pic) {
            g_texError = 2;
            return 0;
        }
        if (!ph)
            setPlaceholder(t, 0);
        if (t->flags & TEXF_COPY) {
            csiDestroyImage(t->copy);
            t->copy = csiDuplicateImage(t->pic);
            if (!t->copy) {
                csiDestroyImage(t->pic);
                t->pic = NULL;
                g_texError = 3;
                return 0;
            }
        }
        if (t->state & TEXS_CUBE)
            for (i = 0; i < 6; i++) {
                char face[0x34];
                csiDestroyImage(t->faces[i]);
                t->faces[i] = NULL;
                _snprintf(face, sizeof(face), "%s.%i", t->name, i + 1);
                face[sizeof(face) - 1] = 0;
                /* (rebuild only: a face found nowhere, or every face of a cube whose own file is missing, is the
                 * placeholder of the cube's size: a checkerboard cube) */
                path = ph ? NULL : texFindFile(face, NULL);
                if (!path)
                    t->faces[i] = placeholderPicture(t, face, (int)t->pic->h.width, (int)t->pic->h.width, !ph);
                if (!(path ? (t->faces[i] = loadPicture(face, path, NULL)) : t->faces[i])) {
                    g_texError = 5;
                    return 0;
                }
            }
    }
    t->width = (int)t->pic->h.width;
    t->height = (int)t->pic->h.height;
    t->memory = csiGetRequestMem(&t->pic->h, 2);
    t->uScale = 256.0f;
    t->vScale = 256.0f;
    if (t->height < t->width)
        t->vScale = (float)((double)(float)t->height * 256.0 / (double)(float)t->width);
    else if (t->width < t->height)
        t->uScale = (float)((double)(float)t->width * 256.0 / (double)(float)t->height);
    if (check && !check(t, TEXOP_UPLOAD)) {
        texUnload(t);
        g_texError = 8;
        return 0;
    }
    { extern unsigned g_hitchCount[4]; g_hitchCount[0]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    t->state |= TEXS_UPLOADED;
    fmt = csiHeaderCheckFormat(&t->pic->h);
    switch (fmt) {
    case CSI_ARGB8888: case CSI_ARGB4444: case CSI_A8: case CSI_ARGB8332: case CSI_ARGB1555: case CSI_AI44:
    case CSI_AI88:
        if (fmt == CSI_ARGB8888 && t->pic->h.reserved04 == CSI_MOD_OPAQUE)
            break;                  /* (modern: a mod's opaque picture, see CSI_MOD_OPAQUE) */
        t->state |= TEXS_ALPHA;
        break;
    }
    if (!s_proc(t, TEXOP_UPLOAD)) {
        if (!g_texError)
            g_texError = 0xd;
        return 0;
    }
    if (!(t->flags & TEXF_KEEP)) {
        csiDestroyImage(t->pic);
        t->pic = NULL;
    }
    return 1;
}

/* @ 0x46df40  the n-th texture in use */
TEXTURE *texGetByIndex(int n)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0] && n-- == 0)
            return &s_tex[i];
    return NULL;
}

/* (modern TexThreads, src\modern\texpar.c) the paths texLoadAll's texLoad calls will read, in their order (a
 * texture's own picture, then its cube faces), handed to the decoding workers; 0 when they don't run */
static int prefetch(unsigned flags)
{
    const char **list;
    char **own;
    int i, f, n = 0, cap = 0, on;
    if (!modsOn() || texParThreads() < 2)
        return 0;
    for (i = 0; i < s_count; i++)
        cap += (s_tex[i].state & TEXS_CUBE) ? 7 : 1;
    if (!cap || !(own = (char **)memCalloc((size_t)cap, sizeof(char *))))
        return 0;
    for (i = 0; i < s_count && n < cap; i++) {
        TEXTURE *t = &s_tex[i];
        const char *path;
        if (!t->name[0] || (t->flags & TEXF_MANUAL) || (flags && !(flags & t->flags)) ||
            (t->state & TEXS_UPLOADED) || t->pic)
            continue;
        if (!(path = texFindFile(t->name, NULL)))
            continue;               /* (the placeholder, and its cube faces too) */
        logLevel(6, "txm: %s: %s\n", t->name, path);
        own[n++] = memStrdup(path);
        if (t->state & TEXS_CUBE)
            for (f = 0; f < 6 && n < cap; f++) {
                char face[0x34];
                _snprintf(face, sizeof(face), "%s.%i", t->name, f + 1);
                face[sizeof(face) - 1] = 0;
                if ((path = texFindFile(face, NULL)) != NULL)
                    own[n++] = memStrdup(path);
            }
    }
    list = (const char **)own;
    on = texParBegin(list, n);
    for (i = 0; i < n; i++)
        memFree(own[i]);
    memFree(own);
    return on;
}

/* @ 0x46df90  load every texture (flags: only those with one of these TEXF_ bits); the number that failed */
int texLoadAll(TEXPROC check, unsigned flags)
{
    int i, failed = 0, loaded = 0;
    int64_t t0 = platCounter(), hz;
    int par = prefetch(flags);
    for (i = 0; i < s_count; i++) {
        TEXTURE *t = &s_tex[i];
        if (!t->name[0] || (t->flags & TEXF_MANUAL) || (flags && !(flags & t->flags)))
            continue;
        loaded++;
        if (!texLoad(t, check)) {
            if (s_onError)
                s_onError(t, g_texError);
            failed++;
        }
    }
    if (par)
        texParEnd();
    hz = platCounterFreq();
    if (modsOn())                   /* (rebuild only: the load's time, for TexThreads) */
        logLevel(2, "txm: %i texture(s) loaded in %i ms (%s)\n", loaded,
                 hz ? (int)((platCounter() - t0) * 1000 / hz) : 0, par ? "decoded in parallel" : "serial");
    return failed;
}

#ifdef RC_NATIVE_RENDER
/* (native renderer, src\native\nload.c) texLoadAll in pieces, one a frame, so the loading screen lives; the relief companions
 * of these textures are made by the workers (texDepthAsync), the last piece waits for them */
static int s_stepAt = -1, s_stepPar;

void texLoadAllStop(void)
{
    if (s_stepAt < 0)
        return;
    texDepthCollect(1);
    texDepthAsync(0);
    if (s_stepPar)
        texParEnd();
    s_stepAt = -1;
}

int texLoadAllStep(TEXPROC check, unsigned flags, int ms, float *share)
{
    static int failed, loaded, most;
    static int64_t t0;
    int n;
    int64_t t = platCounter(), hz = platCounterFreq();
    if (s_stepAt < 0) {
        s_stepAt = failed = loaded = most = 0;
        t0 = t;
        s_stepPar = prefetch(flags);
        texDepthAsync(1);
    }
    for (; s_stepAt < s_count; s_stepAt++) {
        TEXTURE *x = &s_tex[s_stepAt];
        if (!x->name[0] || (x->flags & TEXF_MANUAL) || (flags && !(flags & x->flags)))
            continue;
        if ((platCounter() - t) * 1000 > (int64_t)ms * hz) {
            *share = 0.7f * (float)s_stepAt / (float)s_count;
            return -1;
        }
        loaded++;
        if (!texLoad(x, check)) {
            if (s_onError)
                s_onError(x, g_texError);
            failed++;
        }
    }
    if ((n = texDepthCollect(0)) > 0) {
        most = n > most ? n : most;
        *share = 0.7f + 0.25f * (1.0f - (float)n / (float)most);
        platSleep(1);
        return -1;
    }
    texDepthAsync(0);
    if (s_stepPar)
        texParEnd();
    logLevel(2, "txm: %i texture(s) loaded in %i ms (%s, in pieces)\n", loaded, (int)((platCounter() - t0) * 1000 / hz),
             s_stepPar ? "decoded in parallel" : "read by the main thread");
    s_stepAt = -1;
    *share = 1.0f;
    return failed;
}
#endif

/* @ 0x46e020 */
int texUnload(TEXTURE *t)
{
    if (t && (t->state & TEXS_UPLOADED)) {
        s_proc(t, TEXOP_RELEASE);
        t->state &= ~TEXS_UPLOADED;
        return 1;
    }
    return 0;
}

/* @ 0x46e060 */
int texUnloadAll(void)
{
    int i, n = 0;
    for (i = 0; i < s_count; i++)
        if (s_tex[i].name[0] && !(s_tex[i].flags & TEXF_MANUAL) && texUnload(&s_tex[i]))
            n++;
    return n;
}

/* @ 0x46e0b0  replace the picture with a copy of pic (keep: TEXF_KEEP) */
int texSetPicture(TEXTURE *t, const csiPICTURE *pic, int keep)
{
    if (!t)
        return 0;
    if (t->state & TEXS_UPLOADED)
        texUnload(t);
    setPlaceholder(t, 0);           /* (rebuild only; a placeholder's caller marks it again) */
    csiDestroyImage(t->pic);
    t->pic = NULL;
    csiDestroyImage(t->copy);
    t->copy = NULL;
    if (!pic)
        return 1;
    t->source = 0;
    t->pic = csiDuplicateImage(pic);
    if (!t->pic) {
        t->flags &= ~TEXF_KEEP;
        return 0;
    }
    if (t->flags & TEXF_COPY) {
        t->copy = csiDuplicateImage(pic);
        if (!t->copy) {
            csiDestroyImage(t->pic);
            t->pic = NULL;
            return 0;
        }
    }
    if (keep)
        t->flags |= TEXF_KEEP;
    t->width = (int)t->pic->h.width;
    t->height = (int)t->pic->h.height;
    return 1;
}

/* @ 0x46e180 */
TEXTURE *texFind(const char *name)
{
    int i;
    if (!name)
        return NULL;
    for (i = 0; i < s_count; i++)
        if (!_stricmp(s_tex[i].name, name))
            return &s_tex[i];
    return NULL;
}

/* @ 0x46e1e0  a free entry (from the hint, or from the end with TEXF_FROM_END), named, created in the driver */
TEXTURE *texAlloc(const char *name, unsigned flags)
{
    int i;
    for (;;) {
        TEXTURE *t = NULL;
        if (!(flags & TEXF_FROM_END)) {
            for (i = s_freeHint; i < s_count; i++)
                if (!s_tex[i].name[0]) {
                    t = &s_tex[i];
                    break;
                }
        } else {
            for (i = s_count - 1; i >= 0; i--)
                if (!s_tex[i].name[0]) {
                    t = &s_tex[i];
                    break;
                }
        }
        if (t) {
            s_freeHint = i + 1;
            texClear(t);
            lstrcpynA(t->name, name, sizeof(t->name));
            t->unk68 = -1;
            t->unk64 = -1;
            t->flags |= flags;
            if (!s_proc(t, TEXOP_CREATE)) {
                t->name[0] = 0;
                return NULL;
            }
            return t;
        }
        if (s_freeHint < 1)
            return NULL;
        s_freeHint = 0;
    }
}
