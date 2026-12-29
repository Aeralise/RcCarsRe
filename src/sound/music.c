/* The music (SNDMP, 0x485aa0 - 0x486ef0): MP3 tracks played through DirectShow, the 'GSMP' system address (made at
 * _GM_INIT_SYS_ADDR_SNDMP) and its console command TrackMP. Autoexec.gm lists the tracks
 * (TrackMP map "<file>" cycle <style>: the TrackPath file joins the list with its style; up to 31). Two kinds
 * play: 2 the menus' music, a random track of the chosen style (Sound/Snd_Style, -1 every style in turn) one after
 * the other; 1 the map's track (SNDTrack: Random, Random1, Random2), which goes on where it stopped. A thread waits
 * for the end of a track: then it stops (mode 0), plays it again (1) or the next one (3). Volume: SoundBkVolume
 * (100 = full, 2/5 dB a step, the menus 8 dB quieter), Use_BkSound 0 mutes.
 * The original suspends the thread while muted and keeps the graph's decoders between tracks (only the source
 * filter is replaced); here the thread skips the events while muted, every call holds one lock (the thread works
 * on the graph too), and a new track builds its graph anew. */
#ifdef RCRE_PLAT_SDL
#include <windows.h>
#include "dshowmix.h"               /* (SDL3 build) DirectShow's subset on dr_mp3 + SDL audio, musmix.c */
#else
#define COBJMACROS
#include <dshow.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "modern.h"
#include "plat.h"
#include "gmp.h"
#include "tio.h"
#include "modfs.h"
#include "music.h"
#include "sndmix.h"

#define MUS_MAX 32

enum {                              /* s_state (0x1486758) */
    MS_INIT = 1,                    /* the graph exists */
    MS_FILE = 2,                    /* a source filter is in it */
    MS_READY = 4,                   /* rendered */
    MS_RUN = 8,
    MS_STOP = 0x10,
    MS_PAUSE = 0x20
};

static IGraphBuilder *s_graph;      /* 0x1486744 */
static IMediaControl *s_mc;         /* 0x1486748 */
static IMediaSeeking *s_ms;         /* 0x148674c */
static IMediaEventEx *s_me;         /* 0x1486750 */
static IBaseFilter *s_src;          /* 0x1486754 */
static unsigned s_state;            /* 0x1486758 */
static int s_mute;                  /* 0x148675c Use_BkSound 0 */
static int s_off;                   /* 0x1486760 SNDMP_Init 0: everything answers yes */
static int s_count;                 /* 0x1486764 */
static __int64 s_pos;               /* 0x1486768 the map's track: where it goes on (ms) */
static __int64 s_start;             /* 0x1486770 */
static __int64 s_stop;              /* 0x1486778 */
static int s_mapMode;               /* 0x1486780 */
static float s_volume;              /* 0x1486784 SoundBkVolume - 100 */
static int s_inMap;                 /* 0x1486788 */
static HANDLE s_thread;             /* 0x148678c */
static volatile LONG s_quit;        /* 0x1486790 */
static int s_endMode;               /* 0x1486794 at the end of the track: 0 stop, 1 again, 3 the next */
static int s_played[MUS_MAX];       /* 0x1486798 */
static char s_mapTrack[0x200];      /* 0x14824c0 */
static char s_tracks[MUS_MAX][0x200];   /* 0x14826c0 */
static char s_req[MUS_MAX][0x200];  /* rebuild only: the track's own path (a mod's file stands in for it, s_tracks) */
static int s_styles[MUS_MAX];       /* 0x14866c0 */
static int s_kind = -1;             /* 0x567078 1 the map's track, 2 the menus' music */
static int s_style = -2;            /* 0x56707c */
static int s_lastStyle = -2;        /* 0x567080 */
static void *s_lock;                /* (a platMutex: a CRITICAL_SECTION on Windows) */

static void release(void *pp)       /* 0x486d00 */
{
    IUnknown **p = (IUnknown **)pp;
    if (*p) {
        IUnknown_Release(*p);
        *p = NULL;
    }
}

/* @ 0x486d20  a track must be a file on a fixed, network or RAM disk */
static int trackFileOk(const char *path)
{
    char root[4];
    UINT type;
    if (platFileAttr(path) == PLAT_ATTR_NONE)
        return 0;
#ifdef _WIN32
    if (path[0] && path[1] == ':') {                    /* tfsGetDrive */
        root[0] = path[0], root[1] = ':', root[2] = '\\', root[3] = 0;
        type = GetDriveTypeA(root);
    } else
        type = GetDriveTypeA(NULL);
    return type == DRIVE_FIXED || type == DRIVE_REMOTE || type == DRIVE_RAMDISK;
#else
    (void)root;
    (void)type;
    return 1;                       /* (Linux: no drive types; an existing file will do) */
#endif
}

/* @ 0x486540 */
static void musInit(void)
{
    int v;
    if (s_state)
        return;
    /* (rebuild only, the test aid RCCARSRE_SNDCAP: a run whose sound goes to a file opens no device for the music) */
    if (sndCapOn() || (cfgGetInt(NULL, "SNDMP_Init", &v) && v == 0)) {
        s_state = MS_INIT;
        s_off = 1;
        return;
    }
    if (SUCCEEDED(CoCreateInstance(&CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder,
                                   (void **)&s_graph)) &&
        SUCCEEDED(IGraphBuilder_QueryInterface(s_graph, &IID_IMediaControl, (void **)&s_mc)) &&
        SUCCEEDED(IGraphBuilder_QueryInterface(s_graph, &IID_IMediaSeeking, (void **)&s_ms)) &&
        SUCCEEDED(IGraphBuilder_QueryInterface(s_graph, &IID_IMediaEventEx, (void **)&s_me))) {
        IMediaSeeking_SetTimeFormat(s_ms, &TIME_FORMAT_MEDIA_TIME);
        s_state = MS_INIT;
        s_volume = 0.0f;
        return;
    }
    release(&s_me);
    release(&s_ms);
    release(&s_mc);
    release(&s_graph);
}

/* @ 0x486620 */
static void musTerm(void)
{
    if (!s_state)
        return;
    if (s_off) {
        s_state = 0;
        s_off = 0;
        return;
    }
    release(&s_src);
    release(&s_me);
    release(&s_ms);
    release(&s_mc);
    release(&s_graph);
    s_state = 0;
}

/* every filter out of the graph (0x486920's loop) */
static void removeFilters(void)
{
    IEnumFilters *en = NULL;
    IBaseFilter *f[64];
    ULONG got;
    int n = 0, i;
    if (FAILED(IGraphBuilder_EnumFilters(s_graph, &en)))
        return;
    while (n < 64 && IEnumFilters_Next(en, 1, &f[n], &got) == S_OK && got == 1)
        n++;
    IEnumFilters_Release(en);
    for (i = 0; i < n; i++) {
        IGraphBuilder_RemoveFilter(s_graph, f[i]);
        IBaseFilter_Release(f[i]);
    }
}

/* @ 0x486920  the track closed */
static int musClose(void)
{
    if (!(s_state & MS_INIT))
        return 0;
    if (!s_off) {
        if (s_state & MS_FILE) {
            if (s_state & MS_RUN) {
                IMediaControl_Stop(s_mc);
                s_state = (s_state & ~MS_RUN) | MS_STOP;
            }
            removeFilters();
        }
        release(&s_src);
    }
    s_state &= ~(MS_FILE | MS_READY);
    return 1;
}

static float s_mixDuck;             /* rebuild only ([Sound] SoundMix): dB, the race's music under a loud moment */

/* rebuild only ([Sound] SoundMix, sndfx.c) */
void musicMixDuck(float dB)
{
    if (dB == s_mixDuck)
        return;
    s_mixDuck = dB;
    if (s_inMap)
        musicSetVolume(s_volume);
}

static float s_duck;                /* rebuild only (modern Lua API 1.4): dB added to the race's music */

/* rebuild only (modern Lua API 1.4, rc.levelAmbient{music =}): the race's music lowered by dB (-100: silent, 0:
 * as set); the menus' music never */
void musicDuck(float dB)
{
    if (dB == s_duck)
        return;
    s_duck = dB;
    logLevel(5, "MUSIC: the race's music %+.0f dB (a game mode's script)\n", dB);
    musicSetVolume(s_volume);
}

/* @ 0x4863c0  the volume (SoundBkVolume - 100; the menus' music 20 lower), 40 hundredths of a dB a step */
int musicSetVolume(float vol)
{
    IBasicAudio *ba = NULL;
    float v = vol;
    long iv;
    HRESULT hr;
    s_volume = vol;
    if (s_kind == 2 && !s_inMap)
        v -= 20.0f;
    if (s_inMap)                        /* (modern Lua rc.levelAmbient{music =}: a game mode's race music level) */
        v += s_duck;
    iv = (long)(v * 40.0f);
    if (s_inMap)
        iv += (long)(s_mixDuck * 100.0f);
    if (s_off)
        return 1;
    if (!(s_state & MS_INIT))
        return 0;
    if (iv > 0)
        iv = 0;
    else if ((float)iv <= -3999.0f)
        iv = -10000;
    if (g_modern.mute)              /* (modern: the command line's -mute) */
        iv = -10000;
    hr = IGraphBuilder_QueryInterface(s_graph, &IID_IBasicAudio, (void **)&ba);
    if (SUCCEEDED(hr))
        hr = IBasicAudio_put_Volume(ba, iv);
    release(&ba);
    return SUCCEEDED(hr);
}

/* @ 0x486a50  where the track starts (pos, else start) and stops (ms, -1: its beginning / end); mode: what its end
 * does */
static int setPositions(__int64 pos, __int64 start, __int64 stop, int mode)
{
    LONGLONG cur, end = 0, dur;
    cur = start == -1 ? 0 : start * 10000;
    if (FAILED(IMediaSeeking_GetDuration(s_ms, &dur)))
        dur = 0;
    end = (stop == -1 || dur <= stop * 10000) ? dur : stop * 10000;
    if (pos != -1)
        cur = pos * 10000;
    if (FAILED(IMediaSeeking_SetPositions(s_ms, &cur, AM_SEEKING_AbsolutePositioning, &end,
                                          AM_SEEKING_AbsolutePositioning)))
        return 0;
    s_endMode = mode;
    return 1;
}

/* @ 0x486690  a track ready to run */
static int musOpen(const char *path, __int64 pos, __int64 start, __int64 stop, int mode)
{
#ifndef RCRE_PLAT_SDL
    WCHAR wide[MAX_PATH];
#endif
    IPin *pin = NULL;
    if (!path || !(s_state & MS_INIT))
        return 0;
    if (s_off) {
        s_state |= MS_FILE | MS_READY;
        return 1;
    }
    if (s_state & MS_FILE) {
        if (s_state & (MS_RUN | MS_PAUSE)) {
            IMediaControl_Stop(s_mc);
            s_state |= MS_STOP;
        }
        removeFilters();
        s_state &= ~MS_FILE;
    }
#ifndef RCRE_PLAT_SDL
    MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH);
#endif
    release(&s_src);
#ifdef RCRE_PLAT_SDL
    if (SUCCEEDED(dsmAddSourceFile(s_graph, path, &s_src))) {  /* (the narrow path: musmix.c reads the file) */
#else
    if (SUCCEEDED(IGraphBuilder_AddSourceFilter(s_graph, wide, wide, &s_src))) {
#endif
        s_state |= MS_FILE;
        if (SUCCEEDED(IBaseFilter_FindPin(s_src, L"Output", &pin)))
            s_state |= MS_READY;
        else
            s_state &= ~MS_READY;
    }
    if ((s_state & MS_READY) && (s_state & MS_FILE)) {
        IGraphBuilder_Render(s_graph, pin);
        if (!setPositions(pos, start, stop, mode))
            s_state &= ~MS_READY;
    }
    release(&pin);
    musicSetVolume(s_volume);
    logLevel(5, "music: %s %s\n", *path ? path : "(no track)",
             (s_state & (MS_FILE | MS_READY)) == (MS_FILE | MS_READY) ? "ready" : "can't be played");
    return (s_state & MS_READY) != 0;
}

/* @ 0x486020 */
int musicResume(void)
{
    HRESULT hr;
    if (s_off) {
        s_state = (s_state & ~(MS_STOP | MS_PAUSE)) | MS_RUN;
        return 1;
    }
    if ((s_state & (MS_INIT | MS_FILE | MS_READY)) != (MS_INIT | MS_FILE | MS_READY))
        return 0;
    hr = IMediaControl_Run(s_mc);
    s_state = (s_state & ~(MS_STOP | MS_PAUSE)) | MS_RUN;
    return SUCCEEDED(hr);
}

/* @ 0x486080 */
int musicStop(void)
{
    HRESULT hr;
    platMutexLock(s_lock);
    if (s_off) {
        s_state = (s_state & ~(MS_RUN | MS_PAUSE)) | MS_STOP;
        platMutexUnlock(s_lock);
        return 1;
    }
    if ((s_state & (MS_INIT | MS_FILE | MS_READY)) != (MS_INIT | MS_FILE | MS_READY)) {
        platMutexUnlock(s_lock);
        return 0;
    }
    hr = IMediaControl_Stop(s_mc);
    s_state = (s_state & ~(MS_RUN | MS_PAUSE)) | MS_STOP;
    platMutexUnlock(s_lock);
    return SUCCEEDED(hr);
}

/* @ 0x4860e0 */
static int musPause(void)
{
    if (s_off) {
        s_state = (s_state & ~(MS_RUN | MS_STOP)) | MS_PAUSE;
        return 1;
    }
    if ((s_state & (MS_INIT | MS_FILE | MS_READY)) != (MS_INIT | MS_FILE | MS_READY))
        return 0;
    IMediaControl_Pause(s_mc);
    s_state = (s_state & ~(MS_RUN | MS_STOP)) | MS_PAUSE;
    return 1;
}

/* @ 0x486b50  where the map's track stopped */
static void savePosition(void)
{
    LONGLONG cur;
    if (s_off) {
        s_state = (s_state & ~(MS_RUN | MS_PAUSE)) | MS_STOP;
        return;
    }
    if ((s_state & (MS_INIT | MS_FILE)) == (MS_INIT | MS_FILE) && SUCCEEDED(IMediaSeeking_GetCurrentPosition(s_ms, &cur)))
        s_pos = cur / 10000;
    else
        s_pos = s_start;
}

/* @ 0x485f30  a track of a style into the list; -1: not added */
static int addTrack(const char *path, int style)
{
    char disk[MAX_PATH];
    const char *req = path;
    if (s_off)
        return 0;
    if (path && modsDiskPath(path, disk, 1))    /* modern: a mod's track (any sound format, as a file DirectShow
                                                 * plays) */
        path = disk;
    if (s_count + 1 < MUS_MAX && path && trackFileOk(path)) {
        s_styles[s_count] = style;
        strncpy(s_tracks[s_count], path, 0x1fe);
        strncpy(s_req[s_count], req, 0x1fe);
        s_count++;
        return 1;
    }
    return -1;
}

/* rebuild only (the mods' live reload, src\modern\modreload.c; the original reads the track list once from
 * Autoexec.gm): the music stops and its file is closed (before the mods' temporary copies are deleted) */
void musicReloadBegin(void)
{
    if (s_off)
        return;
    platMutexLock(s_lock);
    musClose();
    platMutexUnlock(s_lock);
}

/* rebuild only: every track's file looked up again (a mod's file or the game's own), then the menus' music starts
 * again with a track of its style; the number of tracks whose file changed */
int musicReloadTracks(void)
{
    char disk[MAX_PATH];
    int i, changed = 0, style = -1;
    if (s_off)
        return 0;
    platMutexLock(s_lock);
    for (i = 0; i < s_count; i++) {
        const char *p = s_req[i][0] && modsDiskPath(s_req[i], disk, 1) ? disk : s_req[i];
        if (!s_req[i][0] || !trackFileOk(p))
            continue;               /* (kept as it is) */
        if (_stricmp(p, s_tracks[i])) {
            logLevel(5, "music: live reload: track %i %s\n", i, p);
            changed++;
        }
        strncpy(s_tracks[i], p, 0x1fe);
    }
    s_kind = -1;                    /* musicPlay builds the graph anew */
    cfgGetInt("Sound", "Snd_Style", &style);
    platMutexUnlock(s_lock);
    musicPlay(2, 1, style);
    return changed;
}

/* @ 0x485fe0 (0x485fa0 each) */
static void clearTracks(void)
{
    int i;
    if (s_off)
        return;
    for (i = 0; i < s_count; i++) {
        s_styles[i] = 0;
        s_tracks[i][0] = 0;
    }
}

/* @ 0x486c00  a random track of the style (-1 either) not played lately; when all of them have played, again */
static int pickTrack(int style)
{
    int start, i, n, tries;
    if (s_count <= 0 || s_count > MUS_MAX)
        return 0;
    if (style == -1)
        style = rand() % 2;
    start = rand() % s_count;
    if (s_count == 1)
        return 0;
    for (tries = 0, i = start;;) {
        if (!s_played[i] && (style == -1 || s_styles[i] == style)) {
            s_played[i] = 1;
            return i;
        }
        if (++i == s_count)
            i = 0;
        if (i != start)
            continue;
        if (style != -1) {                      /* round: this style's tracks may play again */
            for (n = 0, i = 0; i < s_count; i++)
                if (s_styles[i] == style) {
                    s_played[i] = 0;
                    n++;
                }
            i = start;
            if (!n) {
                s_played[0] = 1;
                return 0;
            }
        } else
            memset(s_played, 0, sizeof(s_played));
        if (++tries > 9999) {
            s_played[i] = 1;
            return i;
        }
    }
}

/* @ 0x486350  the menus' next track of the style (-1: the styles in turn) */
static void playStyle(int style)
{
    s_style = style;
    if (style == -1)
        style = (s_lastStyle == -2 ? rand() : s_lastStyle + 1) % 2;
    s_lastStyle = style;
    musOpen(s_tracks[pickTrack(style)], -1, -1, -1, 3);
}

/* @ 0x486140  the map's track (index, -1 or mode 3: a random one of the style), its start and stop (ms) */
static int setMapTrack(int index, int start, int stop, int mode, int style)
{
    if (s_off)
        return 1;
    if (index <= -2 || index >= MUS_MAX)
        return 0;
    if (index == -1 || mode == 3)
        index = pickTrack(style);
    if (index < 0)
        return 0;
    strncpy(s_mapTrack, s_tracks[index], 0x1fe);
    s_pos = s_start = start;
    s_stop = stop;
    s_mapMode = mode;
    return 1;
}

/* @ 0x4861e0 */
static int clearMapTrack(void)
{
    if (s_off)
        return 1;
    s_mapTrack[0] = 0;
    s_stop = s_pos = s_start = 0;
    return musClose();
}

/* @ 0x486230  play a kind of music (1 the map's track, 2 the menus' of a style); run: start it now */
int musicPlay(int kind, int run, int style)
{
    int ok = 1;
    if (s_off)
        return 1;
    platMutexLock(s_lock);
    if (s_kind == kind && kind != 1 && s_style == style) {
        if (run && !s_mute)
            musicResume();
        platMutexUnlock(s_lock);
        return 1;
    }
    cfgSetInt("Sound", "Snd_Style", style);
    if (kind == 1) {
        ok = musOpen(s_mapTrack, s_pos, s_start, s_stop, s_mapMode);
        s_style = -2;
    } else if (kind == 2) {
        if (s_kind == 1)
            savePosition();
        playStyle(style);
        ok = (s_state & MS_READY) != 0;
    }
    s_kind = kind;
    if (run && !s_mute)
        musicResume();
    musicSetVolume(s_volume);
    platMutexUnlock(s_lock);
    return ok;
}

/* @ 0x486480  Use_BkSound and SoundBkVolume (from GSND's settings) */
int musicSettings(void)
{
    int v;
    if (s_off)
        return 1;
    platMutexLock(s_lock);
    if (cfgGetInt("Sound", "Use_BkSound", &v)) {
        s_mute = v == 0;
        if (!s_mute)
            musicResume();
        else
            musicStop();
    }
    if (cfgGetInt("Sound", "SoundBkVolume", &v))
        musicSetVolume((float)v - 100.0f);
    platMutexUnlock(s_lock);
    return 1;
}

/* @ 0x486d70  the end of a track: stop, again or the next */
static unsigned musicThread(void *arg)     /* (rebuild: started through platThreadCreate) */
{
    HANDLE ev = NULL;
    long code;
    LONG_PTR p1, p2;
    LONGLONG zero;
    int style;
    (void)arg;
    IMediaEventEx_GetEventHandle(s_me, (OAEVENT *)&ev);
    while (!s_quit) {
#ifdef RCRE_PLAT_SDL
        (void)ev;
        if (!dsmWaitEvent(s_me, 400))   /* (the player's end of track, musmix.c) */
            continue;
#else
        if (WaitForSingleObject(ev, 400) != WAIT_OBJECT_0)
            continue;
#endif
        platMutexLock(s_lock);
        while (!s_quit && IMediaEventEx_GetEvent(s_me, &code, &p1, &p2, 0) == S_OK) {
            if (code == EC_COMPLETE && !s_mute) {
                switch (s_endMode) {
                case 0:
                    musicStop();
                    break;
                case 1:
                    zero = 0;
                    IMediaSeeking_SetPositions(s_ms, &zero, AM_SEEKING_AbsolutePositioning, NULL,
                                               AM_SEEKING_NoPositioning);
                    break;
                case 3:
                    style = -1;
                    cfgGetInt("Sound", "Snd_Style", &style);
                    if (s_kind == 1)
                        setMapTrack(-1, (int)s_start, (int)s_stop, s_mapMode, style);
                    else
                        playStyle(style);
                    musicPlay(s_kind, 1, style);
                    break;
                }
            }
            IMediaEventEx_FreeEventParams(s_me, code, p1, p2);
        }
        platMutexUnlock(s_lock);
    }
    return 0;
}

/* @ 0x4857d0  '&CMD': TrackMP map "<file>" cycle|stop <n>: a track of the TrackPath folder with its style
 * ("menu": the original calls 0x50ce70 with the path, the "cycle" / "stop" word and the number, but 0x50ce70 is the
 * exe's shared "return 1" stub - the menu kind plays nothing in the shipped game; the same here) */
static int trackCmdProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    char word[0x104], kind[0x20], file[0x104], how[0x20], num[0xa], path[MAX_PATH];
    int res = 0, ok;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (msg != GMP_COMMAND)
        return msg == GMP_CREATE || msg == GMP_DESTROY || msg == GMP_TIMER || msg == GMP_TIMER_CLASS ||
               (msg >= GMP_INIT_APP && msg <= GMP_TERM);
    if (!tioCmdBegin((const char *)param))
        return 1;
    if (!tioCmdToken(word, sizeof(word), 0) || _stricmp(word, "TrackMP")) {
        tioCmdEnd();
        return 1;                               /* not ours */
    }
    if (!tioCmdToken(kind, sizeof(kind), 0) || !tioCmdToken(file, sizeof(file), 1) ||
        !tioCmdToken(how, sizeof(how), 1) || !tioCmdToken(num, sizeof(num), 1)) {
        logErr("Missing parameters");
        tioCmdEnd();
        return 0;
    }
    if (!_stricmp(kind, "menu")) {
        if (_stricmp(how, "stop") && _stricmp(how, "cycle"))
            logWarn("Undefined parameter: %s", how);
        ok = pathMake("Track", file, path) != 0;   /* (then 0x50ce70(path, how, num): "return 1") */
    } else if (!_stricmp(kind, "map")) {
        ok = pathMake("Track", file, path) && addTrack(path, atoi(num)) != -1;
    } else {
        tioCmdEnd();
        logErr("Undefined parameter: %s", kind);
        return 0;
    }
    tioCmdEnd();
    if (!ok)
        logErr("Can't find: %s", file);
    return 0;
}

/* @ 0x485aa0  'GSMP' */
static int gsmpProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0, style = -1, mode, *p = (int *)param;
    char track[0x104];
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        s_lock = platMutexCreate();
        musInit();
        if (!s_off) {
            s_quit = 0;
            s_thread = platThreadCreate(musicThread, NULL);    /* (CreateThread) */
        }
        gmpCreateAddress(GMP_ID_CMD, gmpGetFreeNmb(GMP_ID_CMD), GMPA_CLASS_TICK, trackCmdProc, NULL, 10);
        return 1;
    case GMP_DESTROY:
        if (!s_off) {
            InterlockedExchange(&s_quit, 1);
            /* (rebuild: joined; the original waits 2 s, then terminates it - the loop sees s_quit within 0.4 s) */
            platThreadJoin(s_thread);
            s_thread = NULL;
            clearMapTrack();
            /* (0x50ce70(): the shared "return 1" stub, nothing) */
            clearTracks();
        }
        musTerm();
        platMutexDestroy(s_lock);
        s_lock = NULL;
        return 1;
    case GMP_SYSTEM_STOP:
        if (!s_off)
            musicStop();
        return 1;
    case GMP_SYSTEM_RESUME:
        if (s_off)
            return 1;
        break;
    case GMP_INIT_MAP:                          /* 0x485bef: the map's track */
        s_inMap = 1;
        if (s_off)
            return 1;
        /* SNDTrack is a string variable the sound's settings make with an empty value (0x4835a0: 0x4043e0(0, 0,
         * "SNDTrack", 0x100) = ""), so 0x4047e0 finds it and an empty name (nothing else in the exe writes it but
         * the map's end, 0x485d80) takes the default: a random track of the style, the next one at its end (mode
         * 3). Interim: the rebuild's configuration store has no variable registration, so a missing SNDTrack is
         * read as the empty one (before, the map got no track: "music: (no track) can't be played"). */
        if (!cfgGetStr(NULL, "SNDTrack", track, sizeof(track)))
            track[0] = 0;
        mode = !strcmp(track, "Random") ? 3 : !strcmp(track, "Random1") ? 1 : !strcmp(track, "Random2") ? 0 : -1;
        cfgGetInt("Sound", "Snd_Style", &style);
        platMutexLock(s_lock);
        setMapTrack(-1, -1, -1, mode == -1 ? 3 : mode, style);
        platMutexUnlock(s_lock);
        return 1;
    case GMP_TERM_MAP:
        if (!s_off)
            musicStop();
        s_inMap = 0;
        /* 0x404a30: SNDTrack emptied (the string setter comes with the console's Set) */
        return 1;
    case 0x83:                                  /* {paused, how}: the race paused, or on (how 3 only resumes) */
        if (s_off)
            return 1;
        if (p[0]) {
            platMutexLock(s_lock);
            musPause();
            platMutexUnlock(s_lock);
            return 1;
        }
        if (p[1] != 3) {
            cfgGetInt("Sound", "Snd_Style", &style);
            musicPlay(1, 1, style);
            return 1;
        }
        break;
    case GMP_TIMER:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    default:
        return 0;
    }
    if (!s_mute) {
        platMutexLock(s_lock);
        musicResume();
        platMutexUnlock(s_lock);
    }
    return 1;
}

/* _GM_INIT_SYS_ADDR_SNDMP */
int musicCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('G', 'S', 'M', 'P'), 0, GMPA_CLASS_TICK, gsmpProc, NULL, 0x50) != NULL;
}
