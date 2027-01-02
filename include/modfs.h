/* Mod support (not in the original game; RcCarsRe.ini [Mods] Mods / ModOrder / ModsDisabled, src\modern\modfs.c,
 * docs\MODDING.md). A mod is a folder mods\<name>\ or an archive mods\<name>.zip next to RcCarsRe.exe, holding files
 * under the game's own relative paths; a mod file replaces the game file of the same path for every reader (tio's
 * opens, whole-file loads, existence checks and folder enumerations, the fopen readers of the configuration and
 * the language table, the music / video players). Textures may come as .csi, .png or .dds and sounds as .au,
 * .wav, .mp3 or .ogg under the original name; they are converted to what the game's reader expects. With Mods=0 or
 * without a mods folder every function here answers "not modded" and the game reads exactly as the original. */
#ifndef MODFS_H
#define MODFS_H

#include <stdio.h>

#define MODS_VERSION_MAX 24         /* a mod's version text with its zero (mod.ini [Mod] Version) */
#define MODS_TEXT_MAX 64            /* a mod's name / author with the zero (mod.ini [Mod] Name / Author, UTF-8) */

/* the mods found next to the exe (call after modernLoad, before the first game file is read) */
void modsInit(void);
/* the log of what every mod replaces (after Config.gm, when the packs are loaded) */
void modsReport(void);
/* the temporary files (music / video copies of archived or converted files) removed */
void modsTerm(void);
/* any mod file is in use */
int modsOn(void);

/* a mod serves this full path (in any accepted format) */
int modsExists(const char *path);
/* the bytes of the path as the game's reader expects them (converted when the mod has another format), memAlloc'ed
 * with a zero byte after them; NULL when no mod serves the path or its file cannot be decoded (logged: the game's
 * own file is used then) */
void *modsLoad(const char *path, unsigned *size);
/* (2026-12-03, the parallel texture decoding, src\modern\texpar.c) the mod file that serves a .csi path, found on
 * the main thread (0: none), and its bytes as modsLoad gives them, made on any thread (NULL: it failed; the caller
 * then loads the path with modsLoad, which logs the reason and takes the file out of the lookup) */
typedef struct MODTEXREF {
    const void *entry;              /* the mod file */
    int face;                       /* the cube face of a cube DDS, else -1 */
    int kind;                       /* the file's format when found */
} MODTEXREF;
int modsTexRef(const char *path, MODTEXREF *r);
void *modsTexLoad(const MODTEXREF *r, unsigned *size);
/* the mod's file as a C stream (mode "r..": a folder mod's file itself, an archived one through a temporary copy
 * that is deleted when closed); NULL when not modded */
FILE *modsFopen(const char *path, const char *mode);
/* a file on the disk for the DirectShow players: the mod's own file, or a temporary copy (archived files, sounds
 * converted to .wav); audio: the sound formats may stand in for each other. 1 when out was set */
int modsDiskPath(const char *path, char *out, int audio);
/* the index-th mod file matching a full-path mask (tio's folder enumeration) that exists() does not report as a
 * game file; name: without the folder, with the extension the mask asks for */
int modsFindExtra(const char *mask, int index, char *name, int (*exists)(const char *path));

/* the Mods screen (src\game\menumods.c): every mod found at the start, loaded or not, in the list's order (0 = the
 * top, the highest priority: it wins every conflict) */
typedef struct MODSTAT {
    char name[260];                 /* the folder's or the archive's name (without .zip) */
    char path[260];                 /* the folder (with a trailing backslash) or the archive */
    int zip;                        /* 1: an archive <name>.zip, 0: a folder */
    int place;                      /* 0: the mods folder next to the exe, 1: the game folder's (modsListFolder) */
    int loaded;                     /* its files are in use at this start */
    int disabled;                   /* named by [Mods] ModsDisabled */
    int files, replaces, added;     /* files; of them replacing game files, new ones */
    int hidden;                     /* replacing game files that a mod above it replaces too (loaded mods only) */
    int ignored, bad;               /* not moddable (saves, encrypted ...), not decodable */
    char version[MODS_VERSION_MAX]; /* its mod.ini's [Mod] Version ("": none) */
    char title[MODS_TEXT_MAX];      /* its mod.ini's [Mod] Name, UTF-8 ("": none, the name above is shown) */
    char author[MODS_TEXT_MAX];     /* its mod.ini's [Mod] Author, UTF-8 ("": none) */
} MODSTAT;
/* modern (2026-12-10, the user: the Mods screen shows a mod's version, name and author; a network client whose
 * version differs from the host's can't get ready): a mod's own mod.ini at its top, [Mod] Name / Author / Version
 * (UTF-8 text, no spaces at the ends; Version at most MODS_VERSION_MAX - 1 characters). The mod's name is its Name,
 * the folder's / archive's name without one (ModOrder / ModsDisabled still name the folders and archives). mod.ini
 * is not a game file: it is never put into the table. */
/* a loaded mod's version by its name (its Name or else its folder's, case-insensitive): "" without one, NULL when no
 * such mod is loaded */
const char *modsVersion(const char *name);
/* the loaded mods that have a version, "name=version\n" each (the name as above, UTF-8; the highest priority first),
 * into out (cut at whole entries); the count */
int modsVersionList(char *out, int size);
/* a mod.ini text (UTF-8) in the game's code page for the screens (not UTF-8: copied as it is; letters the font (may be\r
 * NULL) lacks: without their accents) */
struct FONT;
void modsShowText(const char *utf8, char *out, int size, const struct FONT *font);
/* rebuild only, the Mods screen's Refresh: both mods folders listed again with fresh counts, the table in use
 * untouched; *out memAlloc'ed (memFree), the count returned */
int modsListScan(MODSTAT **out);
/* rebuild only, the live reload (src\modern\modreload.c): the table built again from the mods folders with the
 * current g_modern.mods / modOrder / modsDisabled (the old table and the temporary copies dropped, the log as at the
 * start); the number of start-only files (*.gm, RCCars.sb, Interface.sb, RaceTextures.sb, Splines\) that now
 * differ from those the game started with */
int modsRescan(void);
int modsRestartNeeded(void);        /* that number of the last modsRescan */
/* which mod file serves a full path now: 0 none (the game's own), else a hash of the mod, the file, its size /
 * CRC / write time and the cube face (a change means the path's contents changed) */
unsigned modsFileSig(const char *path, int audio);
int modsListCount(void);
/* the counts of a mod that is not loaded are made at its first call (its files listed and checked) */
int modsListGet(int pos, MODSTAT *out);
const char *modsListFolder(int place);
/* mod i of such a list as [Mods] ModOrder / ModsDisabled name it: "A.zip" for an archive; "A" for a folder ("A\" when
 * an archive A is there too) */
void modsListToken(const MODSTAT *list, int n, int i, char *out, int size);

/* rebuild only, modern Lua scripting (src\modern\luamod.c): a mod's own files, by its index (0 .. modsOwnCount() - 1,
 * 0 the lowest priority); only loaded mods answer. Relative paths, lower case keys with backslashes. */
int modsOwnCount(void);
int modsOwnInfo(int i, char *name, int nameSize, int *zip, char *path, int pathSize);
int modsOwnList(int i, const char *ext, char ***out);      /* sorted; free with modsOwnListFree */
void modsOwnListFree(char **list, int n);
unsigned modsOwnStamp(int i, const char *ext);              /* folder mods: names, sizes, times hashed; else 0 */
void *modsOwnRead(int i, const char *rel, unsigned *size);  /* memAlloc'ed + a zero byte; NULL none */

#endif
