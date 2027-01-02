/* Lua menu pages. The frame hook runs after GMP has finished dispatching widget messages. */
#ifndef LUAPAGE_H
#define LUAPAGE_H

#include "lua.h"
#include "gmp.h"

int luaRegisterPage(lua_State *L);
int luaOpenPage(lua_State *L);
int luaClosePage(lua_State *L);
int luaUpdatePage(lua_State *L);
int luaMessageBox(lua_State *L);
void luaPagesFrame(void);
void luaPagesDrop(lua_State *L);
int luaPageProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);
int luaPageIsMenu(GMPGROUP *g);     /* g is a menu's screen, and no race or level is up or loading */

/* The script host owns the budget and code pages. */
int luaPageCall(lua_State *L, int nargs, int back, const char *name);
void luaPageText(lua_State *L, int idx, char *out, int size, int lang);

#endif
