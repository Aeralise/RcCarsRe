/* The network players' Steam names and pictures (modern, not in the original, which sends neither; the user's wish
 * 2026-12-29): everyone's name in a network game is their Steam name and the results page shows their Steam picture; a
 * player without Steam (or with [Network] SteamProfile=0) sends the campaign profile's name and face instead.
 *
 * The name goes with the player's data ('STNM', UTF-8, gmnet.c); every PC writes it in its own language's code page.
 * The picture: 96 x 96 raw pixels (never an encoded file: nothing from the network goes to a picture decoder), in 29
 * messages of the id 0x22, guaranteed, {u8 kind (1 Steam's, 0 the campaign's), u8 part, 960 bytes}, one to each player
 * every 0.1 s (0.3 s in a race), so 3 seconds after a player has come. Kept by the players' wire ids (1 .. 8). */
#include <windows.h>
#include <string.h>
#include <stdlib.h>
#include "gm.h"
#include "mem.h"
#include "csi.h"
#include "gmp.h"
#include "net.h"
#include "gmnet.h"
#include "gameinfo.h"
#include "racers.h"
#include "players.h"
#include "plat.h"
#include "steamprof.h"
#include "gamefont.h"
#include "netface.h"


#define SIDE 96
#define BYTES (SIDE * SIDE * 3)
#define PART 960
#define PARTS ((BYTES + PART - 1) / PART)
#define IDS 9
#define CARS 6

typedef struct NETFACE {
    unsigned char *px;              /* B, G, R */
    unsigned char got[PARTS];
    int nGot, steam;
    int sent;                       /* the parts of our picture this player has been sent */
    int drawn;                      /* the texture holds it */
} NETFACE;

static NETFACE s_face[IDS];         /* by wire id */
static unsigned char s_own[BYTES];
static int s_ownOn, s_ownSteam;
static int s_carId[CARS];
static float s_wait;

int netFaceName(char *utf8, int size)
{
    unsigned char *px = NULL;
    int w, h, ok;
    utf8[0] = 0;
    if (!g_netCfg.steamProfile || g_netCfg.playerName[0])
        return 0;
    ok = steamProfile(utf8, size, &px, &w, &h);
    memFree(px);
    return ok;
}

/* a Cyrillic letter in Latin ones (the fonts of a game that is not Russian have none: such a name was blank), "" none */
static const char *latinOf(const char *u)
{
    static const char *const big[32] = {"A", "B", "V", "G", "D", "E", "Zh", "Z", "I", "Y", "K", "L", "M", "N", "O", "P", "R", "S", "T",
                                        "U", "F", "H", "C", "Ch", "Sh", "Sch", "", "Y", "", "E", "Yu", "Ya"};
    static const char *const small_[32] = {"a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p", "r", "s", "t",
                                           "u", "f", "h", "c", "ch", "sh", "sch", "", "y", "", "e", "yu", "ya"};
    const unsigned char *s = (const unsigned char *)u;
    unsigned c = (s[0] & 0xe0) == 0xc0 ? (s[0] & 0x1fu) << 6 | (s[1] & 0x3fu) : 0;
    if (c >= 0x410 && c < 0x430)
        return big[c - 0x410];
    if (c >= 0x430 && c < 0x450)
        return small_[c - 0x430];
    switch (c) {
    case 0x401: return "Yo";
    case 0x451: return "yo";
    case 0x404: return "Ye";
    case 0x454: return "ye";
    case 0x406: return "I";
    case 0x456: return "i";
    case 0x407: return "Yi";
    case 0x457: return "yi";
    case 0x40e: return "U";
    case 0x45e: return "u";
    case 0x490: return "G";
    case 0x491: return "g";
    }
    return "";
}

/* a letter's place in the game's font: the letter, else (the English fonts have no accents) its plain one, 0 none */
static char glyphOf(const char *u)
{
    static const unsigned cp[2] = {0, 20127 /* US-ASCII: the nearest plain letter */};
    int i;
    for (i = 0; i < 2; i++) {
        char c[8];
        if (platUtf8ToCp(cp[i] ? cp[i] : langCodePage(), u, c, sizeof(c)) != 2 || (unsigned char)c[0] < 0x20 || c[0] == 0x7f ||
            (c[0] == '?' && u[0] != '?'))
            continue;
        if (c[0] == ' ' || !g_fontSmash20 || g_fontSmash20->glyph[(unsigned char)c[0]].page >= 0)
            return c[0];
    }
    return u[0] == '_' ? ' ' : 0;
}

int netFaceShown(const char *utf8, char *out, int size)
{
    const unsigned char *s = (const unsigned char *)utf8;
    int n = 0, letters = 0;
    while (*s && n < size - 1) {
        char u[5], c;
        int k = *s < 0x80 ? 1 : (*s & 0xe0) == 0xc0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 : (*s & 0xf8) == 0xf0 ? 4 : 0, i;
        if (!k) {
            s++;
            continue;
        }
        for (i = 0; i < k && s[i]; i++)
            u[i] = (char)s[i];
        u[i] = 0;
        s += i;
        if (i < k)
            break;
        /* (what the game's fonts cannot show is left out; '%' too: names go through the text formats) */
        c = glyphOf(u);
        if (!c) {
            const char *l = latinOf(u);
            letters += *l != 0;
            while (*l && n < size - 1)
                out[n++] = *l++;
            continue;
        }
        if (c == '%' || (c == ' ' && (!n || out[n - 1] == ' ')))
            continue;
        letters += c != ' ' && c != '?';
        out[n++] = c;
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
    return letters > 0;
}

int netFaceShownCp(unsigned cp, const char *in, char *out, int size)
{
    char u[0x80];
    return platCpToUtf8(cp, in, u, sizeof(u)) > 0 && netFaceShown(u, out, size);
}

void netFaceText(unsigned cp, const char *in, int n, char *out, int size)
{
    int i, k = 0;
    for (i = 0; i < n && in[i] && k < size - 1; i++) {
        char one[2], u[8], c = in[i];
        const char *l = "";
        one[0] = c, one[1] = 0;
        if ((unsigned char)c >= 0x80) {
            if (platCpToUtf8(cp, one, u, sizeof(u)) <= 0)
                continue;
            if (!(c = glyphOf(u)))
                l = latinOf(u);
        }
        if (c)
            out[k++] = c;
        while (*l && k < size - 1)
            out[k++] = *l++;
    }
    out[k] = 0;
}

/* a picture's part (w x h of rows of pitch bytes, B G R A) on SIDE x SIDE, each pixel the mean of what it covers */
static void shrink(const unsigned char *src, int w, int h, int pitch, unsigned char *out)
{
    int x, y, i, j, k;
    for (y = 0; y < SIDE; y++)
        for (x = 0; x < SIDE; x++) {
            int x0 = x * w / SIDE, x1 = (x + 1) * w / SIDE, y0 = y * h / SIDE, y1 = (y + 1) * h / SIDE;
            unsigned sum[3] = {0, 0, 0}, n;
            x1 = x1 > x0 ? x1 : x0 + 1, y1 = y1 > y0 ? y1 : y0 + 1;
            n = (unsigned)((x1 - x0) * (y1 - y0));
            for (j = y0; j < y1; j++)
                for (i = x0; i < x1; i++)
                    for (k = 0; k < 3; k++)
                        sum[k] += src[j * pitch + i * 4 + k];
            for (k = 0; k < 3; k++)
                out[(y * SIDE + x) * 3 + k] = (unsigned char)((sum[k] + n / 2) / n);
        }
}

void netFaceBegin(const PLAYER *p)
{
    unsigned char *px = NULL;
    char name[0x80];
    int w = 0, h = 0, i;
    for (i = 0; i < IDS; i++) {
        memFree(s_face[i].px);
        memset(&s_face[i], 0, sizeof(s_face[i]));
    }
    for (i = 0; i < CARS; i++)
        s_carId[i] = 0;
    s_ownOn = s_ownSteam = 0;
    s_wait = 0.0f;
    if (g_netCfg.steamProfile && steamProfile(name, sizeof(name), &px, &w, &h) && px) {
        shrink(px, w, h, w * 4, s_own);
        s_ownOn = s_ownSteam = 1;
    }
    memFree(px);
    if (!s_ownOn && p && p->face && p->face->h.width && p->face->h.height) {
        /* the campaign's: the part the results page shows (raceresults.c faceDraw) */
        w = (int)p->face->h.width, h = (int)p->face->h.height;
        px = (unsigned char *)memAlloc((size_t)w * h * 4);
        if (px && csiToBGRA(p->face, 0, px, w * 4)) {
            i = (int)((float)h * 0.6171875f);
            shrink(px, w, i > 0 ? i : 1, w * 4, s_own);
            s_ownOn = 1;
        }
        memFree(px);
    }
    logMsg("Network: the player's picture: %s", s_ownSteam ? "the Steam profile's" : s_ownOn ? "the campaign's" : "none");
}

void netFaceNew(int id)
{
    if (id < 1 || id >= IDS)
        return;
    memFree(s_face[id].px);
    memset(&s_face[id], 0, sizeof(s_face[id]));
}

void netFaceFrame(float dt)
{
    unsigned char b[2 + PART];
    int i, n = gmRaceNetCount(), mode = gsGetMode();
    if ((mode != 7 && mode != 8) || !s_ownOn || !netSessionGetActive() || n < 2)
        return;
    if ((s_wait -= dt) > 0.0f)
        return;
    s_wait = racersPlayerCar(0) ? 0.3f : 0.1f;
    for (i = 1; i < n; i++) {       /* (record 0 is this player) */
        NETPLAYER *p = gmRaceNetPlayer(i);
        int id = p ? netPlayerId(p) : 0, at, size;
        if (id < 1 || id >= IDS || s_face[id].sent >= PARTS)
            continue;
        at = s_face[id].sent * PART;
        size = BYTES - at < PART ? BYTES - at : PART;
        b[0] = (unsigned char)s_ownSteam;
        b[1] = (unsigned char)s_face[id].sent;
        memcpy(b + 2, s_own + at, (size_t)size);
        if (gmNetSend0(p, NETFACE_ID, b, 2 + size, NETSEND_GUARANTEED))
            s_face[id].sent++;
    }
}

void netFaceMsg(const GMNETMSG *m)
{
    const unsigned char *d = (const unsigned char *)m->data;
    int id = m->sender ? netPlayerId(m->sender) : 0, part, size;
    NETFACE *f;
    if (id < 1 || id >= IDS || !d || m->size < 3 || (part = d[1]) >= PARTS)
        return;
    size = BYTES - part * PART < PART ? BYTES - part * PART : PART;
    f = &s_face[id];
    if (m->size != (unsigned)size + 2 || f->got[part])
        return;
    if (!f->px && !(f->px = (unsigned char *)memAlloc(BYTES)))
        return;
    memcpy(f->px + part * PART, d + 2, (size_t)size);
    f->got[part] = 1;
    f->steam = d[0] != 0;
    if (++f->nGot == PARTS)
        logMsg("Network: player %i's picture is here (%s)", id, f->steam ? "Steam" : "campaign");
}

void netFaceRacer(int car, int id)
{
    if (car >= 0 && car < CARS)
        s_carId[car] = id;
}

TEXTURE *netFaceTexture(int car, int *steam)
{
    int id = car >= 0 && car < CARS ? s_carId[car] : 0, own, i;
    const unsigned char *px;
    char name[16];
    TEXTURE *t;
    csiHEADER hd;
    csiPICTURE *pic;
    if (id < 1 || id >= IDS)
        return NULL;
    own = netPlayerId(gmRaceNetPlayer(0)) == id;
    px = own ? (s_ownOn ? s_own : NULL) : s_face[id].nGot == PARTS ? s_face[id].px : NULL;
    if (!px)
        return NULL;
    *steam = own ? s_ownSteam : s_face[id].steam;
    _snprintf(name, sizeof(name), "*NetFace%i", id);
    t = texFind(name);
    if (t && s_face[id].drawn)
        return t;
    if (!t && !(t = texCreate(name, 3, TEXF_MANUAL)))
        return NULL;
    memset(&hd, 0, sizeof(hd));
    hd.width = hd.height = SIDE;
    hd.mips = 1;
    csiHeaderApplyFormat(&hd, CSI_ARGB8888);
    if (!(pic = csiCreateImage(&hd)))
        return NULL;
    for (i = 0; i < SIDE * SIDE; i++) {
        memcpy(pic->mip[0] + i * 4, px + i * 3, 3);
        pic->mip[0][i * 4 + 3] = 255;
    }
    texUnload(t);                   /* (as faceSetAI) */
    t->flags |= TEXF_MANUAL;
    texSetPicture(t, pic, 1);
    t->flags &= ~TEXF_MANUAL;
    s_face[id].drawn = texLoad(t, NULL);
    csiDestroyImage(pic);
    return t;
}
