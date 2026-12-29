/* The game modes' pickups: level instances of the class "ModeItem" (modern, Lua API 1.23; src\modern\modeitem.c) */
#ifndef MODEITEM_H
#define MODEITEM_H

#define MODEITEM_CLASS GMP_FOURCC('M', 'I', 'T', 'M')
#define MODEITEM_CLASS_NAME "ModeItem"

int modeItemClassRegister(void);        /* lvlobj.c, with the level objects' classes */
int modeItemShow(const char *name, int on);     /* rc.modeItem: 1 done, 0 no such item */
int modeItemShown(const char *name);    /* 1 shown, 0 hidden, -1 no such item */

#endif
