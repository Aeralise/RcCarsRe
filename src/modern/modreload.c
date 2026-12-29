/* The mods' live reload (not in the original game, which has no mod support; the user's wish 2026-11-15): the
 * main menu's Mods screen (src\game\menumods.c) calls modsApplyLive after Apply has written [Mods] Mods /
 * ModOrder / ModsDisabled, so the new mod set takes effect without a restart. Only in the menus (never while a map
 * runs). In this order:
 *  1. the textures' sources noted (for every texture of the texture manager: the file texFindFile gives and the mod
 *     file that serves it, modfs.c modsFileSig; a cube texture with its six faces); the music's file closed;
 *  2. the mod table built again (modfs.c modsRescan: the old table and the temporary copies dropped, both mods
 *     folders scanned in the new order, the start's log again);
 *  3. what the game read from the files at the start, read again where it can be:
 *     - the slider files (Settings\*.ini / *.crs, settings.c: read again at their next use; the player's own
 *       settings are in RCCars.crs / the configuration variables and stay);
 *     - the language table (lang.c crsReloadLanguage; the folder name of string 2 stays);
 *     - the sound files whose source changed (snd.c sndReloadChanged, in place; snd.ini / chn.ini again);
 *     - every texture whose source changed: a texture read from a file (no picture kept, or a kept one read by
 *       texLoad: TEXTURE.source != 0) loses its picture and is read again (on the hardware again when it was); the
 *       interface's Protected ones as gmrLoadInterface reads them (gmr.c); pictures embedded in the scene databases
 *       (GLTX blobs: kept, source 0) are not touched, they come from the .sb as at the start;
 *     - the Smash fonts' pages (gamefont.c gameFontsReload, in place), the system faces (faces.c facesReload);
 *     - Scripts\championship.ini and AIlayouts.ini (race.c reads them once, at 'RACE' GMP_CREATE);
 *     - the music's track files (music.c musicReloadTracks), then the menus' music again.
 * Not read again (logged by modsRescan, shown by the Mods screen): Config.gm / Autoexec.gm (*.gm: paths,
 * variables, the track list), the scene databases RCCars.sb / Interface.sb / RaceTextures.sb (their objects, the
 * menu cars, embedded pictures, the interface's texture list and sound channels) and Splines\ (loaded at the start,
 * held by pointer). Everything of a map (levels, cars, AI paths, CarProfiles, people) is read when a race loads.
 * Why not gmHardware(1) (0x48f130, the pause menu's texture-quality path): its load state 6 (0x48f640 case 6,
 * rebuilt 2026-11-17 in gmrender.c) only reads again the textures whose texture *folder* changed (the quality
 * folders), not those a mod now serves from the same folder name, and the machine also places the window again
 * (state 4, SetWindowPos). The textures here are reloaded directly, synchronously. */
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "gmload.h"
#include "gmr.h"
#include "settings.h"
#include "snd.h"
#include "music.h"
#include "faces.h"
#include "gamefont.h"
#include "race.h"
#include "modfs.h"
#include "modreload.h"
#include "gmscript.h"
#include "luamod.h"

static unsigned s_epoch;

unsigned modsReloadEpoch(void)
{
    return s_epoch;
}

static unsigned mix(unsigned h, const char *s)
{
    for (; *s; s++)
        h = (h ^ (unsigned char)(*s >= 'A' && *s <= 'Z' ? *s - 'A' + 'a' : *s)) * 16777619u;
    return h;
}

/* which file a texture is read from now: its path and the mod's file (with the faces of a cube texture) */
static unsigned texSig(TEXTURE *t)
{
    char face[0x40];
    const char *f = texFindFile(t->name, NULL);
    unsigned h = 2166136261u;
    int i;
    if (!f)
        return 1;
    h = mix(h, f) ^ modsFileSig(f, 0) * 0x9e3779b1u;
    if (t->state & TEXS_CUBE)
        for (i = 0; i < 6; i++) {
            _snprintf(face, sizeof(face), "%s.%i", t->name, i + 1);
            face[sizeof(face) - 1] = 0;
            if ((f = texFindFile(face, NULL)) != NULL)
                h = mix(h * 31u, f) ^ modsFileSig(f, 0) * 0x85ebca6bu;
        }
    return h ? h : 2;
}

typedef struct TEXSIG {
    TEXTURE *t;
    unsigned sig;
} TEXSIG;

/* the scripts of ScriptPath read again into their entries of the scripts' table (gmscript.c frees the old ones;
 * UPGRADES.ini, the AI's ones, ...), and the race's two pointers taken again; the count of championship.ini and
 * AIlayouts.ini read */
static int reloadScripts(void)
{
    int n = gmcReloadFiles(), k = 0;
    INIFILE *f;
    if ((f = gmcFindScript("championship.ini")) != NULL)
        g_champIni = f, k++;
    if ((f = gmcFindScript("AIlayouts.ini")) != NULL)
        g_aiLayoutsIni = f, k++;
    logLevel(5, "Mods: %i script(s) of ScriptPath read again\n", n);
    return k;
}

int modsApplyLive(MODSLIVE *res)
{
    MODSLIVE r;
    TEXSIG *ts = NULL;
    TEXTURE *t;
    int n = 0, i, embedded = 0;
    memset(&r, 0, sizeof(r));
    if (res)
        *res = r;
    if (g_gameFlags & 0x20) {
        logMsg("Mods: live reload refused: a map is loaded (the Mods screen applies only in the menus)");
        return 0;
    }
    logMsg("Mods: live reload begins");
    while (texGetByIndex(n))
        n++;
    if (n && (ts = (TEXSIG *)memCalloc((size_t)n, sizeof(TEXSIG))) != NULL)
        for (i = 0; i < n; i++) {
            ts[i].t = texGetByIndex(i);
            ts[i].sig = texSig(ts[i].t);
        }
    musicReloadBegin();
    r.restart = modsRescan();
    setTerm();                              /* the slider files: read again when next asked */
    r.language = crsReloadLanguage();
    r.sounds = sndReloadChanged();
    for (i = 0; ts && i < n; i++) {
        t = ts[i].t;
        if (!t->name[0] || texSig(t) == ts[i].sig)
            continue;
        if (gmrIsProtectedTex(t)) {
            if (gmrReloadProtectedTex(t))
                r.textures++;
        } else if (!t->pic || t->source != 0) {
            int up = (t->state & TEXS_UPLOADED) != 0;
            texUnload(t);
            texSetPicture(t, NULL, 0);
            if (up) {
                unsigned manual = t->flags & TEXF_MANUAL;
                t->flags &= ~TEXF_MANUAL;
                if (!texLoad(t, gmTexCheck))
                    logLevel(2, "Mods: live reload: texture %s can't be loaded (error %i)\n", t->name, g_texError);
                t->flags |= manual;
            }
            r.textures++;
            logLevel(5, "Mods: live reload: texture %s read again%s\n", t->name, up ? "" : " (when next used)");
        } else {
            embedded++;                     /* the database's own picture (or a font page: below) */
            logLevel(6, "Mods: live reload: texture %s keeps its embedded picture\n", t->name);
        }
    }
    memFree(ts);
    r.fonts = gameFontsReload();
    r.faces = facesReload();
    r.scripts = reloadScripts();
    r.tracks = musicReloadTracks();
    r.lua = luaModsReload();             /* (modern Lua) the old script states closed, the new mods' loaded */
    s_epoch++;
    logMsg("Mods: live reload done: %i texture(s), %i sound file(s), %i font page(s), %i face(s), %i script(s), "
           "language %s, settings again, %i track(s) changed; %i texture(s) kept their embedded picture; %i "
           "start-only file(s) changed (restart the game for those); %i Lua mod(s)", r.textures, r.sounds, r.fonts,
           r.faces, r.scripts, r.language ? "read again" : "kept", r.tracks, embedded, r.restart, r.lua);
    if (res)
        *res = r;
    return 1;
}
