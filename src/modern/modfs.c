/* Mod support (not in the original game, a modern addition switched by RcCarsRe.ini [Mods] Mods=1; docs\MODDING.md).
 *
 * Mods are folders mods\<name>\ and archives mods\<name>.zip in the exe's folder and in the game's folder. Their
 * files carry the game's relative paths (Sound\cp_reset.au, Textures.1\sand.csi, Settings\..., Language\...); the
 * table built here maps every such path (lower case, backslashes) to the mod that has it. The load order is a list
 * whose top wins (2026-11-15, with the main menu's Mods screen, src\game\menumods.c): the ModOrder names first, in
 * their order (the first one wins every conflict), then the mods it does not name by name (case-insensitive; the
 * first by name wins among them); of a folder and an archive of the same name the folder comes first. ModsDisabled
 * names are listed (for the Mods screen) but not loaded. Inside, s_mods is kept the other way round (the last one
 * wins), so a higher index is a higher priority.
 *
 * tio (src\tio\tio.c tioInitFile, tiopack.c tioLoadFile / tioFileExists / tioFindFile) asks here first, so every
 * reader of the game sees the mod's file in place of the pack's or the disk's, without knowing; the readers that
 * use fopen / GetFileAttributes / DirectShow directly ask through modsFopen / modsExists / modsDiskPath. Requests
 * are full paths: the part after the game folder (g_sysDir) is the key; paths outside it are never modded.
 *
 * Formats: a request for X.csi is also served by X.png (WIC), X.dds (dds.c) or X.hdr / X.exr (modimg.c: a high
 * dynamic range picture brought into 8 bits a channel, e.g. an HDRI sky, 2026-11-20), converted to an ARGB8888 .csi of
 * the picture's own size (no limit but D3D11's 16384); X.N.csi (N 1 .. 6, the faces of a cube texture) also by the
 * N-th face of a cube map X.dds; a request in Textures.<q>\ also by the same file in Textures\ (every quality).
 * A sound request (.au / .wav / .mp3 / .ogg) is served by any of the four, converted to a RIFF WAVE PCM for the
 * DirectSound loader, or to a temporary .wav for the music player.
 *
 * A mod file that cannot be read, unpacked or decoded is marked bad and never offered again: the game's own file is
 * read instead (the user's rule, 2026-11-15). A mod's own .csi is checked and repaired where it can be (fixCsi).
 * The table can be built again while the game runs (modsRescan, the Mods screen's live Apply: modreload.c), and the
 * folders listed alone (modsListScan, the screen's Refresh).
 *
 * Never modded: the player saves (Players\, *.scp), the ghost records (GhostRecords\) and the settings store
 * RCCars.crs, which the game writes back. Nothing is ever written into the mods or the game's folders; temporary
 * files go to %TEMP%\RcCarsRe_mods_<pid>\ and are deleted at the exit. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tio.h"
#include "modern.h"
#ifdef RC_NATIVE_RENDER
#include "material.h"
#endif
#include "modfs.h"
#include "modconv.h"
#include "inflate.h"
#include "dds.h"
#include "csi.h"
#include "font.h"

enum {                              /* what the first bytes of a file say */
    KIND_RAW, KIND_CSI, KIND_PNG, KIND_DDS, KIND_DDSCUBE, KIND_WAVE, KIND_SUNAU, KIND_MP3, KIND_OGG, KIND_BAD,
    KIND_HDR                        /* a Radiance .hdr or an OpenEXR .exr (modimg.c imgHdrDecode) */
};

typedef struct MODINFO {
    char name[MAX_PATH];            /* without .zip */
    char path[MAX_PATH];            /* the folder (with a trailing backslash) or the archive */
    int zip;
    int place;                      /* 0 the mods folder next to the exe, 1 the game folder's */
    int off;                        /* not loaded: ModsDisabled, or Mods=0 */
    int disabled;                   /* named by ModsDisabled */
    int counted;                    /* the counts below are known (modsReport, or countOff for the off ones) */
    int files, replaces, added, hidden, ignored, bad;
    char version[MODS_VERSION_MAX]; /* its mod.ini's [Mod] Version ("" none; modsVersion) */
    char title[MODS_TEXT_MAX];      /* its mod.ini's [Mod] Name (UTF-8; "" none: the folder's / archive's name) */
    char author[MODS_TEXT_MAX];     /* its mod.ini's [Mod] Author (UTF-8; "" none) */
} MODINFO;

typedef struct MODFILE {
    char *key;                      /* relative path, lower case, backslashes */
    char *name;                     /* as in the mod (for the log and the folder mods' files) */
    int mod;                        /* index into s_mods: the load order, a higher one wins */
    int kind;                       /* KIND_* */
    int method;                     /* zip: 0 stored, 8 deflated */
    unsigned localOff, compSize, size, crc;
    unsigned stamp;                 /* a folder mod's file: its last write time (folded), for modsFileSig */
} MODFILE;

static MODINFO *s_mods;
static int s_nMods;
static MODFILE *s_files;
static int s_nFiles;
static char s_root[MAX_PATH];       /* the game folder, as GetFullPathName gives it, with a trailing backslash */
static int s_rootLen;
static char s_tempDir[MAX_PATH];
static int s_tempCount;
static char s_dirs[2][MAX_PATH];    /* the two mods folders (the exe's, the game's; "" when the same) */

static const char *const s_texExt[] = {"csi", "png", "dds", "hdr", "exr", NULL};
static const char *const s_sndExt[] = {"au", "wav", "mp3", "ogg", NULL};

int modsOn(void)
{
    return s_nFiles > 0;
}

/* ---- names ---- */

static void lowerSlashes(char *s)
{
    for (; *s; s++) {
        if (*s == '/')
            *s = '\\';
        else if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s - 'A' + 'a');
    }
}

static const char *extOf(const char *s)
{
    const char *dot = strrchr(s, '.'), *sl = strrchr(s, '\\');
    return dot && (!sl || dot > sl) ? dot + 1 : "";
}

static const char *const *groupOf(const char *ext)
{
    int i;
    for (i = 0; s_texExt[i]; i++)
        if (!_stricmp(ext, s_texExt[i]))
            return s_texExt;
    for (i = 0; s_sndExt[i]; i++)
        if (!_stricmp(ext, s_sndExt[i]))
            return s_sndExt;
    return NULL;
}

/* the key of a full path (relative to the game folder), 0 when outside it */
static int relKey(const char *path, char *key, int size)
{
    char full[MAX_PATH * 2];
    DWORD n;
    if (!path || !*path || !s_rootLen)
        return 0;
    n = platFullPath(path, full, sizeof(full));
    if (!n || n >= sizeof(full))
        return 0;
    if ((int)n <= s_rootLen || _strnicmp(full, s_root, (size_t)s_rootLen))
        return 0;
    lstrcpynA(key, full + s_rootLen, size);
    lowerSlashes(key);
    return key[0] != 0;
}

/* the saves and the settings store the game writes back */
static int blocked(const char *key)
{
    return !strncmp(key, "players\\", 8) || !_stricmp(extOf(key), "scp") || !strncmp(key, "ghostrecords\\", 13) ||
           !strcmp(key, "rccars.crs") || !strcmp(key, "rccars.crs.bak");
}

static int cmpFile(const void *a, const void *b)
{
    const MODFILE *x = (const MODFILE *)a, *y = (const MODFILE *)b;
    int c = strcmp(x->key, y->key);
    return c ? c : x->mod - y->mod;
}

/* the winning (highest mod) entry of a key that can be used, NULL none */
static MODFILE *findKey(const char *key)
{
    int lo = 0, hi = s_nFiles - 1, at = -1;
    while (lo <= hi) {                      /* the last entry with the key */
        int mid = (lo + hi) / 2, c = strcmp(s_files[mid].key, key);
        if (c <= 0) {
            if (!c)
                at = mid;
            lo = mid + 1;
        } else
            hi = mid - 1;
    }
    for (; at >= 0 && !strcmp(s_files[at].key, key); at--)
        if (s_files[at].kind != KIND_BAD)
            return &s_files[at];
    return NULL;
}

/* the mod file that serves a request key (*face: the cube face of a cube DDS, else -1), NULL none. Candidates: the
 * key, its other formats, the Textures\ alias, the cube face; the highest mod wins, then the order listed. */
static MODFILE *resolveKey(const char *key, int audioAlt, int *face)
{
    char cand[MAX_PATH], base[MAX_PATH];
    const char *ext = extOf(key);
    const char *const *grp = groupOf(ext);
    MODFILE *best = NULL, *f;
    int bestFace = -1, pass, i;
    if (face)
        *face = -1;
    if (blocked(key))
        return NULL;
    if (grp == s_sndExt && !audioAlt)
        grp = NULL;
    for (pass = 0; pass < 2; pass++) {      /* 0 the key's own folder, 1 the Textures\ alias of Textures.<q>\ */
        const char *k = key;
        char alias[MAX_PATH];
        if (pass == 1) {
            if (strncmp(key, "textures.", 9) || !strchr(key + 9, '\\'))
                break;
            _snprintf(alias, sizeof(alias), "textures%s", strchr(key + 9, '\\'));
            alias[sizeof(alias) - 1] = 0;
            k = alias;
        }
        lstrcpynA(base, k, sizeof(base));
        if (grp)
            base[strlen(base) - strlen(ext) - 1] = 0;
        for (i = 0; i < (grp ? 8 : 1); i++) {
            if (!grp)
                lstrcpynA(cand, k, sizeof(cand));
            else if (i == 0)
                _snprintf(cand, sizeof(cand), "%s.%s", base, ext);
            else if (grp[i - 1] && _stricmp(grp[i - 1], ext))
                _snprintf(cand, sizeof(cand), "%s.%s", base, grp[i - 1]);
            else
                continue;
            cand[sizeof(cand) - 1] = 0;
            f = findKey(cand);
            if (f && (!best || f->mod > best->mod)) {
                best = f;
                bestFace = -1;
            }
        }
        if (grp == s_texExt) {              /* X.N.csi: face N of a cube map X.dds */
            size_t n = strlen(base);
            if (n > 2 && base[n - 2] == '.' && base[n - 1] >= '1' && base[n - 1] <= '6') {
                _snprintf(cand, sizeof(cand), "%.*s.dds", (int)(n - 2), base);
                cand[sizeof(cand) - 1] = 0;
                f = findKey(cand);
                if (f && f->kind == KIND_DDSCUBE && (!best || f->mod > best->mod)) {
                    best = f;
                    bestFace = base[n - 1] - '1';
                }
            }
        }
        if (best)
            break;                          /* the own folder's file before the alias */
    }
    if (face)
        *face = bestFace;
    return best;
}

static MODFILE *resolve(const char *path, int audioAlt, int *face)
{
    char key[MAX_PATH];
    if (!s_nFiles || !relKey(path, key, sizeof(key)))
        return NULL;
    return resolveKey(key, audioAlt, face);
}

int modsExists(const char *path)
{
    return resolve(path, 1, NULL) != NULL;
}

/* ---- reading a mod file ---- */

static unsigned rd16(const unsigned char *p)
{
    return p[0] | p[1] << 8;
}

static unsigned rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static FILE *openUtf(const char *path)
{
    return fopen(path, "rb");
}

/* the data offset of an archived file (after its local header) */
static int zipDataPos(FILE *f, const MODFILE *e, long long *pos)
{
    unsigned char h[30];
    if (_fseeki64(f, e->localOff, SEEK_SET) || fread(h, 1, 30, f) != 30 || rd32(h) != 0x04034b50u)
        return 0;
    *pos = (long long)e->localOff + 30 + rd16(h + 26) + rd16(h + 28);
    return 1;
}

/* the first max bytes of a file (fewer when it is shorter), for the format check */
static int readHead(const MODFILE *e, unsigned char *out, int max)
{
    const MODINFO *m = &s_mods[e->mod];
    char path[MAX_PATH * 2];
    FILE *f;
    int n = 0;
    if (!m->zip) {
        _snprintf(path, sizeof(path), "%s%s", m->path, e->name);
        path[sizeof(path) - 1] = 0;
        if (!(f = openUtf(path)))
            return 0;
        n = (int)fread(out, 1, (size_t)max, f);
        fclose(f);
        return n;
    }
    if (!(f = fopen(m->path, "rb")))
        return 0;
    {
        long long pos;
        if (zipDataPos(f, e, &pos) && !_fseeki64(f, pos, SEEK_SET)) {
            if (e->method == 0)
                n = (int)fread(out, 1, (size_t)(e->size < (unsigned)max ? e->size : (unsigned)max), f);
            else {
                unsigned cn = e->compSize < 0x10000 ? e->compSize : 0x10000;
                unsigned char *c = (unsigned char *)memAlloc(cn ? cn : 1);
                size_t got = 0;
                if (c && fread(c, 1, cn, f) == cn) {
                    infRaw(c, cn, out, (size_t)max, &got);   /* stops when out is full: the head is valid */
                    n = (int)got;
                }
                memFree(c);
            }
        }
    }
    fclose(f);
    return n;
}

/* the whole file (+ a zero byte); NULL with the reason logged (quiet: not logged; a texture decoding thread,
 * texpar.c, whose failures the main thread then reads again the serial way) */
static unsigned char *readFile(const MODFILE *e, unsigned *size, int quiet)
{
    const MODINFO *m = &s_mods[e->mod];
    char path[MAX_PATH * 2];
    unsigned char *d = NULL;
    FILE *f;
    if (!m->zip) {
        long long n;
        _snprintf(path, sizeof(path), "%s%s", m->path, e->name);
        path[sizeof(path) - 1] = 0;
        if (!(f = openUtf(path))) {
            if (!quiet)
                logMsg("Mods: %s: %s can't be opened", m->name, e->name);
            return NULL;
        }
        _fseeki64(f, 0, SEEK_END);
        n = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        if (n < 0 || n > 0x7ffffff0LL || !(d = (unsigned char *)memAlloc((size_t)n + 1)) ||
            fread(d, 1, (size_t)n, f) != (size_t)n) {
            if (!quiet)
                logMsg("Mods: %s: %s can't be read", m->name, e->name);
            memFree(d);
            fclose(f);
            return NULL;
        }
        fclose(f);
        d[n] = 0;
        *size = (unsigned)n;
        return d;
    }
    if (!(f = fopen(m->path, "rb"))) {
        if (!quiet)
            logMsg("Mods: %s can't be opened", m->path);
        return NULL;
    }
    {
        long long pos;
        unsigned char *c = NULL;
        int ok = 0;
        if (zipDataPos(f, e, &pos) && !_fseeki64(f, pos, SEEK_SET) && e->size < 0x7ffffff0u &&
            (d = (unsigned char *)memAlloc((size_t)e->size + 1)) != NULL) {
            if (e->method == 0)
                ok = fread(d, 1, e->size, f) == e->size;
            else if ((c = (unsigned char *)memAlloc(e->compSize ? e->compSize : 1)) != NULL &&
                     fread(c, 1, e->compSize, f) == e->compSize) {
                size_t got = 0;
                ok = infRaw(c, e->compSize, d, e->size, &got) && got == e->size;
            }
            if (ok && infCrc32(0, d, e->size) != e->crc) {
                if (!quiet)
                    logMsg("Mods: %s: %s has a wrong CRC (damaged archive)", m->name, e->name);
                ok = 0;
            }
        }
        memFree(c);
        fclose(f);
        if (!ok) {
            if (!quiet)
                logMsg("Mods: %s: %s can't be unpacked", m->name, e->name);
            memFree(d);
            return NULL;
        }
        d[e->size] = 0;
        *size = e->size;
        return d;
    }
}

static unsigned char *readRaw(MODFILE *e, unsigned *size)
{
    return readFile(e, size, 0);
}

static void markBad(MODFILE *e, const char *why)
{
    logMsg("Mods: %s: %s can't be decoded (%s); the game's own file is used", s_mods[e->mod].name, e->name, why);
    e->kind = KIND_BAD;
    s_mods[e->mod].bad++;
}

/* readRaw; a file that can't be read is not offered again (the caller reads the game's own file instead) */
static unsigned char *readAll(MODFILE *e, unsigned *size)
{
    unsigned char *d = readRaw(e, size);
    if (!d) {
        logMsg("Mods: %s: %s: the game's own file is used", s_mods[e->mod].name, e->name);
        e->kind = KIND_BAD;
        s_mods[e->mod].bad++;
    }
    return d;
}

/* ---- conversions ---- */

/* a PNG / HDR / DDS picture's .csi (kind: the file's KIND_*); NULL with the reason in err. Touches nothing shared
 * (a texture decoding thread runs it too, texpar.c). */
static void *decodePicture(const MODFILE *e, int kind, const unsigned char *d, unsigned n, int face, unsigned *size,
                           char *err, int errSize)
{
    void *csi = NULL;
    if (kind == KIND_PNG || kind == KIND_HDR) {
        unsigned char *px = NULL;
        int w, h;
        if (kind == KIND_HDR ? !imgHdrDecode(d, n, &w, &h, &px, err, errSize) :
            !imgWicDecode(d, n, &w, &h, &px, err, errSize))
            return NULL;
        csi = imgMakeCsi(w, h, &px, 1, size);
        logLevel(5, "Mods: %s: %s decoded (%s %ix%i)\n", s_mods[e->mod].name, e->name,
                 kind == KIND_HDR ? "HDR" : "PNG", w, h);
        memFree(px);
    } else {
        DDSIMAGE img;
        if (!ddsDecode(d, n, &img, err, errSize))
            return NULL;
        if (face < 0)
            face = 0;
        if (face >= img.faces)
            face = img.faces - 1;
        csi = imgMakeCsi(img.width, img.height, img.level[face], img.mips, size);
        logLevel(5, "Mods: %s: %s decoded (DDS %s %ix%i, %i level(s)%s, face %i)\n", s_mods[e->mod].name, e->name,
                 img.format, img.width, img.height, img.mips, img.faces == 6 ? ", cube" : "", face);
        ddsFree(&img);
    }
    if (!csi)
        lstrcpynA(err, "out of memory", errSize);
    return csi;
}

static void *pictureToCsi(MODFILE *e, const unsigned char *d, unsigned n, int face, unsigned *size)
{
    char err[160];
    void *csi = decodePicture(e, e->kind, d, n, face, size, err, sizeof(err));
    if (!csi)
        markBad(e, err);
    return csi;
}

/* a mod's own .csi checked as the game's reader (csi.c csiLoadPictureMem, the header check 0x4452c0) will read
 * it, and made readable where it can be (2026-11-15, the user's HDUI mod: 512 x 512 ARGB files whose header still
 * says 8 mip levels of the 128 x 128 original but which hold only the first): a mip count of 0 is taken as 1, one
 * above the format's 10 as 10; when the file holds fewer levels than its header says, an ARGB8888 picture gets the
 * missing levels made (2 x 2 average, as for PNG / DDS), another format keeps the levels it has. NULL (the reason
 * in why) when not even the first level is there: the game's own file is read then. */
static void *fixCsi(MODFILE *e, unsigned char *d, unsigned n, unsigned *size, char *why, int whySize)
{
    csiHEADER h;
    unsigned pos, need, have = 0, i, want;
    if (n < sizeof(h)) {
        lstrcpynA(why, "shorter than a CSI header", whySize);
        return NULL;
    }
    memcpy(&h, d, sizeof(h));
    if (h.magic != CSI_MAGIC || h.headerSize != 0xa0 || h.dataOffset < 0xa0 || !h.width || !h.height || !h.bpp ||
        h.bpp > 16 || h.width > 16384 || h.height > 16384) {
        _snprintf(why, (size_t)whySize, "bad CSI header (size %u, data at %u, %u x %u, %u bytes a pixel)",
                  h.headerSize, h.dataOffset, h.width, h.height, h.bpp);
        why[whySize - 1] = 0;
        return NULL;
    }
    want = h.mips ? (h.mips > CSI_MAX_MIPS ? CSI_MAX_MIPS : h.mips) : 1;
    pos = h.dataOffset;
    need = h.width * h.height;
    for (i = 0; i < want && need; i++, need >>= 2) {
        unsigned long long end = (unsigned long long)pos + (unsigned long long)need * h.bpp;
        if (end > n)
            break;
        pos = (unsigned)end;
        have++;
    }
    if (!have) {
        _snprintf(why, (size_t)whySize, "%u x %u CSI with %u bytes of pixels: not even its first level", h.width,
                  h.height, n > h.dataOffset ? n - h.dataOffset : 0);
        why[whySize - 1] = 0;
        return NULL;
    }
    if (have == h.mips) {
        *size = n;
        return d;                   /* as it is */
    }
    if (have < want && csiHeaderCheckFormat(&h) == CSI_ARGB8888 && h.dataOffset == 0xa0) {
        unsigned char *lv[CSI_MAX_MIPS];
        void *csi;
        pos = 0xa0;
        need = h.width * h.height;
        for (i = 0; i < have; i++, need >>= 2) {
            lv[i] = d + pos;
            pos += need * 4;
        }
        csi = imgMakeCsi((int)h.width, (int)h.height, lv, (int)have, size);
        if (csi) {
            logMsg("Mods: %s: %s: its header says %u mip level(s), the file holds %u: the missing ones are made",
                   s_mods[e->mod].name, e->name, h.mips, have);
            memFree(d);
            return csi;
        }
    }
    logMsg("Mods: %s: %s: its header says %u mip level(s), the file holds %u: read with %u", s_mods[e->mod].name,
           e->name, h.mips, have, have);
    ((csiHEADER *)d)->mips = have;
    *size = n;
    return d;
}

void *modsLoad(const char *path, unsigned *size)
{
    char key[MAX_PATH];
    const char *want;
    MODFILE *e;
    unsigned char *d;
    unsigned n = 0;
    int face;
    if (!s_nFiles || !relKey(path, key, sizeof(key)) || !(e = resolveKey(key, 1, &face)))
        return NULL;
    if (!(d = readAll(e, &n)))
        return NULL;
    want = extOf(key);
    if (groupOf(want) == s_texExt && !_stricmp(want, "csi") && (e->kind == KIND_PNG || e->kind == KIND_DDS ||
                                                                e->kind == KIND_DDSCUBE || e->kind == KIND_HDR)) {
        void *csi = pictureToCsi(e, d, n, face, size);  /* (with tioLoadFile's zero byte after it) */
        memFree(d);
        return csi;
    }
    if (e->kind == KIND_CSI && !_stricmp(want, "csi")) {
        char why[160];
        unsigned cn = 0;
        void *csi = fixCsi(e, d, n, &cn, why, sizeof(why));
        if (!csi) {
            memFree(d);
            markBad(e, why);
            return NULL;
        }
        if (size)
            *size = cn;
        return csi;
    }
    if (groupOf(want) == s_sndExt && (!_stricmp(want, "au") || !_stricmp(want, "wav") || _stricmp(want, extOf(e->key)))) {
        char err[160];
        int converted = 0;
        unsigned wn = 0;
        unsigned char *w = (unsigned char *)sndMakeWave(d, n, extOf(e->key), &wn, &converted, err, sizeof(err));
        memFree(d);
        if (!w) {
            markBad(e, err);
            return NULL;
        }
        if (converted)
            logLevel(5, "Mods: %s: %s converted to a %u-byte WAVE\n", s_mods[e->mod].name, e->name, wn);
        *size = wn;
        return w;
    }
    if (size)
        *size = n;
    return d;
}

/* ---- the parallel texture decoding (2026-12-03, src\modern\texpar.c) ---- */

/* the mod file that serves a texture path (a .csi request), for modsTexLoad; 0 when no mod serves it. The main
 * thread only: the lookup reads the table that markBad changes. */
int modsTexRef(const char *path, MODTEXREF *r)
{
    char key[MAX_PATH];
    MODFILE *e;
    int face;
    memset(r, 0, sizeof(*r));
    if (!s_nFiles || !relKey(path, key, sizeof(key)) || _stricmp(extOf(key), "csi") ||
        !(e = resolveKey(key, 1, &face)))
        return 0;
    r->entry = e;
    r->face = face;
    r->kind = e->kind;
    return 1;
}

/* modsLoad's bytes of the file modsTexRef found, on any thread: nothing shared is changed and nothing logged on a
 * failure (NULL: the caller then loads the path the serial way, which logs it and takes the file out) */
void *modsTexLoad(const MODTEXREF *r, unsigned *size)
{
    const MODFILE *e = (const MODFILE *)r->entry;
    unsigned char *d;
    unsigned n = 0;
    if (!e || !(d = readFile(e, &n, 1)))
        return NULL;
    if (r->kind == KIND_PNG || r->kind == KIND_DDS || r->kind == KIND_DDSCUBE || r->kind == KIND_HDR) {
        char err[160];
        void *csi = decodePicture(e, r->kind, d, n, r->face, size, err, sizeof(err));
        memFree(d);
        return csi;
    }
    if (r->kind == KIND_CSI) {
        char why[160];
        unsigned cn = 0;
        void *csi = fixCsi((MODFILE *)e, d, n, &cn, why, sizeof(why));
        if (!csi) {
            memFree(d);
            return NULL;
        }
        *size = cn;
        return csi;
    }
    *size = n;
    return d;
}

/* ---- temporary files (never in the mods or the game's folders) ---- */

static int tempPath(const char *name, char *out)
{
    const char *base = strrchr(name, '\\');
    if (!s_tempDir[0]) {
        char t[MAX_PATH];
        if (!platTempDir(t, sizeof(t)))
            return 0;
        _snprintf(s_tempDir, sizeof(s_tempDir), "%sRcCarsRe_mods_%lu\\", t, (unsigned long)platProcessId());
        s_tempDir[sizeof(s_tempDir) - 1] = 0;
        platMkdir(s_tempDir);
    }
    _snprintf(out, MAX_PATH, "%s%04i_%s", s_tempDir, s_tempCount++, base ? base + 1 : name);
    out[MAX_PATH - 1] = 0;
    return 1;
}

static int writeFile(const char *path, const void *d, unsigned n)
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f)
        return 0;
    ok = fwrite(d, 1, n, f) == n;
    fclose(f);
    if (!ok)
        platDeleteFile(path);
    return ok;
}

FILE *modsFopen(const char *path, const char *mode)
{
    char key[MAX_PATH], tmp[MAX_PATH], m[8];
    MODFILE *e;
    unsigned char *d;
    unsigned n;
    FILE *f;
    if (!s_nFiles || !mode || mode[0] != 'r' || !relKey(path, key, sizeof(key)) || !(e = resolveKey(key, 0, NULL)))
        return NULL;
    if (!s_mods[e->mod].zip) {
        char full[MAX_PATH * 2];
        _snprintf(full, sizeof(full), "%s%s", s_mods[e->mod].path, e->name);
        full[sizeof(full) - 1] = 0;
        return fopen(full, mode);
    }
    if (!(d = readAll(e, &n)))
        return NULL;
    f = NULL;
    if (tempPath(e->name, tmp) && writeFile(tmp, d, n)) {
        _snprintf(m, sizeof(m), "%sD", mode);       /* "D": deleted when closed */
        m[sizeof(m) - 1] = 0;
        f = fopen(tmp, m);
        if (!f)
            platDeleteFile(tmp);
    }
    memFree(d);
    return f;
}

int modsDiskPath(const char *path, char *out, int audio)
{
    char key[MAX_PATH], tmp[MAX_PATH];
    MODFILE *e;
    const char *ext;
    unsigned char *d;
    unsigned n;
    int playable;
    if (!s_nFiles || !relKey(path, key, sizeof(key)) || !(e = resolveKey(key, audio, NULL)))
        return 0;
    ext = extOf(e->key);
    /* DirectShow plays .mp3 and .wav by their extension; the other sound formats go through a .wav */
    playable = !audio || !_stricmp(ext, "mp3") || !_stricmp(ext, "wav");
    if (playable && !s_mods[e->mod].zip) {
        _snprintf(out, MAX_PATH, "%s%s", s_mods[e->mod].path, e->name);
        out[MAX_PATH - 1] = 0;
        return 1;
    }
    if (!(d = readAll(e, &n)))
        return 0;
    if (!playable) {
        char err[160];
        int conv;
        unsigned wn = 0;
        unsigned char *w = (unsigned char *)sndMakeWave(d, n, ext, &wn, &conv, err, sizeof(err));
        memFree(d);
        if (!w) {
            markBad(e, err);
            return 0;
        }
        d = w;
        n = wn;
        _snprintf(key, sizeof(key), "%s.wav", e->name);
        key[sizeof(key) - 1] = 0;
    } else
        lstrcpynA(key, e->name, sizeof(key));
    if (!tempPath(key, tmp) || !writeFile(tmp, d, n)) {
        memFree(d);
        return 0;
    }
    memFree(d);
    lstrcpynA(out, tmp, MAX_PATH);
    logLevel(5, "Mods: %s: %s for the player as %s\n", s_mods[e->mod].name, e->name, out);
    return 1;
}

/* ---- enumeration ---- */

static int maskMatch(const char *mask, const char *s)
{
    for (; *mask; mask++, s++) {
        if (*mask == '*') {
            for (; *s; s++)
                if (maskMatch(mask + 1, s))
                    return 1;
            return maskMatch(mask + 1, s);
        }
        if (!*s || (*mask != '?' && *mask != *s))  /* both lower case (relKey) */
            return 0;
    }
    return !*s;
}

int modsFindExtra(const char *mask, int index, char *name, int (*exists)(const char *path))
{
    char key[MAX_PATH], dir[MAX_PATH], fileMask[MAX_PATH], seen[64][MAX_PATH / 2];
    const char *sl;
    size_t dirLen;
    int i, nSeen = 0;
    if (!s_nFiles || index < 0 || !relKey(mask, key, sizeof(key)))
        return 0;
    sl = strrchr(key, '\\');
    dirLen = sl ? (size_t)(sl - key) + 1 : 0;
    memcpy(dir, key, dirLen);
    dir[dirLen] = 0;
    lstrcpynA(fileMask, key + dirLen, sizeof(fileMask));
    for (i = 0; i < s_nFiles; i++) {
        MODFILE *e = &s_files[i];
        char virt[MAX_PATH], full[MAX_PATH * 2];
        const char *const *grp;
        const char *fn;
        int k, hit = 0, j;
        if (e->kind == KIND_BAD || blocked(e->key) || strncmp(e->key, dir, dirLen) || strchr(e->key + dirLen, '\\'))
            continue;
        if (i + 1 < s_nFiles && !strcmp(s_files[i + 1].key, e->key))
            continue;                       /* only the winner of a key */
        fn = e->key + dirLen;
        grp = groupOf(extOf(fn));
        lstrcpynA(virt, fn, sizeof(virt));
        if (maskMatch(fileMask, virt))
            hit = 1;
        for (k = 0; !hit && grp && grp[k]; k++) {
            _snprintf(virt, sizeof(virt), "%.*s.%s", (int)(strlen(fn) - strlen(extOf(fn)) - 1), fn, grp[k]);
            virt[sizeof(virt) - 1] = 0;
            if (maskMatch(fileMask, virt))
                hit = 1;
        }
        if (!hit)
            continue;
        for (j = 0; j < nSeen && _stricmp(seen[j], virt); j++)
            ;
        if (j < nSeen)
            continue;
        _snprintf(full, sizeof(full), "%s%s%s", s_root, dir, virt);
        full[sizeof(full) - 1] = 0;
        if (exists && exists(full))
            continue;                       /* the game has it: tio lists it already */
        if (nSeen < 64)
            lstrcpynA(seen[nSeen++], virt, MAX_PATH / 2);
        if (index-- == 0) {
            /* the name as the mod writes it (its case), with the extension the mask matched */
            const char *own = strrchr(e->name, '\\');
            own = own ? own + 1 : e->name;
            if (!_stricmp(own, virt))
                lstrcpynA(name, own, 0x100);
            else
                _snprintf(name, 0x100, "%.*s.%s", (int)(strlen(own) - strlen(extOf(own)) - 1), own, extOf(virt));
            name[0xff] = 0;
            return 1;
        }
    }
    return 0;
}

/* ---- scanning ---- */

/* modern (2026-12-10): a mod's mod.ini, [Mod] Name / Author / Version (modfs.h) into its MODINFO */
static void readVersion(int mod, const MODFILE *e)
{
    MODINFO *m = &s_mods[mod];
    unsigned n = 0;
    unsigned char *d;
    char *s, *line, *next;
    int inMod = 0;
    m->version[0] = m->title[0] = m->author[0] = 0;
    if (e->size > 0x10000 || !(d = readFile(e, &n, 0)))
        return;
    s = (char *)d;
    if ((unsigned char)s[0] == 0xef && (unsigned char)s[1] == 0xbb && (unsigned char)s[2] == 0xbf)
        s += 3;                         /* (a UTF-8 mark) */
    for (line = s; line && *line; line = next) {
        char *eq, *k, *v, *end;
        next = strpbrk(line, "\r\n");
        if (next)
            *next++ = 0;
        while (*line == ' ' || *line == '\t')
            line++;
        if (*line == ';' || *line == '#' || !*line)
            continue;
        if (*line == '[') {
            inMod = !_strnicmp(line, "[Mod]", 5);
            continue;
        }
        if (!inMod || !(eq = strchr(line, '=')))
            continue;
        *eq = 0;
        for (k = eq; k > line && (k[-1] == ' ' || k[-1] == '\t'); k--)
            k[-1] = 0;
        if (_stricmp(line, "Version") && _stricmp(line, "Name") && _stricmp(line, "Author"))
            continue;
        for (v = eq + 1; *v == ' ' || *v == '\t' || *v == '"'; v++)
            ;
        for (end = v + strlen(v); end > v && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '"'); end--)
            ;
        *end = 0;
        for (k = v; *k; k++)            /* (no separators of the network list) */
            if ((unsigned char)*k < 0x20 || *k == '=')
                *k = '_';
        if (!_stricmp(line, "Version"))
            lstrcpynA(m->version, v, sizeof(m->version));
        else if (!_stricmp(line, "Name"))
            lstrcpynA(m->title, v, sizeof(m->title));
        else
            lstrcpynA(m->author, v, sizeof(m->author));
    }
    memFree(d);
    if (m->version[0] || m->title[0] || m->author[0])
        logLevel(5, "Mods: %s: mod.ini: name \"%s\", author \"%s\", version \"%s\"\n", m->name, m->title, m->author,
                 m->version);
}

static int addFile(int mod, const char *rel, int method, unsigned off, unsigned csize, unsigned size, unsigned crc,
                   int *cap)
{
    MODFILE *e;
    char key[MAX_PATH];
    const char *r = rel, *own = s_mods[mod].name;
    size_t ol = strlen(own);
    /* an archive of the mod's own folder (mods\X.zip holding X\Sound\...): that top folder is left out */
    if (!_strnicmp(r, own, ol) && (r[ol] == '\\' || r[ol] == '/'))
        r += ol + 1;
    while (*r == '\\' || *r == '/' || (r[0] == '.' && (r[1] == '\\' || r[1] == '/')))
        r += *r == '.' ? 2 : 1;
    if (!*r)
        return 0;
    lstrcpynA(key, r, sizeof(key));
    lowerSlashes(key);
    if (strstr(key, "..\\") || strchr(key, ':'))
        return 0;
    if (!strcmp(key, "mod.ini")) {  /* (modern: the mod's own description, not a game file) */
        MODFILE t;
        memset(&t, 0, sizeof(t));
        t.name = (char *)rel;
        t.mod = mod;
        t.method = method;
        t.localOff = off;
        t.compSize = csize;
        t.size = size;
        t.crc = crc;
        readVersion(mod, &t);
        return 0;
    }
    if (s_nFiles == *cap) {
        MODFILE *g = (MODFILE *)memRealloc(s_files, (size_t)(*cap + 256) * sizeof(MODFILE));
        if (!g)
            return 0;
        s_files = g;
        *cap += 256;
    }
    e = &s_files[s_nFiles];
    memset(e, 0, sizeof(*e));
    e->key = memStrdup(key);
    e->name = memStrdup(rel);
    if (!e->key || !e->name)
        return 0;
    {
        char *c;
        for (c = e->name; *c; c++)
            if (*c == '/')
                *c = '\\';
    }
    e->mod = mod;
    e->method = method;
    e->localOff = off;
    e->compSize = csize;
    e->size = size;
    e->crc = crc;
    s_nFiles++;
    s_mods[mod].files++;
    return 1;
}

static void scanFolder(int mod, const char *dir, const char *rel, int *cap, int depth)
{
    PLATFINDDATA fd;
    char mask[MAX_PATH * 2], sub[MAX_PATH];
    HANDLE h;
    if (depth > 16)
        return;
    _snprintf(mask, sizeof(mask), "%s%s*", dir, rel);
    mask[sizeof(mask) - 1] = 0;
    h = platFindFirst(mask, &fd);
    if (h == PLAT_FIND_NONE)
        return;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, ".."))
            continue;
        _snprintf(sub, sizeof(sub), "%s%s", rel, fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        if (fd.dwFileAttributes & PLAT_ATTR_DIR) {
            lstrcatA(sub, "\\");
            scanFolder(mod, dir, sub, cap, depth + 1);
        } else if (addFile(mod, sub, -1, 0, 0, fd.nFileSizeLow, 0, cap))
            s_files[s_nFiles - 1].stamp = fd.ftLastWriteTime.dwLowDateTime ^ fd.ftLastWriteTime.dwHighDateTime;
    } while (platFindNext(h, &fd));
    platFindClose(h);
}

static void scanZip(int mod, int *cap)
{
    MODINFO *m = &s_mods[mod];
    FILE *f = fopen(m->path, "rb");
    unsigned char tail[0x10000 + 22], *cd = NULL;
    long long size, from;
    unsigned count, cdSize, cdOff, i, p;
    int at = -1, k;
    if (!f) {
        logMsg("Mods: %s can't be opened", m->path);
        return;
    }
    _fseeki64(f, 0, SEEK_END);
    size = _ftelli64(f);
    from = size > (long long)sizeof(tail) ? size - (long long)sizeof(tail) : 0;
    _fseeki64(f, from, SEEK_SET);
    k = (int)fread(tail, 1, (size_t)(size - from), f);
    for (p = k >= 22 ? (unsigned)k - 22 : 0; k >= 22; p--) {
        if (rd32(tail + p) == 0x06054b50u) {
            at = (int)p;
            break;
        }
        if (!p)
            break;
    }
    if (at < 0) {
        logMsg("Mods: %s is not a zip archive (no end record)", m->path);
        fclose(f);
        return;
    }
    count = rd16(tail + at + 10);
    cdSize = rd32(tail + at + 12);
    cdOff = rd32(tail + at + 16);
    if (count == 0xffff || cdOff == 0xffffffffu) {
        logMsg("Mods: %s is a ZIP64 archive, which is not supported (repack it without ZIP64)", m->path);
        fclose(f);
        return;
    }
    if (!(cd = (unsigned char *)memAlloc(cdSize ? cdSize : 1)) || _fseeki64(f, cdOff, SEEK_SET) ||
        fread(cd, 1, cdSize, f) != cdSize) {
        logMsg("Mods: %s: the central directory can't be read", m->path);
        memFree(cd);
        fclose(f);
        return;
    }
    fclose(f);
    for (i = 0, p = 0; i < count && p + 46 <= cdSize && rd32(cd + p) == 0x02014b50u; i++) {
        unsigned flags = rd16(cd + p + 8), method = rd16(cd + p + 10), crc = rd32(cd + p + 16);
        unsigned csize = rd32(cd + p + 20), usize = rd32(cd + p + 24), nl = rd16(cd + p + 28);
        unsigned xl = rd16(cd + p + 30), cl = rd16(cd + p + 32), off = rd32(cd + p + 42);
        char name[MAX_PATH];
        if (p + 46 + nl > cdSize)
            break;
        lstrcpynA(name, (const char *)cd + p + 46, nl + 1 < sizeof(name) ? (int)nl + 1 : (int)sizeof(name));
        p += 46 + nl + xl + cl;
        if (!nl || name[strlen(name) - 1] == '/' || name[strlen(name) - 1] == '\\')
            continue;                       /* a folder */
        if (flags & 1) {
            logMsg("Mods: %s: %s is encrypted, skipped", m->name, name);
            m->ignored++;
            continue;
        }
        if (method != 0 && method != 8) {
            logMsg("Mods: %s: %s uses compression method %u (only stored and deflate are read), skipped", m->name,
                   name, method);
            m->ignored++;
            continue;
        }
        addFile(mod, name, (int)method, off, csize, usize, crc, cap);
    }
    memFree(cd);
}

/* the names of a comma-separated list: the position of name in it (+1), 0 not there. "A" names the folder and the
 * archive A, "A.zip" only the archive, "A\" (or "A/") only the folder (the Mods screen writes these when both
 * exist) */
static int listPos(const char *list, const char *name, int zip)
{
    char item[MAX_PATH];
    const char *s = list;
    int pos = 0;
    while (s && *s) {
        const char *e = strchr(s, ',');
        size_t n = e ? (size_t)(e - s) : strlen(s);
        while (n && (*s == ' ' || *s == '\t'))
            s++, n--;
        while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
            n--;
        if (n >= sizeof(item))
            n = sizeof(item) - 1;
        memcpy(item, s, n);
        item[n] = 0;
        pos++;
        if (item[0]) {
            size_t il = strlen(item);
            if (!_stricmp(item, name))
                return pos;
            if (zip && il > 4 && !_stricmp(item + il - 4, ".zip") && il - 4 == strlen(name) &&
                !_strnicmp(item, name, il - 4))
                return pos;
            if (!zip && il > 1 && (item[il - 1] == '\\' || item[il - 1] == '/') && il - 1 == strlen(name) &&
                !_strnicmp(item, name, il - 1))
                return pos;
        }
        s = e ? e + 1 : NULL;
    }
    return 0;
}

/* the list's order, the top first (the top wins): the ModOrder names in their order, then the others by name; of a
 * folder and an archive of the same name the folder first */
static int cmpMod(const void *a, const void *b)
{
    const MODINFO *x = (const MODINFO *)a, *y = (const MODINFO *)b;
    int px = listPos(g_modern.modOrder, x->name, x->zip), py = listPos(g_modern.modOrder, y->name, y->zip), c;
    if (px != py)                           /* the listed ones first, in the list's order */
        return !px ? 1 : !py ? -1 : px - py;
    c = _stricmp(x->name, y->name);
    if (c)
        return c;
    return x->zip ? 1 : y->zip ? -1 : 0;    /* the folder before the archive: it wins */
}

static int headKind(const MODFILE *e)
{
    unsigned char h[160];
    const char *ext = extOf(e->key);
    int n;
    if (!groupOf(ext))
        return KIND_RAW;
    n = readHead(e, h, sizeof(h));
    if (n >= 0x20 && rd32(h) == 0x4353494du)
        return KIND_CSI;
    if (n >= 8 && !memcmp(h, "\x89PNG\r\n\x1a\n", 8))
        return KIND_PNG;
    if (n > 0 && imgIsHdr(h, (size_t)n))
        return KIND_HDR;
    if (n >= 128 && !memcmp(h, "DDS ", 4)) {
        int cube = (rd32(h + 112) & 0x200) != 0;
        if (n >= 148 && !memcmp(h + 84, "DX10", 4))
            cube = (rd32(h + 136) & 4) != 0;
        return cube ? KIND_DDSCUBE : KIND_DDS;
    }
    if (n >= 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4))
        return KIND_WAVE;
    if (n >= 24 && !memcmp(h, ".snd", 4))
        return KIND_SUNAU;
    if (n >= 4 && !memcmp(h, "OggS", 4))
        return KIND_OGG;
    if (n >= 3 && (!memcmp(h, "ID3", 3) || (h[0] == 0xff && (h[1] & 0xe0) == 0xe0)))
        return KIND_MP3;
    if (!_stricmp(ext, "mp3") || !_stricmp(ext, "wav") || !_stricmp(ext, "au"))
        return KIND_MP3;                    /* other containers: Media Foundation may still read them */
    return KIND_BAD;
}

static const char *kindCheck(const MODFILE *e, int kind)
{
    const char *ext = extOf(e->key);
    if (groupOf(ext) == s_texExt) {
        if (!_stricmp(ext, "csi") && kind != KIND_CSI)
            return "not a CSI file";
        if (!_stricmp(ext, "png") && kind != KIND_PNG)
            return "not a PNG file";
        if (!_stricmp(ext, "dds") && kind != KIND_DDS && kind != KIND_DDSCUBE)
            return "not a DDS file";
        if ((!_stricmp(ext, "hdr") || !_stricmp(ext, "exr")) && kind != KIND_HDR)
            return "not a Radiance .hdr / OpenEXR file";
    } else if (kind == KIND_CSI || kind == KIND_PNG || kind == KIND_DDS || kind == KIND_DDSCUBE || kind == KIND_HDR)
        return "a picture under a sound name";
    if (kind == KIND_BAD)
        return "unknown contents";
    return NULL;                            /* the rest is checked when it is decoded */
}

/* the mods of both mods folders into s_mods / s_nMods (names, places, the ModsDisabled flags; not sorted, no files
 * read), the folders into s_dirs; log 0: quiet (the Mods screen's Refresh) */
static void listMods(int log)
{
    char dir[MAX_PATH], mask[MAX_PATH], dirs[2][MAX_PATH] = {"", ""}, *slash;
    PLATFINDDATA fd;
    HANDLE h;
    int capMods = 0, i, pass;
    /* two places (asked for 2026-11-15): the mods folder next to the exe, then the one in the game's own folder
     * (e.g. the Steam copy's RCCars\mods); a mod of the same name in both is taken once, the exe's first */
    for (pass = 0; pass < 2; pass++) {
    if (pass == 0) {
        platExePath(dir, MAX_PATH - 16);
        slash = strrchr(dir, '\\');
        if (slash)
            slash[1] = 0;
        lstrcatA(dir, "mods\\");
    } else {
        _snprintf(dir, sizeof(dir), "%smods\\", s_root);
        dir[sizeof(dir) - 1] = 0;
        if (!_stricmp(dir, dirs[0]))
            break;
    }
    lstrcpynA(dirs[pass], dir, sizeof(dirs[pass]));
    _snprintf(mask, sizeof(mask), "%s*", dir);
    mask[sizeof(mask) - 1] = 0;
    h = platFindFirst(mask, &fd);
    if (h == PLAT_FIND_NONE) {
        if (log)
            logMsg("Mods: no mods folder (%s)", dir);
        continue;
    }
    do {
        size_t l = strlen(fd.cFileName);
        int isDir = (fd.dwFileAttributes & PLAT_ATTR_DIR) != 0, zip = 0;
        MODINFO *m;
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, ".."))
            continue;
        if (!isDir) {
            if (l <= 4 || _stricmp(fd.cFileName + l - 4, ".zip"))
                continue;
            zip = 1;
        }
        if (s_nMods == capMods) {
            MODINFO *g = (MODINFO *)memRealloc(s_mods, (size_t)(capMods + 16) * sizeof(MODINFO));
            if (!g)
                break;
            s_mods = g;
            capMods += 16;
        }
        m = &s_mods[s_nMods];
        memset(m, 0, sizeof(*m));
        lstrcpynA(m->name, fd.cFileName, sizeof(m->name));
        if (zip)
            m->name[l - 4] = 0;
        _snprintf(m->path, sizeof(m->path), "%s%s%s", dir, fd.cFileName, zip ? "" : "\\");
        m->path[sizeof(m->path) - 1] = 0;
        m->zip = zip;
        m->place = pass;
        for (i = 0; i < s_nMods; i++)
            if (s_mods[i].zip == zip && !_stricmp(s_mods[i].name, m->name))
                break;
        if (i < s_nMods) {
            if (log)
                logMsg("Mods: %s (%s) in %s skipped: the same mod is already in %s", m->name,
                       zip ? "zip" : "folder", dir, dirs[0]);
            continue;
        }
        m->disabled = listPos(g_modern.modsDisabled, m->name, zip) != 0;
        m->off = m->disabled || !g_modern.mods;
        if (m->disabled && g_modern.mods && log)
            logMsg("Mods: %s (%s) not loaded: ModsDisabled", m->name, zip ? "zip" : "folder");
        s_nMods++;
    } while (platFindNext(h, &fd));
    platFindClose(h);
    }
    memcpy(s_dirs, dirs, sizeof(s_dirs));
}

/* the list's order (the top first), then turned round: the last one (the top) wins */
static void sortMods(void)
{
    int i;
    if (s_nMods <= 0)
        return;
    qsort(s_mods, (size_t)s_nMods, sizeof(MODINFO), cmpMod);
    for (i = 0; i < s_nMods / 2; i++) {
        MODINFO t = s_mods[i];
        s_mods[i] = s_mods[s_nMods - 1 - i];
        s_mods[s_nMods - 1 - i] = t;
    }
}

void modsInit(void)
{
    int cap = 0, i, on = 0;
    DWORD n;
    /* with Mods=0 the mods folders are still listed (only their names: the Mods screen shows them and can switch
     * the mods on); no mod file is read and nothing is modded */
    if (!g_modern.mods)
        logMsg("Mods: off (RcCarsRe.ini [Mods] Mods=0); the mods found are only listed for the Mods screen");
    n = platFullPath(g_sysDir, s_root, sizeof(s_root) - 1);
    if (!n || n >= sizeof(s_root) - 1)
        return;
    if (s_root[n - 1] != '\\')
        lstrcatA(s_root, "\\");
    s_rootLen = (int)strlen(s_root);
    listMods(1);
    logMsg("Mods: folders %s%s%s, %i mod(s) (ModOrder=%s ModsDisabled=%s); game folder %s", s_dirs[0],
           s_dirs[1][0] ? " and " : "", s_dirs[1], s_nMods,
           g_modern.modOrder[0] ? g_modern.modOrder : "-", g_modern.modsDisabled[0] ? g_modern.modsDisabled : "-",
           s_root);
    if (!s_nMods)
        return;
    sortMods();
    for (i = s_nMods - 1; i >= 0; i--) {
        if (s_mods[i].off) {
            if (g_modern.mods)
                logMsg("Mods: #%i %s (%s, disabled) %s", s_nMods - i, s_mods[i].name,
                       s_mods[i].zip ? "zip" : "folder", s_mods[i].path);
            continue;
        }
        on++;
        if (s_mods[i].zip)
            scanZip(i, &cap);
        else
            scanFolder(i, s_mods[i].path, "", &cap, 0);
        logMsg("Mods: #%i %s (%s, %i file(s)) %s", s_nMods - i, s_mods[i].name, s_mods[i].zip ? "zip" : "folder",
               s_mods[i].files, s_mods[i].path);
    }
    if (on)
        logMsg("Mods: the list's top wins (#1 over #2 ..)");
    if (!s_nFiles)
        return;
    qsort(s_files, (size_t)s_nFiles, sizeof(MODFILE), cmpFile);
    for (i = 0; i < s_nFiles; i++) {        /* the format checks of the files the game may convert */
        MODFILE *e = &s_files[i];
        const char *why;
        if (blocked(e->key))
            continue;
        e->kind = headKind(e);
        why = kindCheck(e, e->kind);
        if (why)
            markBad(e, why);
    }
}

/* the game file a mod file stands in for (for the log): "" none */
static const char *gameFileOf(const MODFILE *e, char *out)
{
    static const char *const tex[] = {"textures.1\\", "textures.2\\", "textures.3\\", NULL};
    char base[MAX_PATH], full[MAX_PATH * 2];
    const char *ext = extOf(e->key);
    const char *const *grp = groupOf(ext);
    int t, k;
    for (t = 0; t < 4; t++) {
        const char *rel = e->key;
        char alias[MAX_PATH];
        if (t > 0) {
            if (strncmp(e->key, "textures\\", 9) || !tex[t - 1])
                break;
            _snprintf(alias, sizeof(alias), "%s%s", tex[t - 1], e->key + 9);
            alias[sizeof(alias) - 1] = 0;
            rel = alias;
        }
        lstrcpynA(base, rel, sizeof(base));
        if (grp)
            base[strlen(base) - strlen(ext) - 1] = 0;
        for (k = -1; k < 0 || (grp && grp[k]); k++) {
            if (k < 0)
                _snprintf(full, sizeof(full), "%s%s", s_root, rel);
            else
                _snprintf(full, sizeof(full), "%s%s.%s", s_root, base, grp[k]);
            full[sizeof(full) - 1] = 0;
            if (tioGameFileExists(full)) {
                lstrcpynA(out, full + s_rootLen, MAX_PATH);
                return out;
            }
        }
    }
    out[0] = 0;
    return out;
}

void modsReport(void)
{
    int i, files = 0, rep = 0, add = 0, hid = 0, ign = 0, bad = 0, on = 0;
    for (i = 0; i < s_nMods; i++)
        on += !s_mods[i].off;
    if (!on)
        return;
    for (i = 0; i < s_nFiles; i++) {
        MODFILE *e = &s_files[i];
        MODINFO *m = &s_mods[e->mod];
        char game[MAX_PATH];
        if (blocked(e->key)) {
            logMsg("Mods: %s: %s ignored: player saves, ghost records and RCCars.crs can't be modded", m->name,
                   e->name);
            m->ignored++;
            continue;
        }
        if (e->kind == KIND_BAD)
            continue;
        if (!_stricmp(extOf(e->key), "lua")) {  /* (modern Lua: the mod's own script, luamod.c; never a game file,
                                                 * so never hidden by another mod's script of the same path) */
            logLevel(5, "Mods: %s: %s is a Lua script\n", m->name, e->name);
            m->added++;
            continue;
        }
        if (i + 1 < s_nFiles && !strcmp(s_files[i + 1].key, e->key)) {
            logMsg("Mods: %s: %s is hidden by %s (a mod above it in the list)", m->name, e->name,
                   s_mods[s_files[i + 1].mod].name);
            m->hidden++;
            continue;
        }
        if (gameFileOf(e, game)[0]) {
            logMsg("Mods: %s: %s replaces %s", m->name, e->name, game);
            m->replaces++;
        } else {
            logMsg("Mods: %s: %s is a new file", m->name, e->name);
            m->added++;
        }
    }
    for (i = s_nMods - 1; i >= 0; i--) {
        MODINFO *m = &s_mods[i];
        if (m->off)
            continue;
        m->counted = 1;
        logMsg("Mods: #%i %s: %i file(s), %i replace game files, %i new, %i hidden by mods above, %i ignored, %i "
               "can't be decoded", s_nMods - i, m->name, m->files, m->replaces, m->added, m->hidden, m->ignored,
               m->bad);
        files += m->files;
        rep += m->replaces;
        add += m->added;
        hid += m->hidden;
        ign += m->ignored;
        bad += m->bad;
    }
    logMsg("Mods: summary: %i mod(s), %i file(s): %i replace game files, %i new, %i hidden, %i ignored, %i can't be "
           "decoded", on, files, rep, add, hid, ign, bad);
}

/* ---- the list for the Mods screen (src\game\menumods.c) ---- */

/* the counts of a mod that is not loaded: its files listed into a table of their own (nothing is modded by them),
 * checked as modsInit / modsReport check the loaded ones, the table dropped again */
static void countOff(int mod)
{
    MODINFO *m = &s_mods[mod];
    MODFILE *keep = s_files;
    int keepN = s_nFiles, cap = 0, i;
    s_files = NULL;
    s_nFiles = 0;
    m->files = m->replaces = m->added = m->hidden = m->ignored = m->bad = 0;
    m->version[0] = m->title[0] = m->author[0] = 0;
    if (m->zip)
        scanZip(mod, &cap);
    else
        scanFolder(mod, m->path, "", &cap, 0);
    for (i = 0; i < s_nFiles; i++) {
        MODFILE *e = &s_files[i];
        char game[MAX_PATH];
        if (blocked(e->key))
            m->ignored++;
        else if ((e->kind = headKind(e)) != KIND_RAW && kindCheck(e, e->kind))
            m->bad++;
        else if (gameFileOf(e, game)[0])
            m->replaces++;
        else
            m->added++;
        memFree(e->key);
        memFree(e->name);
    }
    memFree(s_files);
    s_files = keep;
    s_nFiles = keepN;
    m->counted = 1;
    logLevel(5, "Mods: %s (%s): %i file(s), %i replace game files, %i new, %i ignored, %i can't be decoded\n",
             m->name, m->off ? "not loaded" : "listed", m->files, m->replaces, m->added, m->ignored, m->bad);
}

/* rebuild only (the Mods screen's Refresh): both mods folders listed again into a list of their own, every mod's
 * files counted and checked as countOff does; nothing of the table in use changes (nothing is loaded or unloaded).
 * loaded / hidden come from the table in use (a mod of the same name and kind loaded now). The list is in the
 * order of the [Mods] ModOrder in use, the top first; *out memAlloc'ed (memFree it), NULL with 0 */
int modsListScan(MODSTAT **out)
{
    MODINFO *keepMods = s_mods;
    MODFILE *keepFiles = s_files;
    int keepN = s_nMods, keepNF = s_nFiles, n, pos, k;
    char keepDirs[2][MAX_PATH];
    MODSTAT *st;
    *out = NULL;
    if (!s_rootLen)
        return 0;
    memcpy(keepDirs, s_dirs, sizeof(keepDirs));
    s_mods = NULL;
    s_nMods = 0;
    s_files = NULL;
    s_nFiles = 0;
    listMods(0);
    sortMods();
    n = s_nMods;
    st = n > 0 ? (MODSTAT *)memCalloc((size_t)n, sizeof(MODSTAT)) : NULL;
    for (pos = 0; st && pos < n; pos++) {
        int i = n - 1 - pos;
        MODINFO *m = &s_mods[i];
        countOff(i);
        lstrcpynA(st[pos].name, m->name, sizeof(st[pos].name));
        lstrcpynA(st[pos].path, m->path, sizeof(st[pos].path));
        st[pos].zip = m->zip;
        st[pos].place = m->place;
        st[pos].disabled = m->disabled;
        st[pos].files = m->files;
        st[pos].replaces = m->replaces;
        st[pos].added = m->added;
        st[pos].ignored = m->ignored;
        st[pos].bad = m->bad;
        lstrcpynA(st[pos].version, m->version, sizeof(st[pos].version));
        lstrcpynA(st[pos].title, m->title, sizeof(st[pos].title));
        lstrcpynA(st[pos].author, m->author, sizeof(st[pos].author));
        for (k = 0; k < keepN; k++)
            if (keepMods[k].zip == m->zip && !_stricmp(keepMods[k].name, m->name) && !keepMods[k].off) {
                st[pos].loaded = 1;
                st[pos].hidden = keepMods[k].hidden;
            }
    }
    memFree(s_mods);
    s_mods = keepMods;
    s_nMods = keepN;
    s_files = keepFiles;
    s_nFiles = keepNF;
    memcpy(s_dirs, keepDirs, sizeof(s_dirs));
    if (!st)
        return 0;
    logLevel(5, "Mods screen: Refresh: %i mod(s) in the mods folders\n", n);
    *out = st;
    return n;
}

/* ---- live reload (rebuild only, the Mods screen's Apply: src\modern\modreload.c) ---- */

static unsigned fnv(unsigned h, const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    while (n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}

unsigned modsFileSig(const char *path, int audio)
{
    MODFILE *e;
    unsigned h = 2166136261u;
    char key[MAX_PATH];
    int face;
    if (!s_nFiles || !relKey(path, key, sizeof(key)) || !(e = resolveKey(key, audio, &face)))
        return 0;
    h = fnv(h, s_mods[e->mod].path, strlen(s_mods[e->mod].path));
    h = fnv(h, e->name, strlen(e->name));
    h = fnv(h, &face, sizeof(face));
    h = fnv(h, &e->size, sizeof(e->size));
    h = fnv(h, &e->crc, sizeof(e->crc));
    h = fnv(h, &e->stamp, sizeof(e->stamp));
    return h ? h : 1;
}

/* the files that are read only at the start of the game (a live reload cannot take them): the scripts Config.gm /
 * Autoexec.gm (*.gm), the scene databases RCCars.sb, Interface.sb, RaceTextures.sb, the splines (Splines\) */
static int restartKey(const char *key)
{
    const char *base = strrchr(key, '\\');
    base = base ? base + 1 : key;
    return !_stricmp(extOf(key), "gm") || !strcmp(base, "rccars.sb") || !strcmp(base, "interface.sb") ||
           !strcmp(base, "racetextures.sb") || !strncmp(key, "splines\\", 8);
}

static char **s_boot;               /* the restart-only files the game started with: "key\tmod\tsize\tcrc\tstamp" */
static int s_nBoot = -1;

static int restartList(char ***out)
{
    char **l = NULL, line[MAX_PATH * 3];
    int i, n = 0;
    for (i = 0; i < s_nFiles; i++) {
        MODFILE *e = &s_files[i];
        char **g;
        if (e->kind == KIND_BAD || blocked(e->key) || !restartKey(e->key) ||
            (i + 1 < s_nFiles && !strcmp(s_files[i + 1].key, e->key)))
            continue;
        _snprintf(line, sizeof(line), "%s\t%s\t%u\t%u\t%u", e->key, s_mods[e->mod].path, e->size, e->crc, e->stamp);
        line[sizeof(line) - 1] = 0;
        if (!(g = (char **)memRealloc(l, (size_t)(n + 1) * sizeof(char *))))
            break;
        l = g;
        l[n++] = memStrdup(line);
    }
    *out = l;
    return n;
}

static void freeList(char **l, int n)
{
    int i;
    for (i = 0; i < n; i++)
        memFree(l[i]);
    memFree(l);
}

static int inList(char **l, int n, const char *s)
{
    int i;
    for (i = 0; i < n; i++)
        if (l[i] && !strcmp(l[i], s))
            return 1;
    return 0;
}

static int s_restart;               /* restart-only files that differ from the start's (modsRescan) */

int modsRestartNeeded(void)
{
    return s_restart;
}

/* the temporary copies deleted (the folder too with all) */
static void clearTemp(int all)
{
    PLATFINDDATA fd;
    char mask[MAX_PATH], p[MAX_PATH];
    HANDLE h;
    if (!s_tempDir[0])
        return;
    _snprintf(mask, sizeof(mask), "%s*", s_tempDir);
    mask[sizeof(mask) - 1] = 0;
    h = platFindFirst(mask, &fd);
    if (h != PLAT_FIND_NONE) {
        do {
            if (fd.dwFileAttributes & PLAT_ATTR_DIR)
                continue;
            _snprintf(p, sizeof(p), "%s%s", s_tempDir, fd.cFileName);
            p[sizeof(p) - 1] = 0;
            platDeleteFile(p);         /* (one still open fails and goes at the exit) */
        } while (platFindNext(h, &fd));
        platFindClose(h);
    }
    if (all) {
        platRmdir(s_tempDir);
        s_tempDir[0] = 0;
    }
}

static void freeTable(void)
{
    int i;
    for (i = 0; i < s_nFiles; i++) {
        memFree(s_files[i].key);
        memFree(s_files[i].name);
    }
    memFree(s_files);
    s_files = NULL;
    s_nFiles = 0;
    memFree(s_mods);
    s_mods = NULL;
    s_nMods = 0;
}

int modsRescan(void)
{
    char **now;
    int nNow, i;
    if (s_nBoot < 0)                /* the first live reload: the table in use is the start's */
        s_nBoot = restartList(&s_boot);
    logMsg("Mods: live reload: the mods folders scanned again (Mods=%i ModOrder=%s ModsDisabled=%s)",
           g_modern.mods, g_modern.modOrder[0] ? g_modern.modOrder : "-",
           g_modern.modsDisabled[0] ? g_modern.modsDisabled : "-");
    clearTemp(0);
    freeTable();
    modsInit();
    modsReport();
#ifdef RC_NATIVE_RENDER
    matReload();                    /* (native renderer: the mods' materials.ini read again, material.c) */
#endif
    nNow = restartList(&now);
    s_restart = 0;
    for (i = 0; i < nNow; i++)
        if (!inList(s_boot, s_nBoot, now[i])) {
            logMsg("Mods: live reload: %.*s differs from the start's: it is read at the start only (restart the "
                   "game)", (int)strcspn(now[i], "\t"), now[i]);
            s_restart++;
        }
    for (i = 0; i < s_nBoot; i++) {
        size_t kl = strcspn(s_boot[i], "\t");
        int j, same = 0;
        for (j = 0; j < nNow; j++)
            if (!strncmp(now[j], s_boot[i], kl) && now[j][kl] == '\t')
                same = 1;           /* the key is there (changed: counted above) */
        if (!same) {
            logMsg("Mods: live reload: %.*s (a mod's at the start) is the game's own now: it is read at the start "
                   "only (restart the game)", (int)kl, s_boot[i]);
            s_restart++;
        }
    }
    freeList(now, nNow);
    return s_restart;
}

int modsListCount(void)
{
    return s_nMods;
}

int modsListGet(int pos, MODSTAT *out)
{
    MODINFO *m;
    int i = s_nMods - 1 - pos;
    if (!out || pos < 0 || i < 0)
        return 0;
    m = &s_mods[i];
    if (!m->counted && m->off)
        countOff(i);
    memset(out, 0, sizeof(*out));
    lstrcpynA(out->name, m->name, sizeof(out->name));
    lstrcpynA(out->path, m->path, sizeof(out->path));
    out->zip = m->zip;
    out->place = m->place;
    out->loaded = !m->off;
    out->disabled = m->disabled;
    out->files = m->files;
    out->replaces = m->replaces;
    out->added = m->added;
    out->hidden = m->hidden;
    out->ignored = m->ignored;
    out->bad = m->bad;
    lstrcpynA(out->version, m->version, sizeof(out->version));
    lstrcpynA(out->title, m->title, sizeof(out->title));
    lstrcpynA(out->author, m->author, sizeof(out->author));
    return 1;
}

const char *modsListFolder(int place)
{
    return place == 0 || place == 1 ? s_dirs[place] : "";
}

void modsListToken(const MODSTAT *list, int n, int i, char *out, int size)
{
    int k, both = 0;
    for (k = 0; k < n; k++)
        if (k != i && list[k].zip != list[i].zip && !_stricmp(list[k].name, list[i].name))
            both = 1;
    _snprintf(out, size, "%s%s", list[i].name, list[i].zip ? ".zip" : both ? "\\" : "");
    out[size - 1] = 0;
}

void modsTerm(void)
{
    clearTemp(1);                   /* the temporary copies */
    freeTable();
    if (s_nBoot > 0)
        freeList(s_boot, s_nBoot);
    s_boot = NULL;
    s_nBoot = -1;
    sndConvTerm();
}

/* ---- the mods' own files (rebuild only, modern Lua scripting: src\modern\luamod.c) ----
 * A script reads only the files of its own mod (rc.readFile, rc.include, rc.playSound, rc.hudImage), whatever the
 * other mods hold under the same path: these functions take the mod's index in s_mods (0 = the lowest priority,
 * loaded first) and never look at the other mods or the game's files. A folder mod's files are listed and read from
 * its folder as they are now (so the developer mode's hot reload sees edited and new scripts); an archive's from the
 * table built at the scan. Paths are relative to the mod, without "..", drive letters or a leading slash. */

int modsOwnCount(void)
{
    return s_nMods;
}

/* the mod at index i (loaded only): its name, archive or folder, its folder / archive path; 0 when not loaded */
int modsOwnInfo(int i, char *name, int nameSize, int *zip, char *path, int pathSize)
{
    if (i < 0 || i >= s_nMods || s_mods[i].off)
        return 0;
    if (name)
        lstrcpynA(name, s_mods[i].name, nameSize);
    if (zip)
        *zip = s_mods[i].zip;
    if (path)
        lstrcpynA(path, s_mods[i].path, pathSize);
    return 1;
}

/* a relative path made a key (lower case, backslashes, no leading "./" or "\"); 0 when it leaves the mod */
static int ownKey(const char *rel, char *key, int size)
{
    while (*rel == '\\' || *rel == '/' || (rel[0] == '.' && (rel[1] == '\\' || rel[1] == '/')))
        rel += *rel == '.' ? 2 : 1;
    if (!*rel || (int)strlen(rel) >= size)
        return 0;
    lstrcpynA(key, rel, size);
    lowerSlashes(key);
    if (!strcmp(key, "..") || strstr(key, "..\\") || strstr(key, "\\..") || strchr(key, ':'))
        return 0;
    return 1;
}

static void ownScan(const char *dir, const char *rel, const char *ext, char ***list, int *n, int *cap,
                    unsigned *stamp, int depth)
{
    PLATFINDDATA fd;
    char mask[MAX_PATH * 2], sub[MAX_PATH];
    HANDLE h;
    if (depth > 8)
        return;
    _snprintf(mask, sizeof(mask), "%s%s*", dir, rel);
    mask[sizeof(mask) - 1] = 0;
    h = platFindFirst(mask, &fd);
    if (h == PLAT_FIND_NONE)
        return;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, ".."))
            continue;
        _snprintf(sub, sizeof(sub), "%s%s", rel, fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        if (fd.dwFileAttributes & PLAT_ATTR_DIR) {
            lstrcatA(sub, "\\");
            ownScan(dir, sub, ext, list, n, cap, stamp, depth + 1);
            continue;
        }
        if (_stricmp(extOf(sub), ext))
            continue;
        lowerSlashes(sub);
        if (stamp) {
            *stamp = fnv(*stamp, sub, strlen(sub));
            *stamp = fnv(*stamp, &fd.ftLastWriteTime, sizeof(fd.ftLastWriteTime));
            *stamp = fnv(*stamp, &fd.nFileSizeLow, sizeof(fd.nFileSizeLow));
        }
        if (list) {
            if (*n == *cap) {
                char **g = (char **)memRealloc(*list, (size_t)(*cap + 16) * sizeof(char *));
                if (!g)
                    break;
                *list = g;
                *cap += 16;
            }
            (*list)[(*n)++] = memStrdup(sub);
        }
    } while (platFindNext(h, &fd));
    platFindClose(h);
}

static int cmpStr(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* the mod's files with the extension (without the dot), relative keys sorted by name; *out memAlloc'ed (each name
 * and the array: modsOwnListFree); the count */
int modsOwnList(int i, const char *ext, char ***out)
{
    char **list = NULL;
    int n = 0, cap = 0, k;
    *out = NULL;
    if (i < 0 || i >= s_nMods || s_mods[i].off)
        return 0;
    if (!s_mods[i].zip)
        ownScan(s_mods[i].path, "", ext, &list, &n, &cap, NULL, 0);
    else
        for (k = 0; k < s_nFiles; k++) {
            if (s_files[k].mod != i || _stricmp(extOf(s_files[k].key), ext))
                continue;
            if (n == cap) {
                char **g = (char **)memRealloc(list, (size_t)(cap + 16) * sizeof(char *));
                if (!g)
                    break;
                list = g;
                cap += 16;
            }
            list[n++] = memStrdup(s_files[k].key);
        }
    if (n > 1)
        qsort(list, (size_t)n, sizeof(char *), cmpStr);
    *out = list;
    return n;
}

void modsOwnListFree(char **list, int n)
{
    freeList(list, n);
}

/* a hash of a folder mod's files with the extension (names, sizes, write times): a change means one was edited,
 * added or removed; 0 for an archive or a mod not loaded */
unsigned modsOwnStamp(int i, const char *ext)
{
    unsigned h = 2166136261u;
    if (i < 0 || i >= s_nMods || s_mods[i].off || s_mods[i].zip)
        return 0;
    ownScan(s_mods[i].path, "", ext, NULL, NULL, NULL, &h, 0);
    return h ? h : 1;
}

/* the bytes of the mod's own file (+ a zero byte), memAlloc'ed; NULL when it has no such file */
void *modsOwnRead(int i, const char *rel, unsigned *size)
{
    char key[MAX_PATH], path[MAX_PATH * 2];
    int k;
    if (i < 0 || i >= s_nMods || s_mods[i].off || !ownKey(rel, key, sizeof(key)))
        return NULL;
    if (!s_mods[i].zip) {
        unsigned char *d = NULL;
        long long n;
        FILE *f;
        DWORD at;
        _snprintf(path, sizeof(path), "%s%s", s_mods[i].path, key);
        path[sizeof(path) - 1] = 0;
        at = platFileAttr(path);
        if (at == PLAT_ATTR_NONE || (at & PLAT_ATTR_DIR) || !(f = fopen(path, "rb")))
            return NULL;
        _fseeki64(f, 0, SEEK_END);
        n = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        if (n < 0 || n > 0x7ffffff0LL || !(d = (unsigned char *)memAlloc((size_t)n + 1)) ||
            fread(d, 1, (size_t)n, f) != (size_t)n) {
            memFree(d);
            fclose(f);
            return NULL;
        }
        fclose(f);
        d[n] = 0;
        *size = (unsigned)n;
        return d;
    }
    for (k = 0; k < s_nFiles; k++)
        if (s_files[k].mod == i && !strcmp(s_files[k].key, key))
            return readRaw(&s_files[k], size);
    return NULL;
}

/* ---- modern (2026-12-10): the mods' versions (mod.ini [Mod] Version; modfs.h) ---- */

const char *modsVersion(const char *name)
{
    int i;
    if (!name)
        return NULL;
    for (i = s_nMods - 1; i >= 0; i--)
        if (!s_mods[i].off && !_stricmp(s_mods[i].title[0] ? s_mods[i].title : s_mods[i].name, name))
            return s_mods[i].version;
    return NULL;
}

int modsVersionList(char *out, int size)
{
    int i, n = 0, used = 0;
    if (!out || size <= 0)
        return 0;
    out[0] = 0;
    for (i = s_nMods - 1; i >= 0; i--) {
        char item[MAX_PATH + MODS_VERSION_MAX + 4];
        int len;
        const char *nm = s_mods[i].title[0] ? s_mods[i].title : s_mods[i].name;
        if (s_mods[i].off || !s_mods[i].version[0] || modsVersion(nm) != s_mods[i].version)
            continue;                   /* (two mods of one name: the higher one's) */
        len = _snprintf(item, sizeof(item), "%s=%s\n", nm, s_mods[i].version);
        if (len < 0 || used + len >= size)
            break;
        memcpy(out + used, item, (size_t)len + 1);
        used += len;
        n++;
    }
    return n;
}

/* a mod.ini text (UTF-8) in the game's code page for the screens (langCodePage; not UTF-8: as it is). When the
 * font lacks a letter of it (the English fonts have no accented ones) the letters without their accents (Windows'
 * best fit into US-ASCII, code page 20127: e for an e with an accent) */
void modsShowText(const char *utf8, char *out, int size, const FONT *font)
{
    const unsigned char *c;
    if (!out || size <= 0)
        return;
    out[0] = 0;
    if (!utf8)
        return;
    if (platUtf8ToCp(langCodePage(), utf8, out, size) <= 0) {
        lstrcpynA(out, utf8, size);
        return;
    }
    out[size - 1] = 0;
    for (c = (const unsigned char *)out; font && *c; c++)
        if (*c >= 0x80 && font->glyph[*c].page == -1) {
            platUtf8ToCp(20127, utf8, out, size);
            out[size - 1] = 0;
            break;
        }
}
