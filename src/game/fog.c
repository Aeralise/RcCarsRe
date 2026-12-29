/* The fog: the address 'FOG$' (handler 0x532630, made at game event 0xb with flags 1, priority 0x14; the functions
 * 0x5327f0 .. 0x532e58). Every level has a slider file Settings\fog_<level>.ini (configuration group 3, section
 * "fog_<level>", 0x5329e0): Start / End (raw), Density x 0.001, ColorR / ColorG / ColorB (0xffRRGGBB). At the map's
 * start (GMP_INIT_MAP, 0x532880) the level model's name picks the section and a fade of 0.5 s begins from the fog
 * that was set last (0x5328e0(0)); every frame (GMP_TIMER, 0x532c10) the faded values go to the renderer
 * (rhwSetFog 0x46f510 -> driver op 0xb 0x4618e0). The driver switches the fog on for the level's environment and
 * the game objects (0x480830 with VIDEO_UseFog and Video/VIDEO_Fog: mode option 0x20000) as EXP table fog
 * (0x461970): f = exp(-density x eye depth), so Start / End are carried but not used.
 *
 * The shipped values (DVD Settings, the same in the Steam pack): Density 6 / 12 / 10 / 20 (beach_1 .. 4), 21 / 14 /
 * 26 / 9 (country_1 .. 4), 23 / 25 (urban_1 / 2), i.e. 0.006 .. 0.026 per metre; colours beach_1 224 251 255,
 * beach_2 / 3 209 227 255, beach_4 238 211 144, country_1 205 173 121, country_2 157 73 0, country_3 183 136 84,
 * country_4 230 152 118, urban_1 66 126 212, urban_2 171 201 243. A level without its section: colour 0xffffffff,
 * density 0 (no fog).
 *
 * Interim: the messages 0x7e (a fog of an object's variables FOG_Start, FOG_End, FOG_EndInt and FOG_Color, read by
 * 0x5328e0(object) through 0x43cae0 / 0x43ca90, density = FOG_EndInt as it is) and the group-0 variables of
 * GMP_INIT_APP (0x5327f0: their defaults 2000, 6000, 0x50, 0x00bd1400 and the interface 0x481b00('FOG$')) are not
 * rebuilt: no code or script of the game sends 0x7e (xref of the handler: only 0x4a26b0; no "FOG_" in the Scripts
 * or databases); 0x7f (back to the level's fog) is.
 * Modern (the mods' Lua rc.fog, src\modern\luafx.c): the values of fogFrame's rhwSetFog may be a script's. */
#include <string.h>
#include <stdio.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "settings.h"
#include "gmload.h"
#include "fog.h"
#include "luafx.h"
#include "weather.h"

typedef struct FOGVAL {             /* colour, start, end, density */
    unsigned color;
    float start, end, density;
} FOGVAL;

static FOGVAL s_cur;                /* 0x165cbe0 .. 0x165cbec what was set last */
static FOGVAL s_level;              /* 0x165ccf0 .. 0x165ccfc the level's */
static FOGVAL s_from;               /* 0x165cd08 .. 0x165cd14 the fade's start */
static FOGVAL s_to;                 /* 0x165cd20 .. 0x165cd2c the fade's end */
static float s_time;                /* 0x165cd00 */
static int s_target;                /* 0x165cd18 the target was read (1) */
static int s_on;                    /* 0x165cd30 a map is loaded */
static char s_name[0x104];          /* 0x165cbf0 the level model's name */

/* @ 0x5329e0  the level's section fog_<name> */
static void fogLoad(void)
{
    char sect[0x100];
    int v;
    float start = 0.0f, end = 0.0f, density = 0.0f, r = 0.0f, g = 0.0f, b = 0.0f;
    _snprintf(sect, sizeof(sect), "fog_%s", s_name);
    sect[sizeof(sect) - 1] = 0;
    if (!setHasSection(sect)) {     /* 0x404b90(3, section) */
        s_level.start = 0.0f;
        s_level.density = 0.0f;
        s_level.end = 1.0f;
        s_level.color = 0xffffffffu;
        s_to = s_level;
        logLevel(5, "FOG$: no section %s: no fog\n", sect);
        return;
    }
    if (setGetInt(sect, "Start", &v))
        start = (float)v;
    if (setGetInt(sect, "End", &v))
        end = (float)v;
    if (setGetInt(sect, "Density", &v))
        density = (float)v;
    if (setGetInt(sect, "ColorR", &v))
        r = (float)v;
    if (setGetInt(sect, "ColorG", &v))
        g = (float)v;
    b = g;                          /* (0x532b7e: without ColorB the green value is taken) */
    if (setGetInt(sect, "ColorB", &v))
        b = (float)v;
    s_level.density = density * 0.001f;
    s_level.start = start;
    s_level.end = end;
    s_level.color = (((unsigned)(int)r | 0xffffff00u) << 8 | ((unsigned)(int)g & 0xff)) << 8 | ((unsigned)(int)b & 0xff);
    s_to = s_level;
    logLevel(5, "FOG$: %s: colour %08x density %.3f (start %.0f end %.0f)\n", sect, s_level.color,
             (double)s_level.density, (double)s_level.start, (double)s_level.end);
}

/* @ 0x5328e0  a fade from what was set last to the level's fog (obj NULL; an object's variables: not rebuilt) */
static void fogFadeTo(void)
{
    s_from = s_cur;
    s_time = 0.0f;
    s_to = s_level;
    s_target = 1;
}

static float fade(float from, float to)
{
    float d = (to - from) * s_time;
    return d + d + from;
}

/* @ 0x532c10  every frame: the faded values (over 0.5 s; the colour's alpha 0 meanwhile) to the renderer */
static void fogFrame(void)
{
    s_time += g_gmp.dt;
    if (!(s_time <= 0.5f)) {
        s_cur = s_to;
    } else {
        int c;
        unsigned rgb = 0;
        s_cur.start = fade(s_from.start, s_to.start);
        s_cur.end = fade(s_from.end, s_to.end);
        s_cur.density = fade(s_from.density, s_to.density);
        for (c = 16; c >= 0; c -= 8) {
            double f = (double)(s_from.color >> c & 0xff), t = (double)(s_to.color >> c & 0xff);
            double d = (t - f) * (double)s_time;
            rgb |= ((unsigned)(int)(d + d + f) & 0xff) << c;   /* __ftol */
        }
        s_cur.color = rgb;
    }
    {   /* (modern Lua rc.fog: the values handed over may be a script's; s_cur, the next fade's start, stays) */
        FOGVAL v = s_cur;
        luaFxFog(&v.color, &v.start, &v.end, &v.density);
        weatherFog(&v.color, &v.density);   /* (modern Weather: greyer, thicker in rain and storm) */
        rhwSetFog(v.color, v.start, v.end, v.density);
    }
}

/* @ 0x532630 'FOG$' */
static int fogProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_TIMER_CLASS:
        return 1;
    case GMP_INIT_APP:              /* 0x5327f0: the FOG_* variables (not rebuilt, see the header) */
        s_on = 0;
        return 1;
    case GMP_TERM_APP:
        s_on = 0;
        return 1;
    case GMP_INIT_MAP: {            /* 0x532880 */
        const GMMAP *map = (const GMMAP *)param;
        s_on = 1;
        s_name[0] = 0;
        if (map && map->model)      /* (the original reads map + 0x148 without a test) */
            lstrcpynA(s_name, map->model->name, sizeof(s_name));
        fogLoad();
        fogFadeTo();
        return 1;
    }
    case GMP_TERM_MAP:              /* 0x5328d0 */
        s_on = 0;
        s_name[0] = 0;
        return 1;
    }
    if (!self)
        return 0;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    case GMP_TIMER:
        if (s_on && rhwIsActive())
            fogFrame();
        return 1;
    case 0x7f:
        fogFadeTo();
        return 1;
    }
    return 0;
}

/* game event 0xb (0x4a2a17): 'FOG$' (flags 1, priority 0x14) */
int fogCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('F', 'O', 'G', '$'), 0, GMPA_CLASS_TICK, fogProc, NULL, 0x14) != NULL;
}
