/* GLEX: the level scripts (RCCARS.exe 0x4e0a80 - 0x4e27d0). A SCRI object's text is a timeline, one entry per
 * line: "<time> <keyword> <arguments>" (RCCars.sb: LevelEntry, RaceEntry, LevelFinish, NetEntry, 2PLEntry,
 * RaceAgain; RCCarsDB\beach_4.sb: ChampionshipEntry, ChampionshipWin; beach_1 / country_3 / country_4: DemoEntry).
 * 0x4e0f30 parses a script by name (0x4e11f0 with the arguments of 0x4e1a20) into entries of 0x570 bytes and
 * starts it; the runner 0x4e1d90 executes every entry whose time has come and waits at a `Block` until its game
 * message has arrived (GLEX 0x6b GMP_INIT_MAP, 0x6d GMP_INIT, the first 0x68 = GMP_RENDER, the key press,
 * the network's sync); GLEX message 3 moves the script's camera (0x4e2460: `TranslateCamera`'s flight between two
 * camera matrices, 0x406c30, and `CameraInterest`'s look-at) and advances the script's time while no entry is due.
 * The camera opcodes act on view 0's camera; `CameraFollow None` takes the view from its owner (focus slot 12), so
 * no car moves the camera until `CameraFollow $Active` gives it back (the car's GMP_SET_FOCUS snaps it).
 *
 * Interim (not the original's code path, or left out):
 *  - there is no 'GLEX' address: race.c / mapevent.c / cockpit.c pass its messages (raceScriptMsg, raceScriptFrame,
 *    raceScriptRendered); the time advances only while the gmp is not idle and the race screen runs (race.c);
 *  - the level's scripts, cameras and markers (GLEX 600 at mapEvent 3: 0x4e1120 / 0x4e1170 / 0x4e11b0, the SCRI
 *    ones only with header flag 4) are kept as copies of the fields used, not as modDuplicate objects in DESC
 *    lists; the database's are looked up in its tree (the same objects in the same order as GLEX 0x69's lists);
 *  - the text is read by a small line reader here instead of tio's text stream (0x4e11f0's tiohReadLine /
 *    ReadWord / ReadStr / ReadFloat / CheckKeyword): `//` and C comments, words, quoted strings, numbers (strtod;
 *    the shipped scripts' numbers are exact in both), 'FOURCC' constants; the keywords any case;
 *  - opcode 6 Console (0x47dc50) is not rebuilt (logged); 7 Message goes to the '&MSG' overlay (gmrovl.c);
 *    ShowTable's network table of modes
 *    7 / 8 (0x4cc770) is the results page of the other modes with the network's buttons (raceresults.c); the key
 *    press flag 0x40 (`Block PressKey`, `OnKey`) is never set here; the network's 0x80 (`Block Syncronize`) comes
 *    with the timed net id 9 (race.c, raceScriptSynced).
 * Rebuild only: a log line (level 5) for every entry executed. */
#include <ctype.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "mod.h"
#include "gmload.h"
#include "gmview.h"
#include "r3d_camera.h"
#include "r3dscene.h"
#include "players.h"
#include "racers.h"
#include "racelogic.h"
#include "gmrdlg.h"
#include "modern.h"
#include "part.h"
#include "race.h"
#include "gmnet.h"
#include "net.h"
#include "plat.h"
#include "gamepad.h"
#include "luamod.h"
#include "d3d8emu.h"
#include "gmrovl.h"

/* (modern, not in the original) the countdown's steps (Show3 / Show2 / Show1 / StartRace: 3, 2, 1, 0) to the pads'
 * CountdownRumble (gamepad.c) and the mods' Lua onCountdown */
static void countdownModern(int n)
{
    if (n == 3 && getenv("RCCARSRE_SRAND")) {  /* rebuild only, a test aid (default off): the countdown's first step
                                                 * seeds rand() and restarts the frame dumps' numbering, so that two
                                                 * runs (the renderer comparisons) show the same race at a frame */
        srand((unsigned)atoi(getenv("RCCARSRE_SRAND")));
        d8DumpRebase();
        logMsg("GLEX: RCCARSRE_SRAND: the countdown starts, rand() seeded, frame dumps counted from here");
    }
    padCountdown(n);
    luaEvCountdown(n);
}

int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz,
               float *out);                                     /* 0x4089b0 */

typedef struct GLEXARG {            /* 0x114 bytes: an entry's argument (0x4e1a20) */
    int type;                       /* +0x00 0 a word / nothing, 1 None, 2 int, 3 float, 4 string, 5 an instance's
                                     * name, 6 $Active, 7 $Focus, 8 $Follow, 9 an address, 10 a marker's matrix,
                                     * 11 a camera's matrix, 12 All */
    int i1;                         /* +0x04 the int / the address's id / a Block's keyword */
    int i2;                         /* +0x08 the address's number */
    float f;                        /* +0x0c the float */
    int index;                      /* +0x10 $Active $n: n - 1 */
    union {
        char s[0x100];              /* +0x14 the string / word */
        float m[16];                /* +0x14 the matrix */
    } u;
} GLEXARG;

typedef struct GLEXENTRY {          /* 0x570 bytes */
    float time;                     /* +0x000 */
    int op;                         /* +0x004 the keyword's number */
    int nArgs;                      /* +0x008 */
    GLEXARG arg[5];                 /* +0x00c */
} GLEXENTRY;

typedef char glexArgSize[sizeof(GLEXARG) == 0x114 ? 1 : -1];
typedef char glexEntrySize[sizeof(GLEXENTRY) == 0x570 ? 1 : -1];
typedef char glexArg1Off[offsetof(GLEXENTRY, arg) + sizeof(GLEXARG) == 0x120 ? 1 : -1];

/* the keywords of 0x4e11f0 */
static const struct { const char *name; int id; } s_keys[] = {
    {"NOP", 1}, {"Label", 2}, {"SetIdle", 3}, {"ClearIdle", 4}, {"Set", 5}, {"Console", 6}, {"Message", 7},
    {"CameraFollow", 8}, {"CameraFollow2", 9}, {"SetCamera", 10}, {"TranslateCamera", 11},
    {"CameraInterest", 12}, {"SetFocus", 13}, {"SetFocus2", 14}, {"SetActive", 15}, {"SetActive2", 16},
    {"SetPosition", 17}, {"ShowInstance", 18}, {"HideInstance", 19}, {"Show3", 25}, {"Show2", 26},
    {"Show1", 27}, {"StartRace", 28}, {"ShowFinish", 29}, {"ShowTable", 30}, {"Cancel", 20}, {"CloseMap", 21},
    {"LoadMap", 24}, {"Block", 22}, {"OnKey", 23}, {"EnterDemo", 31}, {"ShowWin", 32}, {"HideWin", 33},
    {"ShowSync", 34}, {"NetStartRace", 35}, {"GMP_INIT_MAP", 100}, {"GMP_INIT", 101}, {"GMP_RENDER", 102},
    {"PressKey", 103}, {"Syncronize", 104}};

static R3D_CAMERA s_scratch;        /* 0x14ab4d8 (made at GLEX message 1): the cameras' matrices are made in it */
static GLEXENTRY *s_ent;            /* 0x14ab4dc */
static int s_pos;                   /* 0x14ab4e0 the next entry */
static int s_n;                     /* 0x14ab4fc */
static int s_cap;                   /* 0x14ab500 */
static float s_time;                /* 0x14ab4d4 the script's time */
static unsigned s_flags;            /* 0x149a708: 1 running, 2 a camera flight, 4 the camera's interest, 8 / 0x10 /
                                     * 0x20 / 0x40 / 0x80 GMP_INIT_MAP / GMP_INIT / GMP_RENDER / PressKey /
                                     * Syncronize have come */
static float s_flyTime;             /* 0x14ab508 */
static R3DINST *s_interest;         /* 0x14ab50c the object looked at (NULL: the point) */
static float s_interestPos[3];      /* 0x14ab510 */
static const char *s_label;         /* 0x14ab51c OnKey's label */
static float s_flyDur;              /* 0x14ab520 */
static float s_flyTo[16];           /* 0x14ab528 */
static float s_flyFrom[16];         /* 0x14ab568 */

/* ---- the text (interim for tio's text stream) ---- */

typedef struct GLEXRDR {
    char *buf;                      /* the text with its comments blanked */
    char *line, *p;                 /* the current line, the position in it */
    char *next;                     /* the next line */
    const char *name;
    int lineNo, err;
} GLEXRDR;

static void rdError(GLEXRDR *r, const char *what, const char *arg)
{
    logErr("Script %s, line %i: %s%s%s", r->name, r->lineNo, what, arg ? " " : "", arg ? arg : "");
    r->err = 1;
}

/* the text without comments (`//` to the line's end, C comments; the line ends stay) */
static char *rdStrip(const char *text, int size)
{
    char *b = (char *)memAlloc((size_t)size + 1);
    int i = 0, o = 0, q = 0;
    if (!b)
        return NULL;
    while (i < size && text[i]) {
        char c = text[i];
        if (!q && c == '/' && i + 1 < size && text[i + 1] == '/') {
            while (i < size && text[i] && text[i] != '\n')
                i++;
            continue;
        }
        if (!q && c == '/' && i + 1 < size && text[i + 1] == '*') {
            for (i += 2; i < size && text[i] && !(text[i] == '*' && i + 1 < size && text[i + 1] == '/'); i++)
                if (text[i] == '\n')
                    b[o++] = '\n';
            i += 2;
            continue;
        }
        if (c == '"')
            q = !q;
        if (c == '\n')
            q = 0;
        b[o++] = c == '\r' ? ' ' : c;
        i++;
    }
    b[o] = 0;
    return b;
}

/* tiohReadLine: the next line with something on it; 0 at the end */
static int rdLine(GLEXRDR *r)
{
    while (r->next && *r->next) {
        char *s = r->next, *e = strchr(s, '\n');
        if (e) {
            *e = 0;
            r->next = e + 1;
        } else
            r->next = s + strlen(s);
        r->lineNo++;
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s) {
            r->line = r->p = s;
            return 1;
        }
    }
    return 0;
}

/* tiohReadChar(0x600): the next character on the line (blanks skipped), not taken; 0 at the line's end */
static char rdPeek(GLEXRDR *r)
{
    while (*r->p == ' ' || *r->p == '\t')
        r->p++;
    return *r->p;
}

/* tiohReadChar(c): the expected character taken */
static void rdChar(GLEXRDR *r, char c)
{
    if (rdPeek(r) == c)
        r->p++;
    else {
        char s[2] = {c, 0};
        rdError(r, "expected", s);
    }
}

/* tiohReadWord */
static const char *rdWord(GLEXRDR *r, char *w, int size)
{
    int n = 0;
    rdPeek(r);
    while (*r->p && *r->p != ' ' && *r->p != '\t' && *r->p != '"' && *r->p != '\'' && *r->p != '=' &&
           *r->p != '$') {
        if (n < size - 1)
            w[n++] = *r->p;
        r->p++;
    }
    w[n] = 0;
    if (!n)
        rdError(r, "a word expected", NULL);
    return w;
}

/* tiohReadWord with the word expected */
static void rdWordIs(GLEXRDR *r, const char *want)
{
    char w[0x40];
    if (_stricmp(rdWord(r, w, sizeof(w)), want))
        rdError(r, "expected", want);
}

/* tiohReadStr: a quoted string (at most size - 1 characters kept) */
static const char *rdStr(GLEXRDR *r, char *s, int size)
{
    int n = 0;
    s[0] = 0;
    if (rdPeek(r) != '"') {
        rdError(r, "a string expected", NULL);
        return s;
    }
    for (r->p++; *r->p && *r->p != '"'; r->p++)
        if (n < size - 1)
            s[n++] = *r->p;
    s[n] = 0;
    if (*r->p == '"')
        r->p++;
    else
        rdError(r, "unclosed string", NULL);
    return s;
}

/* tiohReadFloat */
static float rdFloat(GLEXRDR *r)
{
    char *e;
    double v;
    rdPeek(r);
    v = strtod(r->p, &e);
    if (e == r->p)
        rdError(r, "a number expected", NULL);
    r->p = e;
    return (float)v;
}

/* tiohReadInt */
static int rdInt(GLEXRDR *r)
{
    char *e;
    long v;
    rdPeek(r);
    v = strtol(r->p, &e, 10);
    if (e == r->p)
        rdError(r, "a number expected", NULL);
    r->p = e;
    return (int)v;
}

/* tiohReadExp_I: an integer or a character constant ('$CAR' as the compiler's multi-character constant) */
static int rdExpI(GLEXRDR *r)
{
    unsigned v = 0;
    if (rdPeek(r) != '\'')
        return rdInt(r);
    for (r->p++; *r->p && *r->p != '\''; r->p++)
        v = v << 8 | (unsigned char)*r->p;
    if (*r->p == '\'')
        r->p++;
    else
        rdError(r, "unclosed constant", NULL);
    return (int)v;
}

/* tiohCheckKeyword: the keyword's number, 0 when it is none */
static int keyword(const char *w)
{
    int i;
    for (i = 0; i < (int)(sizeof(s_keys) / sizeof(s_keys[0])); i++)
        if (!_stricmp(w, s_keys[i].name))
            return s_keys[i].id;
    return 0;
}

/* ---- the objects ---- */

typedef struct GLEXFIND {
    const char *name;
    unsigned cls;
    MODOBJ *found;
} GLEXFIND;

static int findProc(MODOBJ *o, int msg, void *param)
{
    GLEXFIND *f = (GLEXFIND *)param;
    (void)msg;
    if (o->cls == f->cls && (f->cls != MOD_SCRI || (o->flags10 & 4)) && !_stricmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return modForAllChild(o, findProc, param);
}

typedef struct GLEXCOPY {           /* the level's part of an object GLEX keeps (interim for its DESC lists) */
    unsigned cls;
    char name[0x40];
    char *text;                     /* SCRI */
    int size;
    float pos[3], dir[3];           /* CAMR */
    MODTRS trs;                     /* MARK */
} GLEXCOPY;

static GLEXCOPY *s_copies;          /* (0x14ab4f0 / 0x14ab4f4 / 0x14ab4f8: the level's SCRI / MARK / CAMR lists) */
static int s_nCopies;

static int copyProc(MODOBJ *o, int msg, void *param)
{
    (void)msg;
    if ((o->cls == MOD_SCRI && (o->flags10 & 4)) || o->cls == MOD_CAMR || o->cls == MOD_MARK) {
        GLEXCOPY *n = (GLEXCOPY *)memRealloc(s_copies, (size_t)(s_nCopies + 1) * sizeof(GLEXCOPY));
        if (n) {
            GLEXCOPY *c = &n[s_nCopies++];
            s_copies = n;
            memset(c, 0, sizeof(*c));
            c->cls = o->cls;
            memcpy(c->name, o->name, sizeof(c->name));
            if (o->cls == MOD_SCRI && ((MODSCRI *)o)->text && (c->text = (char *)memAlloc((size_t)((MODSCRI *)o)->size
                                                                                         + 1)) != NULL) {
                c->size = ((MODSCRI *)o)->size;
                memcpy(c->text, ((MODSCRI *)o)->text, (size_t)c->size);
                c->text[c->size] = 0;
            } else if (o->cls == MOD_CAMR) {
                memcpy(c->pos, ((MODCAMR *)o)->pos, sizeof(c->pos));
                memcpy(c->dir, ((MODCAMR *)o)->dir, sizeof(c->dir));
            } else if (o->cls == MOD_MARK)
                c->trs = ((MODINST *)o)->trs;
        }
    }
    return modForAllChild(o, copyProc, param);
}

/* the level's lists emptied (0x4e1100 at GLEX 0x6c) */
static void copiesFree(void)
{
    int i;
    for (i = 0; i < s_nCopies; i++)
        memFree(s_copies[i].text);
    memFree(s_copies);
    s_copies = NULL;
    s_nCopies = 0;
}

/* @ 0x4e0a80 message 600 (mapEvent 3, the level's model): its scripts (header flag 4, 0x4e1120), cameras
 * (0x4e1170) and markers (0x4e11b0) kept, as the model is freed when the load ends. Interim: the fields used are
 * copied here instead of modDuplicate into GLEX's DESC lists (the rebuilt SCRI kind has no copy case). */
static void copiesTake(MODOBJ *model)
{
    copiesFree();
    if (model)
        copyProc(model, 0, NULL);
}

/* 0x4e1040 (SCRI), 0x4e10c0 (CAMR), 0x4e1080 (MARK): the level's first, then the database's (the database's
 * lists of GLEX 0x69 hold the same objects as the tree: looked up there directly) */
static const GLEXCOPY *findObj(const char *name, unsigned cls, GLEXCOPY *db)
{
    GLEXFIND f;
    int i;
    for (i = 0; i < s_nCopies; i++)
        if (s_copies[i].cls == cls && !_stricmp(s_copies[i].name, name))
            return &s_copies[i];
    f.name = name;
    f.cls = cls;
    f.found = NULL;
    if (modGetDBRoot())
        findProc(modGetDBRoot(), 0, &f);
    if (!f.found)
        return NULL;
    memset(db, 0, sizeof(*db));
    db->cls = cls;
    if (cls == MOD_SCRI) {
        db->text = ((MODSCRI *)f.found)->text;
        db->size = ((MODSCRI *)f.found)->size;
    } else if (cls == MOD_CAMR) {
        memcpy(db->pos, ((MODCAMR *)f.found)->pos, sizeof(db->pos));
        memcpy(db->dir, ((MODCAMR *)f.found)->dir, sizeof(db->dir));
    } else
        db->trs = ((MODINST *)f.found)->trs;
    return db;
}

/* ---- the parser ---- */

/* @ 0x4e1a20  one argument by the mask of the kinds allowed: 1 None, 2 "instance", 4 $Active, 8 $Focus, 0x10
 * $Follow, 0x20 'address' n, 0x40 Marker "name", 0x80 Camera "name", 0x100 All, 0x200 "string", 0x400 int,
 * 0x800 float, 0x1000 a word only */
static void parseArg(GLEXRDR *r, GLEXARG *a, unsigned mask)
{
    char w[0x100];
    const char *src;
    char c;
    a->type = 0;
    c = rdPeek(r);
    if (c == '"') {
        if (mask & 2) {
            a->type = 5;
            src = rdStr(r, w, 0x40);
        } else if (mask & 0x200) {
            a->type = 4;
            src = rdStr(r, w, 0x100);
        } else
            return;
    } else if (c == '$') {
        rdChar(r, '$');
        rdWord(r, w, 0x40);
        if (!_stricmp(w, "Active") && (mask & 4))
            a->type = 6;
        else if (!_stricmp(w, "Focus") && (mask & 8))
            a->type = 7;
        else if (!_stricmp(w, "Follow") && (mask & 0x10))
            a->type = 8;
        a->index = 0;
        if (rdPeek(r) != '$')
            return;
        rdChar(r, '$');
        a->index = rdInt(r) - 1;
        return;
    } else if (c == '\'') {
        if (mask & 0x20) {
            a->type = 9;
            a->i1 = rdExpI(r);
            a->i2 = rdInt(r);
            return;
        }
        rdError(r, "Address not allowed", NULL);
        return;
    } else if (!isalpha((unsigned char)c)) {
        if (mask & 0x400) {
            a->type = 2;
            a->i1 = rdInt(r);
            return;
        }
        if (!(mask & 0x800))
            return;
        a->type = 3;
        a->f = rdFloat(r);
        return;
    } else {
        src = rdWord(r, w, 0x40);
        if (!(mask & 0x1000)) {
            if (!_stricmp(w, "None") && (mask & 1)) {
                a->type = 1;
                return;
            }
            if (!_stricmp(w, "All") && (mask & 0x100)) {
                a->type = 0xc;
                return;
            }
            if (!_stricmp(w, "Camera") && (mask & 0x80)) {
                const GLEXCOPY *cam;
                GLEXCOPY db;
                a->type = 0xb;
                rdStr(r, w, 0x40);
                if (!(cam = findObj(w, MOD_CAMR, &db))) {
                    rdError(r, "Camera not found:", w);
                    return;
                }
                camSetPos(&s_scratch, cam->pos[0], cam->pos[1], cam->pos[2]);
                camLookAt(&s_scratch, cam->dir);
                memcpy(a->u.m, s_scratch.world, sizeof(a->u.m));
                return;
            }
            if (_stricmp(w, "Marker") || !(mask & 0x40))
                return;
            {
                const GLEXCOPY *mk;
                GLEXCOPY db;
                a->type = 10;
                rdStr(r, w, 0x40);
                if (!(mk = findObj(w, MOD_MARK, &db))) {
                    rdError(r, "Marker not found:", w);
                    return;
                }
                mtxFromTRS(mk->trs.pos[0], mk->trs.pos[1], mk->trs.pos[2], mk->trs.rot[0], mk->trs.rot[1],
                           mk->trs.rot[2], mk->trs.scale[0], mk->trs.scale[1], mk->trs.scale[2], a->u.m);
                return;
            }
        }
    }
    strncpy(a->u.s, src, sizeof(a->u.s) - 1);
    a->u.s[sizeof(a->u.s) - 1] = 0;
}

/* one line into the entry */
static void parseEntry(GLEXRDR *r, GLEXENTRY *e, float *maxTime)
{
    char w[0x100];
    e->time = rdFloat(r);
    if (*maxTime <= e->time)
        *maxTime = e->time;
    rdWord(r, w, 0x40);
    e->op = keyword(w);
    switch (e->op) {
    case 1: case 3: case 4: case 20: case 21: case 25: case 26: case 27: case 28: case 29: case 30: case 31:
    case 32: case 33: case 34: case 35:
        break;
    case 2:                             /* Label <word> */
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0x1000);
        break;
    case 5:                             /* Set "name" = "string" / int */
        e->nArgs = 2;
        parseArg(r, &e->arg[0], 0x200);
        rdChar(r, '=');
        parseArg(r, &e->arg[1], 0x600);
        break;
    case 6:                             /* Console "text" */
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0x200);
        break;
    case 7:                             /* Message <id> "text" */
        e->nArgs = 2;
        e->arg[0].type = 2;
        e->arg[0].i1 = rdExpI(r);
        parseArg(r, &e->arg[1], 0x200);
        break;
    case 8:                             /* CameraFollow(2) */
    case 9:
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0x2f);
        break;
    case 10:                            /* SetCamera */
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0xc2);
        break;
    case 11:                            /* TranslateCamera Camera / Marker "name" <seconds> */
        e->nArgs = 2;
        parseArg(r, &e->arg[0], 0xc0);
        e->arg[1].type = 3;
        e->arg[1].f = rdFloat(r);
        break;
    case 12:                            /* CameraInterest */
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0xff);
        break;
    case 13:                            /* SetFocus(2) */
    case 14:
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0x37);
        break;
    case 15:                            /* SetActive(2) */
    case 16:
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0x3b);
        break;
    case 17:                            /* SetPosition (parsed, not executed: 0x4e1d90 has no case for it) */
        e->nArgs = 2;
        parseArg(r, &e->arg[0], 0x3f);
        parseArg(r, &e->arg[1], 0xc0);
        break;
    case 18:                            /* Show / HideInstance */
    case 19:
        e->nArgs = 1;
        parseArg(r, &e->arg[0], 0x13e);
        break;
    case 22:                            /* Block <message keyword> */
        e->nArgs = 1;
        e->arg[0].type = 2;
        e->arg[0].i1 = keyword(rdWord(r, w, 0x40));
        if (e->arg[0].i1 < 100 || e->arg[0].i1 > 104)
            rdError(r, "Wrong Block type", NULL);
        break;
    case 23:                            /* OnKey Any Goto <label> */
        rdWordIs(r, "Any");
        rdWordIs(r, "Goto");
        e->nArgs = 2;
        e->arg[0].type = 2;
        e->arg[0].i1 = 0;
        e->arg[1].type = 4;
        rdWord(r, e->arg[1].u.s, 0x40);
        break;
    case 24:                            /* LoadMap "level" ["entry"] (0x4e17d1: the second string when the line
                                         * goes on) */
        e->nArgs = 1;
        e->arg[0].type = 4;
        rdStr(r, e->arg[0].u.s, 0x40);
        if (rdPeek(r)) {
            e->nArgs = 2;
            e->arg[1].type = 4;
            rdStr(r, e->arg[1].u.s, 0x40);
        }
        break;
    default:
        rdError(r, "Undefined keyword", w);
    }
}

/* @ 0x4e11f0  the script's lines appended to the entries; a line that starts with a letter is `Include "name"`
 * (that script's lines appended, its times as they are) */
static int parse(const char *name, float *maxTime)
{
    GLEXCOPY db;
    const GLEXCOPY *s = findObj(name, MOD_SCRI, &db);
    GLEXRDR r;
    float local = 0.0f;
    if (!s || !s->text) {
        logMsg("Script %s not found or has no body", name);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.name = name;
    if (!(r.buf = rdStrip(s->text, s->size)))
        return 0;
    r.next = r.buf;
    while (rdLine(&r)) {
        if (!isalpha((unsigned char)rdPeek(&r))) {
            GLEXENTRY *e;
            if (s_n == s_cap) {
                GLEXENTRY *n = (GLEXENTRY *)memRealloc(s_ent, (size_t)(s_cap + 100) * sizeof(GLEXENTRY));
                if (!n) {
                    memFree(r.buf);
                    return 0;
                }
                memset(n + s_cap, 0, 100 * sizeof(GLEXENTRY));
                s_ent = n;
                s_cap += 100;
            }
            e = &s_ent[s_n];
            parseEntry(&r, e, &local);
            s_n++;
        } else {
            char inc[0x40];
            float before = local;
            rdWordIs(&r, "Include");
            rdStr(&r, inc, sizeof(inc));
            if (!parse(inc, &local)) {
                memFree(r.buf);
                return 0;
            }
            *maxTime = local - before + *maxTime;
        }
    }
    memFree(r.buf);                     /* (the latest time is kept as the original does; nothing reads it) */
    return !r.err;
}

/* ---- start / stop ---- */

/* @ 0x4e0ff0 */
int glexStop(void)
{
    if (!(s_flags & 1))
        return 0;
    memFree(s_ent);
    s_ent = NULL;
    s_cap = 0;
    s_n = 0;
    s_flags = 0;
    s_pos = 0;
    s_label = NULL;
    return 1;
}

/* @ 0x4e0f30  the script parsed and started (not while one runs); 0 when it is not found or wrong */
int glexStart(const char *name)
{
    float maxTime = 0.0f;
    static int scratch;
    if (!name || (s_flags & 1))
        return 0;
    if (!scratch) {                     /* (GLEX message 1: 0x405d00) */
        camInit(&s_scratch);
        scratch = 1;
    }
    if (!(s_ent = (GLEXENTRY *)memCalloc(100, sizeof(GLEXENTRY))))
        return 0;
    s_n = 0;
    s_cap = 100;
    s_label = NULL;
    if (!parse(name, &maxTime)) {
        memFree(s_ent);
        s_ent = NULL;
        s_cap = 0;
        s_n = 0;
        logLevel(2, "GLEX: script %s could not be started\n", name);
        return 0;
    }
    s_pos = 0;
    s_flags = 1;
    s_time = 0.0f;
    logLevel(5, "GLEX: script %s started (%i entries)\n", name, s_n);
    return 1;
}

int raceScriptRunning(void)
{
    return (s_flags & 1) != 0;
}

/* ---- the opcodes' helpers ---- */

/* @ 0x4e2560  SetFocus / SetActive / CameraFollow: the address of the argument into focus slot `slot` (12 / 13:
 * the owner of view 0 / 1, 0x487320) */
static void setFocus(int slot, const GLEXARG *a)
{
    GMPADDR *addr = NULL;
    R3DINST *i;
    switch (a->type) {
    case 1:                             /* None */
        gmpSetFocus(NULL, slot, NULL);
        return;
    case 5:
        if ((i = instFindName(g_scene, a->u.s)) != NULL)
            addr = i->addr;
        break;
    case 6:
        addr = gmpGetFocus(a->index + 8);
        break;
    case 7:
        addr = gmpGetFocus(a->index + 4);
        break;
    case 8:
        addr = viewGetOwner(viewGet(a->index), NULL);
        break;
    case 9:
        addr = gmpFindAddress((unsigned)a->i1, a->i2);
        break;
    }
    if (slot == 0xc)
        viewSetOwner(viewGet(0), addr, NULL);
    else if (slot == 0xd)
        viewSetOwner(viewGet(1), addr, NULL);
    else
        gmpSetFocus(addr, slot, NULL);
}

/* @ 0x4e2670  Show / HideInstance: the message to the argument's address (All: a broadcast) */
static void sendTo(int msg, const GLEXARG *a)
{
    GMPADDR *addr = NULL;
    R3DINST *i;
    switch (a->type) {
    case 5:
        if (!(i = instFindName(g_scene, a->u.s)))
            return;
        addr = i->addr;
        break;
    case 6:
        addr = gmpGetFocus(a->index + 8);
        break;
    case 7:
        addr = gmpGetFocus(a->index + 4);
        break;
    case 8:
        addr = viewGetOwner(viewGet(a->index), NULL);
        break;
    case 9:
        addr = gmpFindAddress((unsigned)a->i1, a->i2);
        break;
    case 0xc:
        gmpBroadcastMsg(msg, NULL, 0x20);
        return;
    default:
        return;
    }
    if (addr)
        gmpSendMsg(addr, msg, NULL, NULL);
}

/* the instance of a game object's address (the original's user data with address flag 8; the cars': racers.c) */
static R3DINST *instOfAddr(GMPADDR *a)
{
    R3DINST *i;
    if (!a)
        return NULL;
    if ((i = racersInstOf(a)) != NULL)
        return i;
    return (a->flags & 8) && a->user && ((R3DINST *)a->user)->magic == MOD_FOURCC('S', 'N', 'I', 'A') ?
           (R3DINST *)a->user : NULL;
}

/* @ 0x4e2740  CameraInterest's object (+0xf8 its matrix): by name, the active / focused object of a player
 * (0x4870c0 / 0x487050), a view's owner (0x487080), an address with an instance */
static R3DINST *argObject(const GLEXARG *a)
{
    switch (a->type) {
    case 5:
        return instFindName(g_scene, a->u.s);
    case 6:
        return instOfAddr(gmpGetFocus(a->index + 8));
    case 7:
        return instOfAddr(gmpGetFocus(a->index + 4));
    case 8:
        return instOfAddr(viewGetOwner(viewGet(a->index), NULL));
    case 9:
        return instOfAddr(gmpFindAddress((unsigned)a->i1, a->i2));
    }
    return NULL;
}

/* ---- the runner ---- */

/* @ 0x4e1d90  the entries whose time has come; 0: the next one is due later (the time goes on), 1: blocked or
 * the script is over */
static int glexRun(void)
{
    int i;
    if (!s_ent || !(s_flags & 1))
        return 1;
    if (s_label && (s_flags & 0x40)) {  /* OnKey: the key came, on from the label */
        for (; s_pos < s_n; s_pos++)
            if (s_ent[s_pos].op == 2 && !_stricmp(s_ent[s_pos].arg[0].u.s, s_label)) {
                s_time = s_ent[s_pos].time;
                break;
            }
        s_label = NULL;
    }
    if (s_pos > 0 && s_pos < s_n && s_ent[s_pos].op != 25 && luaModeStartHeld()) {
        /* (modern, Lua API 1.13 rc.mode.holdStart: a hold that comes after Show3 already ran - "Race again"'s
         * script RaceAgain shows 3 at once, before the mode's onModeLoad holds the start - goes back to that Show3,
         * unless GO (op 28) came already, so the countdown waits whole) */
        int k;
        for (k = s_pos - 1; k >= 0 && s_ent[k].op != 25 && s_ent[k].op != 28; k--)
            ;
        if (k >= 0 && s_ent[k].op == 25) {
            logLevel(5, "GLEX: the held start goes back to Show3 (entry %i, script time %.3f -> %.3f)\n", k, s_time,
                     s_ent[k].time);
            s_pos = k;
            s_time = s_ent[k].time;
        }
    }
    for (; s_pos < s_n; s_pos++) {
        GLEXENTRY *e = &s_ent[s_pos];
        if (e->op == 22) {
            unsigned bit = e->arg[0].i1 == 100 ? 8 : e->arg[0].i1 == 101 ? 0x10 : e->arg[0].i1 == 102 ? 0x20 :
                           e->arg[0].i1 == 103 ? 0x40 : e->arg[0].i1 == 104 ? 0x80 : 0;
            if (bit && !(s_flags & bit))
                return 1;
        }
        if (s_time < e->time)
            return 0;
        if (e->op == 25 && luaModeStartHeld())  /* (modern, Lua API 1.13 rc.mode.holdStart: the countdown waits,
                                                 * the script's time with it) */
            return 1;
        logLevel(5, "GLEX: %.3f op %i (script time %.3f)\n", e->time, e->op, s_time);
        switch (e->op) {
        case 3:                         /* SetIdle */
            gmpSetGMPIdle();
            break;
        case 4:                         /* ClearIdle */
            gmpClearGMPIdle();
            break;
        case 5:                         /* Set: a console variable (0x404a30 / 0x4049d0) */
            if (e->arg[1].type == 4)
                cfgSetStr(NULL, e->arg[0].u.s, e->arg[1].u.s);
            else if (e->arg[1].type == 2)
                cfgSetInt(NULL, e->arg[0].u.s, e->arg[1].i1);
            break;
        case 6:                         /* Console (0x47dc50): interim */
            logLevel(2, "GLEX: Console \"%s\" is not rebuilt\n", e->arg[0].u.s);
            break;
        case 7:                         /* Message (0x4e1faa): the text into '&MSG' with the flags (0x47ff40) */
            msgOverlaySet(g_msgAddr, (unsigned)e->arg[0].i1, "%s", e->arg[1].u.s);
            break;
        case 8:                         /* CameraFollow / CameraFollow2 */
            setFocus(0xc, &e->arg[0]);
            break;
        case 9:
            setFocus(0xd, &e->arg[0]);
            break;
        case 10: {                      /* SetCamera: view 0 at the object's / matrix's position, looking along its
                                         * Z axis; a flight stops */
            const float *m = NULL;
            R3DINST *o;
            if (e->arg[0].type == 5) {
                if ((o = instFindName(g_scene, e->arg[0].u.s)) != NULL)
                    m = o->matrix;
            } else if (e->arg[0].type == 10 || e->arg[0].type == 11)
                m = e->arg[0].u.m;
            if (m) {
                R3D_CAMERA *cam;
                float dir[3];
                dir[0] = m[8], dir[1] = m[9], dir[2] = m[10];   /* 0x40cbf0 */
                s_flags &= ~2u;
                if ((cam = viewGet(0)) != NULL) {
                    camSetPos(cam, m[12], m[13], m[14]);        /* 0x40cbb0 */
                    camLookDir(cam, dir);
                }
            }
            break;
        }
        case 11: {                      /* TranslateCamera: from view 0's matrix to the argument's in arg 2 s */
            R3D_CAMERA *cam = viewGet(0);
            s_flyTime = 0.0f;
            s_flags |= 2;
            s_flyDur = e->arg[1].f;
            if (cam)
                memcpy(s_flyFrom, cam->world, sizeof(s_flyFrom));
            memcpy(s_flyTo, e->arg[0].u.m, sizeof(s_flyTo));
            break;
        }
        case 12:                        /* CameraInterest */
            if (e->arg[0].type == 1)
                s_flags &= ~4u;
            else {
                s_flags |= 4;
                s_interest = NULL;
                if (e->arg[0].type == 11 || e->arg[0].type == 10)
                    s_interestPos[0] = e->arg[0].u.m[12], s_interestPos[1] = e->arg[0].u.m[13],
                    s_interestPos[2] = e->arg[0].u.m[14];
                else
                    s_interest = argObject(&e->arg[0]);
            }
            break;
        case 13:                        /* SetFocus / SetFocus2 / SetActive / SetActive2 */
            setFocus(4, &e->arg[0]);
            break;
        case 14:
            setFocus(5, &e->arg[0]);
            break;
        case 15:
            setFocus(8, &e->arg[0]);
            break;
        case 16:
            setFocus(9, &e->arg[0]);
            break;
        case 18:                        /* ShowInstance / HideInstance */
            sendTo(0x81, &e->arg[0]);
            break;
        case 19:
            sendTo(0x82, &e->arg[0]);
            break;
        case 20:                        /* Cancel */
            glexStop();
            s_pos++;
            return 0;
        case 21:                        /* CloseMap */
            gmUnload(2);
            s_pos++;
            return 0;
        case 22:                        /* Block (PressKey: the key is taken) */
            if (e->arg[0].i1 == 103)
                s_flags &= ~0x40u;
            break;
        case 23:                        /* OnKey Any Goto <label> */
            s_label = e->arg[1].u.s;
            if (!_stricmp(s_label, "None"))
                s_label = NULL;
            s_flags &= ~0x40u;
            break;
        case 24: {                      /* LoadMap */
            char level[0x40], entry[0x40];
            strcpy(level, e->arg[0].u.s);
            strcpy(entry, e->arg[1].u.s);
            gmLoadMap(level, e->nArgs == 1 ? NULL : entry);
            glexStop();
            return 0;
        }
        case 25:                        /* Show3 */
            raceStartSound();
            cockpitFadeStart();
            for (i = 0; i < 2; i++)
                cockpitMessage(i, 5, 1.0f, 0.0f, 1);
            countdownModern(3);              /* (modern: the pads' pulse, Lua onCountdown) */
            logLevel(5, "RACE: countdown 3 (script time %.3f)\n", s_time);
            break;
        case 26:                        /* Show2 */
            for (i = 0; i < 2; i++)
                cockpitMessage(i, 6, 1.0f, 0.0f, 1);
            countdownModern(2);
            logLevel(5, "RACE: countdown 2 (script time %.3f)\n", s_time);
            break;
        case 27:                        /* Show1 */
            for (i = 0; i < 2; i++)
                cockpitMessage(i, 7, 1.0f, 0.0f, 1);
            countdownModern(1);
            logLevel(5, "RACE: countdown 1 (script time %.3f)\n", s_time);
            break;
        case 28:                        /* StartRace / NetStartRace */
        case 35:
            gmpBroadcastMsg(0x259, NULL, 0x20);
            for (i = 0; i < 2; i++)
                cockpitMessage(i, 9, 2.0f, 0.0f, 1);
            countdownModern(0);
            logLevel(5, "RACE: GO - broadcast 0x259 (script time %.3f)\n", s_time);
            break;
        case 30:                        /* ShowTable: the results screen 0x4c45f0 (raceresults.c); modes 7 / 8 the
                                         * network's 0x4cc770 (interim: the same page with the network's buttons,
                                         * raceresults.c) */
            if (gsGetMode() == 7 || gsGetMode() == 8) {
                logLevel(5, "RACE: ShowTable, the network's results (script time %.3f)\n", s_time);
                resultsShow();
            } else {
                logLevel(5, "RACE: ShowTable (script time %.3f)\n", s_time);
                resultsShow();
            }
            break;
        case 31:                        /* EnterDemo */
            g_gameFlags |= 0x200;
            break;
        case 32:                        /* ShowWin: the championship's dialog 0x4c1420 (menuchampwin.c) */
            champWinShow();
            break;
        case 33:                        /* HideWin: the top screen popped (0x43fb20 / 0x43fb40) */
            champWinHide();
            break;
        case 34:                        /* ShowSync (0x4e22fc): the box "Synchronization with server" over the race
                                         * screen, the own flag 2 (loaded); the host's start of the sync pending */
            {   /* test aid RCCARSRE_NETSTALL=<ms>[,deaf] (rebuild only, default off): the main thread blocked that
                 * long here, as a level's first frames' texture uploads did (16 s on a tester's PC, 2026-11-20);
                 * the network kept alive meanwhile (net.c netKeepAlive), with ",deaf" not (the old behaviour) */
                const char *e = getenv("RCCARSRE_NETSTALL");
                int ms = e ? atoi(e) : 0;
                if (ms > 0) {
                    unsigned end = platTicksMs() + (unsigned)ms;
                    int deaf = strstr(e, "deaf") != NULL;
                    logMsg("RCCARSRE_NETSTALL: the main thread blocked for %i ms%s", ms, deaf ? " (no keep-alive)" : "");
                    while ((int)(end - platTicksMs()) > 0) {
                        platSleep(20);
                        if (!deaf)
                            netKeepAlive();
                    }
                }
            }
            if (g_modern.waitingForPlayers)  /* (modern: the host's chat says "Waiting for players...", race.c) */
                gmrMessageBoxHidden();
            gmrMessageBox(gmRaceScreen(), 0xa47e, 0x274e, 0, 0x274e);
            gmRaceNetSetLoaded(1);
            if (gsGetMode() == 7)
                gmRaceNetSetStart(1);
            break;
        }
    }
    glexStop();
    return 1;
}

/* @ 0x4e2460  the script's camera: a flight's step (0x406c30, at its end the target), view 0's camera set to it
 * (0x406730); then the interest's look-at (0x4063e0) */
static void glexCamera(float dt)
{
    R3D_CAMERA *cam;
    float m[16], p[3];
    if (!s_ent || !(s_flags & 1))
        return;
    cam = viewGet(0);
    if (s_flags & 2) {
        s_flyTime = dt + s_flyTime;
        if (s_flyTime < s_flyDur)
            camInterpolate(s_flyFrom, s_flyTo, s_flyTime, s_flyDur, m);
        else {
            memcpy(m, s_flyTo, sizeof(m));
            s_flags &= ~2u;
        }
        if (!cam)
            return;
        camSetWorld(cam, m, 0);
    }
    if (cam && (s_flags & 4)) {
        if (s_interest) {
            p[0] = s_interest->matrix[12], p[1] = s_interest->matrix[13], p[2] = s_interest->matrix[14];
            camLookAt(cam, p);
            return;
        }
        camLookAt(cam, s_interestPos);
    }
}

/* ---- GLEX's messages (interim: passed by race.c, mapevent.c, cockpit.c) ---- */

/* @ 0x4e0a80 messages 0x6b (GMP_INIT_MAP: the block flag 8), 0x6d (GMP_INIT: 0x10), each running the entries;
 * 0x6c (GMP_TERM_MAP): the script stops. (The network modes' parts are not rebuilt.) */
void raceScriptMsg(int msg)
{
    switch (msg) {
    case GMP_INIT_MAP:
        s_flags |= 8;
        if (s_flags & 1)
            glexRun();
        if (gsGetMode() == 7 || gsGetMode() == 8) {     /* 0x4e0a80 0x6b: `Syncronize` not yet; not loaded */
            s_flags &= ~0x80u;
            gmRaceNetSetLoaded(0);
        }
        break;
    case GMP_INIT:
        s_flags |= 0x10;
        if (s_flags & 1)
            glexRun();
        break;
    case GMP_TERM_MAP:
        glexStop();
        copiesFree();
        break;
    }
}

/* @ 0x4e0a80 message 0x3f7 (the timed net id 9 came, race.c): `Block Syncronize` passes */
void raceScriptSynced(void)
{
    s_flags |= 0x80;
}

/* @ 0x4e0a80 message 0x68 (a view's draw): the first one sets the block flag 0x20 (GMP_RENDER) and runs the
 * entries */
void raceScriptRendered(void)
{
    if (s_flags & 0x20)
        return;
    s_flags |= 0x20;
    if (s_flags & 1)
        glexRun();
}

/* @ 0x4e0a80 message 3: the camera, the entries; the time goes on while none is due */
void raceScriptFrame(float dt)
{
    if (gmpIsGMPIdle())
        return;
    if (!(s_flags & 1))
        return;
    glexCamera(dt);
    if (!glexRun())
        s_time = dt + s_time;
}

/* mapEvent 3 (0x4e0180): GLEX 600 with the level's model, then the map's entry script (0x4e0f30, "LevelEntry" by
 * default) */
int raceScriptStart(void)
{
    GMMAP *map = gmGetMap();
    const char *aid;
    copiesTake(map ? map->model : NULL);
    aid = getenv("RCCARSRE_ENTRY");     /* (rebuild only, a test aid, default off: another entry script,
                                                     * e.g. ChampionshipEntry with RCCARSRE_TRACK=9) */
    if (aid && *aid) {
        logLevel(5, "GLEX: test aid RCCARSRE_ENTRY: %s instead of %s\n", aid, map ? map->entry : "?");
        return glexStart(aid);
    }
    return glexStart(map && map->entry[0] ? map->entry : "LevelEntry");
}
