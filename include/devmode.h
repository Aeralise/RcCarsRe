/* The rebuild's developer mode (modern, not in the original; src\modern\devmode.c, src\modern\devview.c): the
 * command line's -dev opens a console window (the log as it is written, typed commands), an in-game overlay of what
 * is missing, and the commands of README "Developer mode". Without -dev none of it exists: every hook below returns
 * at once (g_dev is 0). The original's own -dev (g_devMode, 0x147d544) is set by the same switch. */
#ifndef DEVMODE_H
#define DEVMODE_H

#include <windows.h>

struct R3D_CAMERA;
struct CARPHYS;
struct RACECAR;
struct GMPGROUP;

extern int g_dev;                   /* -dev: the developer mode runs (console, overlay, commands) */

/* gminit.c: the switches (-dev, -logs, -nomenu, -tracks <t>, -test model <m>) before anything else is read;
 * devInit after them (the console, Saves\Dev); devAfterConfig after Config.gm (its DebugLevel may lower the level) */
void devParseCmdLine(const char *cmd);
void devInit(void);
void devAfterConfig(void);
void devTerm(void);
int devNoMenu(void);                /* -dev -nomenu: the original's -dev startup (no main menu) */
int devKeepSaves(void);             /* -devkeep: Saves\Dev is not copied afresh from Saves (saves.c) */

/* log.c: every line written (kind: DEVLOG_*); the overlay and the missing list take theirs from here */
enum { DEVLOG_MSG, DEVLOG_TRACE, DEVLOG_WARN, DEVLOG_ERR, DEVLOG_LEVEL };
void devLogLine(int kind, unsigned level, const char *text);
int devLogBuffered(void);           /* the log file is flushed once a frame (devFrameBegin), not per line */

/* gmwin.c */
void devFrameBegin(void);           /* the queued commands, the log flush; before the frame's time step */
float devTimeScale(void);           /* `timescale`: the game clock's factor (1) */
void devViewCamera(int view, struct R3D_CAMERA *cam);   /* after the view owner's 0x66: freecam, the model viewer */
void devDraw(void);                 /* after the frame's GMP_RENDER: the model viewer, collision spheres, overlay */
int devWndMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);   /* 1: taken (not passed on) */

/* menumain.c (GMP_TIMER of the top main menu, a player chosen): -tracks / -test model / queued `track` start */
int devMenuTick(struct GMPGROUP *g);

/* the race (carphys.c, racelogic.c) */
int devNoclipOn(void);
int devNoclipStep(struct CARPHYS *c, float dt);         /* 1: the step was the noclip flight's */
int devMouseTaken(void);            /* noclip / freecam steer with the mouse (padcam.c leaves the orbit alone) */
int devNoclipSkipCheckpoint(const struct RACECAR *car); /* 1: the pass is not counted (noclip) */

/* d3d8emu.c */
int devWireframe(void);
void devPresent(void);              /* before the frame is shown: the `screenshot` request */
const char *devScreenshot(int arm); /* (Lua rc.screenshot) a PNG's path; arm 1: of the next presented frame */
void devScreenshotArm(void);        /* (Lua rc.screenshot) the name made by devScreenshot(0) asked for now */

/* the model viewer (src\modern\devview.c) */
int devViewerOpen(const char *name);  /* 1: shown */
void devViewerClose(void);
int devViewerActive(void);
void devViewerFrame(float dt);
void devViewerDraw(void);
void devViewerCamera(struct R3D_CAMERA *cam);
int devViewerKey(UINT msg, WPARAM wp, LPARAM lp);
void devViewerList(const char *filter);
void devConsolePrint(const char *fmt, ...);     /* a line on the console only (not the log) */
void devOverlayAdd(unsigned color, const char *text);

int devTrackIndex(const char *name);     /* rebuild only (Lua rc.startRace) */
#endif
