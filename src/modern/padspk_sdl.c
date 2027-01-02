/* [Controls] PadSpeaker / PadHaptics in the SDL3 / Linux build (new code, not in the original; 2026-11-17; it replaces
 * src\modern\padspk.c there, build_game_sdl.bat): not available. The Windows build reaches a Sony pad's speaker and
 * voice coils through its WASAPI endpoint (USB) and raw HID reports (Bluetooth haptics); SDL_Gamepad gives neither
 * the pad's audio endpoint nor raw reports, so these do nothing (the game's own sounds are unchanged; logged once). */
#include <windows.h>
#include "gm.h"
#include "gamepad.h"

static void noteOnce(void)
{
    static int noted;
    if (!noted) {
        noted = 1;
        logMsg("PAD: PadSpeaker / PadHaptics are not available in the SDL build");
    }
}

void padSpeakerShot(struct SNDCHAN *bullet, int first, const float *point, struct COLLOBJ *hitCar,
                    const struct R3DINST *shooter)
{
    (void)bullet, (void)first, (void)point, (void)hitCar, (void)shooter;
}

int padSpeakerPlay(int player, const char *key, const unsigned char *wave, unsigned size, float gain)
{
    (void)player, (void)key, (void)wave, (void)size, (void)gain;
    noteOnce();
    return 0;
}

int padSpeakerPlayGame(int player, const char *name, float gain)
{
    (void)player, (void)name, (void)gain;
    noteOnce();
    return 0;
}

void padSpeakerNote(const struct CARPHYS *c, int kind, float kmh)
{
    (void)c, (void)kind, (void)kmh;
}

void padHitSound(const struct CARPHYS *c, struct SNDCHAN *ch, int index, int kind, float kmh, int ms)
{
    (void)c, (void)ch, (void)index, (void)kind, (void)kmh, (void)ms;
}

void padHitCarSound(const struct CARPHYS *c, struct SNDCHAN *ch, int index, int group)
{
    (void)c, (void)ch, (void)index, (void)group;
}

void padSpeakerHit(int player, struct SNDCHAN *ch, int index, float k, float dB, float pitch, float gain, float cutHz)
{
    (void)player, (void)ch, (void)index, (void)k, (void)dB, (void)pitch, (void)gain, (void)cutHz;
}

void padSpeakerFrame(void)
{
}

int padHapticsPlay(int player, const char *key, const unsigned char *wave, unsigned size, float gain)
{
    (void)player, (void)key, (void)wave, (void)size, (void)gain;
    noteOnce();
    return 0;
}

int padHapticsPlayGame(int player, const char *name, float gain)
{
    (void)player, (void)name, (void)gain;
    noteOnce();
    return 0;
}

void padHapticsSilence(void)
{
}

/* (the car's haptics: padHapticsLive 0, so gamepad.c takes the motors for everything) */
void padHapticsAwake(int player, int menu, float seconds)
{
    (void)player, (void)menu, (void)seconds;
}

void padHapticsCar(int player, const struct PFXCAR *c)
{
    (void)player, (void)c;
}

int padHapticsEvent(int player, int ev, float strength, float side, float front, float seconds)
{
    (void)player, (void)ev, (void)strength, (void)side, (void)front, (void)seconds;
    return 0;
}

int padHapticsLive(int player)
{
    (void)player;
    return 0;
}

void padSpeakerTerm(void)
{
}
