/* Modern, not in the original game: a mod's 3D scene behind the menus (src\modern\menu3d.c, Lua API 1.27
 * rc.menu3d; RcCarsRe.ini [Modern] Menu3d). With no mod asking for one (or Menu3d=0) every function here returns at
 * once and the menus are the original's. */
#ifndef MENU3D_H
#define MENU3D_H

struct R3DINST;
struct GMPADDR;
struct lua_State;

int menu3dShowing(void);            /* a mod's scene is drawn behind the menu screens this frame */
void menu3dFrame(float dt);         /* gmwin.c, once a frame after the scripts (loading, cameras, models, cars) */
void menu3dDraw(void);              /* gmwin.c, after the back buffer's clear, before GMP_RENDER */
/* gmr.c: gmrUnloadInterface (before a race) / GMP_TERM_APP: the loaded scene goes, nothing is loaded again until
 * gmrLoadInterface (menu3dResume) */
void menu3dUnload(void);
void menu3dResume(void);
/* gmrapv.c gmrApvSet: the car a screen's preview shows (the turntable follows the garage / Quick race choice) */
void menu3dApvSet(struct GMPADDR *a, struct R3DINST *inst);
void menu3dCarsGone(void);          /* gmrapv.c menuCarsUnload, modcars.c modCarPreviewFree: those instances go */
int menu3dHidesPreview(void);       /* gmrapv.c: the scene's car replaces the screens' own preview widget */
/* gmrdlg.c, the dialog's background while the scene shows: 0 the Podl_* pictures under the widgets (alpha 0 .. 1),
 * 1 the same pictures over them, 2 the light beams (0 / 1) */
float menu3dUi(int what);
/* luamod.c: a mod's script state closed (its scene is not drawn any more; the loaded level is kept for a moment, so
 * a reload that asks for the same level does not convert it again) */
void menu3dOwnerGone(const char *mod);
/* hotreload.c: a scene database (.sb) of a mod changed on the disk: the menu's scene is loaded again */
void menu3dFilesChanged(void);
/* luamod.c openSandbox: rc.menu3d, rc.menu3dCamera, rc.menu3dModel, rc.menu3dLight, rc.menu3dInfo into the rc table
 * on the top of the stack, bound to the mod's name */
void menu3dLuaRegister(struct lua_State *L, const char *mod);
/* the plug for the camera clips (Blender camera animation, another module's API): a screen's camera with
 * clip = "<name>" asks the sampler for the clip's eye, target and vertical field of view (degrees) t seconds into
 * it (its own looping / holding); 0 = no such clip (then the camera's pos / target / fov). NULL: none (default). */
typedef int (*MENU3DCLIPFN)(const char *clip, float t, float *pos, float *target, float *fov);
void menu3dSetClipSampler(MENU3DCLIPFN fn);
/* sound.c: the listener (the scene camera's world matrix) while the background race's engines are heard (rc.menu3d
 * race.engines), NULL otherwise (the menus have no view of their own) */
const float *menu3dListener(void);
/* gmscene.c drawView (the race's view draw, which draws the menu's view too): the scene's lights before the
 * environment, its own models / cars after the game objects; nothing unless the menu's view is being drawn */
void menu3dViewLights(void);
void menu3dViewObjects(void);
void menu3dViewLightsEnd(void);

/* The scene's own main menu (rc.menu3d{menu = {...}}): pages of up to eight entries in the main menu's button slots
 * instead of its eight buttons (src\game\menumain.c). An entry opens another page, calls a function of the mod, or
 * does an action that menumain.c maps onto the original screens' own buttons and handlers. */
#define MENU3D_ITEM_ID 0x6f8                /* the page's buttons 0x6f8 .. 0x6ff */
#define MENU3D_ITEMS 8
#define MENU3D_PAGE_MSG 0x2f3               /* the main menu: after a page's slide-out, the next page */
int menu3dMenuOn(void);                     /* a page menu replaces the main menu's buttons */
unsigned menu3dMenuEpoch(void);             /* changes when the pages are set, dropped or switched */
int menu3dMenuShots(void);                  /* the main menu's track shots / car preview stay (default: hidden) */
int menu3dMenuCount(void);                  /* the current page's entries */
void menu3dMenuLabel(int i, char *out, int size);   /* in the game's code page */
const char *menu3dMenuAction(int i);        /* its action ("" for a page / function entry) */
int menu3dMenuTitle(char *out, int size);   /* the page's title; 0: the page has none (the original header) */
/* entry i pressed: 1 = another page (the buttons are made again), 2 = an action (*action filled), 0 = nothing more
 * (a function of the mod ran) */
int menu3dMenuSelect(int i, char *action, int size);
int menu3dMenuBack(void);                   /* Esc / Back: 1 = up to the page that opened this one */
int menu3dMenuDepth(void);
const char *menu3dMenuOwner(void);          /* the scene's mod ("" none) */                  /* 0 on the first page */
void menu3dMenuExitAsked(int on);           /* the Exit question is up (its camera) */
/* after the main menu opened a screen of that handler, a click on its button id (Host, Join, an Options tab) */
void menu3dMenuClickLater(int (*proc)(int, struct GMPADDR *, void *, void *, struct GMPADDR *), int id);

#endif
