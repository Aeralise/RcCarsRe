/* The racers' face pictures (0x4e57d0 .. 0x4e5cf0): the system faces of the folders FacesPath (Config.gm:
 * .\FacesSys, .\Faces; on the Steam release FacesSys is in RCCars.pack), the textures `*DefaultPlayer` (the
 * current player's face, 0x14acaa8) and `*AIPlayer1` .. (the AI racers', 0x14ab5f4 ..), and their lookups.
 *  - 0x4e57d0 (a game event): every `*.tga` of every FacesPath folder is loaded and kept with its file name
 *    (0x14ab608, 0x108 bytes each, the picture at entry + 0x104 -> + 0x6c), the list sorted by name (qsort,
 *    0x4e5da0); `face1.tga` (or the first one) is the default picture; `*DefaultPlayer` and `*AIPlayer<i>` are
 *    made (0x46da00(name, 3, 0x10)) with the default picture.
 *  - 0x4e5b80(name, copy): the picture whose file name is `name` (case-insensitive), NULL when none.
 *  - 0x4e5ae0(copy): `face1.tga`, else the list's first picture.
 *  - 0x4e5c00(profile): the profile's face (+ 0x114) into `*DefaultPlayer` (from 0x4e85b0, the current player).
 *  - 0x4e5c70(i, picture): an AI's face into `*AIPlayer<i>`, i = 1 .. 5 (from the racers' setup 0x4a5430).
 *  - 0x4e5cf0(i): the texture of index i (0: `*DefaultPlayer`), read by the results table (0x4c48e0).
 *
 * Interim: the original's image library (0x447930 / 0x447a20 / 0x4424a0 / 0x445390) is replaced by a small TGA
 * reader for the shipped faces (uncompressed or RLE true colour, 24 / 32 bits) into ARGB8888; the folders' *.jpg
 * are not read (the original does not read them either: the mask is *.tga). The system faces are loaded at the
 * first race setup, `*DefaultPlayer` is filled there too (the original: at 0x4e85b0 whenever the current player
 * changes); the message box "face1.tga file can't be found" (0x195) is a log line. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "csi.h"
#include "tex.h"
#include "faces.h"
#include "placeholder.h"

#define FACES_MAX 0x14              /* 0x4e5991: at most 20 system faces */
#define AI_FACES 5

typedef struct FACE {               /* 0x108 bytes in the original: the file's path, the image */
    char name[0x104];
    csiPICTURE *pic;
} FACE;

static FACE s_faces[FACES_MAX];     /* 0x14ab608 */
static int s_nFaces;                /* 0x14ab5f0 */
static int s_loaded;
static csiPICTURE *s_phFace;        /* rebuild only: the placeholder when there is no system face at all */
static TEXTURE *s_texPlayer;        /* 0x14acaa8 *DefaultPlayer */
static TEXTURE *s_texAI[AI_FACES + 1];  /* 0x14ab5f4 .. *AIPlayer1 .. */

/* Interim for 0x447930 ..: a TGA file (types 2 / 10, 24 / 32 bits) as an ARGB8888 picture, top row first */
static csiPICTURE *tgaLoad(const char *path)
{
    unsigned size = 0, pos, w, h, bpp, x, y, n = 0, total;
    unsigned char *buf = (unsigned char *)tioLoadFile(path, &size), *px;
    csiPICTURE *pic = NULL;
    csiHEADER hd;
    int type, top;
    if (!buf)
        return NULL;
    if (size < 18)
        goto done;
    type = buf[2];
    w = buf[12] | (unsigned)buf[13] << 8;
    h = buf[14] | (unsigned)buf[15] << 8;
    bpp = buf[16] / 8;
    top = (buf[17] & 0x20) != 0;
    pos = 18 + buf[0];
    if ((type != 2 && type != 10) || (bpp != 3 && bpp != 4) || !w || !h || buf[1])
        goto done;
    memset(&hd, 0, sizeof(hd));
    hd.width = w;
    hd.height = h;
    hd.mips = 1;
    csiHeaderApplyFormat(&hd, CSI_ARGB8888);
    pic = csiCreateImage(&hd);
    if (!pic)
        goto done;
    px = pic->mip[0];
    total = w * h;
    while (n < total) {
        unsigned count = 1, raw = 1, k;
        if (type == 10) {
            if (pos >= size)
                break;
            count = (buf[pos] & 0x7f) + 1u;
            raw = !(buf[pos] & 0x80);
            pos++;
        }
        for (k = 0; k < count && n < total; k++, n++) {
            const unsigned char *s;
            unsigned char *d;
            if (k == 0 || raw) {
                if (pos + bpp > size) {
                    n = total;
                    break;
                }
                s = buf + pos;
                pos += bpp;
            } else
                s = buf + pos - bpp;
            x = n % w;
            y = top ? n / w : h - 1 - n / w;
            d = px + ((size_t)y * w + x) * 4;
            d[0] = s[0];                        /* B G R (A): the bytes of 0xAARRGGBB */
            d[1] = s[1];
            d[2] = s[2];
            d[3] = bpp == 4 ? s[3] : 0xff;
        }
    }
done:
    memFree(buf);
    return pic;
}

static int faceCompare(const void *a, const void *b)       /* 0x4e5da0 */
{
    return _stricmp(((const FACE *)a)->name, ((const FACE *)b)->name);
}

/* the pictures of every FacesPath folder's *.tga (the file part of 0x4e57d0), sorted by name */
static void loadFiles(void)
{
    char mask[MAX_PATH], name[0x104], path[MAX_PATH];
    const char *dir;
    int k, i;
    for (k = 0; (dir = pathGet("FacesPath", k, 0)) != NULL; k++) {
        _snprintf(mask, sizeof(mask), "%s\\*.tga", dir);
        mask[sizeof(mask) - 1] = 0;
        for (i = 0; s_nFaces < FACES_MAX && tioFindFile(mask, i, name); i++) {
            _snprintf(path, sizeof(path), "%s\\%s", dir, name);
            path[sizeof(path) - 1] = 0;
            s_faces[s_nFaces].pic = tgaLoad(path);
            if (!s_faces[s_nFaces].pic) {
                logLevel(2, "faces: %s could not be read\n", path);
                continue;
            }
            if (s_faces[s_nFaces].pic->h.width != 0x80 || s_faces[s_nFaces].pic->h.height != 0x100) {
                /* 0x4e589b / 0x4e58a8: only 128 x 256 pictures are taken (tgaLoadHeader) */
                logLevel(2, "faces: %s is not 128 x 256, skipped\n", path);
                csiDestroyImage(s_faces[s_nFaces].pic);
                s_faces[s_nFaces].pic = NULL;
                continue;
            }
            lstrcpynA(s_faces[s_nFaces].name, name, sizeof(s_faces[s_nFaces].name));
            s_nFaces++;
        }
    }
    qsort(s_faces, (size_t)s_nFaces, sizeof(FACE), faceCompare);
}

static csiPICTURE **s_old;          /* rebuild only: the pictures a live reload replaced (racers may still point at
                                     * them; freed by facesFree) */
static int s_nOld;

/* rebuild only (the mods' live reload, src\modern\modreload.c): the system faces read again; the textures
 * *DefaultPlayer / *AIPlayer<i> keep their copies (set again at the next race setup) */
int facesReload(void)
{
    int i;
    csiPICTURE **g;
    if (!s_loaded)
        return 0;
    g = (csiPICTURE **)memRealloc(s_old, (size_t)(s_nOld + s_nFaces + 1) * sizeof(*g));
    if (!g)
        return 0;
    s_old = g;
    for (i = 0; i < s_nFaces; i++) {
        s_old[s_nOld++] = s_faces[i].pic;
        s_faces[i].pic = NULL;
    }
    s_nFaces = 0;
    loadFiles();
    logLevel(5, "faces: live reload: %i system face(s)\n", s_nFaces);
    return s_nFaces;
}

/* @ 0x4e57d0 (the parts used by the race; see the file header) */
int facesLoadSys(void)
{
    char name[0x104];
    const csiPICTURE *def;
    int i;
    if (s_loaded)
        return 1;
    s_loaded = 1;
    loadFiles();
    def = faceDefault();
    if (!def)
        logErr("face1.tga file can't be found");
    if (!def && phOn() && (s_phFace = phTexturePicture(64, 64)) != NULL) {
        /* rebuild only (src\modern\placeholder.c): no system face at all, the faces show the placeholder */
        logMsg("faces: face1.tga not found, placeholder used");
        def = s_phFace;
    }
    s_texPlayer = texCreate("*DefaultPlayer", 3, TEXF_MANUAL);
    if (s_texPlayer && def)
        texSetPicture(s_texPlayer, def, 1);
    for (i = 1; i <= AI_FACES; i++) {
        _snprintf(name, sizeof(name), "*AIPlayer%i", i);
        s_texAI[i] = texCreate(name, 3, TEXF_MANUAL);
        if (s_texAI[i] && def)
            texSetPicture(s_texAI[i], def, 1);
    }
    logLevel(5, "faces: %i system face(s)%s\n", s_nFaces, def ? "" : ", no default");     /* (rebuild only) */
    return 1;
}

/* the pictures (the textures belong to the texture manager) */
void facesFree(void)
{
    int i;
    for (i = 0; i < s_nFaces; i++) {
        csiDestroyImage(s_faces[i].pic);
        s_faces[i].pic = NULL;
    }
    s_nFaces = 0;
    s_loaded = 0;
    csiDestroyImage(s_phFace);      /* (the textures keep copies of their own) */
    s_phFace = NULL;
    for (i = 0; i < s_nOld; i++)
        csiDestroyImage(s_old[i]);
    memFree(s_old);
    s_old = NULL;
    s_nOld = 0;
}

/* @ 0x4e5b80 (copy 0) */
const csiPICTURE *faceFind(const char *name)
{
    int i;
    for (i = 0; name && i < s_nFaces; i++)
        if (!_stricmp(s_faces[i].name, name))
            return s_faces[i].pic;
    return NULL;
}

/* @ 0x4e5ae0 (copy 0) */
const csiPICTURE *faceDefault(void)
{
    const csiPICTURE *p = faceFind("face1.tga");
    if (p)
        return p;
    return s_nFaces ? s_faces[0].pic : NULL;
}

/* @ 0x4e5d20 */
int faceCount(void)
{
    return s_nFaces;
}

/* @ 0x4e5d30  a copy of system face i and its file name (NULL when there is none) */
csiPICTURE *faceCopy(int i, char *name)
{
    if (i < 0 || i >= s_nFaces || !s_faces[i].pic)
        return NULL;
    if (name)
        strcpy(name, s_faces[i].name);
    return csiDuplicateImage(s_faces[i].pic);
}

/* @ 0x4e5c00  the player's face into *DefaultPlayer: the texture unloaded and kept out of texLoadAll (flag 0x10)
 * while it has no picture; with the profile's picture (+ 0x114) the picture is copied (kept, TEXF_KEEP), the flag
 * cleared and the texture uploaded. The original takes the profile: no profile -> 1, a profile without a face -> 0
 * (the old picture stays, the texture stays manual and not uploaded); the rebuild passes the picture (NULL = a
 * profile without a face). Without the flag cleared the texture is never uploaded and the driver leaves the
 * previous texture bound (drv.c drvUseTexture): the results table then showed a font page / the arrow marks
 * instead of the faces. */
int faceSetPlayer(const csiPICTURE *pic)
{
    TEXTURE *t = s_texPlayer;
    if (!t)
        return 0;
    texUnload(t);
    t->flags |= TEXF_MANUAL;
    if (!pic)
        return 0;
    texSetPicture(t, pic, 1);
    t->flags &= ~TEXF_MANUAL;
    return texLoad(t, NULL);
}

/* @ 0x4e5c70  an AI's face into *AIPlayer<index> (1 .. 5): as 0x4e5c00; a NULL picture empties the texture
 * (it stays manual and is not uploaded) and returns 1 */
int faceSetAI(int index, const csiPICTURE *pic)
{
    TEXTURE *t;
    if (index < 1 || index > AI_FACES || !(t = s_texAI[index]))
        return 0;
    texUnload(t);
    t->flags |= TEXF_MANUAL;
    texSetPicture(t, pic, 1);
    if (!pic)
        return 1;
    t->flags &= ~TEXF_MANUAL;
    return texLoad(t, NULL);
}

/* @ 0x4e5cf0 */
TEXTURE *faceTexture(int index)
{
    if (index == 0)
        return s_texPlayer;
    if (index > 0 && index <= AI_FACES)
        return s_texAI[index];
    return NULL;
}
