/* Engine core of the rebuilt RCCARS.exe: window, main loop, startup sequence, game events, logging,
 * configuration and language tables. Builds as a 64-bit exe; the parts of CRSGame20.dll the game uses are rebuilt
 * in src\crsdll.
 * Pieces marked "interim" stand in for engine subsystems that are not reconstructed yet (gmp message
 * system, tio/crss configuration store, scripts); their behaviour matches what the startup needs. */
#ifndef GM_H
#define GM_H

#include <stdio.h>
#include <windows.h>

/* globals of the original (addresses in RCCARS.exe) */
extern HINSTANCE g_hInstance;       /* 0x57dd48 */
extern HWND g_hWnd;                 /* 0x58460c main window */
extern HWND g_splashWnd;            /* 0x148fc44 startup dialog of CRSGame20.dll */
extern int g_devMode;               /* 0x147d544 -dev */
extern unsigned g_gameFlags;        /* 0x149a710: 0x20 map running, 0x100 video active (the intro) and the
                                     * Championship screen (0x4be37f: 0x4e8610 ignores IsOpened), 0x200 demo race */
extern volatile unsigned g_fps;     /* 0x148fe10 frame timer rate, 0 = free running */
extern volatile int g_quit;         /* 0x148fc70 leave the main loop */
extern int g_appIcon;               /* 0x148fc60 icon resource id */
extern int g_logLevel;              /* 0x57dcc8 */
extern char g_sysDir[MAX_PATH];     /* 0x584e4c base directory, ends with '\' */
extern char g_appName[64];          /* 0x55e044 "CREAT Studio", replaced by game event 1 */

/* gmwin.c */
int gmCheckInstance(void);                                  /* 0x48b9c0 */
int gmCreateWnd(void);                                      /* 0x48ba40 */
void gmTermWnd(void);                                       /* 0x48bb90 */
void gmMainLoop(void);                                      /* 0x48bc10 */
void gmQuit(void);                                          /* 0x48bda0 */
LRESULT CALLBACK gmWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);  /* 0x48c0c0 */


/* gmwin.c: frame */
void gmFrameTick(void);                                     /* 0x48bdc0 */

/* gmrender.c: the renderer start */
int gmInitRender(void);                                     /* game event 9 */
void gmTermRender(void);                                    /* game event 0x17 */
int gmHwDriver(int ask);                                    /* 0x48f4e0 */
int gmHardware(int resume);                                 /* 0x48f130 */
void gmStopHardware(void);                                  /* 0x48f310 */
int gmHwBusy(void);                                         /* 0x48f120 */
int gmCreateGrnd(void);                                     /* _GM_INIT_SYS_ADDR_RENDER */
int gmRendSys(void);                                        /* 0x48f350 */
void gmTermRendSys(void);                                   /* 0x48f4a0 */

/* gmdb.c: the database */
int gmInitDatabase(void);                                   /* 0x48e120 */
void gmTermDatabase(void);                                  /* 0x48e250 */
int gmInitDbTextures(void);                                 /* _GM_INIT_DBTEX, 0x48e430 */

/* gmunload.c */
int gmUnload(int mode);                                     /* 0x48c5e0 'GUNL': 4 = quit */

/* gminit.c */
void gmFailInit(int step, int code, int quit);              /* 0x48a230 */

/* gmevent.c (game side) */
int gmSendEvent(int ev);                                    /* 0x4a26b0 */

/* log.c: the five log channels of 0x401130 - 0x401270 */
void logOpen(void);                                         /* 0x488eb0 */
void logClose(void);
void logSetBuffered(void);          /* rebuild only (developer mode): the file buffered, see logFlush */
void logFlush(void);                /* rebuild only: the buffered lines written out */
void __cdecl logMsg(const char *fmt, ...);                  /* 0x401130 */
void __cdecl logTrace(const char *fmt, ...);                /* 0x401180 */
void __cdecl logWarn(const char *fmt, ...);                 /* 0x4011d0 */
void __cdecl logErr(const char *fmt, ...);                  /* 0x401220 */
void __cdecl logLevel(unsigned level, const char *fmt, ...);/* 0x401270 */

/* cfg.c (interim configuration store) */
int cfgLoadCrs(const char *path);                           /* 0x488b80 (RCCars.crs) */
int cfgLoadGm(const char *path);                            /* 0x4885b0 (config.gm) */
extern int g_cfgDebugLevel;                                 /* 0x147d598 Config.gm has DebugLevel > 0 */
int cfgGetInt(const char *section, const char *name, int *out);            /* 0x404770 */
int cfgGetStr(const char *section, const char *name, char *out, int size); /* 0x4047e0 */
int cfgSetInt(const char *section, const char *name, int value);           /* 0x4049d0 */
int cfgSetStr(const char *section, const char *name, const char *value);   /* 0x404a30 */
int cfgSetBin(const char *section, const char *name, const void *data, int size);
int cfgSaveCrs(void);                                       /* 0x488d60 -> 0x403f40 (into Saves\RCCars.crs) */
int cfgGetBin(const char *section, const char *name, void *out, int *size); /* 0x404890 */
int gmRunScript(const char *name);                          /* 0x488ab0 its lines to the '&CMD' addresses */
int pathScript(const char *name, char *out);                /* 0x4875a0 file in ScriptPath */
int pathMake(const char *kind, const char *name, char *out);/* 0x4893d0 file in <kind>Path */
const char *pathGet(const char *kind, int index, int quality);  /* 0x489590 folder of the path table */
void cfgExpandPath(const char *src, char *dst);             /* 0x488e10 ".\x" -> configuration folder */

/* ini.c (interim tio "Section Keys" reader) */
typedef struct INIFILE INIFILE;
INIFILE *iniOpen(const char *path);
INIFILE *iniOpenText(const char *text);     /* a script's text in memory (interim for 0x437910); free() it */
int iniGetString(INIFILE *f, const char *sect, const char *key, int size, char *out);      /* 0x43cb30 */
int iniGetInt(INIFILE *f, const char *sect, const char *key, int *out);                   /* 0x43ca90 */
int iniGetFloats(INIFILE *f, const char *sect, const char *key, int n, float *out);       /* 0x43cb90 */

/* lang.c */
extern char g_langDir[MAX_PATH];    /* 0x148fa3c <game>\Language */
extern char g_langName[MAX_PATH];   /* 0x148fb40 the language's folder (string 2 of its table) */
int crsLoadLanguage(void);
unsigned langCodePage(void);        /* rebuild only (lang.c): the code page of the language's texts and fonts */
int langCharFromUnicode(unsigned cp);   /* rebuild only (lang.c): a typed character as that code page's byte, -1 */
int crsReloadLanguage(void);        /* rebuild only: the mods' live reload (lang.c) */
void *crsLoadGameTable(const char *lang);  /* rebuild only (Discord): Language\Game\<lang>.tbl, NULL if missing */
void crsFreeGameTable(void *table);
int __stdcall crsGetString(void *table, unsigned id, char *out, int size);   /* 0x401510 */
const char *__stdcall crsConvertPtr(UINT_PTR idOrText);    /* CRSGame20.dll */

/* crsapp.c */
extern unsigned g_crsFlags;                                 /* 0x584608 */
int crsInitApp(const char *name, const char *comment, unsigned flags);       /* 0x401dd0 */

/* intro.c (game side) */
int introStep(void);                                        /* 0x4a3120 */
int videoHook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result);    /* 0x4a3000 */
void videoTerm(void);                                       /* 0x4a2350 */
extern int g_introState;                                    /* 0x149a73c */

#endif
