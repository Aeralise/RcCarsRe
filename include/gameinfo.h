/* Track and car texts, times and money of the menus (src\game\gameinfo.c). */
#ifndef GAMEINFO_H
#define GAMEINFO_H

typedef struct TIMEPARTS {
    unsigned short hours, minutes, seconds, hundredths;
} TIMEPARTS;

int trackInfo(int track, char *name, char *shortName, char *text1, char *text2, char *text3);  /* 0x4a8b10 */
int trackShotName(int track, int shot, char *out);                                             /* 0x4a8fb0 */
int carInfo(int car, char *name, char *className, char *dbName, char *text1, char *text2);     /* 0x49fa40 */
int boosterInfo(int car, int level, char *tex, char *name, char *shortName, char *text);         /* 0x49fe70 */
int engineInfo(int car, int level, char *tex, char *name, char *shortName, char *text);          /* 0x4a02e0 */
int tiresInfo(int car, int level, char *tex, char *name, char *shortName, char *text);           /* 0x4a06d0 */
int timeSplit(float seconds, TIMEPARTS *t);                                                    /* 0x49ec00 */
char *timeFormatParts(const TIMEPARTS *t, char *out, int format);                              /* 0x49ecf0 */
char *timeFormat(float seconds, char *out, int format);                                        /* 0x49eca0 */
int moneyFormat(float value, int currency, int group, int decimals, char *out, int size);      /* 0x4a9a40 */
int moneyText(float value, char *out, int size);                                               /* 0x4a9a00 */

#endif
