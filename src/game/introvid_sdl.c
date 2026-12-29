/* The intro video in the SDL3 / Linux builds (new code, not in the original; 2026-11-17; _re\research\reimpl\linux.md
 * 10): Tracks\Intro.dat is an MPEG-1 program stream (pack headers with the MPEG-1 marker, a sequence header of
 * 640 x 480 at 25 fps, video stream 0xe0, MPEG audio stream 0xc0), which pl_mpeg (third_party\pl_mpeg, MIT) decodes:
 * the video into the window's own surface (SDL_GetWindowSurface: the renderer does not exist yet at
 * _GM_INIT_AFTER_SHOW), stretched over the client area as DirectShow's video window was, or with its aspect kept and
 * centred when the window is borderless (intro.c videoPlace); the MP2 audio into an SDL audio stream at the
 * SoundBkVolume level (videoOpen's volume rule). The play follows the wall clock (plm_decode with the time since the
 * last tick); intro.c calls vsdlTick from its state 3 every frame. The window surface is destroyed at the end, so the
 * Vulkan renderer gets the window. The full-screen video mode (VIDEO_RunInWindow 0) plays in the window as it is.
 * Test aid (rebuild only, default off): RCCARSRE_INTRODUMP=<folder>[,<every n-th frame>] writes the decoded frames as
 * BMP (frame_NNNN.bmp, the video's own frame numbers). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#ifdef _MSC_VER
#pragma warning(push, 0)             /* (third-party code: its conversions are its own) */
#endif
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "gm.h"
#include "plat.h"
#include "modern.h"
#include "introvid.h"

static plm_t *s_plm;
static unsigned char *s_file;
static SDL_Surface *s_frame;        /* the last decoded picture (BGRA) */
static SDL_AudioStream *s_audio;
static int64_t s_last;
static double s_stop;               /* seconds, < 0: to the end */
static int s_done, s_playing, s_frameNo, s_newFrame;
static char s_dumpDir[MAX_PATH];
static int s_dumpEvery = 25;

static void dumpFrame(const SDL_Surface *s, int no)
{
    char path[MAX_PATH + 32];
    unsigned char h[54];
    FILE *f;
    int y, w = s->w, hh = s->h, rowBytes = w * 4;
    unsigned size = (unsigned)(54 + rowBytes * hh);
    snprintf(path, sizeof(path), "%s\\frame_%04d.bmp", s_dumpDir, no);
    if (!(f = platFopen(path, "wb")))
        return;
    memset(h, 0, sizeof(h));
    h[0] = 'B', h[1] = 'M';
    memcpy(h + 2, &size, 4);
    h[10] = 54, h[14] = 40;
    memcpy(h + 18, &w, 4);
    memcpy(h + 22, &hh, 4);
    h[26] = 1, h[28] = 32;
    fwrite(h, 1, 54, f);
    for (y = hh - 1; y >= 0; y--)   /* (bottom-up) */
        fwrite((const unsigned char *)s->pixels + (size_t)y * s->pitch, 1, (size_t)rowBytes, f);
    fclose(f);
}

static void onVideo(plm_t *plm, plm_frame_t *frame, void *user)
{
    (void)plm, (void)user;
    if (!s_frame || s_frame->w != (int)frame->width || s_frame->h != (int)frame->height) {
        SDL_DestroySurface(s_frame);
        s_frame = SDL_CreateSurface((int)frame->width, (int)frame->height, SDL_PIXELFORMAT_ARGB8888);
        if (!s_frame)
            return;
    }
    plm_frame_to_bgra(frame, (uint8_t *)s_frame->pixels, s_frame->pitch);    /* (B G R A bytes = ARGB8888 LE) */
    s_frameNo++;
    s_newFrame = 1;
    if (s_dumpDir[0] && (s_frameNo - 1) % s_dumpEvery == 0)
        dumpFrame(s_frame, s_frameNo - 1);
}

static void onAudio(plm_t *plm, plm_samples_t *samples, void *user)
{
    (void)plm, (void)user;
    if (s_audio)
        SDL_PutAudioStreamData(s_audio, samples->interleaved, (int)(samples->count * 2 * sizeof(float)));
}

int vsdlInit(void)
{
    char v[MAX_PATH + 16], *c;
    s_done = 0;
    if (platGetEnv("RCCARSRE_INTRODUMP", v, sizeof(v)) && v[0]) {
        if ((c = strchr(v, ',')) != NULL) {
            *c = 0;
            s_dumpEvery = atoi(c + 1) > 0 ? atoi(c + 1) : 25;
        }
        lstrcpynA(s_dumpDir, v, sizeof(s_dumpDir));
        logMsg("RCCARSRE_INTRODUMP: every %i. frame into %s", s_dumpEvery, s_dumpDir);
    }
    return 1;
}

int vsdlOpen(const char *path, int volCentiDb)
{
    FILE *f;
    long n;
    vsdlTerm();
    if (!(f = platFopen(path, "rb")))
        return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    s_file = n > 0 ? (unsigned char *)malloc((size_t)n) : NULL;
    if (!s_file || fread(s_file, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(s_file);
        s_file = NULL;
        return 0;
    }
    fclose(f);
    s_plm = plm_create_with_memory(s_file, (size_t)n, 0);
    if (!s_plm || !plm_probe(s_plm, 5000 * 1024) || !plm_get_num_video_streams(s_plm)) {
        logMsg("Intro: %s is not an MPEG-1 stream pl_mpeg reads", path);
        vsdlTerm();
        return 0;
    }
    plm_set_video_decode_callback(s_plm, onVideo, NULL);
    plm_set_audio_decode_callback(s_plm, onAudio, NULL);
    plm_set_loop(s_plm, 0);
    if (plm_get_num_audio_streams(s_plm) > 0) {
        SDL_AudioSpec spec;
        spec.format = SDL_AUDIO_F32;
        spec.channels = 2;
        spec.freq = plm_get_samplerate(s_plm);
        if ((SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO)) &&
            (s_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL)) != NULL) {
            SDL_SetAudioStreamGain(s_audio, volCentiDb <= -10000 ? 0.0f : SDL_powf(10.0f, volCentiDb / 2000.0f));
            plm_set_audio_enabled(s_plm, 1);
            plm_set_audio_lead_time(s_plm, 0.1);     /* (the audio decoded 0.1 s ahead of the clock) */
        } else
            plm_set_audio_enabled(s_plm, 0);
    } else
        plm_set_audio_enabled(s_plm, 0);
    logMsg("Intro (pl_mpeg): %s: %ix%i, %.2f fps, %.1f s, audio %s %i Hz", path, plm_get_width(s_plm),
           plm_get_height(s_plm), plm_get_framerate(s_plm), plm_get_duration(s_plm), s_audio ? "on" : "off",
           plm_get_samplerate(s_plm));
    return 1;
}

int vsdlPlayPart(double start, double stop)
{
    if (!s_plm)
        return 0;
    if (start > 0.0 && !plm_seek(s_plm, start, 0))
        return 0;
    s_stop = stop;
    s_done = 0;
    s_playing = 1;
    s_last = platCounter();
    if (s_audio)
        SDL_ResumeAudioStreamDevice(s_audio);
    return 1;
}

/* (2026-11-17, after the first Steam Deck run: the intro stayed black there, sound on) The window surface path is a
 * software framebuffer; on Wayland / gamescope SDL has no native one and builds it on a renderer of its own choice,
 * which a window made for Vulkan (SDL_WINDOW_VULKAN, plat_sdl.c) did not show. On Linux the picture now goes through
 * an SDL_Renderer of a Vulkan-capable kind ("vulkan", else "gpu" = SDL_GPU on Vulkan): both draw on the window's own
 * Vulkan surface, which works on X11, Wayland and gamescope alike; it is destroyed with the video (vsdlTerm), before
 * the game's Vulkan renderer makes its surface. Windows keeps the window surface (it showed the video there).
 * RCCARSRE_INTROPATH=renderer / surface (a test aid) picks the path in every SDL build. The path used is logged. */
static SDL_Renderer *s_ren;
static SDL_Texture *s_tex;
static int s_renTried;

static int useRenderer(void)
{
    char v[32];
    if (platGetEnv("RCCARSRE_INTROPATH", v, sizeof(v)) && v[0])
        return !_stricmp(v, "renderer");
#ifdef _WIN32
    return 0;
#else
    return 1;
#endif
}

/* the renderer path: 1 when the picture was shown, 0 to fall back to the window surface */
static int presentRenderer(SDL_Window *w)
{
    static const char *const kinds[] = {"vulkan", "gpu"};
    SDL_FRect dst;
    int ow = 0, oh = 0, i;
    if (!s_renTried) {
        s_renTried = 1;
        if (!useRenderer()) {
            logMsg("Intro (pl_mpeg): the picture through the window surface (SDL_UpdateWindowSurface)");
            return 0;
        }
        for (i = 0; i < 2 && !s_ren; i++)
            if (!(s_ren = SDL_CreateRenderer(w, kinds[i])))
                logMsg("Intro (pl_mpeg): no SDL renderer '%s': %s", kinds[i], SDL_GetError());
        if (!s_ren) {
            logMsg("Intro (pl_mpeg): the picture through the window surface (no renderer)");
            return 0;
        }
        logMsg("Intro (pl_mpeg): the picture through the SDL renderer '%s'", SDL_GetRendererName(s_ren));
    }
    if (!s_ren)
        return 0;
    if (!s_tex || s_tex->w != s_frame->w || s_tex->h != s_frame->h) {
        SDL_DestroyTexture(s_tex);
        s_tex = SDL_CreateTexture(s_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, s_frame->w,
                                  s_frame->h);
        if (!s_tex) {
            logMsg("Intro (pl_mpeg): no renderer texture: %s", SDL_GetError());
            return 1;               /* (nothing shown, but the window surface would not work beside the renderer) */
        }
        SDL_SetTextureScaleMode(s_tex, SDL_SCALEMODE_LINEAR);
    }
    SDL_UpdateTexture(s_tex, NULL, s_frame->pixels, s_frame->pitch);
    SDL_GetCurrentRenderOutputSize(s_ren, &ow, &oh);
    dst.x = dst.y = 0.0f, dst.w = (float)ow, dst.h = (float)oh;
    if (modernBorderless()) {
        RECT a, f;
        a.left = a.top = 0, a.right = ow, a.bottom = oh;
        modernFitAspect(&a, s_frame->w, s_frame->h, &f);
        dst.x = (float)f.left, dst.y = (float)f.top, dst.w = (float)(f.right - f.left), dst.h = (float)(f.bottom - f.top);
    }
    SDL_SetRenderDrawColor(s_ren, 0, 0, 0, 255);
    SDL_RenderClear(s_ren);
    SDL_RenderTexture(s_ren, s_tex, NULL, &dst);
    SDL_RenderPresent(s_ren);
    return 1;
}

/* the picture into the window: stretched over the client area, or with its aspect kept (borderless) */
static void present(void)
{
    SDL_Window *w = (SDL_Window *)platSdlWindow();
    SDL_Surface *ws;
    SDL_Rect r;
    if (w && s_frame && presentRenderer(w))
        return;
    if (!w || !s_frame || !(ws = SDL_GetWindowSurface(w))) {
        static int logged;
        if (w && s_frame && !logged++)
            logMsg("Intro (pl_mpeg): no window surface for the picture (%s)", SDL_GetError());
        return;
    }
    r.x = r.y = 0, r.w = ws->w, r.h = ws->h;
    if (modernBorderless()) {
        RECT a, f;
        a.left = a.top = 0, a.right = ws->w, a.bottom = ws->h;
        modernFitAspect(&a, s_frame->w, s_frame->h, &f);
        SDL_FillSurfaceRect(ws, NULL, 0);
        r.x = f.left, r.y = f.top, r.w = f.right - f.left, r.h = f.bottom - f.top;
    }
    SDL_BlitSurfaceScaled(s_frame, NULL, ws, &r, SDL_SCALEMODE_LINEAR);
    SDL_UpdateWindowSurface(w);
}

/* intro.c state 3, every frame: the stream decoded up to now, the newest picture shown; 1 when the part is over */
int vsdlTick(void)
{
    int64_t now = platCounter();
    double dt = (double)(now - s_last) / (double)platCounterFreq();
    s_last = now;
    if (!s_plm || s_done)
        return 1;
    if (dt > 0.1)
        dt = 0.1;                   /* (a stall: the video goes on from where it was, as a paused graph) */
    plm_decode(s_plm, dt);
    if (s_newFrame) {
        s_newFrame = 0;
        present();
    }
    if (plm_has_ended(s_plm) || (s_stop >= 0.0 && plm_get_time(s_plm) >= s_stop)) {
        s_done = 1;
        logMsg("Intro (pl_mpeg): the part ended at %.2f s, %i frames", plm_get_time(s_plm), s_frameNo);
    }
    if (!s_done)
        platSleep(1);               /* (the original's 10 fps timer is not in charge while the video plays) */
    return s_done;
}

void vsdlSkip(void)
{
    s_done = 1;
}

int vsdlDone(void)
{
    return s_done;
}

void vsdlTerm(void)
{
    SDL_Window *w = (SDL_Window *)platSdlWindow();
    if (s_audio) {
        SDL_DestroyAudioStream(s_audio);
        s_audio = NULL;
    }
    if (s_plm) {
        plm_destroy(s_plm);
        s_plm = NULL;
    }
    free(s_file);
    s_file = NULL;
    SDL_DestroySurface(s_frame);
    s_frame = NULL;
    if (s_tex) {
        SDL_DestroyTexture(s_tex);
        s_tex = NULL;
    }
    if (s_ren) {                    /* (its Vulkan surface goes before the game's renderer makes its own) */
        SDL_DestroyRenderer(s_ren);
        s_ren = NULL;
    }
    s_renTried = 0;
    if (w && SDL_WindowHasSurface(w))
        SDL_DestroyWindowSurface(w);    /* (the window to the Vulkan renderer) */
    s_playing = 0;
}
