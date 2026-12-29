/* Equivalence test of our ini reader / writer (src\plat\platini.c) against Windows' profile functions (new code,
 * not part of the game; 2026-11-17). Works only on copies in a scratch folder (argument 1); argument 2 .. n: real
 * ini files to copy there and test on (e.g. a copy of out\RcCarsRe.ini - the originals are only read).
 * Each case runs the Windows function on one copy and ours on another, then compares the results (strings,
 * lengths, numbers) and the written files byte for byte. Build: tools\build_initest.bat. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "plat.h"
#include "inilayout.h"

static int s_fail, s_ok;
static char s_dir[MAX_PATH];

static void path(char *out, const char *name)
{
    _snprintf(out, MAX_PATH, "%s\\%s", s_dir, name);
}

static void put(const char *name, const char *bytes)
{
    char p[MAX_PATH];
    FILE *f;
    path(p, name);
    f = fopen(p, "wb");
    if (f) {
        fwrite(bytes, 1, strlen(bytes), f);
        fclose(f);
    }
}

static int same(const char *a, const char *b)
{
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    int ca, cb, r = 1;
    if (!fa || !fb) {
        r = !fa && !fb;
    } else {
        do {
            ca = fgetc(fa);
            cb = fgetc(fb);
            if (ca != cb) {
                r = 0;
                break;
            }
        } while (ca != EOF);
    }
    if (fa)
        fclose(fa);
    if (fb)
        fclose(fb);
    return r;
}

static void result(int ok, const char *what)
{
    if (ok)
        s_ok++;
    else {
        s_fail++;
        printf("FAIL  %s\n", what);
    }
}

static void readCase(const char *file, const char *sec, const char *key, const char *def, unsigned size)
{
    char p[MAX_PATH], a[512], b[512], what[400];
    DWORD na;
    unsigned nb;
    path(p, file);
    memset(a, 0x55, sizeof(a));
    memset(b, 0x55, sizeof(b));
    na = GetPrivateProfileStringA(sec, key, def, a, size, p);
    nb = platIniGetString(sec, key, def, b, size, p);
    _snprintf(what, sizeof(what), "get %s [%s] %s (def \"%s\", size %u): \"%s\" %u / \"%s\" %u", file, sec, key,
              def ? def : "(null)", size, a, (unsigned)na, b, nb);
    what[sizeof(what) - 1] = 0;
    result(na == nb && !strcmp(a, b), what);
}

static void intCase(const char *file, const char *sec, const char *key, int def)
{
    char p[MAX_PATH], what[200];
    UINT a;
    unsigned b;
    path(p, file);
    a = GetPrivateProfileIntA(sec, key, def, p);
    b = platIniGetInt(sec, key, def, p);
    _snprintf(what, sizeof(what), "int %s [%s] %s: %d / %d", file, sec, key, (int)a, (int)b);
    what[sizeof(what) - 1] = 0;
    result(a == b, what);
}

/* the same write on two copies of src (or both missing when src is NULL) */
static void writeCase(const char *src, const char *sec, const char *key, const char *value)
{
    char s[MAX_PATH], a[MAX_PATH], b[MAX_PATH], what[400];
    BOOL ra;
    int rb;
    path(a, "w_win.ini");
    path(b, "w_own.ini");
    DeleteFileA(a);
    DeleteFileA(b);
    if (src) {
        path(s, src);
        CopyFileA(s, a, FALSE);
        CopyFileA(s, b, FALSE);
    }
    ra = WritePrivateProfileStringA(sec, key, value, a);
    WritePrivateProfileStringA(NULL, NULL, NULL, a);     /* flush Windows' profile cache */
    rb = platIniWrite(sec, key, value, b);
    _snprintf(what, sizeof(what), "write %s [%s] %s = %s: result %d / %d, files %s", src ? src : "(none)", sec, key,
              value ? value : "(delete)", ra != 0, rb, same(a, b) ? "same" : "DIFFERENT");
    what[sizeof(what) - 1] = 0;
    result((ra != 0) == (rb != 0) && same(a, b), what);
    if (!same(a, b)) {              /* the two files around the first difference */
        static char da[65536], db[65536];
        FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
        size_t la = fa ? fread(da, 1, sizeof(da) - 1, fa) : 0, lb = fb ? fread(db, 1, sizeof(db) - 1, fb) : 0, k = 0, j;
        if (fa)
            fclose(fa);
        if (fb)
            fclose(fb);
        while (k < la && k < lb && da[k] == db[k])
            k++;
        printf("      at byte %u (sizes %u / %u)\n      win: ", (unsigned)k, (unsigned)la, (unsigned)lb);
        for (j = k > 20 ? k - 20 : 0; j < la && j < k + 40; j++)
            printf(da[j] == '\r' ? "\\r" : da[j] == '\n' ? "\\n" : "%c", da[j]);
        printf("\n      own: ");
        for (j = k > 20 ? k - 20 : 0; j < lb && j < k + 40; j++)
            printf(db[j] == '\r' ? "\\r" : db[j] == '\n' ? "\\n" : "%c", db[j]);
        printf("\n");
    }
}

/* every key line of a file's sections, read both ways */
static void allKeys(const char *file)
{
    char p[MAX_PATH], line[2048], sec[256] = "";
    FILE *f;
    path(p, file);
    f = fopen(p, "rb");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        char *s = line, *eq;
        line[strcspn(line, "\r\n")] = 0;
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (e) {
                *e = 0;
                lstrcpynA(sec, s + 1, sizeof(sec));
            }
            continue;
        }
        eq = strchr(s, '=');
        if (!sec[0] || !eq || eq == s)
            continue;
        *eq = 0;
        while (eq > s && (eq[-1] == ' ' || eq[-1] == '\t'))
            *--eq = 0;
        readCase(file, sec, s, "", 256);
        readCase(file, sec, s, "", 4);
        intCase(file, sec, s, -7);
        _strupr(s);
        readCase(file, sec, s, "x", 256);
    }
    fclose(f);
}

/* the exe's own settings: comments behind the values (platIniComment) and the layout (src\modern\inilayout.c) */
static void ownGet(const char *file, const char *sec, const char *key, const char *want)
{
    char p[MAX_PATH], v[512], what[700];
    path(p, file);
    platIniGetString(sec, key, "(none)", v, sizeof(v), p);
    _snprintf(what, sizeof(what), "own %s [%s] %s: \"%s\", wanted \"%s\"", file, sec, key, v, want);
    what[sizeof(what) - 1] = 0;
    result(!strcmp(v, want), what);
}

static int hasText(const char *file, const char *text)
{
    static char d[1 << 20];
    char p[MAX_PATH];
    size_t n;
    FILE *f;
    path(p, file);
    f = fopen(p, "rb");
    if (!f)
        return 0;
    n = fread(d, 1, sizeof(d) - 1, f);
    fclose(f);
    d[n] = 0;
    return strstr(d, text) != NULL;
}

static void ownCases(void)
{
    char p[MAX_PATH], q[MAX_PATH];
    const char *f = "RcCarsRe.ini";
    path(p, f);
    put(f, "[Modern]\r\nA=1  ; 0 = off, 1 = on\r\nB=  ; nothing\r\nC=a;b\r\nD=\"x ; y\"  ; a name\r\nE=5;6 ; t\r\nF=;t\r\n"
           "G=\"q\"\r\nH= 7\t; tab\r\nI=\r\nJ=it's  ; s\r\n");
    ownGet(f, "Modern", "A", "1");
    ownGet(f, "Modern", "B", "");
    ownGet(f, "Modern", "C", "a;b");
    ownGet(f, "Modern", "D", "x ; y");
    ownGet(f, "Modern", "E", "5;6");
    ownGet(f, "Modern", "F", "");
    ownGet(f, "Modern", "G", "q");
    ownGet(f, "Modern", "H", "7");
    ownGet(f, "Modern", "I", "");
    ownGet(f, "Modern", "J", "it's");
    result(platIniGetInt("Modern", "A", 9, p) == 1, "own int A");
    platIniWrite("Modern", "A", "0", p);
    platIniWrite("Modern", "B", "n ;m", p);
    platIniWrite("Modern", "F", "3", p);
    platIniWrite("Modern", "D", "z", p);
    platIniWrite("Modern", "K", "say \"hi\" ; you", p);
    ownGet(f, "Modern", "A", "0");
    ownGet(f, "Modern", "B", "n ;m");
    ownGet(f, "Modern", "F", "3");
    ownGet(f, "Modern", "D", "z");
    ownGet(f, "Modern", "K", "say \"hi\" ; you");
    result(hasText(f, "A=0  ; 0 = off, 1 = on\r\n"), "own: A keeps its comment");
    result(hasText(f, "B=\"n ;m\"  ; nothing\r\n"), "own: B quoted, keeps its comment");
    result(hasText(f, "D=z  ; a name\r\n"), "own: D keeps its comment");
    /* the layout: a new file, an older one, nothing to do the second time */
    DeleteFileA(p);
    result(iniLayoutUpdate(p, 0) == 0 && GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES, "layout: no file stays none");
    result(iniLayoutUpdate(p, 1) == 1, "layout: a new file");
    result(iniLayoutUpdate(p, 1) == 0, "layout: a new file, second time");
    ownGet(f, "Controls", "Rumble", "0.7");
    ownGet(f, "General", "PlayerName", "");
    put(f, "; ==== RcCarsRe.ini options (x) ====\r\n; Mods 1 = x\r\n; ==== end of options ====\r\n[Modern]\r\nRumble=0.25\r\n"
           "PlayerName=a ;b\r\nMenu3d=1\r\nSSAO=0\r\nMasterVolume=77\r\n[Graphics]\r\nShadows=realtime\r\nDisplay=window\r\nWidth=800\r\n"
           "SSAO=1\r\nWetness=1\r\nFoo=bar\r\n[VR]\r\nVrFov=80\r\n[Vulkan]\r\nDevice=RTX\r\n[D3D12]\r\nAdapter=auto\r\n[RayTracing]\r\nX=1\r\n[Mine]\r\nY=2\r\n");
    path(q, "RcCarsRe.before");
    CopyFileA(p, q, FALSE);
    result(iniLayoutUpdate(p, 1) == 1, "layout: an older file");
    ownGet(f, "Controls", "Rumble", "0.25");
    ownGet(f, "General", "PlayerName", "a ;b");
    ownGet(f, "Modern", "Menu3d", "1");
    ownGet(f, "Graphics", "SSAO", "1");     /* (its own section wins) */
    ownGet(f, "Sound", "MasterVolume", "77");
    ownGet(f, "Lighting", "Shadows", "realtime");
    ownGet(f, "Display", "Display", "window");
    ownGet(f, "Display", "Width", "800");
    ownGet(f, "Graphics", "Foo", "bar");
    ownGet(f, "VR", "VrFov", "80");
    ownGet(f, "Vulkan", "Device", "RTX");
    ownGet(f, "Mine", "Y", "2");
    ownGet(f, "Modern", "Rumble", "(none)");
    ownGet(f, "Graphics", "Shadows", "(none)");
    result(!hasText(f, "D3D12") && !hasText(f, "RayTracing") && !hasText(f, "Wetness") && !hasText(f, "===="), "layout: removed parts gone");
    {
        char o[MAX_PATH];
        path(o, "RcCarsRe.ini.old");
        result(same(o, q), "layout: the old file kept whole");
    }
    result(iniLayoutUpdate(p, 1) == 0, "layout: an older file, second time");
    platIniWrite("Controls", "Rumble", "0.5", p);
    result(iniLayoutUpdate(p, 1) == 0, "layout: nothing to do after a value's change");
    platIniWrite("Controls", "Rumble", NULL, p);
    result(iniLayoutUpdate(p, 1) == 1, "layout: a missing key comes back");
    ownGet(f, "Controls", "Rumble", "0.7");
    ownGet(f, "General", "PlayerName", "a ;b");
}

/* a copy of a real settings file through the layout: every value it had must still be read, from its section now */
static void ownReal(const char *src, int n)
{
    char p[MAX_PATH], o[MAX_PATH], name[64], line[2048], sec[256] = "", a[1024], b[1024], what[1500];
    FILE *f;
    int keys = 0;
    _snprintf(name, sizeof(name), "RcCarsRe_real%d.ini", n);
    path(p, name);
    CopyFileA(src, p, FALSE);
    result(iniLayoutUpdate(p, 1) >= 0, "layout: a real file");
    result(iniLayoutUpdate(p, 1) == 0, "layout: a real file, second time");
    path(o, "plain.ini");
    CopyFileA(src, o, FALSE);
    f = fopen(o, "rb");
    while (f && fgets(line, sizeof(line), f)) {
        char *eq;
        const char *s;
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '[') {
            line[strcspn(line, "]")] = 0;
            lstrcpynA(sec, line + 1, sizeof(sec));
            continue;
        }
        eq = strchr(line, '=');
        if (line[0] == ';' || !eq)
            continue;
        *eq = 0;
        if (!strcmp(sec, "D3D12") || !strcmp(sec, "RayTracing"))
            continue;
        platIniGetString(sec, line, "(none)", a, sizeof(a), o);
        s = iniLayoutSection(line);
        platIniGetString(!strcmp(s, "Modern") ? sec : s, line, "(none)", b, sizeof(b), p);
        _snprintf(what, sizeof(what), "layout of %s: [%s] %s was \"%s\", now \"%s\"", src, sec, line, a, b);
        what[sizeof(what) - 1] = 0;
        if (strcmp(a, b))
            printf("%s\n", what);
        keys++;
    }
    if (f)
        fclose(f);
    printf("%s: %d keys compared, the new file is %s\n", src, keys, p);
}

int main(int argc, char **argv)
{
    int i;
    char p[MAX_PATH];
    if (argc < 2) {
        printf("usage: initest <scratch folder> [real ini files to copy and test...]\n");
        return 2;
    }
    lstrcpynA(s_dir, argv[1], sizeof(s_dir));
    CreateDirectoryA(s_dir, NULL);
    put("a.ini", "; comment = not a key\r\n[Modern]\r\nDisplay=window\r\n  Width = 1280  \r\nQ=\"quoted\"\r\n"
                 "S='single'\r\nE=\r\nN1=12abc\r\nN2=-5\r\nN3=0x10\r\nN4= 7\r\nN5=abc\r\nN6=+3\r\nN7=4294967295\r\n"
                 "N8=012\r\nN9=-0x10\r\nN10=0X1f\r\nN11=  \r\nN12=0x\r\nN13=-\r\n"
                 "dup=first\r\ndup=second\r\n\r\n[Other]\r\nKey=other\r\n[modern]\r\nLate=1\r\n");
    put("lf.ini", "[Modern]\nA=1\nB=2\n\n[X]\nC=3");
    put("noeol.ini", "[Modern]\r\nA=1");
    put("blank.ini", "[Modern]\r\nA=1\r\n\r\n\r\n[Next]\r\nB=2\r\n");
    put("empty.ini", "");
    put("nosec.ini", "A=1\r\n");
    for (i = 2; i < argc; i++) {
        char name[32];
        _snprintf(name, sizeof(name), "real%d.ini", i - 1);
        path(p, name);
        CopyFileA(argv[i], p, FALSE);
        printf("real%d.ini = copy of %s\n", i - 1, argv[i]);
    }
    /* reads */
    readCase("a.ini", "Modern", "Display", "", 256);
    readCase("a.ini", "modern", "DISPLAY", "", 256);
    readCase("a.ini", "Modern", "Width", "", 256);
    readCase("a.ini", "Modern", "Q", "", 256);
    readCase("a.ini", "Modern", "S", "", 256);
    readCase("a.ini", "Modern", "E", "def", 256);
    readCase("a.ini", "Modern", "dup", "", 256);
    readCase("a.ini", "Modern", "Late", "none", 256);
    readCase("a.ini", "Other", "Key", "", 256);
    readCase("a.ini", "Modern", "Missing", "def  ", 256);
    readCase("a.ini", "Modern", "Missing", "", 256);
    readCase("a.ini", "Nope", "Display", "d", 256);
    readCase("a.ini", "Modern", "Display", "", 3);
    readCase("a.ini", "Modern", "Display", "", 1);
    readCase("a.ini", "Modern", "; comment", "c", 256);
    readCase("missing.ini", "Modern", "Display", "deflt", 256);
    readCase("lf.ini", "X", "C", "", 256);
    readCase("noeol.ini", "Modern", "A", "", 256);
    readCase("nosec.ini", "Modern", "A", "d", 256);
    for (i = 1; i <= 13; i++) {
        char k[8];
        _snprintf(k, sizeof(k), "N%d", i);
        intCase("a.ini", "Modern", k, 42);
    }
    intCase("a.ini", "Modern", "E", 42);
    intCase("a.ini", "Modern", "Missing", 42);
    intCase("a.ini", "Modern", "Missing", -3);
    /* writes */
    writeCase("a.ini", "Modern", "Display", "borderless");
    writeCase("a.ini", "Modern", "display", "borderless");
    writeCase("a.ini", "Modern", "Width", "1920");
    writeCase("a.ini", "Modern", "NewKey", "v");
    writeCase("a.ini", "Other", "NewKey", "v");
    writeCase("a.ini", "Brand", "NewKey", "v");
    writeCase("a.ini", "Modern", "Display", NULL);
    writeCase("a.ini", "Modern", "Nothing", NULL);
    writeCase("a.ini", "Modern", "dup", "x");
    writeCase("a.ini", "Modern", "Empty", "");
    writeCase("lf.ini", "Modern", "C", "3");
    writeCase("lf.ini", "X", "D", "4");
    writeCase("lf.ini", "Modern", "A", "9");
    writeCase("noeol.ini", "Modern", "B", "2");
    writeCase("noeol.ini", "Modern", "A", "2");
    writeCase("noeol.ini", "New", "B", "2");
    writeCase("noeol.ini", "Modern", "A", NULL);
    writeCase("lf.ini", "X", "C", NULL);
    writeCase("lf.ini", "Modern", "B", NULL);
    writeCase("a.ini", "Modern", "Width", NULL);
    writeCase("a.ini", "Modern", "Q", "has \"quotes\"");
    writeCase("a.ini", "Modern", "E", "now");
    writeCase("blank.ini", "Modern", "Z", "26");
    writeCase("empty.ini", "Modern", "A", "1");
    writeCase("nosec.ini", "Modern", "A", "1");
    writeCase(NULL, "Modern", "A", "1");
    for (i = 2; i < argc; i++) {
        char name[32];
        _snprintf(name, sizeof(name), "real%d.ini", i - 1);
        allKeys(name);
        writeCase(name, "Modern", "Display", "window");
        writeCase(name, "Modern", "Renderer", "d3d11");
        writeCase(name, "Modern", "BrandNewKey", "1");
        writeCase(name, "Modern", "ShadowSoft", NULL);
        writeCase(name, "Settings", "X", "1");
    }
    ownCases();
    for (i = 2; i < argc; i++)
        ownReal(argv[i], i - 1);
    printf("%d ok, %d failed\n", s_ok, s_fail);
    return s_fail ? 1 : 0;
}
