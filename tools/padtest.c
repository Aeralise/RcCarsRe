/* padtest: which output reports move a real DualSense's coils. A console tool for the user, with the pad in his hands; no
 * game. It plays numbered patterns, asks which were felt and writes answer and measurements to padtest_eredmeny.txt.
 * padtest --dry opens no device: the reports go to padtest_dry.bin (id, length, bytes) and their CRC is checked.
 * padtest --auto2 (with --dry too): the second page, which starts after 60 s: short clicks into a sleeping stream and into
 * a running one, then the game's own countdown and menu clicks (padfx.c).
 * Report layouts: SAxense by egormanga / Sdore (https://github.com/egormanga/SAxense, https://apps.sdore.me/SAxense) for
 * 0x32, the Linux driver hid-playstation for 0x31. Built by tools\build_padtest.bat. */
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gamepad.h"
#include "padfx.h"

unsigned infCrc32(unsigned crc, const void *data, size_t len);

enum { F_NEW = 1, F_OLDCRC = 2, F_SEQ = 4, F_SHORT = 8, F_SETREPORT = 16, F_NOPRE = 32, F_POWER = 64, F_TRIGGERS = 128 };
typedef struct TESTPAT {
    const char *text;
    float low, high;                /* the motors (0x31) */
    float l, r, hz;                 /* the coils (0x32) */
    int flags;
} TESTPAT;

static const TESTPAT s_pat[] = {
    {"motoros rezgés, mindkét oldal", 0.8f, 0.8f},
    {"motoros rezgés, bal", 0.9f, 0.0f},
    {"motoros rezgés, jobb", 0.0f, 0.9f},
    {"haptika, JAVÍTOTT jelentés, bal, 60 Hz", 0, 0, 0.9f, 0.0f, 60, F_NEW},
    {"haptika, JAVÍTOTT jelentés, jobb, 60 Hz", 0, 0, 0.0f, 0.9f, 60, F_NEW},
    {"haptika, JAVÍTOTT jelentés, bal, 160 Hz", 0, 0, 0.9f, 0.0f, 160, F_NEW},
    {"haptika, JAVÍTOTT jelentés, jobb, 160 Hz", 0, 0, 0.0f, 0.9f, 160, F_NEW},
    {"haptika, javított, közben ravasz-jelentések (mint a játékban)", 0, 0, 0.9f, 0.9f, 60, F_NEW | F_TRIGGERS},
    {"haptika, javított, számláló az 1. bájtban", 0, 0, 0.9f, 0.9f, 60, F_NEW | F_SEQ},
    {"haptika, javított, előtte energiatakarékosság ki", 0, 0, 0.9f, 0.9f, 60, F_NEW | F_POWER},
    {"haptika, javított, előkészítő jelentés nélkül", 0, 0, 0.9f, 0.9f, 60, F_NEW | F_NOPRE},
    {"haptika, javított, 142 bájtos írás", 0, 0, 0.9f, 0.9f, 60, F_NEW | F_SHORT},
    {"haptika, javított, HidD_SetOutputReport", 0, 0, 0.9f, 0.9f, 60, F_NEW | F_SETREPORT},
    {"haptika, a RÉGI hibás jelentés (várhatóan semmi)", 0, 0, 0.9f, 0.9f, 60, F_OLDCRC},
};
#define N_PAT ((int)(sizeof(s_pat) / sizeof(s_pat[0])))

static HANDLE s_dev = INVALID_HANDLE_VALUE;
static FILE *s_dry, *s_log;
static int s_outLen, s_bt, s_badCrc, s_dryN;
static unsigned s_seq;
static volatile LONG s_quit;

static double nowMs(void)
{
    LARGE_INTEGER f, n;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&n);
    return (double)n.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* one report to the pad (or into the dry run's file); the Windows error, 0 none */
static DWORD put(unsigned char *b, int len, int setReport)
{
    DWORD n = 0;
    if (s_dry) {
        static const unsigned char hdr = 0xa2;
        int body = b[0] == 0x31 ? 74 : 138;
        unsigned crc = infCrc32(infCrc32(0, &hdr, 1), b, (size_t)body);
        s_badCrc += memcmp(&crc, b + body, 4) != 0;
        s_dryN++;
        fwrite(&len, 4, 1, s_dry), fwrite(b, 1, (size_t)len, s_dry);
        return 0;
    }
    if (setReport)
        return HidD_SetOutputReport(s_dev, b, (ULONG)len) ? 0 : GetLastError();
    return WriteFile(s_dev, b, (DWORD)len, &n, NULL) ? 0 : GetLastError();
}

/* report 0x31 (USB 0x02): the motors, or with noVib the coils left to the audio haptics */
static DWORD state(float low, float high, int noVib, int trig, int power)
{
    static const int zones[10] = {2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
    unsigned char b[1024];
    PADOUT o;
    int len;
    memset(&o, 0, sizeof(o));
    o.low = low, o.high = high, o.noVib = noVib;
    if (trig) {
        o.triggers = 1;
        padTrigFeedback(o.trigR, zones);
        if (trig & 1)
            padTrigOff(o.trigR);
        padTrigOff(o.trigL);
    }
    len = padHidOutput(PADHID_DUALSENSE, s_bt, &o, s_seq++, b, s_outLen);
    if (len && power && s_bt) {     /* (flags 1 bit 1 POWER_SAVE_CONTROL_ENABLE, the control byte at common + 9 stays 0) */
        static const unsigned char hdr = 0xa2;
        unsigned crc;
        b[3 + 1] |= 0x02;
        crc = infCrc32(infCrc32(0, &hdr, 1), b, 74);
        memcpy(b + 74, &crc, 4);
    }
    return len ? put(b, len, 0) : ERROR_BAD_LENGTH;
}

static void reset(void)
{
    unsigned char b[1024];
    int len = padHidResetOutput(PADHID_DUALSENSE, s_bt, s_seq++, b, s_outLen);
    if (len)
        put(b, len, 0);
}

static BOOL WINAPI onCtrl(DWORD type)
{
    (void)type;
    InterlockedExchange(&s_quit, 1);
    Sleep(400);                     /* (the main thread resets the pad) */
    return TRUE;
}

static void say(const char *s)      /* the screen and the result file */
{
    fputs(s, stdout), fflush(stdout);
    if (s_log)
        fputs(s, s_log), fflush(s_log);
}

static void wait(double until)
{
    while (!s_quit && nowMs() < until)
        Sleep(until - nowMs() > 3.0 ? 1 : 0);
}

static void play(int i)
{
    const TESTPAT *p = &s_pat[i];
    char t[400];
    double t0, worst = 0, end;
    DWORD err = 0, e;
    unsigned sent = 0, bad = 0, fr = 0;
    unsigned char counter = 0;
    if (!p->flags) {
        err = state(p->low, p->high, 0, 0, 0);
        for (end = nowMs() + 2000; !s_quit && nowMs() < end;)
            wait(nowMs() + 100);
        e = state(0, 0, 0, 0, 0);
        snprintf(t, sizeof(t), "      hibakód %lu / %lu\n", err, e);
        say(t);
        return;
    }
    if (!s_bt) {
        say("      kihagyva: ez a jelentés csak Bluetooth-on van\n");
        return;
    }
    if (!(p->flags & F_NOPRE))      /* (the vibration bits off: the coils go back to the audio haptics; SDL and SAxense) */
        state(0, 0, 1, 0, p->flags & F_POWER);
    t0 = nowMs();
    for (; !s_quit && sent + bad < 188; sent += !e, bad += e != 0) {    /* 188 x 10.67 ms: 2 s */
        unsigned char b[1024];
        signed char pcm[64];
        double w;
        int k, len;
        for (k = 0; k < 32; k++, fr++) {
            float edge = fr < 60 ? (float)fr / 60 : fr > 5950 ? (float)(6016 - fr) / 66 : 1.0f, s = sinf(6.2831853f * p->hz * (float)fr / 3000.0f) * edge * 127.0f;
            pcm[2 * k] = (signed char)(s * p->l), pcm[2 * k + 1] = (signed char)(s * p->r);
        }
        len = padHidHapticsReport(counter++, pcm, b, s_outLen);
        if ((p->flags & (F_SEQ | F_OLDCRC)) && len) {
            static const unsigned char hdr = 0xa2;
            int body = p->flags & F_OLDCRC ? 137 : 138;
            unsigned crc;
            if (p->flags & F_SEQ)
                b[1] = (unsigned char)((counter & 15) << 4);
            memset(b + 137, 0, 5);
            crc = infCrc32(infCrc32(0, &hdr, 1), b, (size_t)body);
            memcpy(b + body, &crc, 4);
        }
        if ((p->flags & F_TRIGGERS) && (sent + bad) % 10 == 0)
            state(0, 0, 1, 2 | ((sent + bad) / 10 & 1), 0);
        w = nowMs();
        e = len ? put(b, p->flags & F_SHORT ? 142 : len, p->flags & F_SETREPORT) : ERROR_BAD_LENGTH;
        w = nowMs() - w;
        worst = w > worst ? w : worst;
        err = e ? e : err;
        if (bad > 20)
            break;
        wait(t0 + (double)(sent + bad + 1) * 32000.0 / 3000.0);
    }
    if (p->flags & F_TRIGGERS)
        state(0, 0, 1, 3, 0);
    snprintf(t, sizeof(t), "      %u jelentés, %u hiba (kód %lu), %.0f ms, leghosszabb írás %.1f ms\n", sent, bad, err, nowMs() - t0, worst);
    say(t);
}

/* ---- the second page ---- */

typedef struct TESTPAT2 {
    const char *text;
    int ms;                         /* a click of this length, 150 Hz; 0: the game's events */
    int awake;                      /* the stream runs from 0.6 s before to 0.6 s after, else only while something sounds */
    int ev[4];                      /* PFXE_*, -1 none */
    float gap;                      /* s between the clicks */
    int drive;                      /* over the ground of a drive (sand, 8 m/s) */
} TESTPAT2;

static const TESTPAT2 s_pat2[] = {
    {"3 rövid kattanás (30 ms), ALVÓ adatfolyam", 30, 0, {0}, 1.0f},
    {"3 rövid kattanás (70 ms), ALVÓ adatfolyam", 70, 0, {0}, 1.0f},
    {"3 hosszabb kattanás (200 ms), ALVÓ adatfolyam", 200, 0, {0}, 1.0f},
    {"3 rövid kattanás (30 ms), FUTÓ adatfolyam", 30, 1, {0}, 1.0f},
    {"3 rövid kattanás (70 ms), FUTÓ adatfolyam", 70, 1, {0}, 1.0f},
    {"3 hosszabb kattanás (200 ms), FUTÓ adatfolyam", 200, 1, {0}, 1.0f},
    {"az új visszaszámlálás: 3 - 2 - 1 - RAJT", 0, 1, {PFXE_TICK, PFXE_TICK, PFXE_TICK, PFXE_GO}, 1.0f},
    {"menü: léptetés, háromszor", 0, 1, {PFXE_MENUMOVE, PFXE_MENUMOVE, PFXE_MENUMOVE, -1}, 0.7f},
    {"menü: elfogadás, háromszor", 0, 1, {PFXE_MENUPRESS, PFXE_MENUPRESS, PFXE_MENUPRESS, -1}, 0.7f},
    {"menü: visszalépés, háromszor", 0, 1, {PFXE_MENUBACK, PFXE_MENUBACK, PFXE_MENUBACK, -1}, 0.7f},
    {"vezetés homokon, közben 4 könnyű ütközés: bója, üdítősdoboz, ember, kutya", 0, 1, {PFXE_CONE, PFXE_CAN, PFXE_PERSON, PFXE_DOG}, 1.0f, 1},
    {"vezetés homokon, közben 4 könnyű ütközés: másik autó, fal, labda, rák", 0, 1, {PFXE_CAR, PFXE_WALL, PFXE_BALL, PFXE_CRAB}, 1.0f, 1},
};
#define N_PAT2 ((int)(sizeof(s_pat2) / sizeof(s_pat2[0])))

static void play2(int i)
{
    static float pcm[2 * PFX_RATE * 8];
    static PADFX fx;
    const PFXGAIN g = {1, 1, 1, 1};
    const TESTPAT2 *p = &s_pat2[i];
    int lead = p->awake ? 18 * 32 * PFX_RATE / 3000 : 0, step = (int)(p->gap * PFX_RATE), n, k, f, c, quiet = 99;
    unsigned sent = 0, bad = 0;
    unsigned char counter = 0;
    DWORD err = 0, e;
    double t0, w, worst = 0;
    char t[300];
    if (!s_bt) {
        say("      kihagyva: ez a jelentés csak Bluetooth-on van\n");
        return;
    }
    memset(pcm, 0, sizeof(pcm));
    pfxInit(&fx, 1);
    fx.gain = g;
    if (p->drive) {
        PFXCAR car;
        memset(&car, 0, sizeof(car));
        car.run = 1, car.speed = 8;
        for (c = 0; c < 2; c++)
            car.side[c].surf = PFXS_SAND, car.side[c].contact = 1, car.side[c].turn = 8;
        pfxSetCar(&fx, &car, &g);
        pfxRender(&fx, pcm, lead);
    }
    for (n = lead, c = 0; c < (p->ms ? 3 : 4); c++, n += step) {
        if (p->ms) {
            int len = p->ms * PFX_RATE / 1000;
            for (k = 0; k < len; k++) {
                float a = k < 5 ? (float)k / 5 : k > len - 15 ? (float)(len - k) / 15 : 1.0f;
                pcm[2 * (n + k)] = pcm[2 * (n + k) + 1] = 0.9f * a * sinf(6.2831853f * 150.0f * (float)k / PFX_RATE);
            }
        } else if (p->ev[c] >= 0) {
            fx.car.run = 1;
            fx.stream = PFX_LEAD;       /* (this page makes its own lead-in) */
            pfxEvent(&fx, p->ev[c], p->ev[c] == PFXE_TICK ? (float)(c + 1) / 3 : p->drive ? 0.25f : 1.0f, 0, 0, 0);
            pfxRender(&fx, pcm + 2 * n, step);
        }
    }
    n = (n + 31) / 32;
    state(0, 0, 1, 0, 0);
    t0 = nowMs();
    for (f = 0; f < n && !s_quit && bad < 20; f++) {
        unsigned char b[1024];
        signed char s8[64];
        int len, any = 0;
        for (k = 0; k < 64; k++) {
            float v = pcm[64 * f + k] * 127.0f;
            s8[k] = (signed char)(v > 127 ? 127 : v < -127 ? -127 : v);
            any |= s8[k] != 0;
        }
        quiet = any ? 0 : quiet + 1;
        if (p->awake || quiet <= 3) {   /* (asleep: three reports of silence after a sound, as the game did) */
            len = padHidHapticsReport(counter++, s8, b, s_outLen);
            w = nowMs();
            e = len ? put(b, len, 0) : ERROR_BAD_LENGTH;
            w = nowMs() - w;
            worst = w > worst ? w : worst;
            err = e ? e : err;
            sent += !e, bad += e != 0;
        }
        wait(t0 + (double)(f + 1) * 32000.0 / 3000.0);
    }
    snprintf(t, sizeof(t), "      %u jelentés, %u hiba (kód %lu), %.0f ms, leghosszabb írás %.1f ms\n", sent, bad, err, nowMs() - t0, worst);
    say(t);
}

/* the first DualSense; 0 none */
static int openPad(void)
{
    GUID g;
    HDEVINFO set;
    DWORD i;
    int ok = 0;
    HidD_GetHidGuid(&g);
    set = SetupDiGetClassDevsA(&g, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    for (i = 0; set != INVALID_HANDLE_VALUE && !ok; i++) {
        union { SP_DEVICE_INTERFACE_DETAIL_DATA_A d; char buf[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A) + 600]; } det;
        SP_DEVICE_INTERFACE_DATA ifd;
        HIDD_ATTRIBUTES at;
        PHIDP_PREPARSED_DATA pp = NULL;
        HIDP_CAPS caps;
        HANDLE h;
        memset(&ifd, 0, sizeof(ifd)), memset(&det, 0, sizeof(det)), memset(&at, 0, sizeof(at)), memset(&caps, 0, sizeof(caps));
        ifd.cbSize = sizeof(ifd), det.d.cbSize = sizeof(det.d), at.Size = sizeof(at);
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &g, i, &ifd))
            break;
        if (!SetupDiGetDeviceInterfaceDetailA(set, &ifd, &det.d, sizeof(det), NULL, NULL) ||
            (!strstr(det.d.DevicePath, "054c") && !strstr(det.d.DevicePath, "054C")))
            continue;
        h = CreateFileA(det.d.DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        if (HidD_GetAttributes(h, &at) && padHidKind(at.VendorID, at.ProductID) == PADHID_DUALSENSE &&
            HidD_GetPreparsedData(h, &pp) && HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS && caps.UsagePage == 1 &&
            (caps.Usage == 5 || caps.Usage == 4)) {
            unsigned char f[128] = {0x05};
            char t[200];
            ok = 1;
            s_dev = h;
            s_bt = caps.InputReportByteLength > 64;
            s_outLen = caps.OutputReportByteLength > 1024 ? 1024 : caps.OutputReportByteLength;
            if (s_bt && caps.FeatureReportByteLength && caps.FeatureReportByteLength <= sizeof(f))
                HidD_GetFeature(h, f, caps.FeatureReportByteLength);    /* (the full reports, as in the game) */
            snprintf(t, sizeof(t), "DualSense: %s, kimeneti jelentés %i bájt\n", s_bt ? "Bluetooth" : "USB", s_outLen);
            say(t);
        }
        if (pp)
            HidD_FreePreparsedData(pp);
        if (!ok)
            CloseHandle(h);
    }
    if (set != INVALID_HANDLE_VALUE)
        SetupDiDestroyDeviceInfoList(set);
    return ok;
}

int main(int argc, char **argv)
{
    int dry = 0, automatic = 0, page2 = 0, i;
    char t[300], dir[MAX_PATH], *k;
    WCHAR in[300];
    DWORD n = 0;
    for (i = 1; i < argc; i++) {
        dry |= !strcmp(argv[i], "--dry");
        page2 |= !strcmp(argv[i], "--auto2");
        automatic |= !strncmp(argv[i], "--auto", 6);
    }
    SetConsoleOutputCP(CP_UTF8);
    if (GetModuleFileNameA(NULL, dir, sizeof(dir)) && (k = strrchr(dir, '\\')) != NULL)
        *k = 0, SetCurrentDirectoryA(dir);
    s_log = fopen(dry ? "padtest_dry.txt" : page2 ? "padtest_eredmeny2.txt" : "padtest_eredmeny.txt", "w");
    say(page2 ? "DualSense rezgéspróba, 2. lap. 12 minta, köztük 2 másodperc szünet.\n" :
        "DualSense rezgéspróba. Minden minta 2 másodperc, köztük 1 másodperc szünet.\n");
    if (dry) {
        s_dry = fopen("padtest_dry.bin", "wb"), s_bt = 1, s_outLen = 547;
        if (!s_dry)
            return 2;
        say("--dry: eszköz nem nyílik meg\n");
    } else {
        if (automatic) {   /* (starts by itself after a minute) */
            printf("Fogd a kontrollert két kézzel. Magától indul:\n");
            for (i = 60; i > 0; i--)
                printf("  %i ...\n", i), fflush(stdout), Sleep(1000);
        } else {
            printf("Zárd be a játékot, és fogd a kontrollert két kézzel. Enter: indul. Ctrl+C: megszakítás.\n");
            ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), in, 299, &n, NULL);
        }
        SetConsoleCtrlHandler(onCtrl, TRUE);
        if (!openPad()) {
            say("Nincs DualSense (vagy nem nyitható meg).\nEnter: kilépés.\n");
            ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), in, 299, &n, NULL);
            return 1;
        }
    }
    timeBeginPeriod(1);
    for (i = 0; i < (page2 ? N_PAT2 : N_PAT) && !s_quit; i++) {
        snprintf(t, sizeof(t), "\n%3i.  %s\n", i + 1, page2 ? s_pat2[i].text : s_pat[i].text);
        say(t);
        if (page2)
            play2(i);
        else
            play(i);
        wait(nowMs() + (dry ? 0 : page2 ? 2000 : 1000));
    }
    reset();
    timeEndPeriod(1);
    if (dry) {
        if (page2)
            snprintf(t, sizeof(t), "\n%i jelentés, %i hibás CRC (várható: 0)\n", s_dryN, s_badCrc);
        else
            snprintf(t, sizeof(t), "\n%i jelentés, %i hibás CRC (várható: csak a régi, %i. minta 188 jelentése)\n", s_dryN, s_badCrc, N_PAT);
        say(t);
        return s_badCrc != (page2 ? 0 : 188);
    }
    CloseHandle(s_dev);
    if (s_quit)
        return 1;
    if (page2)
        printf("\nHa kevesebbet éreztél a háromból, azt is írd oda (például: 1 nem, 2 csak kettő, 4 mind).");
    printf("\nMelyik számokat érezted? Írd be szóközzel elválasztva (megjegyzést is írhatsz), majd Enter:\n> ");
    n = 0;
    if (ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), in, 299, &n, NULL)) {
        char u[1000];
        int m = WideCharToMultiByte(CP_UTF8, 0, in, (int)n, u, sizeof(u) - 1, NULL, NULL);
        u[m > 0 ? m : 0] = 0;
        if (s_log)
            fprintf(s_log, "\nÉreztem: %s\n", u);
    }
    if (s_log)
        fclose(s_log);
    printf("Köszönöm! Az eredmény: %s. Enter: kilépés.\n", page2 ? "padtest_eredmeny2.txt" : "padtest_eredmeny.txt");
    ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), in, 299, &n, NULL);
    return 0;
}
