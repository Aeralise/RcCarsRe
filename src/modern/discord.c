/* Discord Rich Presence (RcCarsRe.ini [Discord] Discord=1, DiscordAppId, DiscordLanguage; not in the original, added
 * 2026-11-15 on the user's wish). No Discord SDK: the Discord desktop client's local IPC pipe
 * \\.\pipe\discord-ipc-0 .. 9 is opened directly (frames and JSON: discordmsg.c, include\discord.h):
 *   handshake (opcode 0) {"v":1,"client_id":"<DiscordAppId>"} -> the client answers a frame (opcode 1) with
 *   {"cmd":"DISPATCH","evt":"READY",...}; then SET_ACTIVITY frames {"cmd":"SET_ACTIVITY","args":{"pid":..,
 *   "activity":{..}},"nonce":".."}, each answered with the same cmd and nonce (evt "ERROR" with data.code /
 *   data.message on a refusal); opcode 2 CLOSE from the client ends the connection, opcode 3 PING is answered with
 *   opcode 4 PONG and the same payload. Closing the pipe clears the presence (the client watches the process).
 * Threads: the game's main thread only looks at the game's state once a frame (discordTick: a handful of getters
 * and a compare) and, when something shown changed, writes the wanted activity under a lock and wakes the worker. The
 * worker thread does all pipe I/O (overlapped reads, writes with a 2 s limit): it connects (and reconnects when
 * Discord starts later or restarts, every 15 s, logged once), sends the newest wanted activity at most every 4 s
 * (Discord accepts 5 updates per 20 s) and logs READY, every SET_ACTIVITY and its answer. Nothing blocks the game.
 * What is shown (texts below in English, Hungarian, Russian and Polish; the track names from the game's own table):
 *   menus:   details "In the menus"; large image `icon`, large text "RC Cars"
 *   race:    details the mode (gsGetMode 0x4a4db0; " · VR" while the VR session runs), state "<track> · Lap x/y ·
 *            Place p/n" ("On the grid" before GO), elapsed time from GO (race clock, so it follows pauses and
 *            Race again); large image the track's key (beach_1 ..), large text the track's name, small image `icon`
 *            with small text "RC Cars"
 *   paused:  state "<track> · Paused", no time
 *   results: state "<track> · Finished: place p of n" (or "Results" when not finished)
 *   network: details "Network Race" / state "In lobby" in the lobby, "Racing online" in the race; the session as
 *            the party {id "rcre-<session id>", size [players, max]}, "instance": true and (NetDiscordJoin) the join
 *            secret "rcre1:<address>:<port>:<session id>" (src\net\netupnp.c)
 * The join (NetDiscordJoin, added 2026-11-15): after READY the worker subscribes to ACTIVITY_JOIN and
 * ACTIVITY_JOIN_REQUEST; a JOIN's secret goes to the main thread (netRequestJoin: the menus' join path); a JOIN_REQUEST
 * is answered SEND_ACTIVITY_JOIN_INVITE at once (NetDiscordAutoAccept=1) or after the host's Yes / No box in the
 * lobby (CLOSE_ACTIVITY_JOIN_REQUEST for No). The launch command Discord uses when the game is not running:
 * HKCU\Software\Classes\discord-<DiscordAppId> (registerLaunch). */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "gm.h"
#include "gmp.h"
#include "modern.h"
#include "discord.h"
#include "players.h"
#include "race.h"
#include "racelogic.h"
#include "vr.h"
#include "net.h"
#include "gmnet.h"
#include "gmrdlg.h"
#include "plat.h"
#ifndef _WIN32
/* (Linux) Discord's IPC is a Unix socket: $XDG_RUNTIME_DIR (or TMPDIR / TMP / TEMP / /tmp)/discord-ipc-N, also the
 * Flatpak and Snap clients' app/com.discordapp.Discord/ and snap.discord/ folders under it; the same frames as the
 * Windows pipe (discordmsg.c). The launch command for joins is not registered (a desktop file's work there). */
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

/* ---- the texts (UTF-8; translations written for the rebuild, not the game's) ----
 * T_MENUS: In the menus | A menükben | В меню | W menu
 * T_PAUSED: Paused | Szünet | Пауза | Pauza
 * T_GRID: On the grid | Rajt előtt | На старте | Na starcie
 * T_LAP: Lap %d/%d | Kör: %d/%d | Круг %d/%d | Okrążenie %d/%d
 * T_LAP_OPEN: Lap %d | Kör: %d | Круг %d | Okrążenie %d
 * T_PLACE: Place %d/%d | Hely: %d/%d | Место %d/%d | Miejsce %d/%d
 * T_FINISHED: Finished: place %d of %d | Célba ért: %d. hely %d indulóból | Финиш: %d-е место из %d |
 *             Meta: %d. miejsce na %d
 * T_RESULTS: Results | Eredmények | Результаты | Wyniki
 * T_MODE_RACE: Race | Verseny | Гонка | Wyścig
 * T_MODE_QUICK: Quick Race | Gyors verseny | Быстрая гонка | Szybki wyścig
 * T_MODE_GHOST: Ghost Race | Szellemfutam | Гонка с тенью | Wyścig z duchem
 * T_MODE_TRAINING: Training | Edzés | Тренировка | Trening
 * T_MODE_CHAMP: Championship | Bajnokság | Чемпионат | Mistrzostwa
 * T_MODE_DEMO: Demo | Bemutató | Демо | Demo
 * T_MODE_NET: Network Race | Hálózati verseny | Сетевая гонка | Wyścig sieciowy
 * T_MODE_SPLIT: Split Screen | Osztott képernyő | Разделённый экран | Podzielony ekran
 * T_NET_LOBBY: In lobby | Váróteremben | В лобби | W lobby
 * T_NET_RACING: Racing online | Online verseny | Гонка по сети | Wyścig online */
enum { T_MENUS, T_PAUSED, T_GRID, T_LAP, T_LAP_OPEN, T_PLACE, T_FINISHED, T_RESULTS, T_MODE_RACE, T_MODE_QUICK,
       T_MODE_GHOST, T_MODE_TRAINING, T_MODE_CHAMP, T_MODE_DEMO, T_MODE_NET, T_MODE_SPLIT, T_NET_LOBBY,
       T_NET_RACING, T_COUNT };
static const char *const s_text[T_COUNT][4] = {
    /* T_MENUS */ {"In the menus", "A men\xc3\xbckben", "\xd0\x92 \xd0\xbc\xd0\xb5\xd0\xbd\xd1\x8e", "W menu"},
    /* T_PAUSED */ {"Paused", "Sz\xc3\xbcnet", "\xd0\x9f\xd0\xb0\xd1\x83\xd0\xb7\xd0\xb0", "Pauza"},
    /* T_GRID */ {"On the grid", "Rajt el\xc5\x91tt", "\xd0\x9d\xd0\xb0 \xd1\x81\xd1\x82\xd0\xb0\xd1\x80\xd1\x82\xd0\xb5",
                  "Na starcie"},
    /* T_LAP */ {"Lap %d/%d", "K\xc3\xb6r: %d/%d", "\xd0\x9a\xd1\x80\xd1\x83\xd0\xb3 %d/%d",
                 "Okr\xc4\x85\xc5\xbc" "enie %d/%d"},
    /* T_LAP_OPEN */ {"Lap %d", "K\xc3\xb6r: %d", "\xd0\x9a\xd1\x80\xd1\x83\xd0\xb3 %d", "Okr\xc4\x85\xc5\xbc" "enie %d"},
    /* T_PLACE */ {"Place %d/%d", "Hely: %d/%d", "\xd0\x9c\xd0\xb5\xd1\x81\xd1\x82\xd0\xbe %d/%d", "Miejsce %d/%d"},
    /* T_FINISHED */ {"Finished: place %d of %d", "C\xc3\xa9lba \xc3\xa9rt: %d. hely %d indul\xc3\xb3" "b\xc3\xb3l",
                      "\xd0\xa4\xd0\xb8\xd0\xbd\xd0\xb8\xd1\x88: %d-\xd0\xb5 \xd0\xbc\xd0\xb5\xd1\x81\xd1\x82\xd0\xbe "
                      "\xd0\xb8\xd0\xb7 %d", "Meta: %d. miejsce na %d"},
    /* T_RESULTS */ {"Results", "Eredm\xc3\xa9nyek",
                     "\xd0\xa0\xd0\xb5\xd0\xb7\xd1\x83\xd0\xbb\xd1\x8c\xd1\x82\xd0\xb0\xd1\x82\xd1\x8b", "Wyniki"},
    /* T_MODE_RACE */ {"Race", "Verseny", "\xd0\x93\xd0\xbe\xd0\xbd\xd0\xba\xd0\xb0", "Wy\xc5\x9b" "cig"},
    /* T_MODE_QUICK */ {"Quick Race", "Gyors verseny",
                        "\xd0\x91\xd1\x8b\xd1\x81\xd1\x82\xd1\x80\xd0\xb0\xd1\x8f \xd0\xb3\xd0\xbe\xd0\xbd\xd0\xba\xd0\xb0",
                        "Szybki wy\xc5\x9b" "cig"},
    /* T_MODE_GHOST */ {"Ghost Race", "Szellemfutam",
                        "\xd0\x93\xd0\xbe\xd0\xbd\xd0\xba\xd0\xb0 \xd1\x81 \xd1\x82\xd0\xb5\xd0\xbd\xd1\x8c\xd1\x8e",
                        "Wy\xc5\x9b" "cig z duchem"},
    /* T_MODE_TRAINING */ {"Training", "Edz\xc3\xa9s",
                           "\xd0\xa2\xd1\x80\xd0\xb5\xd0\xbd\xd0\xb8\xd1\x80\xd0\xbe\xd0\xb2\xd0\xba\xd0\xb0", "Trening"},
    /* T_MODE_CHAMP */ {"Championship", "Bajnoks\xc3\xa1g",
                        "\xd0\xa7\xd0\xb5\xd0\xbc\xd0\xbf\xd0\xb8\xd0\xbe\xd0\xbd\xd0\xb0\xd1\x82", "Mistrzostwa"},
    /* T_MODE_DEMO */ {"Demo", "Bemutat\xc3\xb3", "\xd0\x94\xd0\xb5\xd0\xbc\xd0\xbe", "Demo"},
    /* T_MODE_NET */ {"Network Race", "H\xc3\xa1l\xc3\xb3zati verseny",
                      "\xd0\xa1\xd0\xb5\xd1\x82\xd0\xb5\xd0\xb2\xd0\xb0\xd1\x8f \xd0\xb3\xd0\xbe\xd0\xbd\xd0\xba\xd0\xb0",
                      "Wy\xc5\x9b" "cig sieciowy"},
    /* T_MODE_SPLIT */ {"Split Screen", "Osztott k\xc3\xa9perny\xc5\x91",
                        "\xd0\xa0\xd0\xb0\xd0\xb7\xd0\xb4\xd0\xb5\xd0\xbb\xd1\x91\xd0\xbd\xd0\xbd\xd1\x8b\xd0\xb9 "
                        "\xd1\x8d\xd0\xba\xd1\x80\xd0\xb0\xd0\xbd", "Podzielony ekran"},
    /* T_NET_LOBBY */ {"In lobby", "V\xc3\xa1r\xc3\xb3teremben", "\xd0\x92 \xd0\xbb\xd0\xbe\xd0\xb1\xd0\xb1\xd0\xb8",
                       "W lobby"},
    /* T_NET_RACING */ {"Racing online", "Online verseny",
                        "\xd0\x93\xd0\xbe\xd0\xbd\xd0\xba\xd0\xb0 \xd0\xbf\xd0\xbe \xd1\x81\xd0\xb5\xd1\x82\xd0\xb8",
                        "Wy\xc5\x9b" "cig online"},
};

#define SEP " \xc2\xb7 "                /* " · " */
#define GAME_NAME "RC Cars"

/* the languages' table names (Language\Game\<name>.tbl) and their code pages */
static const char *const s_langTbl[4] = {"English", "Hungarian", "Russian", "Polish"};
static const UINT s_langCp[4] = {1252, 1250, 1251, 1250};

/* the art assets of the user's Discord application: the track keys by track index 0 .. 9 (the order of
 * 0x4a8fb0's shot names and of the strings 0x9c72 + i "Beach_1" ..) */
static const char *const s_trackKey[10] = {"beach_1", "country_3", "beach_3", "urban_2", "country_2",
                                           "beach_2", "urban_1", "country_1", "country_4", "beach_4"};

/* the mode's text (NOTES.md "Game mode": 1 quick race, 2 / 3 ghost race, 4 training, 5 championship, 6 demo, 7 / 8
 * network create / join, 9 / 10 split screen) */
static int modeText(int mode)
{
    switch (mode) {
    case 1: return T_MODE_QUICK;
    case 2: case 3: return T_MODE_GHOST;
    case 4: return T_MODE_TRAINING;
    case 5: return T_MODE_CHAMP;
    case 6: return T_MODE_DEMO;
    case 7: case 8: return T_MODE_NET;
    case 9: case 10: return T_MODE_SPLIT;
    }
    return T_MODE_RACE;
}

/* ---- the shared state (main thread -> worker) ---- */

static void *s_lock;                /* (platMutex: a CRITICAL_SECTION on Windows) */
static DCACTIVITY s_want;               /* the newest wanted activity */
static volatile LONG s_wantSeq;         /* counted up at every change (0: none yet) */
static HANDLE s_thread, s_wake;

/* the worker woken (Windows: its event; Linux: it polls every 200 ms) */
static void wakeWorker(void)
{
#ifdef _WIN32
    SetEvent(s_wake);
#endif
}
static volatile LONG s_quit;
static int s_on;
/* the network game's join (NetDiscordJoin), shared with the main thread under s_lock */
static char s_joinIn[0x80];             /* an ACTIVITY_JOIN's secret for the main thread */
static char s_askId[32], s_askName[64]; /* an "Ask to join" request: the user's id and name */
static int s_askState;                  /* 1 waits for the box, 2 the box is open, 3 answered yes, 4 answered no */

static int s_lang;                      /* 0 .. 3: the presence's language (English, Hungarian, Russian, Polish) */
static int s_gameLang;                  /* the game table's language, -1 another one */
static void *s_trackTable;              /* the presence language's game table when it is not the game's (NULL: the
                                         * game's own) */
static UINT s_trackCp;                  /* the code page of the track names' table */

static int langIndex(const char *name)
{
    if (!_stricmp(name, "English"))
        return 0;
    if (!_stricmp(name, "Hungarian"))
        return 1;
    if (!_stricmp(name, "Russian"))
        return 2;
    if (!_strnicmp(name, "Pol", 3))
        return 3;
    return -1;
}

/* a text of the table's code page as UTF-8 */
static void toUtf8(const char *s, UINT cp, char *out, int cap)
{
    if (platCpToUtf8(cp, s, out, cap) <= 0) {      /* (MultiByteToWideChar + WideCharToMultiByte, plat) */
        int i;
        for (i = 0; s[i] && i < cap - 1; i++)       /* ASCII only then */
            out[i] = (unsigned char)s[i] < 0x80 ? s[i] : '?';
        out[i] = 0;
    }
}

/* the track's name: the game string 40000 + track (trackInfo 0x4a8b10's name) of the presence language's table */
static void trackName(int track, char *out, int cap)
{
    char s[0x40];
    out[0] = 0;
    if (track < 0 || track > 9)
        return;
    s[0] = 0;
    if (crsGetString(s_trackTable, 40000 + track, s, 0x20) < 2)
        return;
    while (s[0] && s[strlen(s) - 1] == ' ')         /* (hungarian.tbl: "Radar ") */
        s[strlen(s) - 1] = 0;
    toUtf8(s, s_trackCp, out, cap);
}

/* ---- what the game shows: a key compared once a frame ---- */

enum { SCR_MENUS, SCR_RACE, SCR_PAUSED, SCR_RESULTS };

typedef struct DCKEY {
    int screen, mode, track, vr;
    int have, lap, laps, place, count, finalPlace, gen, started;
    int net, netPlayers, netMax;        /* (a network session: its players and max) */
    unsigned netId;                     /* the session's id (the party id) */
    char secret[64];                    /* the join secret (NetDiscordJoin), "" none */
} DCKEY;

static DCKEY s_key;
static int s_keyValid;
static long long s_start;               /* the race's timestamps.start (Unix seconds) */
static int s_startGen = -1, s_wasRunning;

static void readKey(DCKEY *k, float *elapsed)
{
    NETSESSION *s;
    memset(k, 0, sizeof(*k));
    *elapsed = -1.0f;
    if ((s = netSessionGetActive()) != NULL) {     /* (the network game: the party and the join secret) */
        k->net = 1;
        k->netPlayers = gmRaceNetCount() > 0 ? gmRaceNetCount() : netSessionGetNCurPlayers(s);
        k->netMax = netSessionGetNMaxPlayers(s);
        k->netId = netSessionId();
        if (g_netCfg.discordJoin && !netJoinSecret(k->secret, sizeof(k->secret)))
            k->secret[0] = 0;
    }
    if (!gmRaceScreen()) {              /* (the race screen 0x148fe18 exists from the load's end to the unload) */
        k->screen = SCR_MENUS;
        return;
    }
    k->screen = resultsShowing() ? SCR_RESULTS : gmpIsGMPIdle() ? SCR_PAUSED : SCR_RACE;
    k->mode = gsGetMode();
    k->track = gsGetTrack();
    k->vr = g_modern.vr && vrRunning();
    k->have = racePlayerStatus(&k->lap, &k->place, &k->finalPlace, NULL, &k->count, &k->gen, elapsed);
    k->started = *elapsed >= 0.0f;
    k->laps = k->mode == 10 ? 0 : gsGetLaps();      /* mode 10: unlimited laps */
    if (k->lap < 1)
        k->lap = 1;
    if (k->laps > 0 && k->lap > k->laps)
        k->lap = k->laps;
    if (k->screen != SCR_RESULTS)
        k->finalPlace = 0;
    if (!k->started)
        k->place = 0;
}

static void addPart(char *out, int cap, const char *part)
{
    int n = (int)strlen(out);
    if (!part[0])
        return;
    _snprintf(out + n, cap - n, "%s%s", n ? SEP : "", part);
    out[cap - 1] = 0;
}

static void buildActivity(const DCKEY *k, float elapsed, DCACTIVITY *a)
{
    char part[DC_TEXT_MAX * 2], track[DC_TEXT_MAX];
    int running;
    memset(a, 0, sizeof(*a));
    if (k->net) {                       /* the session as the party: Discord shows "(n of max)" by the state */
        _snprintf(a->partyId, sizeof(a->partyId), "rcre-%08x", k->netId);
        a->partyId[sizeof(a->partyId) - 1] = 0;
        a->partySize = k->netPlayers > 0 ? k->netPlayers : 1;
        a->partyMax = k->netMax >= a->partySize ? k->netMax : a->partySize;
        lstrcpynA(a->joinSecret, k->secret, sizeof(a->joinSecret));
        a->instance = 1;
    }
    if (k->screen == SCR_MENUS) {
        if (k->net) {                   /* "Network Race" | "In lobby" */
            lstrcpynA(a->details, s_text[T_MODE_NET][s_lang], sizeof(a->details));
            lstrcpynA(a->state, s_text[T_NET_LOBBY][s_lang], sizeof(a->state));
        } else
            lstrcpynA(a->details, s_text[T_MENUS][s_lang], sizeof(a->details));
        lstrcpyA(a->largeImage, "icon");
        lstrcpyA(a->largeText, GAME_NAME);
        s_wasRunning = 0;
        return;
    }
    lstrcpynA(a->details, s_text[k->net ? T_NET_RACING : modeText(k->mode)][s_lang], sizeof(a->details));
    if (k->vr)
        addPart(a->details, sizeof(a->details), "VR");
    trackName(k->track, track, sizeof(track));
    addPart(a->state, sizeof(a->state), track);
    if (k->screen == SCR_PAUSED)
        addPart(a->state, sizeof(a->state), s_text[T_PAUSED][s_lang]);
    else if (k->screen == SCR_RESULTS) {
        if (k->have && k->finalPlace >= 0)
            _snprintf(part, sizeof(part), s_text[T_FINISHED][s_lang], k->finalPlace + 1, k->count);
        else
            lstrcpynA(part, s_text[T_RESULTS][s_lang], sizeof(part));
        part[sizeof(part) - 1] = 0;
        addPart(a->state, sizeof(a->state), part);
    } else if (k->have && !k->started)
        addPart(a->state, sizeof(a->state), s_text[T_GRID][s_lang]);
    else if (k->have) {
        if (k->laps > 0)
            _snprintf(part, sizeof(part), s_text[T_LAP][s_lang], k->lap, k->laps);
        else
            _snprintf(part, sizeof(part), s_text[T_LAP_OPEN][s_lang], k->lap);
        part[sizeof(part) - 1] = 0;
        addPart(a->state, sizeof(a->state), part);
        if (k->count > 1) {
            _snprintf(part, sizeof(part), s_text[T_PLACE][s_lang], k->place + 1, k->count);
            part[sizeof(part) - 1] = 0;
            addPart(a->state, sizeof(a->state), part);
        }
    }
    if (k->track >= 0 && k->track <= 9)
        lstrcpyA(a->largeImage, s_trackKey[k->track]);
    else
        lstrcpyA(a->largeImage, "icon");
    lstrcpynA(a->largeText, track[0] ? track : GAME_NAME, sizeof(a->largeText));
    lstrcpyA(a->smallImage, "icon");
    lstrcpyA(a->smallText, GAME_NAME);
    /* the elapsed time from GO on the race clock: set at GO, at a new race (Race again) and when the pause ends
     * (the clock stood meanwhile), not at every lap / place change */
    running = k->screen == SCR_RACE && k->started;
    if (running && (!s_wasRunning || k->gen != s_startGen)) {
        s_start = (long long)time(NULL) - (long long)elapsed;
        s_startGen = k->gen;
    }
    s_wasRunning = running;
    if (running)
        a->startTime = s_start;
}

#define DC_ASK_ID 0x7e01                /* the "Ask to join" box's Yes (gmrMessageBox's id) */

/* the main thread's part of the join: an ACTIVITY_JOIN's secret to the menus' join (netupnp.c), an "Ask to join"
 * as a Yes / No box in the game's style when the host is in the lobby (the game's language and code page) */
static void joinTick(void)
{
    static const struct {
        const char *lang;
        UINT cp;
        const wchar_t *fmt;
    } asks[] = {{"Hungarian", 1250, L"%s csatlakozna a hálózati játékodhoz. Beengeded?"},
                {"Russian", 1251, L"%s хочет присоеди"
                                  L"ниться к вашей и"
                                  L"гре. Впустить?"},
                {"Polish", 1250, L"%s chce dołączyć do twojej gry. Wpuścić?"},
                {NULL, 1252, L"%s asks to join your network game. Let them in?"}};
    static char text[0x200];
    char secret[0x80], name[64];
    GMPGROUP *top = gmpGetTopScreen();
    int ask = 0;
    platMutexLock(s_lock);
    lstrcpynA(secret, s_joinIn, sizeof(secret));
    s_joinIn[0] = 0;
    if (s_askState == 1 && top && netSessionIsHost() && gmrDialogHandler(top) == menuNetLobbyProc &&
        !gmpGroupIsBusy(top)) {
        ask = 1;
        s_askState = 2;
        lstrcpynA(name, s_askName, sizeof(name));
    }
    platMutexUnlock(s_lock);
    if (secret[0])
        netRequestJoin(secret);
    if (ask) {
        int i = 0;
#ifdef _WIN32
        wchar_t wn[64], w[0x100];
#else
        char u[0x300], line[0x300];
        const wchar_t *f;
        int n = 0;
#endif
        while (asks[i].lang && _strnicmp(g_langName, asks[i].lang, 3))
            i++;
#ifdef _WIN32
        if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, wn, 64))
            lstrcpyW(wn, L"?");
        _snwprintf(w, 0xff, asks[i].fmt, wn);
        w[0xff] = 0;
        if (!WideCharToMultiByte(asks[i].cp, 0, w, -1, text, sizeof(text), "?", NULL))
            lstrcpyA(text, "Let a Discord friend join?");
#else
        /* (Linux) the wide format as UTF-8 (wchar_t is UTF-32 there), the name (UTF-8) put in, then the code page */
        for (f = asks[i].fmt; *f && n < (int)sizeof(u) - 5; f++) {
            unsigned c = (unsigned)*f;
            if (c < 0x80)
                u[n++] = (char)c;
            else if (c < 0x800)
                u[n++] = (char)(0xc0 | c >> 6), u[n++] = (char)(0x80 | (c & 0x3f));
            else
                u[n++] = (char)(0xe0 | c >> 12), u[n++] = (char)(0x80 | (c >> 6 & 0x3f)),
                u[n++] = (char)(0x80 | (c & 0x3f));
        }
        u[n] = 0;
        snprintf(line, sizeof(line), u, name);
        if (platUtf8ToCp(asks[i].cp, line, text, sizeof(text)) <= 0)
            lstrcpyA(text, "Let a Discord friend join?");
#endif
        gmrMessageBox(top, (UINT_PTR)text, 0x2718, 0x2719, DC_ASK_ID);
    }
}

/* the lobby's box answer (0x266): 1 when it was the "Ask to join" box */
int discordJoinAnswer(const void *param)
{
    int yes;
    if (!s_on)
        return 0;
    platMutexLock(s_lock);
    if (s_askState != 2) {
        platMutexUnlock(s_lock);
        return 0;
    }
    yes = param && *(const int *)param == DC_ASK_ID;
    s_askState = yes ? 3 : 4;
    platMutexUnlock(s_lock);
    logMsg("Discord: the host answered the \"Ask to join\": %s", yes ? "yes" : "no");
    wakeWorker();
    return 1;
}

void discordTick(void)
{
    DCKEY k;
    DCACTIVITY a;
    float elapsed;
    if (!s_on)
        return;
    joinTick();
    readKey(&k, &elapsed);
    if (s_keyValid && !memcmp(&k, &s_key, sizeof(k)))
        return;
    s_key = k;
    s_keyValid = 1;
    buildActivity(&k, elapsed, &a);
    platMutexLock(s_lock);
    s_want = a;
    s_wantSeq++;
    platMutexUnlock(s_lock);
    wakeWorker();
}

/* ---- the worker: the pipe ---- */

#define RETRY_MS 15000                  /* a new connection try while Discord is not there */
#define SEND_MS 4000                    /* SET_ACTIVITY at most this often */
#define READY_MS 10000                  /* the handshake's answer within this */
#define WRITE_MS 2000                   /* a write that does not finish in this drops the connection */
#define RBUF 0x10000

#ifdef _WIN32
typedef struct DCCONN {
    HANDLE pipe, readEvent, writeEvent;
    OVERLAPPED rov;
    int reading, ready, index;
    unsigned char rbuf[RBUF];
    int rlen;
    DWORD connectedAt;
} DCCONN;

static int pipeWrite(DCCONN *c, int opcode, const char *json, int len)
{
    static unsigned char frame[0x4000];
    OVERLAPPED ov;
    DWORD done = 0;
    int n = dcFrameEncode(frame, sizeof(frame), opcode, json, len);
    if (!n)
        return 0;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = c->writeEvent;
    if (!WriteFile(c->pipe, frame, (DWORD)n, NULL, &ov) && GetLastError() != ERROR_IO_PENDING)
        return 0;
    if (WaitForSingleObject(c->writeEvent, WRITE_MS) != WAIT_OBJECT_0) {
        CancelIoEx(c->pipe, &ov);
        GetOverlappedResult(c->pipe, &ov, &done, TRUE);
        return 0;
    }
    return GetOverlappedResult(c->pipe, &ov, &done, FALSE) && done == (DWORD)n;
}

static void pipeClose(DCCONN *c)
{
    DWORD n;
    if (c->pipe == INVALID_HANDLE_VALUE)
        return;
    if (c->reading) {
        CancelIoEx(c->pipe, &c->rov);
        GetOverlappedResult(c->pipe, &c->rov, &n, TRUE);
    }
    CloseHandle(c->pipe);
    c->pipe = INVALID_HANDLE_VALUE;
    c->reading = c->ready = 0;
    c->rlen = 0;
}

static int pipeOpen(DCCONN *c)
{
    char name[32];
    int i;
    for (i = 0; i < 10; i++) {
        sprintf(name, "\\\\.\\pipe\\discord-ipc-%d", i);
        c->pipe = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (c->pipe != INVALID_HANDLE_VALUE) {
            c->index = i;
            c->reading = c->ready = 0;
            c->rlen = 0;
            return 1;
        }
    }
    return 0;
}

static int startRead(DCCONN *c)
{
    /* (Windows: an overlapped read) */
    if (c->reading)
        return 1;
    if (c->rlen >= RBUF)
        return 0;                       /* a frame larger than the buffer */
    memset(&c->rov, 0, sizeof(c->rov));
    c->rov.hEvent = c->readEvent;
    if (!ReadFile(c->pipe, c->rbuf + c->rlen, (DWORD)(RBUF - c->rlen), NULL, &c->rov) &&
        GetLastError() != ERROR_IO_PENDING)
        return 0;
    c->reading = 1;                     /* (a read done at once signals the event too) */
    return 1;
}

#else
typedef struct DCCONN {
    int fd, ready, index;
    unsigned char rbuf[RBUF];
    int rlen;
    DWORD connectedAt;
} DCCONN;

/* a frame written whole within WRITE_MS (else the connection is dropped) */
static int pipeWrite(DCCONN *c, int opcode, const char *json, int len)
{
    static unsigned char frame[0x4000];
    int n = dcFrameEncode(frame, sizeof(frame), opcode, json, len), done = 0;
    unsigned start = platTickCount();
    if (!n)
        return 0;
    while (done < n) {
        struct pollfd pf;
        ssize_t w;
        pf.fd = c->fd, pf.events = POLLOUT, pf.revents = 0;
        if (platTickCount() - start > WRITE_MS || poll(&pf, 1, 100) < 0)
            return 0;
        if (!(pf.revents & POLLOUT))
            continue;
        w = send(c->fd, frame + done, (size_t)(n - done), MSG_NOSIGNAL);
        if (w < 0 && errno != EAGAIN && errno != EINTR)
            return 0;
        if (w > 0)
            done += (int)w;
    }
    return 1;
}

static void pipeClose(DCCONN *c)
{
    if (c->fd >= 0)
        close(c->fd);
    c->fd = -1;
    c->ready = 0;
    c->rlen = 0;
}

static int pipeOpen(DCCONN *c)
{
    static const char *const envs[] = {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"};
    static const char *const subs[] = {"", "app/com.discordapp.Discord/", "snap.discord/"};
    char base[200];
    int e, s, i;
    for (e = 0; e <= 4; e++) {
        const char *b = e < 4 ? getenv(envs[e]) : "/tmp";
        if (!b || !*b)
            continue;
        for (s = 0; s < 3; s++)
            for (i = 0; i < 10; i++) {
                struct sockaddr_un a;
                int fd;
                snprintf(base, sizeof(base), "%s/%sdiscord-ipc-%d", b, subs[s], i);
                if (strlen(base) >= sizeof(a.sun_path))
                    continue;
                memset(&a, 0, sizeof(a));
                a.sun_family = AF_UNIX;
                strcpy(a.sun_path, base);
                fd = socket(AF_UNIX, SOCK_STREAM, 0);
                if (fd < 0)
                    return 0;
                if (!connect(fd, (struct sockaddr *)&a, sizeof(a))) {
                    c->fd = fd;
                    c->index = i;
                    c->ready = 0;
                    c->rlen = 0;
                    return 1;
                }
                close(fd);
            }
    }
    return 0;
}
#endif

static unsigned s_nonce;
static unsigned s_sentNonce;            /* the last SET_ACTIVITY's nonce */

static int sendActivity(DCCONN *c, const DCACTIVITY *a)
{
    static char json[0x3000];
    int n = dcActivityJson(json, sizeof(json), a, platProcessId(), ++s_nonce);   /* (GetCurrentProcessId) */
    if (!n) {
        logMsg("Discord: SET_ACTIVITY #%u does not fit the frame, skipped", s_nonce);
        return 1;
    }
    s_sentNonce = s_nonce;
    logMsg("Discord: SET_ACTIVITY #%u sent: \"%s\" | \"%s\" | %s / %s | start %lld%s | party %s %d/%d | join %s",
           s_nonce, a->details, a->state, a->largeImage, a->largeText, a->startTime, a->instance ? " | instance" : "",
           a->partyId[0] ? a->partyId : "-", a->partySize, a->partyMax, a->joinSecret[0] ? a->joinSecret : "-");
    return pipeWrite(c, DC_OP_FRAME, json, n);
}

/* an "Ask to join" answered */
static int joinReply(DCCONN *c, int accept, const char *id)
{
    static char json[160];
    int n = dcJoinReplyJson(json, sizeof(json), accept, id, ++s_nonce);
    logMsg("Discord: %s #%u sent", accept ? "SEND_ACTIVITY_JOIN_INVITE" : "CLOSE_ACTIVITY_JOIN_REQUEST", s_nonce);
    return n && pipeWrite(c, DC_OP_FRAME, json, n);
}

/* one frame from the client; 0 drops the connection */
static int handleFrame(DCCONN *c, int op, const char *json, int len)
{
    char cmd[32], evt[32], nonce[16], code[16], msg[160];
    if (op == DC_OP_PING)
        return pipeWrite(c, DC_OP_PONG, json, len);
    if (op == DC_OP_CLOSE) {
        dcJsonGet(json, "code", code, sizeof(code));
        dcJsonGet(json, "message", msg, sizeof(msg));
        logMsg("Discord: the client closed the connection (code %s: %s)", code, msg);
        return 0;
    }
    if (op != DC_OP_FRAME)
        return 1;
    dcJsonGet(json, "cmd", cmd, sizeof(cmd));
    dcJsonGet(json, "evt", evt, sizeof(evt));
    if (!strcmp(cmd, "DISPATCH") && !strcmp(evt, "READY")) {
        char v[8];
        dcJsonGet(json, "v", v, sizeof(v));
        c->ready = 1;
        logMsg("Discord: READY on discord-ipc-%d (RPC version %s); the presence follows", c->index, v);
        if (g_netCfg.discordJoin) {     /* (the network game's join: Join / Ask to join from the profile) */
            static char sub[160];
            int n = dcSubscribeJson(sub, sizeof(sub), "ACTIVITY_JOIN", ++s_nonce);
            if (!n || !pipeWrite(c, DC_OP_FRAME, sub, n))
                return 0;
            n = dcSubscribeJson(sub, sizeof(sub), "ACTIVITY_JOIN_REQUEST", ++s_nonce);
            if (!n || !pipeWrite(c, DC_OP_FRAME, sub, n))
                return 0;
            logMsg("Discord: SUBSCRIBE ACTIVITY_JOIN / ACTIVITY_JOIN_REQUEST sent");
        }
        return 1;
    }
    if (!strcmp(cmd, "DISPATCH") && !strcmp(evt, "ACTIVITY_JOIN")) {
        char secret[0x80];
        dcJsonGet(json, "secret", secret, sizeof(secret));
        logMsg("Discord: ACTIVITY_JOIN (%s secret)", !strncmp(secret, "rcre1:", 6) ? "a RcCarsRe" : "an unknown");
        platMutexLock(s_lock);
        lstrcpynA(s_joinIn, secret, sizeof(s_joinIn));
        platMutexUnlock(s_lock);
        return 1;
    }
    if (!strcmp(cmd, "DISPATCH") && !strcmp(evt, "ACTIVITY_JOIN_REQUEST")) {
        char id[32], name[64];
        dcJsonGet(json, "id", id, sizeof(id));          /* (data.user.id: the first "id" of the frame) */
        dcJsonGet(json, "username", name, sizeof(name));
        logMsg("Discord: ACTIVITY_JOIN_REQUEST from \"%s\" (%s)", name, g_netCfg.discordAutoAccept ?
               "accepted at once, NetDiscordAutoAccept=1" : "the host is asked");
        if (!id[0] || strspn(id, "0123456789") != strlen(id))
            return 1;
        if (g_netCfg.discordAutoAccept)
            return joinReply(c, 1, id);
        platMutexLock(s_lock);
        lstrcpynA(s_askId, id, sizeof(s_askId));
        lstrcpynA(s_askName, name, sizeof(s_askName));
        s_askState = 1;
        platMutexUnlock(s_lock);
        return 1;
    }
    dcJsonGet(json, "nonce", nonce, sizeof(nonce));
    if (!strcmp(evt, "ERROR")) {
        dcJsonGet(json, "code", code, sizeof(code));
        dcJsonGet(json, "message", msg, sizeof(msg));
        logMsg("Discord: %s #%s answered: ERROR %s: %s", cmd[0] ? cmd : "?", nonce, code, msg);
        return 1;
    }
    if (!strcmp(cmd, "SET_ACTIVITY"))
        logMsg("Discord: SET_ACTIVITY #%s answered: ok", nonce);
    else if (cmd[0] && strcmp(cmd, "DISPATCH"))
        logMsg("Discord: %s #%s answered: ok", cmd, nonce);
    return 1;
}

/* the complete frames in the buffer; 0 drops the connection */
static int parseFrames(DCCONN *c)
{
    static char json[RBUF + 1];
    for (;;) {
        int op, len;
        if (c->rlen < DC_FRAME_HEADER)
            return 1;
        if (!dcFrameHeader(c->rbuf, &op, &len) || len > RBUF - DC_FRAME_HEADER)
            return 0;
        if (c->rlen < DC_FRAME_HEADER + len)
            return 1;
        memcpy(json, c->rbuf + DC_FRAME_HEADER, (size_t)len);
        json[len] = 0;
        memmove(c->rbuf, c->rbuf + DC_FRAME_HEADER + len, (size_t)(c->rlen - DC_FRAME_HEADER - len));
        c->rlen -= DC_FRAME_HEADER + len;
        if (!handleFrame(c, op, json, len))
            return 0;
    }
}

static DCCONN s_conn;

#ifndef _WIN32
/* (Linux) the worker: the same steps as Windows' below, on the socket with poll every 200 ms */
static unsigned workerPx(void *param)
{
    DCCONN *c = &s_conn;
    DWORD nextTry = platTickCount(), lastSend = 0;
    LONG sentSeq = 0;
    int quiet = 0, everSent = 0;
    (void)param;
    c->fd = -1;
    while (!s_quit) {
        DWORD now = platTickCount();
        struct pollfd pf;
        if (c->fd < 0) {
            if ((LONG)(now - nextTry) >= 0) {
                if (pipeOpen(c)) {
                    char hs[128];
                    int n = dcHandshakeJson(hs, sizeof(hs), g_modern.discordAppId);
                    logMsg("Discord: connected to discord-ipc-%d (Unix socket), handshake (client id %s)", c->index,
                           g_modern.discordAppId);
                    c->connectedAt = now;
                    quiet = 0;
                    sentSeq = 0;
                    everSent = 0;
                    if (!pipeWrite(c, DC_OP_HANDSHAKE, hs, n)) {
                        logMsg("Discord: the handshake could not be written; retrying every %i s", RETRY_MS / 1000);
                        pipeClose(c);
                        quiet = 1;
                        nextTry = now + RETRY_MS;
                    }
                } else {
                    if (!quiet)
                        logMsg("Discord: not running (no discord-ipc socket); retrying quietly every %i s",
                               RETRY_MS / 1000);
                    quiet = 1;
                    nextTry = now + RETRY_MS;
                }
            }
            if (c->fd < 0) {
                platSleep(200);
                continue;
            }
        }
        if (!c->ready && now - c->connectedAt > READY_MS) {
            logMsg("Discord: no READY within %i s; retrying every %i s", READY_MS / 1000, RETRY_MS / 1000);
            pipeClose(c);
            quiet = 1;
            nextTry = now + RETRY_MS;
            continue;
        }
        if (c->ready) {
            LONG seq;
            DCACTIVITY a;
            char id[32];
            int answer = 0;
            platMutexLock(s_lock);
            seq = s_wantSeq;
            a = s_want;
            if (s_askState == 3 || s_askState == 4) {
                answer = s_askState;
                lstrcpynA(id, s_askId, sizeof(id));
                s_askState = 0;
            }
            platMutexUnlock(s_lock);
            if (seq && seq != sentSeq && (!everSent || now - lastSend >= SEND_MS)) {
                if (!sendActivity(c, &a)) {
                    logMsg("Discord: write failed, connection lost; retrying quietly every %i s", RETRY_MS / 1000);
                    pipeClose(c);
                    quiet = 1;
                    nextTry = now + RETRY_MS;
                    continue;
                }
                sentSeq = seq;
                lastSend = now;
                everSent = 1;
            }
            if (answer && !joinReply(c, answer == 3, id)) {
                pipeClose(c);
                quiet = 1;
                nextTry = now + RETRY_MS;
                continue;
            }
        }
        pf.fd = c->fd, pf.events = POLLIN, pf.revents = 0;
        if (poll(&pf, 1, 200) > 0 && (pf.revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t got = c->rlen < RBUF ? recv(c->fd, c->rbuf + c->rlen, (size_t)(RBUF - c->rlen), 0) : -1;
            if (got <= 0) {
                logMsg("Discord: connection lost (Discord closed?); retrying quietly every %i s", RETRY_MS / 1000);
                pipeClose(c);
                quiet = 1;
                nextTry = platTickCount() + RETRY_MS;
                continue;
            }
            c->rlen += (int)got;
            if (!parseFrames(c)) {
                pipeClose(c);
                quiet = 1;
                nextTry = platTickCount() + RETRY_MS;
            }
        }
    }
    pipeClose(c);
    return 0;
}
#else
static DWORD WINAPI worker(void *param)
{
    DCCONN *c = &s_conn;
    DWORD nextTry = GetTickCount(), lastSend = 0;
    LONG sentSeq = 0;
    int quiet = 0, everSent = 0;
    (void)param;
    c->pipe = INVALID_HANDLE_VALUE;
    while (!s_quit) {
        DWORD now = GetTickCount(), wait = 1000, r;
        HANDLE h[2];
        if (c->pipe == INVALID_HANDLE_VALUE) {
            if ((LONG)(now - nextTry) >= 0) {
                if (pipeOpen(c)) {
                    char hs[128];
                    int n = dcHandshakeJson(hs, sizeof(hs), g_modern.discordAppId);
                    logMsg("Discord: connected to \\\\.\\pipe\\discord-ipc-%d, handshake (client id %s)", c->index,
                           g_modern.discordAppId);
                    c->connectedAt = now;
                    quiet = 0;
                    if (!pipeWrite(c, DC_OP_HANDSHAKE, hs, n) || !startRead(c)) {
                        logMsg("Discord: the handshake could not be written; retrying every %i s", RETRY_MS / 1000);
                        pipeClose(c);
                        quiet = 1;
                        nextTry = now + RETRY_MS;
                    }
                } else {
                    if (!quiet)
                        logMsg("Discord: not running (no discord-ipc pipe); retrying quietly every %i s",
                               RETRY_MS / 1000);
                    quiet = 1;
                    nextTry = now + RETRY_MS;
                }
            }
            if (c->pipe == INVALID_HANDLE_VALUE) {
                r = (DWORD)(nextTry - now);
                WaitForSingleObject(s_wake, r > RETRY_MS ? RETRY_MS : r);
                continue;
            }
            sentSeq = 0;
            everSent = 0;
        }
        if (!c->ready && now - c->connectedAt > READY_MS) {
            logMsg("Discord: no READY within %i s; retrying every %i s", READY_MS / 1000, RETRY_MS / 1000);
            pipeClose(c);
            quiet = 1;
            nextTry = now + RETRY_MS;
            continue;
        }
        if (c->ready) {
            LONG seq;
            DCACTIVITY a;
            platMutexLock(s_lock);
            seq = s_wantSeq;
            a = s_want;
            platMutexUnlock(s_lock);
            if (seq && seq != sentSeq) {
                if (!everSent || now - lastSend >= SEND_MS) {
                    if (!sendActivity(c, &a)) {
                        logMsg("Discord: write failed, connection lost; retrying quietly every %i s",
                               RETRY_MS / 1000);
                        pipeClose(c);
                        quiet = 1;
                        nextTry = now + RETRY_MS;
                        continue;
                    }
                    sentSeq = seq;
                    lastSend = now;
                    everSent = 1;
                } else
                    wait = SEND_MS - (now - lastSend);
            }
            {   /* the host's answer to an "Ask to join" (the box, NetDiscordAutoAccept=0) */
                char id[32];
                int answer = 0;
                platMutexLock(s_lock);
                if (s_askState == 3 || s_askState == 4) {
                    answer = s_askState;
                    lstrcpynA(id, s_askId, sizeof(id));
                    s_askState = 0;
                }
                platMutexUnlock(s_lock);
                if (answer && !joinReply(c, answer == 3, id)) {
                    pipeClose(c);
                    quiet = 1;
                    nextTry = now + RETRY_MS;
                    continue;
                }
            }
        } else
            wait = READY_MS - (now - c->connectedAt) + 1;
        if (!startRead(c)) {
            logMsg("Discord: connection lost; retrying quietly every %i s", RETRY_MS / 1000);
            pipeClose(c);
            quiet = 1;
            nextTry = now + RETRY_MS;
            continue;
        }
        h[0] = s_wake;
        h[1] = c->readEvent;
        r = WaitForMultipleObjects(2, h, FALSE, wait > 1000 ? 1000 : wait);
        if (r == WAIT_OBJECT_0 + 1) {
            DWORD got = 0;
            c->reading = 0;
            /* (ERROR_MORE_DATA: a message-mode pipe's message longer than the read; its bytes are there) */
            if (!GetOverlappedResult(c->pipe, &c->rov, &got, FALSE) && GetLastError() != ERROR_MORE_DATA) {
                logMsg("Discord: connection lost (Discord closed?); retrying quietly every %i s", RETRY_MS / 1000);
                pipeClose(c);
                quiet = 1;
                nextTry = GetTickCount() + RETRY_MS;
                continue;
            }
            c->rlen += (int)got;
            if (!parseFrames(c)) {
                pipeClose(c);
                quiet = 1;
                nextTry = GetTickCount() + RETRY_MS;
            }
        }
    }
    pipeClose(c);
    return 0;
}

/* (NetDiscordJoin) the launch command Discord uses to start the game for a join when it is not running: the URL
 * protocol HKCU\Software\Classes\discord-<DiscordAppId> (only that key, only under HKCU), its shell\open\command
 * "<exe>" -gamedir "<game folder>" (gminit.c changes to that folder first). Written only when it differs. */
static void registerLaunch(void)
{
    char key[0x80], exe[MAX_PATH], dir[MAX_PATH], cmd[MAX_PATH * 2 + 32], old[MAX_PATH * 2 + 32], desc[0x80];
    HKEY h;
    DWORD type, size = sizeof(old);
    int n;
    if (!g_modern.discordAppId[0] || strspn(g_modern.discordAppId, "0123456789") != strlen(g_modern.discordAppId))
        return;
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    lstrcpynA(dir, g_sysDir, MAX_PATH);
    n = lstrlenA(dir);
    if (n > 3 && dir[n - 1] == '\\')
        dir[n - 1] = 0;                 /* (no backslash before the closing quote) */
    _snprintf(cmd, sizeof(cmd), "\"%s\" -gamedir \"%s\"", exe, dir);
    cmd[sizeof(cmd) - 1] = 0;
    _snprintf(key, sizeof(key), "Software\\Classes\\discord-%s\\shell\\open\\command", g_modern.discordAppId);
    old[0] = 0;
    if (RegGetValueA(HKEY_CURRENT_USER, key, NULL, RRF_RT_REG_SZ, &type, old, &size) == ERROR_SUCCESS &&
        !strcmp(old, cmd))
        return;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, key, 0, NULL, 0, KEY_SET_VALUE, NULL, &h, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExA(h, NULL, 0, REG_SZ, (const BYTE *)cmd, (DWORD)strlen(cmd) + 1);
    RegCloseKey(h);
    _snprintf(key, sizeof(key), "Software\\Classes\\discord-%s", g_modern.discordAppId);
    if (RegCreateKeyExA(HKEY_CURRENT_USER, key, 0, NULL, 0, KEY_SET_VALUE, NULL, &h, NULL) == ERROR_SUCCESS) {
        _snprintf(desc, sizeof(desc), "URL:Run game %s protocol", g_modern.discordAppId);
        desc[sizeof(desc) - 1] = 0;
        RegSetValueExA(h, NULL, 0, REG_SZ, (const BYTE *)desc, (DWORD)strlen(desc) + 1);
        RegSetValueExA(h, "URL Protocol", 0, REG_SZ, (const BYTE *)"", 1);
        RegCloseKey(h);
    }
    logMsg("Discord: the launch command for joins registered: HKCU\\Software\\Classes\\discord-%s\\shell\\open\\command "
           "= %s", g_modern.discordAppId, cmd);
}
#endif

void discordInit(void)
{
    int want;
    if (!g_modern.discord) {
        logMsg("Discord: Rich Presence off (RcCarsRe.ini [Discord] Discord=0)");
        return;
    }
    s_gameLang = langIndex(g_langName);
    want = g_modern.discordLang == DCLANG_AUTO ? s_gameLang : g_modern.discordLang - DCLANG_ENGLISH;
    s_lang = want >= 0 && want < 4 ? want : 0;
    /* the track names from the presence language's own table when the game runs in another language */
    s_trackTable = s_lang != s_gameLang ? crsLoadGameTable(s_langTbl[s_lang]) : NULL;
    s_trackCp = s_trackTable ? s_langCp[s_lang] : s_gameLang >= 0 ? s_langCp[s_gameLang] : 1252;
    s_lock = platMutexCreate();
#ifndef _WIN32
    s_quit = 0;
    s_thread = platThreadCreate(workerPx, NULL);
    if (!s_thread) {
        logMsg("Discord: no worker thread, Rich Presence off");
        return;
    }
    s_on = 1;
    logMsg("Discord: Rich Presence on (application %s, Unix socket; the join launch command is not registered)",
           g_modern.discordAppId);
    return;
#else
    s_wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    s_conn.readEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    s_conn.writeEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!s_wake || !s_conn.readEvent || !s_conn.writeEvent) {
        logMsg("Discord: no events, Rich Presence off");
        return;
    }
    s_quit = 0;
    s_thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!s_thread) {
        logMsg("Discord: no worker thread, Rich Presence off");
        return;
    }
    SetThreadPriority(s_thread, THREAD_PRIORITY_BELOW_NORMAL);
    s_on = 1;
    if (g_netCfg.discordJoin)
        registerLaunch();
    logMsg("Discord: Rich Presence on (application %s, texts %s, track names from the %s table)",
           g_modern.discordAppId, s_langTbl[s_lang], s_trackTable ? s_langTbl[s_lang] : "game's");
#endif
}

void discordTerm(void)
{
    if (!s_on)
        return;
    s_on = 0;
    InterlockedExchange(&s_quit, 1);
    wakeWorker();
#ifndef _WIN32
    platThreadJoin(s_thread);           /* (the worker sees s_quit within 0.2 s) */
    logMsg("Discord: closed");
#else
    if (WaitForSingleObject(s_thread, 3000) != WAIT_OBJECT_0)
        logMsg("Discord: the worker did not stop in 3 s");
    else
        logMsg("Discord: closed");
    CloseHandle(s_thread);
#endif
    s_thread = NULL;
    crsFreeGameTable(s_trackTable);
    s_trackTable = NULL;
}
