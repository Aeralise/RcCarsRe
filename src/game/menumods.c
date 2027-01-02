/* The main menu's Mods screen (not in the original: a modern addition of the rebuild, the user's wish 2026-11-15,
 * switched by RcCarsRe.ini [Mods] ModsMenu=1). It takes the place of the main menu's "Demo play" item (button slot
 * 6, text 0x2723, id 0x649 in 0x4c9610; its action 0x4ca390 -> 0x4deb70(.., 0x268, 0, 0x26d, 0), the demo race, is
 * not rebuilt) and is built only from the original's menu parts, as the other main-menu screens:
 *  - the screen is a dialog on the menus' procedure 0x4de310 (gmrdlg.c gmrDialogProc: the `Podl_*` background, the
 *    beams, the slide-in 0x267 / out 0x268, the menus' music, keyboard / mouse / gamepad focus 0x48eae0);
 *  - the header 0x4de840 ("Mods", the big button = Apply, the small one = "Main menu", which also answers Esc /
 *    Backspace / the pad's B and drops the changes), menu buttons 0x4de9b0 in the right column (Move up, Move down,
 *    Refresh; Previous / Next page when the list is longer than its eight rows);
 *  - the list: one `&ENM` row per mod (title "<place>. <name>", Off / On from the game's strings 0x15 / 0x14, Smash20)
 *    with `&STT` cells beside it (its file count, how many game files it replaces, a red "!" when some of its files
 *    cannot be decoded); the row of the chosen mod has the enum's arrow mark; a column header with the static's rule;
 *    the `messagebox_empty` frame (0x4acc30 kind 1) around it all, kept clear of the header, of the right column's
 *    buttons (a focused one slides 0.1 of the screen to the left, gmrbtn.c btnDrawNormal) and of Apply;
 *  - a master row "Mods" Off / On ([Mods] Mods), the chosen mod's details, the note; Apply tells with the menus'
 *    message box 0x4cb930 (OK = 0x2710), then the screen slides out.
 * Keys: Up / Down move the focus (and scroll the list at its ends), PgUp / PgDn scroll a page, Left / Right / Enter /
 * Space switch the focused mod on or off, the buttons move the chosen mod up or down. The list's top is the most
 * important mod: it wins every conflict (modfs.c).
 * Apply (2026-11-15: live): writes [Mods] Mods / ModOrder (every mod, the top first) / ModsDisabled into
 * RcCarsRe.ini only (modernSaveMods; nothing is written into the mods or the game's folders) when they changed, puts
 * them into g_modern, shows "Applying mods..." over the screen for two frames, then reloads (modreload.c
 * modsApplyLive: the mod table, textures, sounds, music, settings, texts, fonts, faces, scripts) and tells "Mods
 * applied" (and whether start-only files changed: *.gm, RCCars.sb, Interface.sb, RaceTextures.sb, Splines\). Apply
 * without a change still reloads (a mod's files may have been edited). A mod that disables itself during the reload
 * (moddisable.c) is on Off afterwards, and its notice takes the place of "Mods applied".
 * Refresh: both mods folders listed again (modfs.c modsListScan; nothing is loaded): new mods come below the list,
 * switched on, removed ones go, every mod's counts are made again; the order and the on / off switches not applied
 * yet are kept for the mods still there. They take effect with Apply.
 * The texts in English, Hungarian, Russian and Polish by the game's language (g_langName, string 2 of its table), in
 * the table's code page.
 * Test aid (rebuild only, default off): RCCARSRE_MODSTEST, see testStep. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "mem.h"
#include "rhw.h"
#include "font.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gmr.h"
#include "racelogic.h"
#include "modfs.h"
#include "modreload.h"
#include "moddisable.h"
#include "modern.h"

#define ROWS 8                      /* the list's visible rows (modern 2026-12-10: 8, room for the version's row) */
#define SPLIT 0.6f                  /* the rows' title share */

enum {
    ID_TITLE = 0xe00, ID_APPLY, ID_BACK, ID_UP, ID_DOWN, ID_PGUP, ID_PGDN, ID_MASTER, ID_HEAD, ID_HEAD_FILES,
    ID_HEAD_REPL, ID_RANGE, ID_INFO, ID_WARN, ID_NOTE, ID_EMPTY, ID_BOX, ID_REFRESH, ID_SETTINGS, ID_VERSION,
    ID_ROW = 0xe20, ID_FILES = 0xe40, ID_REPL = 0xe60, ID_BAD = 0xe80
};

enum {
    T_MODS, T_UP, T_DOWN, T_PGUP, T_PGDN, T_COL_MOD, T_COL_FILES, T_COL_REPL, T_FOLDER, T_ZIP, T_IN_EXE, T_IN_GAME,
    T_COUNTS, T_BAD, T_NONE, T_NOTE, T_PENDING, T_BOX, T_FAIL, T_REFRESH, T_APPLYING, T_BOX_RESTART, T_SETTINGS,
    T_VERSION, T_NOVERSION, T_AUTHOR, T_COUNT
};

/* English, Hungarian (code page 1250), Russian (1251), Polish (1250) */
static const char *const s_text[4][T_COUNT] = {
    {"Mods", "Move up", "Move down", "Previous page", "Next page", "Mod", "Files", "Replaces", "Folder", "Zip archive",
     "%s in the mods folder next to RcCarsRe.exe", "%s in the game's mods folder",
     "%i file(s): %i replace game files, %i new, %i hidden by mods above",
     "%i file(s) can't be decoded (see game_dbg.log)",
     "No mods found. Put mods into the mods folder next to\nRcCarsRe.exe or in the game folder (docs\\MODDING.md).",
     "Apply loads the changes at once.\n*.gm, RCCars.sb, Interface.sb, Splines: a restart is needed.",
     "Some changed files are read only at the start:\nrestart the game (see game_dbg.log).",
     "Mods applied.",
     "RcCarsRe.ini can't be written.",
     "Refresh", "Applying mods...",
     "Mods applied.\nSome files need a restart\n(see game_dbg.log).", "Settings",
     "Version: %s", "Version: not given (mod.ini [Mod] Version)", "Author: %s"},
    {"Modok", "Feljebb", "Lejjebb", "El\xf5z\xf5 oldal", "K\xf6vetkez\xf5 oldal", "Mod", "F\xe1jlok", "Csere", "Mappa",
     "Zip-arch\xedvum",
     "%s a RcCarsRe.exe melletti mods mapp\xe1" "ban",
     "%s a j\xe1t\xe9k mods mapp\xe1j\xe1" "ban",
     "%i f\xe1jl: %i a j\xe1t\xe9k f\xe1jljait cser\xe9li, %i \xfaj, %i egy feljebb l\xe9v\xf5 mod alatt rejtve",
     "%i f\xe1jl nem olvashat\xf3 (l\xe1sd game_dbg.log)",
     "Nincs mod. A modokat a RcCarsRe.exe melletti vagy\na j\xe1t\xe9k mods mapp\xe1j\xe1" "ba tedd (docs\\MODDING.md).",
     "Az alkalmaz\xe1s azonnal bet\xf6lti a v\xe1ltoz\xe1sokat.\n*.gm, RCCars.sb, Interface.sb, Splines: "
     "\xfajraind\xedt\xe1s kell.",
     "N\xe9h\xe1ny f\xe1jlt csak indul\xe1skor olvas a j\xe1t\xe9k:\nind\xedtsd \xfajra (l\xe1sd game_dbg.log).",
     "Modok alkalmazva.",
     "A RcCarsRe.ini nem \xedrhat\xf3.",
     "Friss\xedt\xe9s", "Modok alkalmaz\xe1sa...",
     "Modok alkalmazva.\nN\xe9h\xe1ny f\xe1jlhoz \xfajraind\xedt\xe1s kell\n(l\xe1sd game_dbg.log).",
     "Be\xe1ll\xedt\xe1sok", "Verzi\xf3: %s", "Verzi\xf3: nincs megadva (mod.ini [Mod] Version)",
     "K\xe9sz\xedt\xf5: %s"},
    {"\xcc\xee\xe4\xfb", "\xc2\xfb\xf8\xe5", "\xcd\xe8\xe6\xe5", "\xcf\xf0\xe5\xe4. \xf1\xf2\xf0\xe0\xed\xe8\xf6\xe0",
     "\xd1\xeb\xe5\xe4. \xf1\xf2\xf0\xe0\xed\xe8\xf6\xe0", "\xcc\xee\xe4", "\xd4\xe0\xe9\xeb\xfb",
     "\xc7\xe0\xec\xe5\xed", "\xcf\xe0\xef\xea\xe0", "Zip-\xe0\xf0\xf5\xe8\xe2",
     "%s \xe2 \xef\xe0\xef\xea\xe5 mods \xf0\xff\xe4\xee\xec \xf1 RcCarsRe.exe",
     "%s \xe2 \xef\xe0\xef\xea\xe5 mods \xe8\xe3\xf0\xfb",
     "\xd4\xe0\xe9\xeb\xee\xe2: %i, \xe7\xe0\xec\xe5\xed\xff\xfe\xf2 \xf4\xe0\xe9\xeb\xfb \xe8\xe3\xf0\xfb: %i, "
     "\xed\xee\xe2\xfb\xf5: %i, \xf1\xea\xf0\xfb\xf2\xee \xec\xee\xe4\xe0\xec\xe8 \xe2\xfb\xf8\xe5: %i",
     "\xd4\xe0\xe9\xeb\xee\xe2 \xf1 \xee\xf8\xe8\xe1\xea\xee\xe9: %i (\xf1\xec. game_dbg.log)",
     "\xcc\xee\xe4\xfb \xed\xe5 \xed\xe0\xe9\xe4\xe5\xed\xfb. \xcf\xee\xeb\xee\xe6\xe8\xf2\xe5 \xe8\xf5 \xe2 "
     "\xef\xe0\xef\xea\xf3 mods \xf0\xff\xe4\xee\xec\n\xf1 RcCarsRe.exe \xe8\xeb\xe8 \xe2 \xef\xe0\xef\xea\xe5 "
     "\xe8\xe3\xf0\xfb (docs\\MODDING.md).",
     "\xc8\xe7\xec\xe5\xed\xe5\xed\xe8\xff \xef\xf0\xe8\xec\xe5\xed\xff\xfe\xf2\xf1\xff \xf1\xf0\xe0\xe7\xf3.\n"
     "*.gm, RCCars.sb, Interface.sb, Splines: \xed\xf3\xe6\xe5\xed "
     "\xef\xe5\xf0\xe5\xe7\xe0\xef\xf3\xf1\xea.",
     "\xd7\xe0\xf1\xf2\xfc \xf4\xe0\xe9\xeb\xee\xe2 \xf7\xe8\xf2\xe0\xe5\xf2\xf1\xff \xf2\xee\xeb\xfc\xea\xee "
     "\xef\xf0\xe8 \xe7\xe0\xef\xf3\xf1\xea\xe5:\n\xef\xe5\xf0\xe5\xe7\xe0\xef\xf3\xf1\xf2\xe8\xf2\xe5 "
     "\xe8\xe3\xf0\xf3 (\xf1\xec. game_dbg.log).",
     "\xcc\xee\xe4\xfb \xef\xf0\xe8\xec\xe5\xed\xe5\xed\xfb.",
     "\xcd\xe5 \xf3\xe4\xe0\xeb\xee\xf1\xfc \xe7\xe0\xef\xe8\xf1\xe0\xf2\xfc RcCarsRe.ini.",
     "\xce\xe1\xed\xee\xe2\xe8\xf2\xfc", "\xcf\xf0\xe8\xec\xe5\xed\xe5\xed\xe8\xe5 \xec\xee\xe4\xee\xe2...",
     "\xcc\xee\xe4\xfb \xef\xf0\xe8\xec\xe5\xed\xe5\xed\xfb.\n\xd7\xe0\xf1\xf2\xfc \xf4\xe0\xe9\xeb\xee\xe2 "
     "\xf2\xf0\xe5\xe1\xf3\xe5\xf2\n\xef\xe5\xf0\xe5\xe7\xe0\xef\xf3\xf1\xea\xe0 (\xf1\xec. game_dbg.log).",
     "\xcd\xe0\xf1\xf2\xf0\xee\xe9\xea\xe8", "\xc2\xe5\xf0\xf1\xe8\xff: %s",
     "\xc2\xe5\xf0\xf1\xe8\xff: \xed\xe5 \xf3\xea\xe0\xe7\xe0\xed\xe0 (mod.ini [Mod] Version)", "\xc0\xe2\xf2\xee\xf0: %s"},
    {"Mody", "W g\xf3r\xea", "W d\xf3\xb3", "Poprzednia strona", "Nast\xeapna strona", "Mod", "Pliki", "Zamienia",
     "Folder", "Archiwum zip",
     "%s w folderze mods obok RcCarsRe.exe", "%s w folderze mods gry",
     "Plik\xf3w: %i, zamienia pliki gry: %i, nowe: %i, ukryte przez mody wy\xbf" "ej: %i",
     "Plik\xf3w z b\xb3\xea" "dem: %i (zob. game_dbg.log)",
     "Brak mod\xf3w. Umie\x9c\xe6 je w folderze mods obok\nRcCarsRe.exe lub w folderze gry (docs\\MODDING.md).",
     "Zmiany dzia\xb3" "aj\xb9 od razu.\n*.gm, RCCars.sb, Interface.sb, Splines: wymagaj\xb9 restartu.",
     "Cz\xea\x9c\xe6 plik\xf3w jest czytana tylko przy starcie:\nuruchom gr\xea ponownie (zob. game_dbg.log).",
     "Mody zastosowane.",
     "Nie mo\xbfna zapisa\xe6 RcCarsRe.ini.",
     "Od\x9cwie\xbf", "Stosowanie mod\xf3w...",
     "Mody zastosowane.\nCz\xea\x9c\xe6 plik\xf3w wymaga\nponownego uruchomienia\n(zob. game_dbg.log).",
     "Ustawienia", "Wersja: %s", "Wersja: nie podano (mod.ini [Mod] Version)", "Autor: %s"}};

/* the places (screen fractions). The frame stays clear of the header (it ends at 0.137), of the right column's
 * buttons (they start at 0.725 and a focused one slides 0.1 to the left: 0.625) and of Apply (from 0.873) */
static const float s_frame[4] = {0.075f, 0.15f, 0.7f, 0.855f}; /* (left: clear of Apply's rounded end below) */
#define COL_X0 0.105f               /* the rows (enum: title and Off / On) */
#define COL_X1 0.47f
#define FILES_X1 0.55f              /* the file count */
#define REPL_X1 0.64f               /* the replaced game files */
#define BAD_X1 0.675f               /* the warning mark */
#define MASTER_Y 0.165f
#define HEAD_Y 0.215f
#define ROW_Y 0.265f
#define ROW_H 0.036f
#define ROW_STEP 0.04f

static MODSTAT *s_stat;             /* every mod found (modsListGet, or Refresh's modsListScan) */
static int s_n;
static int s_loaded;                /* s_stat read */
static unsigned s_epoch;            /* modsReloadEpoch when it was */
static int s_open;                  /* the screen is on the stack, perhaps under another one */
static int *s_order, *s_on;         /* the state applied last (or the start's): list position -> mod, mod -> on */
static int *s_wOrder, *s_wOn;       /* the screen's working state */
static int s_master, s_wMaster;     /* [Mods] Mods */
static int s_dirty;                 /* Refresh changed the set of mods: Apply writes the lists */
static int s_rows;                  /* the rows in use: min(s_n, ROWS) (ROWS are made) */
static int s_top;                   /* the list position in the first row */
static int s_sel;                   /* the chosen mod's list position */
static int s_applying;              /* 1: "Applying mods..." shown, the reload at the next timer after 2 frames */
static int s_applyFrames;
static int s_box;                   /* a message box of this screen is open */
static DWORD s_boxAt;               /* (test aid) when it was opened */
static int s_boxClosed;             /* (test aid) the box's answer sent */

static int langIndex(void)
{
    if (!_stricmp(g_langName, "Hungarian"))
        return 1;
    if (!_stricmp(g_langName, "Russian"))
        return 2;
    if (!_strnicmp(g_langName, "Pol", 3))
        return 3;
    return 0;
}

static const char *text(int t)
{
    return s_text[langIndex()][t];
}

/* the main menu's label of the screen's item (menumain.c) */
UINT_PTR menuModsLabel(void)
{
    return (UINT_PTR)text(T_MODS);
}

int menuModsOpen(void)
{
    return s_open;
}

static void freeList(void)
{
    memFree(s_stat);
    memFree(s_order);
    s_stat = NULL;
    s_order = s_on = s_wOrder = s_wOn = NULL;
    s_n = 0;
}

/* the arrays for n mods (s_stat taken as it is) */
static int allocList(MODSTAT *st, int n)
{
    s_stat = st;
    s_n = n;
    if (n <= 0) {
        s_n = 0;
        s_order = s_on = s_wOrder = s_wOn = NULL;
        return 1;
    }
    s_order = n > 0 ? (int *)memCalloc((size_t)n * 4, sizeof(int)) : NULL;
    if (n > 0 && !s_order) {
        memFree(st);
        s_stat = NULL;
        s_n = 0;
        return 0;
    }
    s_on = s_order + n;
    s_wOrder = s_on + n;
    s_wOn = s_wOrder + n;
    return 1;
}

/* the mods of modfs once (the counts of the mods not loaded are made now); again after a live reload */
static int loadList(void)
{
    MODSTAT *st;
    int i, n;
    if (s_loaded && s_epoch == modsReloadEpoch())
        return s_n > 0;
    freeList();
    s_epoch = modsReloadEpoch();
    s_loaded = 1;
    s_dirty = 0;
    s_master = s_wMaster = g_modern.mods;
    n = modsListCount();
    if (n <= 0)
        return allocList(NULL, 0) && 0;
    st = (MODSTAT *)memCalloc((size_t)n, sizeof(MODSTAT));
    if (!st || !allocList(st, n))
        return 0;
    for (i = 0; i < s_n; i++) {
        modsListGet(i, &s_stat[i]);
        s_order[i] = s_wOrder[i] = i;
        s_on[i] = s_wOn[i] = !s_stat[i].disabled;
    }
    return 1;
}

/* the text cut to fit w pixels, with "..." */
static void fitText(FONT *f, const char *in, char *out, int size, float w)
{
    int n;
    lstrcpynA(out, in, size);
    if ((float)fontTextWidth(f, out, FONT_PROP) <= w)
        return;
    for (n = (int)strlen(out); n > 0; n--) {
        out[n] = 0;
        lstrcatA(out, "...");
        if ((float)fontTextWidth(f, out, FONT_PROP) <= w)
            return;
        out[n] = 0;
    }
}

/* a widget's colour, its alpha (the slide-in's fade) kept */
static void setRgb(GMPADDR *a, unsigned rgb)
{
    if (a)
        gmpSetColor(a, (gmpGetColor(a) & 0xff000000u) | (rgb & 0xffffffu));
}

static GMPADDR *makeStatic(GMPGROUP *g, int nmb, const float *r, unsigned flags, unsigned rgb)
{
    GMPADDR *a = gmpGroupCreateMember(g, GMR_STT, nmb, 6);
    if (!a)
        return NULL;
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, flags, rgb, 0);
    gmrStaticSetText(a, (UINT_PTR)"");
    return a;
}

static void setText(GMPGROUP *g, int nmb, const char *s)
{
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, nmb), (UINT_PTR)"%s", s);
}

/* a widget shown and selectable, or hidden */
static void showWidget(GMPGROUP *g, GMPADDR *a, int on, int selectable)
{
    if (!a)
        return;
    gmpShowAddress(a, on);
    if (selectable)
        gmpGroupSetSelectable(g, a, on);
}

/* the rows from the list position s_top on, the chosen one marked; the details of the chosen mod */
static void refresh(GMPGROUP *g)
{
    char buf[0x200], name[0x100];
    int k;
    for (k = 0; k < ROWS; k++) {
        int pos = s_top + k, used = k < s_rows, i, chosen;
        const MODSTAT *st;
        GMPADDR *a = gmpGroupFind(g, GMR_ENM, ID_ROW + k);
        showWidget(g, a, used, 1);
        showWidget(g, gmpGroupFind(g, GMR_STT, ID_FILES + k), used, 0);
        showWidget(g, gmpGroupFind(g, GMR_STT, ID_REPL + k), used, 0);
        showWidget(g, gmpGroupFind(g, GMR_STT, ID_BAD + k), used, 0);
        if (!used)
            continue;
        i = s_wOrder[pos];
        chosen = pos == s_sel;
        st = &s_stat[i];
        modsShowText(st->title[0] ? st->title : st->name, name, sizeof(name), g_fontSmash20);  /* (mod.ini Name first) */
        _snprintf(buf, sizeof(buf), "%i. %s", pos + 1, name);
        buf[sizeof(buf) - 1] = 0;
        fitText(g_fontSmash20, buf, name, 0x40, (COL_X1 - COL_X0) * SPLIT * (float)g_screenW);
        gmrEnumSetup(a, (UINT_PTR)name, g_fontSmash20, SPLIT, chosen);
        if (gmrEnumGetIndex(a) != s_wOn[i])
            gmrEnumSelect(a, s_wOn[i], 0);
        _snprintf(buf, sizeof(buf), "%i", st->files);
        buf[sizeof(buf) - 1] = 0;
        setText(g, ID_FILES + k, buf);
        _snprintf(buf, sizeof(buf), "%i", st->replaces);
        buf[sizeof(buf) - 1] = 0;
        setText(g, ID_REPL + k, buf);
        setText(g, ID_BAD + k, st->bad ? "!" : "");
        setRgb(gmpGroupFind(g, GMR_STT, ID_FILES + k), chosen ? 0xffffff : 0xd0d0d0);
        setRgb(gmpGroupFind(g, GMR_STT, ID_REPL + k), chosen ? 0xffffff : 0xd0d0d0);
    }
    buf[0] = 0;
    if (s_n > ROWS)
        _snprintf(buf, sizeof(buf), "%i - %i / %i", s_top + 1, s_top + s_rows, s_n);
    buf[sizeof(buf) - 1] = 0;
    setText(g, ID_RANGE, buf);
    setText(g, ID_EMPTY, s_n ? "" : text(T_NONE));
    if (s_n > 0 && s_sel >= 0 && s_sel < s_n) {
        const MODSTAT *st = &s_stat[s_wOrder[s_sel]];
        char where[0x100];
        _snprintf(where, sizeof(where), text(st->place ? T_IN_GAME : T_IN_EXE), text(st->zip ? T_ZIP : T_FOLDER));
        where[sizeof(where) - 1] = 0;
        _snprintf(buf, sizeof(buf), "%s%s: %s\n", st->name, st->zip ? ".zip" : "", where);
        buf[sizeof(buf) - 1] = 0;
        _snprintf(name, sizeof(name), text(T_COUNTS), st->files, st->replaces, st->added, st->hidden);
        name[sizeof(name) - 1] = 0;
        strncat(buf, name, sizeof(buf) - strlen(buf) - 1);
        setText(g, ID_INFO, buf);
        if (st->version[0])
            _snprintf(buf, sizeof(buf), text(T_VERSION), st->version);
        else
            lstrcpynA(buf, text(T_NOVERSION), sizeof(buf));
        buf[sizeof(buf) - 1] = 0;
        if (st->author[0]) {        /* (mod.ini Author) */
            char who[0x100];
            modsShowText(st->author, name, sizeof(name), g_fontSmash20);
            _snprintf(who, sizeof(who), text(T_AUTHOR), name);
            who[sizeof(who) - 1] = 0;
            strncat(buf, "      ", sizeof(buf) - strlen(buf) - 1);
            strncat(buf, who, sizeof(buf) - strlen(buf) - 1);
        }
        setText(g, ID_VERSION, buf);
        buf[0] = 0;
        if (st->bad)
            _snprintf(buf, sizeof(buf), text(T_BAD), st->bad);
        buf[sizeof(buf) - 1] = 0;
        setText(g, ID_WARN, buf);
    } else {
        setText(g, ID_INFO, "");
        setText(g, ID_VERSION, "");
        setText(g, ID_WARN, "");
    }
    setText(g, ID_NOTE, text(modsRestartNeeded() ? T_PENDING : T_NOTE));
    {   /* the buttons that can act; the ones switched on first, so that a focused button switched off hands the
         * focus to its neighbour (Move up at the top: Move down) */
        static const int ids[4] = {ID_UP, ID_DOWN, ID_PGUP, ID_PGDN};
        int on[4], pass;
        on[0] = s_sel > 0;
        on[1] = s_sel >= 0 && s_sel < s_n - 1;
        on[2] = s_top > 0;
        on[3] = s_top + s_rows < s_n;
        for (pass = 1; pass >= 0; pass--)
            for (k = 0; k < 4; k++)
                if (on[k] == pass)
                    gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, ids[k]), pass);
        gmpShowAddress(gmpGroupFind(g, GMR_BTN, ID_PGUP), s_n > ROWS);
        gmpShowAddress(gmpGroupFind(g, GMR_BTN, ID_PGDN), s_n > ROWS);
    }
    {   /* modern Lua: Settings for the chosen mod when its scripts run and declared options (menumodopts.c) */
        const MODSTAT *st = s_n > 0 && s_sel >= 0 && s_sel < s_n ? &s_stat[s_wOrder[s_sel]] : NULL;
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, ID_SETTINGS),
                              st && st->loaded && menuModOptsAvailable(st->name, st->zip));
        gmpShowAddress(gmpGroupFind(g, GMR_BTN, ID_SETTINGS), g_modern.luaScripts);
    }
}

/* the first row at top (clamped), the chosen mod kept in view */
static void scrollTo(int top)
{
    if (top > s_n - s_rows)
        top = s_n - s_rows;
    if (top < 0)
        top = 0;
    s_top = top;
    if (s_sel < s_top)
        s_sel = s_top;
    if (s_sel >= s_top + s_rows)
        s_sel = s_top + s_rows - 1;
}

/* the chosen mod one place up (dir -1) or down (1); it stays chosen and in view */
static void move(GMPGROUP *g, int dir)
{
    int to = s_sel + dir, t;
    if (s_sel < 0 || to < 0 || to >= s_n)
        return;
    t = s_wOrder[s_sel];
    s_wOrder[s_sel] = s_wOrder[to];
    s_wOrder[to] = t;
    s_sel = to;
    if (s_sel < s_top)
        s_top = s_sel;
    if (s_sel >= s_top + s_rows)
        s_top = s_sel - s_rows + 1;
    refresh(g);
}

static int changed(void)
{
    int i;
    if (s_wMaster != s_master || s_dirty)
        return 1;
    for (i = 0; i < s_n; i++)
        if (s_wOrder[i] != s_order[i] || s_wOn[i] != s_on[i])
            return 1;
    return 0;
}

/* the mod of the list (index into s_stat) with that name / zip, -1 none */
static int findMod(const MODSTAT *list, int n, const MODSTAT *m)
{
    int i;
    for (i = 0; i < n; i++)
        if (list[i].zip == m->zip && !_stricmp(list[i].name, m->name))
            return i;
    return -1;
}

/* Refresh: the mods folders listed again (nothing loaded); the working order and switches kept for the mods still
 * there, the new ones below them, switched on; the state applied last mapped the same way (a new or a removed mod
 * makes the lists differ: Apply writes them) */
static void refreshList(GMPGROUP *g)
{
    MODSTAT *ns = NULL, *os = s_stat;
    int nn = modsListScan(&ns), on = s_n, i, j, pos, mapped = 0;
    int *oOrder = s_order, *oOn = s_on, *oWOrder = s_wOrder, *oWOn = s_wOn;
    char *placed;
    if (nn < 0)
        nn = 0;
    placed = (char *)memCalloc((size_t)(nn + 1), 1);
    if (!placed) {
        memFree(ns);
        return;
    }
    s_stat = NULL;
    s_order = NULL;
    if (!allocList(ns, nn)) {
        memFree(placed);
        s_stat = os;                /* (out of memory: the old list stays) */
        s_n = on;
        s_order = oOrder, s_on = oOn, s_wOrder = oWOrder, s_wOn = oWOn;
        return;
    }
    for (pos = 0, i = 0; i < on; i++)               /* the working order */
        if ((j = findMod(ns, nn, &os[oWOrder[i]])) >= 0 && !placed[j]) {
            placed[j] = 1;
            s_wOrder[pos] = j;
            s_wOn[j] = oWOn[oWOrder[i]];
            pos++;
        }
    for (j = 0; j < nn; j++)
        if (!placed[j]) {
            s_wOrder[pos++] = j;
            s_wOn[j] = 1;
            logLevel(5, "Mods screen: Refresh: new mod %s%s\n", ns[j].name, ns[j].zip ? ".zip" : "");
        }
    memset(placed, 0, (size_t)nn + 1);
    for (pos = 0, i = 0; i < on; i++)               /* the applied state, the same way */
        if ((j = findMod(ns, nn, &os[oOrder[i]])) >= 0 && !placed[j]) {
            placed[j] = 1;
            s_order[pos] = j;
            s_on[j] = oOn[oOrder[i]];
            pos++;
            mapped++;
        }
    for (j = 0; j < nn; j++)
        if (!placed[j]) {
            s_order[pos++] = j;
            s_on[j] = 0;
        }
    if (mapped != nn || mapped != on)
        s_dirty = 1;
    logLevel(5, "Mods screen: Refresh: %i mod(s) before, %i now, %i kept\n", on, nn, mapped);
    memFree(placed);
    memFree(os);
    memFree(oOrder);
    s_rows = s_n < ROWS ? s_n : ROWS;
    if (s_sel >= s_n)
        s_sel = s_n - 1;
    if (s_sel < 0 && s_n > 0)
        s_sel = 0;
    scrollTo(s_top);
    refresh(g);
    {   /* a focused row that is gone: the master row */
        GMPADDR *f = gmpGroupGetFocus(g, NULL, NULL);
        if (f && f->id == GMR_ENM && f->nmb >= ID_ROW + s_rows && f->nmb < ID_ROW + ROWS)
            gmpGroupSetFocus(g, gmpGroupFind(g, GMR_ENM, ID_MASTER));
    }
}

static void openBox(GMPGROUP *g, const char *message)
{
    s_box = 1;
    s_boxClosed = 0;
    s_boxAt = platTickCount();
    gmrMessageBox(g, (UINT_PTR)message, 0x2710, 0, ID_BOX);
}

/* the next notice of a mod that disabled itself in the screen's box; 0: there is none */
static int openNotice(GMPGROUP *g)
{
    char notice[MODS_NOTICE_MAX], format[2 * MODS_NOTICE_MAX], *out = format;
    const char *in;
    if (!modsDisableNotice(notice))
        return 0;
    for (in = notice; *in; in++) {
        if (*in == '%')             /* gmrMessageBox takes its text as a format */
            *out++ = '%';
        *out++ = *in;
    }
    *out = 0;
    openBox(g, format);
    return 1;
}

/* Apply: the working state into RcCarsRe.ini (when it differs) and into g_modern, then "Applying mods..." and,
 * two frames later (applyNow), the live reload */
static void apply(GMPGROUP *g)
{
    size_t cap = (size_t)s_n * 270 + 1;
    char *order, *off, tok[270];
    int i;
    if (changed()) {
        order = (char *)memCalloc(cap, 2);
        if (!order)
            return;
        off = order + cap;
        for (i = 0; i < s_n; i++) {
            modsListToken(s_stat, s_n, s_wOrder[i], tok, sizeof(tok));
            if (i)
                strcat(order, ",");
            strcat(order, tok);
            if (!s_wOn[s_wOrder[i]]) {
                if (off[0])
                    strcat(off, ",");
                strcat(off, tok);
            }
        }
        if (strlen(order) >= sizeof(g_modern.modOrder) || strlen(off) >= sizeof(g_modern.modsDisabled))
            logMsg("Mods screen: the lists are longer than the %i characters read at the start; the end is lost",
                   (int)sizeof(g_modern.modOrder) - 1);
        if (!modernSaveMods(s_wMaster, order, off)) {
            memFree(order);
            openBox(g, text(T_FAIL));
            return;
        }
        g_modern.mods = s_wMaster;          /* (modfs reads these: the live reload takes the new state) */
        lstrcpynA(g_modern.modOrder, order, sizeof(g_modern.modOrder));
        lstrcpynA(g_modern.modsDisabled, off, sizeof(g_modern.modsDisabled));
        memFree(order);
    } else
        logLevel(5, "Mods screen: Apply without changes: the files are read again\n");
    s_applying = 1;
    s_applyFrames = 0;
}

/* the live reload, then the list as modfs has it now and the box */
static void applyNow(GMPGROUP *g)
{
    MODSLIVE r;
    s_applying = 0;
    memset(&r, 0, sizeof(r));
    modsApplyLive(&r);
    modsDisableRequested(&r);
    loadList();
    s_rows = s_n < ROWS ? s_n : ROWS;
    if (s_sel >= s_n)
        s_sel = s_n - 1;
    scrollTo(s_top);
    refresh(g);
    if (!openNotice(g))
        openBox(g, text(r.restart ? T_BOX_RESTART : T_BOX));
}

/* "Applying mods..." over the screen, in the message box's look (0x4cb930: the dimmed screen, the `messagebox`
 * panel with its middle, Smash26 white text) */
static void drawApplying(void)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    float w = 378.0f * g_modern.uiScale / (float)g_screenW, h = 146.0f * g_modern.uiScale / (float)g_screenH;
    float r[4], px[4];
    r[0] = 0.5f - w * 0.5f, r[1] = 0.5f - h * 0.5f, r[2] = 0.5f + w * 0.5f, r[3] = 0.5f + h * 0.5f;
    r2dRect(full, 0x7f000020u, 4);
    gmrPanelFrame(r, 0, 0xffffffffu, 4);
    r2dToScreen(r, px);
    fontDrawTextF(g_fontSmash26, text(T_APPLYING), px, FONT_PROP | FONT_HCENTER | FONT_VCENTER, 0xffffffffu);
}

/* (rebuild only) the screen's widgets: the master row, ROWS rows (those past the mods hidden), the header
 * (0x4de840), the menu buttons (0x4de9b0), the details; the focus on the first row */
static void build(GMPGROUP *g)
{
    float r[4];
    GMPADDR *a, *first;
    int k;
    s_rows = s_n < ROWS ? s_n : ROWS;
    memcpy(s_wOrder, s_order, (size_t)s_n * sizeof(int));
    memcpy(s_wOn, s_on, (size_t)s_n * sizeof(int));
    s_wMaster = s_master;
    s_top = 0;
    s_sel = s_n > 0 ? 0 : -1;
    r[0] = COL_X0, r[1] = MASTER_Y, r[2] = COL_X1, r[3] = MASTER_Y + ROW_H;
    first = a = gmpGroupCreateMember(g, GMR_ENM, ID_MASTER, 0x2006);
    if (a) {
        gmpSetRect(a, r);
        gmrEnumSetup(a, (UINT_PTR)text(T_MODS), g_fontSmash20, SPLIT, 1);
        gmrEnumNoYes(a);
        gmrEnumSetValueWidth(a, 0.9f);
        gmrEnumSelect(a, s_wMaster != 0, 0);
    }
    for (k = 0; k < ROWS; k++) {
        r[0] = COL_X0, r[2] = COL_X1;
        r[1] = ROW_Y + (float)k * ROW_STEP, r[3] = r[1] + ROW_H;
        a = gmpGroupCreateMember(g, GMR_ENM, ID_ROW + k, 0x2006);
        if (a) {
            gmpSetRect(a, r);
            gmrEnumSetup(a, (UINT_PTR)"", g_fontSmash20, SPLIT, 0);
            gmrEnumNoYes(a);
            gmrEnumSetValueWidth(a, 0.9f);
            if (!k && s_n > 0)
                first = a;
        }
        r[0] = COL_X1, r[2] = FILES_X1;
        makeStatic(g, ID_FILES + k, r, FONT_PROP | FONT_HCENTER | FONT_VCENTER, 0xd0d0d0);
        r[0] = FILES_X1, r[2] = REPL_X1;
        makeStatic(g, ID_REPL + k, r, FONT_PROP | FONT_HCENTER | FONT_VCENTER, 0xd0d0d0);
        r[0] = REPL_X1, r[2] = BAD_X1;
        makeStatic(g, ID_BAD + k, r, FONT_PROP | FONT_HCENTER | FONT_VCENTER, 0xff4040);
    }
    /* the column header: one static with the rule under it, the column names over it */
    r[0] = COL_X0, r[1] = HEAD_Y, r[2] = BAD_X1, r[3] = HEAD_Y + ROW_H;
    if ((a = makeStatic(g, ID_HEAD, r, FONT_PROP | FONT_BOTTOM, 0xffffff)) != NULL) {
        gmrStaticSetText(a, (UINT_PTR)"%s", text(T_COL_MOD));
        gmrStaticSetLine(a, 0x400000, 1);
    }
    r[0] = COL_X0 + (COL_X1 - COL_X0) * SPLIT, r[2] = COL_X1;
    makeStatic(g, ID_RANGE, r, FONT_PROP | FONT_BOTTOM | FONT_HCENTER, 0xd0d0d0);
    r[0] = COL_X1, r[2] = FILES_X1;
    if ((a = makeStatic(g, ID_HEAD_FILES, r, FONT_PROP | FONT_BOTTOM | FONT_HCENTER, 0xffffff)) != NULL)
        gmrStaticSetText(a, (UINT_PTR)"%s", text(T_COL_FILES));
    r[0] = FILES_X1, r[2] = BAD_X1;
    if ((a = makeStatic(g, ID_HEAD_REPL, r, FONT_PROP | FONT_BOTTOM | FONT_HCENTER, 0xffffff)) != NULL)
        gmrStaticSetText(a, (UINT_PTR)"%s", text(T_COL_REPL));
    r[0] = COL_X0, r[1] = ROW_Y, r[2] = BAD_X1, r[3] = ROW_Y + 3.0f * ROW_STEP;
    makeStatic(g, ID_EMPTY, r, FONT_PROP, 0xffffff);
    r[0] = COL_X0, r[1] = ROW_Y + (float)ROWS * ROW_STEP + 0.007f, r[2] = BAD_X1, r[3] = r[1] + 0.078f;
    makeStatic(g, ID_INFO, r, FONT_PROP | FONT_ELLIPSIS, 0xffffff);
    r[1] = r[3] + 0.002f, r[3] = r[1] + 0.036f;         /* (modern: the chosen mod's version, mod.ini) */
    makeStatic(g, ID_VERSION, r, FONT_PROP | FONT_ELLIPSIS, 0xffd23c);
    r[1] = r[3] + 0.002f, r[3] = r[1] + 0.036f;
    makeStatic(g, ID_WARN, r, FONT_PROP | FONT_ELLIPSIS, 0xff4040);
    r[1] = r[3] + 0.002f, r[3] = r[1] + 0.078f;        /* two lines, inside the frame (0.855) */
    makeStatic(g, ID_NOTE, r, FONT_PROP | FONT_ELLIPSIS, 0xd0d0d0);
    gmrDialogHeader(g, (UINT_PTR)text(T_MODS), ID_TITLE, 0x2756, ID_APPLY, 0x2716, ID_BACK);   /* Apply, Main menu */
    gmrDialogButton(g, 0, (UINT_PTR)text(T_UP), ID_UP, 1, 0, 0);
    gmrDialogButton(g, 1, (UINT_PTR)text(T_DOWN), ID_DOWN, 1, 0, 0);
    gmrDialogButton(g, 2, (UINT_PTR)text(T_REFRESH), ID_REFRESH, 1, 0, 0);
    gmrDialogButton(g, 3, (UINT_PTR)text(T_PGUP), ID_PGUP, 1, 0, 0);
    gmrDialogButton(g, 4, (UINT_PTR)text(T_PGDN), ID_PGDN, 1, 0, 0);
    gmrDialogButton(g, 5, (UINT_PTR)text(T_SETTINGS), ID_SETTINGS, 1, 0, 0);   /* (modern Lua options) */
    refresh(g);
    if (first)
        gmpGroupSetFocus(g, first);
}

/* the focused widget's row (0 .. s_rows - 1), -1 none */
static int focusRow(GMPGROUP *g, GMPADDR **out)
{
    GMPADDR *f = gmpGroupGetFocus(g, NULL, NULL);
    if (out)
        *out = f;
    if (!f || f->id != GMR_ENM || f->nmb < ID_ROW || f->nmb >= ID_ROW + s_rows)
        return -1;
    return f->nmb - ID_ROW;
}

/* the frame's keys before the engine's: scrolling at the list's ends, a page, Enter / Space switch a row */
static int keys(GMPGROUP *g, const INPUTMAP *m)
{
    GMPADDR *f;
    int k = focusRow(g, &f);
    if (s_applying)
        return 1;
    if (f && f->id == GMR_ENM && (inpFired(m, INP_ENTER) || inpFired(m, INP_SPACE))) {
        int v = gmrEnumGetIndex(f) ? 0 : 1;
        gmrEnumSelect(f, v, 1);
        gmrPlaySound(2, f->nmb);
        if (f->nmb == ID_MASTER)
            s_wMaster = v;
        else if (k >= 0)
            s_wOn[s_wOrder[s_top + k]] = v;
        return 1;
    }
    if (k < 0)
        return 0;
    if (inpFired(m, INP_DOWN) && k == s_rows - 1 && s_top + s_rows < s_n) {
        s_top++;
        s_sel = s_top + k;
    } else if (inpFired(m, INP_UP) && k == 0 && s_top > 0) {
        s_top--;
        s_sel = s_top;
    } else if (inpFired(m, INP_PGDN) && s_top + s_rows < s_n) {
        scrollTo(s_top + ROWS);
        s_sel = s_top + k;
    } else if (inpFired(m, INP_PGUP) && s_top > 0) {
        scrollTo(s_top - ROWS);
        s_sel = s_top + k;
    } else
        return 0;
    gmrPlaySound(1, f->nmb);
    refresh(g);
    return 1;
}

/* GMP_NOTIFY: a row or the master switched, a button pressed */
static void notify(GMPGROUP *g, GMPADDR *from)
{
    int id = from ? from->nmb : 0;
    if (s_applying)
        return;
    if (id == ID_MASTER) {
        s_wMaster = gmrEnumGetIndex(from) != 0;
        return;
    }
    if (from && from->id == GMR_ENM && id >= ID_ROW && id < ID_ROW + s_rows) {
        s_wOn[s_wOrder[s_top + id - ID_ROW]] = gmrEnumGetIndex(from) != 0;
        return;
    }
    logLevel(5, "Mods screen: button 0x%x (changes %s)\n", id, changed() ? "made" : "none");
    switch (id) {
    case ID_UP:
        move(g, -1);
        break;
    case ID_DOWN:
        move(g, 1);
        break;
    case ID_REFRESH:
        refreshList(g);
        break;
    case ID_PGUP:
        scrollTo(s_top - ROWS);
        refresh(g);
        break;
    case ID_PGDN:
        scrollTo(s_top + ROWS);
        refresh(g);
        break;
    case ID_APPLY:
        apply(g);
        break;
    case ID_SETTINGS:                   /* (modern Lua) the chosen mod's settings page, after sliding out */
        if (s_sel >= 0 && s_sel < s_n && s_stat[s_wOrder[s_sel]].loaded &&
            menuModOptsAvailable(s_stat[s_wOrder[s_sel]].name, s_stat[s_wOrder[s_sel]].zip)) {
            menuModOptsFor(s_stat[s_wOrder[s_sel]].name, s_stat[s_wOrder[s_sel]].zip);
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuModOptsProc);
        }
        break;
    case ID_BACK:                       /* "Main menu" (and Esc): the changes not applied are dropped */
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        break;
    }
}

/* ---- the test aid (rebuild only, default off) ----
 * RCCARSRE_MODSTEST=<step>;<step>;... runs in the Mods screen (open it with RCCARSRE_MENU=649), one step a second,
 * without key or mouse input, through the same functions as the buttons:
 *   w<s>        wait s seconds          r           Refresh                 a       Apply (its box closes after 2 s)
 *   on:<mod>    switch the mod on       off:<mod>   switch it off           top:<mod>  move it to the top (Move up)
 *   master:0|1  the master row          main:<s>    slide out to the main menu, open the Mods screen again after s
 *   set:<mod>   (modern Lua) the mod's Settings page (menumodopts.c; it stays open: its own buttons close it)
 *   <mod>: the mod's name ("X.zip" for an archive). The steps are logged ("Mods screen: test aid: ..."). */
static int s_testStep;
static float s_testWait = 2.0f;
static float s_testMain = -1.0f;    /* main:<s>: the time left in the main menu */

static int testFind(const char *name)
{
    size_t l = strlen(name);
    int i, zip = l > 4 && !_stricmp(name + l - 4, ".zip");
    for (i = 0; i < s_n; i++)
        if (s_stat[s_wOrder[i]].zip == zip && (int)strlen(s_stat[s_wOrder[i]].name) == (int)(zip ? l - 4 : l) &&
            !_strnicmp(s_stat[s_wOrder[i]].name, name, zip ? l - 4 : l))
            return i;
    return -1;
}

/* the next step; 1 when one ran */
static int testStep(GMPGROUP *g, float dt)
{
    const char *v = getenv("RCCARSRE_MODSTEST"), *s;
    char step[0x100];
    int k, pos;
    if (!v || s_applying || s_box || gmpGroupIsBusy(g))
        return 0;
    if ((s_testWait -= dt) > 0.0f)
        return 0;
    for (s = v, k = 0; s && k < s_testStep; k++)
        if ((s = strchr(s, ';')) != NULL)
            s++;
    if (!s || !*s)
        return 0;
    lstrcpynA(step, s, sizeof(step));
    if (strchr(step, ';'))
        *strchr(step, ';') = 0;
    s_testStep++;
    s_testWait = 1.0f;
    logMsg("Mods screen: test aid: step %i \"%s\"", s_testStep, step);
    if (step[0] == 'w')
        s_testWait = (float)atof(step + 1);
    else if (!strcmp(step, "r"))
        refreshList(g);
    else if (!strcmp(step, "a"))
        apply(g);
    else if (!strncmp(step, "master:", 7)) {
        s_wMaster = atoi(step + 7) != 0;
        gmrEnumSelect(gmpGroupFind(g, GMR_ENM, ID_MASTER), s_wMaster, 0);
    } else if (!strncmp(step, "main:", 5)) {
        s_testMain = (float)atof(step + 5);
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
    } else if ((!strncmp(step, "on:", 3) || !strncmp(step, "off:", 4) || !strncmp(step, "top:", 4)) &&
               (pos = testFind(strchr(step, ':') + 1)) >= 0) {
        if (step[1] == 'o') {               /* top */
            s_sel = pos;
            scrollTo(pos < s_top ? pos : s_top);
            while (s_sel > 0)
                move(g, -1);
        } else
            s_wOn[s_wOrder[pos]] = step[1] == 'n';
        refresh(g);
    } else if (!strncmp(step, "set:", 4) && (pos = testFind(step + 4)) >= 0) {
        GMPADDR one;                        /* (modern Lua) the mod's Settings page, as its button opens it */
        s_sel = pos;
        refresh(g);
        memset(&one, 0, sizeof(one));
        one.nmb = ID_SETTINGS;
        notify(g, &one);
    } else
        logMsg("Mods screen: test aid: step \"%s\" not understood (or no such mod)", step);
    return 1;
}

/* (test aid) the screen's box closed 2 s after it opened, as its OK button would */
static void testBox(GMPGROUP *g)
{
    GMPGROUP *top;
    static int one = 1;
    if (!getenv("RCCARSRE_MODSTEST") || !s_box || s_boxClosed || platTickCount() - s_boxAt < 2000)
        return;
    top = gmpGetTopScreen();
    if (top && top != g && top->addr) {     /* the box's screen: its OK, as the button sends it (0x4cb9c0) */
        logMsg("Mods screen: test aid: the box closed");
        gmpSendMsg(top->addr, GMP_NOTIFY, &one, NULL);
        s_boxClosed = 1;
    }
}

/* (test aid, the main menu's timer: menumain.c) 1 when the main menu should open the Mods screen again */
int menuModsTestReenter(float dt)
{
    if (s_testMain < 0.0f)
        return 0;
    if ((s_testMain -= dt) > 0.0f)
        return 0;
    s_testMain = -1.0f;
    return 1;
}

/* the Mods screen's handler on the menus' dialog procedure 0x4de310 (gmrDialogProc) */
int menuModsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    int k;
    (void)self;
    switch (msg) {
    case GMP_INIT_DIALOG:
        s_open = 1;
        loadList();
        s_applying = 0;
        s_box = 0;
        build(g);
        logLevel(5, "Mods screen: %i mod(s)\n", s_n);
        break;
    case GMP_TERM_DIALOG:
        s_open = 0;
        break;
    case GMP_TIMER:                     /* the chosen mod follows the focused row (keys, mouse) */
        testBox(g);
        if (s_applying && s_applyFrames >= 2) {
            applyNow(g);
            break;
        }
        k = focusRow(g, NULL);
        if (k >= 0 && s_top + k != s_sel) {
            s_sel = s_top + k;
            refresh(g);
        }
        testStep(g, g_gmp.dt);
        break;
    case 0x8c:
        if (!gmpGroupIsBusy(g) && keys(g, (const INPUTMAP *)param))
            return 0;
        break;
    case 0x265: {                       /* after the widgets: the frame around the list, faded with them */
        GMPADDR *a = gmpGroupFind(g, GMR_STT, ID_NOTE);
        unsigned alpha = a ? gmpGetColor(a) & 0xff000000u : 0xff000000u;
        if (alpha)
            gmrPanelFrame(s_frame, 1, alpha | 0xffffffu, 4);
        if (s_applying) {
            drawApplying();
            s_applyFrames++;
        }
        testBox(g);
        break;
    }
    case GMP_NOTIFY:
        notify(g, from);
        break;
    case 0x266:                         /* the message box after Apply closed: the next notice, or back to the main
                                         * menu (the test aid goes on with its steps instead) */
        s_box = 0;
        if (!openNotice(g) && !getenv("RCCARSRE_MODSTEST"))
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        break;
    case 0x26a:                         /* (modern Lua) slid out for the settings page: it goes on top; this
                                         * screen slides in again when the page is closed */
        if (param)
            gmpPushScreen(gmrDialogProc, param, 6);
        return 1;
    case 0x26b:                         /* slid out: the screen goes */
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    }
    return 1;
}
