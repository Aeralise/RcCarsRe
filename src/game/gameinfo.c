/* Names and texts of the tracks and the cars, and the number formats of the menus: track texts (0x4a8b10), track
 * shot names (0x4a8fb0), car texts (0x49fa40), times (0x49ec00 - 0x49ecf0) and money (0x4a9a00 / 0x4a9a40). */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gameinfo.h"
#include "modtracks.h"

static void copyOut(char *out, const char *s, int size)
{
    if (out)
        lstrcpynA(out, s, size);
}

/* @ 0x4a8b10  the texts of track 0 .. 9: name (game strings 40000 + i), short name (0x9c72 + i), and three
 * descriptions (0x9c54 / 0x9c5e / 0x9c68 + i); NULL outputs are skipped */
int trackInfo(int track, char *name, char *shortName, char *text1, char *text2, char *text3)
{
    char tmp[0x100];
    if (track > 9)                  /* (modern: a mod's added track, src\modern\modtracks.c) */
        return modTrackInfo(track, name, shortName, text1, text2, text3);
    if (track < 0 || track > 9)
        return 0;
    crsGetString(NULL, 0x9c72 + track, shortName ? shortName : tmp, 0x20);
    crsGetString(NULL, 40000 + track, name ? name : tmp, 0x20);
    crsGetString(NULL, 0x9c54 + track, text1 ? text1 : tmp, 0x100);
    crsGetString(NULL, 0x9c5e + track, text2 ? text2 : tmp, 0x100);
    crsGetString(NULL, 0x9c68 + track, text3 ? text3 : tmp, 0x100);
    return 1;
}

/* @ 0x4a8fb0  the name of a track's shot picture (shot -1: "<name>_L", else "<name>_<shot>", shots 0 .. 4); the
 * number of shots, 5 */
int trackShotName(int track, int shot, char *out)
{
    static const char *const names[10] = {"shot_Beach1", "shot_Country3", "shot_Beach3", "shot_Urban2",
                                          "shot_Country2", "shot_Beach2", "shot_Urban1", "shot_Country1",
                                          "shot_Country4", "shot_Beach4"};
    if (track > 9)                  /* (modern: a mod's added track) */
        return modTrackShotName(track, shot, out);
    if (track < 0 || track > 9)
        return 0;
    if (out) {
        if (shot == -1) {
            sprintf(out, "%s_L", names[track]);
            return 5;
        }
        if (shot < 0 || shot > 4)
            return 0;
        sprintf(out, "%s_%i", names[track], shot);
    }
    return 5;
}

/* @ 0x49fa40  the texts of car 0 .. 2: name (0x9ca4 + 4i), class (0x9ca5 + 4i), the database name ("Car1" ..),
 * and two descriptions (0x9ca6 / 0x9ca7 + 4i) */
int carInfo(int car, char *name, char *className, char *dbName, char *text1, char *text2)
{
    char tmp[0x100];
    if (car < 0 || car > 2)
        return 0;
    copyOut(dbName, car == 0 ? "Car1" : car == 1 ? "Car2" : "Car3", 0x100);
    crsGetString(NULL, 0x9ca4 + car * 4, name ? name : tmp, 0x20);
    crsGetString(NULL, 0x9ca5 + car * 4, className ? className : tmp, 0x20);
    crsGetString(NULL, 0x9ca6 + car * 4, text1 ? text1 : tmp, 0x100);
    crsGetString(NULL, 0x9ca7 + car * 4, text2 ? text2 : tmp, 0x100);
    return 1;
}

/* the car upgrades (booster, engine "resonator", tires) of car 0 .. 2 at level 0 .. 3: the picture's name
 * ("upgr_<kind><level>_<car>", car from 1), the name, the short name and the description; level 0 is the default part
 * (one string for both names, no description). Level n of car c: names at base + 2 k and base + 2 k + 1 with
 * k = 3 c + n - 1, the short names in rows of three from the last car's down */
static int upgradeInfo(const char *kind, unsigned defName, unsigned base, unsigned shortBase, int car, int level,
                       char *tex, char *name, char *shortName, char *text)
{
    char tmp[0x100];
    int k;
    if (car < 0 || car > 2 || level < 0 || level > 3)
        return 0;
    sprintf(tex ? tex : tmp, "upgr_%s%i_%i", kind, level, car + 1);    /* "upgr_boost%i_%i" 0x56b774 .. */
    if (!level) {
        strcpy(name ? name : tmp, crsConvertPtr(defName));
        strcpy(shortName ? shortName : tmp, crsConvertPtr(defName));
        if (text)
            text[0] = 0;
        return 1;
    }
    k = car * 3 + level - 1;
    crsGetString(NULL, base + 2 * k, name ? name : tmp, 0x20);
    crsGetString(NULL, shortBase + (2 - k / 3) * 3 + k % 3, shortName ? shortName : tmp, 0x20);
    crsGetString(NULL, base + 2 * k + 1, text ? text : tmp, 0x100);
    return 1;
}

/* @ 0x49fe70 */
int boosterInfo(int car, int level, char *tex, char *name, char *shortName, char *text)
{
    return upgradeInfo("boost", 0xa348, 0x9cb0, 0x9d0e, car, level, tex, name, shortName, text);
}

/* @ 0x4a02e0 */
int engineInfo(int car, int level, char *tex, char *name, char *shortName, char *text)
{
    return upgradeInfo("reson", 0xa349, 0x9ccc, 0x9d05, car, level, tex, name, shortName, text);
}

/* @ 0x4a06d0 */
int tiresInfo(int car, int level, char *tex, char *name, char *shortName, char *text)
{
    return upgradeInfo("tires", 0xa34a, 0x9cea, 0x9cfc, car, level, tex, name, shortName, text);
}

/* @ 0x49ec00  seconds to hours, minutes, seconds and hundredths */
int timeSplit(float seconds, TIMEPARTS *t)
{
    int s;
    if (!t || !(seconds >= 0.0f))
        return 0;
    memset(t, 0, sizeof(*t));
    t->hours = (unsigned short)(int)(seconds * 0.000277778f);
    t->minutes = (unsigned short)(int)(seconds * 0.0166667f - (float)(t->hours * 60));
    s = (int)seconds;
    t->seconds = (unsigned short)(s % 60);
    t->hundredths = (unsigned short)((int)(seconds * 100.0f) % 100);
    return 1;
}

/* @ 0x49ecf0  formats: 0 "h:mm", 1 "h:mm AM/PM", 2 "h:mm:ss", 3 "m:ss.hh" (minutes in total), 4 "m:ss" */
char *timeFormatParts(const TIMEPARTS *t, char *out, int format)
{
    if (!out)
        return NULL;
    switch (format) {
    case 0:
        sprintf(out, "%i:%02i", t->hours, t->minutes);
        break;
    case 1:
        if (t->hours % 24 < 13)
            sprintf(out, "%i:%02i AM", t->hours, t->minutes);
        else
            sprintf(out, "%i:%02i PM", t->hours - 12, t->minutes);
        break;
    case 2:
        sprintf(out, "%i:%02i:%02i", t->hours, t->minutes, t->seconds);
        break;
    case 3:
        sprintf(out, "%i:%02i.%02i", t->minutes + t->hours * 60, t->seconds, t->hundredths);
        break;
    case 4:
        sprintf(out, "%i:%02i", t->minutes + t->hours * 60, t->seconds);
        break;
    default:
        *out = 0;
    }
    return out;
}

/* @ 0x49eca0 */
char *timeFormat(float seconds, char *out, int format)
{
    TIMEPARTS t;
    if (!out)
        return NULL;
    if (!timeSplit(seconds, &t)) {
        *out = 0;
        return out;
    }
    return timeFormatParts(&t, out, format);
}

/* @ 0x4a9a40  money: the currency sign ("$", or 0x88 the font's euro), groups of `group` digits separated by
 * spaces, `decimals` fraction digits */
int moneyFormat(float value, int currency, int group, int decimals, char *out, int size)
{
    static char text[0x100], tmp[0x100];
    char frac[16], pad[16];
    int unit = 1, n, d, p, rem, q, k;
    if (!out || size < 1 || group < 0 || group > 15 || decimals < 0 || decimals > 15)
        return 0;
    if (currency != 0 && currency != 1)
        return 0;
    strcpy(text, currency == 0 ? "$" : "\x88");
    for (k = 0; k < group; k++)
        unit *= 10;
    n = (int)value;
    if (value < 0.0f) {
        sprintf(tmp, "%s-", text);
        strcpy(text, tmp);
    }
    d = unit;
    p = unit * unit;
    while (p <= n) {
        d = p;
        p = d * unit;
    }
    if (n / d == 0) {
        sprintf(tmp, "%s%i", text, n);
        strcpy(text, tmp);
    } else {
        rem = n % d;
        sprintf(tmp, "%s%i", text, n / d);
        strcpy(text, tmp);
        while ((d /= unit) > 0) {
            pad[0] = 0;
            q = rem / d;
            rem %= d;
            for (k = unit / 10; q < k && k > 1; k /= 10)
                strcat(pad, "0");
            sprintf(tmp, "%s %s%i", text, pad, q);
            strcpy(text, tmp);
        }
    }
    if (decimals) {
        sprintf(frac, "%0.*f", decimals, (double)(value - (float)n));
        sprintf(tmp, "%s%s", text, frac + 1);
        strcpy(text, tmp);
    }
    strncpy(out, text, (size_t)size - 1);
    out[size - 1] = 0;
    return 1;
}

/* @ 0x4a9a00  the player's money in the configured currency (config `Currency`), groups of three */
int moneyText(float value, char *out, int size)
{
    int currency = 0;
    cfgGetInt(NULL, "Currency", &currency);
    return moneyFormat(value, currency, 3, 0, out, size);
}
