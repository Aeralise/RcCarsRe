/* The mods' hot reload (modern, not in the original game; native renderer only for now: src\modern\hotreload.c,
 * RcCarsRe.ini [Mods] HotReload). */
#ifndef HOTRELOAD_H
#define HOTRELOAD_H

#ifdef RC_NATIVE_RENDER
int hotReloadOn(void);              /* HotReload=1, or auto (the default) with -dev */
void hotReloadFrame(void);          /* gmwin.c, once a frame before the scripts */
#endif

#endif
