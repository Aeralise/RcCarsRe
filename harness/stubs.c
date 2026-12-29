/* Stand-ins for the game exe's logging and globals, so that game modules (src\tio, ...) link into the test. */
#include <windows.h>

char g_sysDir[MAX_PATH] = "C:\\";
int g_logLevel;

void __cdecl logMsg(const char *fmt, ...) { (void)fmt; }
void __cdecl logTrace(const char *fmt, ...) { (void)fmt; }
void __cdecl logWarn(const char *fmt, ...) { (void)fmt; }
void __cdecl logErr(const char *fmt, ...) { (void)fmt; }
void __cdecl logLevel(unsigned level, const char *fmt, ...) { (void)level; (void)fmt; }

/* the mod support (src\modern\modfs.c) is not in the test: no mods */
int modsOn(void) { return 0; }
int modsExists(const char *path) { (void)path; return 0; }
void *modsLoad(const char *path, unsigned *size) { (void)path; (void)size; return NULL; }
int modsFindExtra(const char *mask, int index, char *name, int (*exists)(const char *path))
{
    (void)mask; (void)index; (void)name; (void)exists;
    return 0;
}
