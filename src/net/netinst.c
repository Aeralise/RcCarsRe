/* The rebuild's network switches (not in the original; the user's decisions of 2026-11-15):
 *  - RcCarsRe.ini [General], [Network], [Discord]: PlayerName / PlayerName2 (the displayed name of player 1 / the
 *    split screen's player 2 in races, results, tables, Discord and the network game; empty = the profile's; at most 10 printable
 *    characters; a display name only, never written into a profile, RCCars.crs or a ghost file; playerDisplayName), NetSessionName (a hosted session's name; empty = the game's
 *    Network\sessionName, "SmashCars Race" by default), NetPort (the host's UDP game port, default 2302), NetDiscoveryPort (the LAN discovery
 *    port, default 2301), NetBind (any = every interface, loopback = 127.0.0.1 only: no LAN, no firewall prompt, or a
 *    local address);
 *  - the two-instance switch -instance N (or RCCARSRE_INSTANCE=N, N = 1 .. 16) for testing on one PC: the original is
 *    single-instance (gmCheckInstance 0x48b9c0); an instance skips that check and gets
 *      its own game port NetPort + N - 1,
 *      its own log game_dbg_N.log,
 *      its own ini overlay RcCarsRe.instN.ini next to the exe ([Display] Display / Width / Height / WindowX / WindowY;
 *      made with a window of 960 x 540 side by side when it is missing; RcCarsRe.ini stays the base),
 *      its own scratch save folder <exe>\Saves\Instance<N>\, a fresh copy of <exe>\Saves made at its start (saves.c;
 *      the base folder and the game's Players are only read);
 *  - test aids (environment, off by default): RCCARSRE_NETBIND=loopback|any|<address> (over NetBind),
 *    RCCARSRE_NETLOSS=<per cent>, RCCARSRE_NETDELAY=<ms>, RCCARSRE_NETJITTER=<ms> (the transport's simulator),
 *    RCCARSRE_NETAUTO=host | join:<address>[:<port>] (the menus create / join a game by themselves and get ready,
 *    src\game\menunet.c).
 * A join from outside (the Discord join secret "rcre1:<address>:<port>:<session id>") is netupnp.c's netRequestJoin.
 * Planned, not built: an Internet list. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "net.h"
#include "modern.h"


NETCFG g_netCfg = {2302, 2301};      /* (the rest zero; netCfgLoad fills it) */
static char s_logName[32] = "game_dbg.log";

static void exeDir(char *path)
{
    char *slash;
    platExePath(path, MAX_PATH - 32);
    path[MAX_PATH - 33] = 0;
    slash = strrchr(path, '\\');
    if (slash)
        slash[1] = 0;
    else
        path[0] = 0;
}

/* the switch from the command line or the environment, before the log is opened */
void netInstanceInit(const char *cmd)
{
    const char *v = cmd ? strstr(cmd, "-instance") : NULL;
    int n = 0;
    if (v && (v == cmd || v[-1] == ' ' || v[-1] == '\t'))
        n = atoi(v + 9);
    if (!n && (v = getenv("RCCARSRE_INSTANCE")) != NULL)
        n = atoi(v);
    if (n < 1 || n > 16)
        n = 0;
    g_netCfg.instance = n;
    if (n)
        _snprintf(s_logName, sizeof(s_logName), "game_dbg_%i.log", n);
}

const char *netInstanceLogName(void)
{
    return s_logName;
}

int netInstanceSkipCheck(void)
{
    return g_netCfg.instance != 0;
}

int netGamePort(void)
{
    return g_netCfg.port + (g_netCfg.instance ? g_netCfg.instance - 1 : 0);
}

static int iniInt(const char *path, const char *key, int def, int write)
{
    char v[32];
    modernIniGet(key, "", v, sizeof(v), path);
    if (!v[0]) {
        _snprintf(v, sizeof(v), "%i", def);
        v[sizeof(v) - 1] = 0;
        if (write)
            modernIniPut(key, v, path);
        return def;
    }
    return atoi(v);
}

static void setBind(const char *v)
{
    if (!v || !v[0] || !_stricmp(v, "any")) {
        g_netCfg.bindLoopback = 0;
        g_netCfg.bindAddr[0] = 0;
    } else if (!_stricmp(v, "loopback") || !strcmp(v, "127.0.0.1")) {
        g_netCfg.bindLoopback = 1;
        g_netCfg.bindAddr[0] = 0;
    } else {
        g_netCfg.bindLoopback = 0;
        lstrcpynA(g_netCfg.bindAddr, v, sizeof(g_netCfg.bindAddr));
    }
}

/* a network display name made safe: spaces trimmed at both ends, at most max characters (the profile's 10 for a
 * player, 0x3f for a session), printable ASCII only (the game font's letters; anything else '?'); a player's
 * also with the letters of the game's own language, which the others' games put into theirs (gmnet.c 'CPAG') */
static void safeName(const char *in, char *out, int max)
{
    int n = 0, i;
    while (*in == ' ' || *in == '\t')
        in++;
    for (i = 0; in[i] && n < max; i++) {
        unsigned char c = (unsigned char)in[i];
        out[n++] = (c >= 0x20 && c < 0x7f) || (c >= 0xa0 && max == 10) ? (char)c : '?';
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

/* the displayed name of player 0 / 1 (PlayerName / PlayerName2), else the given profile name */
const char *playerDisplayName(int player, const char *profile)
{
    const char *n = player == 1 ? g_netCfg.playerName2 : g_netCfg.playerName;
    return n[0] ? n : profile;
}

int netDisplayName(const char *profile, char *out, int size)
{
    char tmp[0x40];
    if (g_netCfg.playerName[0]) {
        lstrcpynA(out, g_netCfg.playerName, size);
        return 1;
    }
    if (g_netCfg.instance >= 2 && profile) {    /* (two instances on one PC: "<profile> N", display only) */
        char base[0x10];
        safeName(profile, base, 8);
        _snprintf(tmp, sizeof(tmp), "%s %i", base, g_netCfg.instance);
        tmp[sizeof(tmp) - 1] = 0;
        lstrcpynA(out, tmp, size);
        return 1;
    }
    return 0;
}

/* the ini's string key; written empty when missing (so that it shows in the file) */
static void iniStr(const char *path, const char *key, char *out, int size, int write)
{
    char v[0x100];
    modernIniGet(key, "\x01", v, sizeof(v), path);
    if (v[0] == '\x01') {
        if (write)
            modernIniPut(key, "", path);
        v[0] = 0;
    }
    lstrcpynA(out, v, size);
}

/* ---- modern (server features): the player's ids for the hosts' bans ----
 * The client id: random, made once, kept in <exe>\NetClientId.txt (-instance N: NetClientId_instN.txt).
 * The fingerprints: SHA-256 (BCrypt) of "RcCarsRe-hwid-v1" + the data: hwid = the physical adapters' MAC addresses
 * (GetAdaptersAddresses, no loopback / tunnel / virtual ones, sorted) + the system volume's serial + the machine GUID
 * (HKLM\SOFTWARE\Microsoft\Cryptography MachineGuid, read only); macid = the MAC addresses alone. Only the hashes
 * leave the PC (the HELLO); nothing raw is sent or stored. */
static int sha256Hex(const unsigned char *data, unsigned size, char *hex)
{
    unsigned char h[32];
    int i, ok = platSha256(data, size, h);  /* (BCrypt's SHA-256 on Windows, platdisp_win32.c) */
    hex[0] = 0;
    if (!ok)
        return 0;
    for (i = 0; i < 32; i++)
        sprintf(hex + i * 2, "%02x", h[i]);
    return 1;
}


static void netIds(void)
{
    char path[MAX_PATH], id[32], guid[64], buf[0x1000];
    unsigned char macs[32][6];
    int nMacs, n, i;
    FILE *f;
    unsigned serial;
    exeDir(path);
    if (g_netCfg.instance)
        _snprintf(path + strlen(path), 32, "NetClientId_inst%d.txt", g_netCfg.instance);
    else
        lstrcatA(path, "NetClientId.txt");
    id[0] = 0;
    if ((f = fopen(path, "rb")) != NULL) {
        if (!fgets(id, sizeof(id), f))
            id[0] = 0;
        fclose(f);
    }
    g_netCfg.clientId = (unsigned)strtoul(id, NULL, 16);
    if (!g_netCfg.clientId) {
        LARGE_INTEGER c;
        c.QuadPart = platCounter();
        platRandom(&g_netCfg.clientId, 4);     /* (BCryptGenRandom) */
        g_netCfg.clientId ^= c.LowPart;
        if (!g_netCfg.clientId)
            g_netCfg.clientId = 1;
        if ((f = fopen(path, "wb")) != NULL) {
            fprintf(f, "%08x\r\n", g_netCfg.clientId);
            fclose(f);
        }
    }
    nMacs = platPhysicalMacs(macs, 32);     /* (sorted; GetAdaptersAddresses, platdisp_win32.c) */
    n = _snprintf(buf, sizeof(buf), "RcCarsRe-hwid-v1");
    for (i = 0; i < nMacs; i++)
        n += _snprintf(buf + n, sizeof(buf) - (size_t)n, "%02x%02x%02x%02x%02x%02x;", macs[i][0], macs[i][1],
                       macs[i][2], macs[i][3], macs[i][4], macs[i][5]);
    sha256Hex((const unsigned char *)buf, (unsigned)n, g_netCfg.macid);
    serial = platSystemVolumeSerial();      /* (GetVolumeInformationA of the system drive) */
    platMachineGuid(guid, sizeof(guid));    /* (HKLM ... Cryptography MachineGuid; Linux: /etc/machine-id) */
    n += _snprintf(buf + n, sizeof(buf) - (size_t)n, "vol:%08lx;guid:%s", (unsigned long)serial, guid);
    sha256Hex((const unsigned char *)buf, (unsigned)n, g_netCfg.hwid);
    SecureZeroMemory(buf, sizeof(buf));
    logMsg("Network: player ids: client %08x, hwid %.8s.., macid %.8s.. (%d physical adapter(s); hashes only)",
           g_netCfg.clientId, g_netCfg.hwid, g_netCfg.macid, nMacs);
}

/* after modernLoad: the ini's Net* keys (written with their defaults when missing), the test aids, and an
 * instance's overlay over the display settings */
void netCfgLoad(void)
{
    char path[MAX_PATH], v[64];
    const char *e;
    exeDir(path);
    lstrcatA(path, "RcCarsRe.ini");
    g_netCfg.port = iniInt(path, "NetPort", 2302, 1);
    if (g_netCfg.port < 1024 || g_netCfg.port > 65000)
        g_netCfg.port = 2302;
    g_netCfg.discoveryPort = iniInt(path, "NetDiscoveryPort", 2301, 1);
    if (g_netCfg.discoveryPort < 1024 || g_netCfg.discoveryPort > 65535)
        g_netCfg.discoveryPort = 2301;
    modernIniGet("NetBind", "", v, sizeof(v), path);
    if (!v[0]) {
        lstrcpyA(v, "any");
        modernIniPut("NetBind", v, path);
    }
    setBind(v);
    {
        char raw[0x100];
        iniStr(path, "PlayerName", raw, sizeof(raw), 1);
        safeName(raw, g_netCfg.playerName, 10);
        iniStr(path, "PlayerName2", raw, sizeof(raw), 1);
        safeName(raw, g_netCfg.playerName2, 10);
        iniStr(path, "NetSessionName", raw, sizeof(raw), 1);
        safeName(raw, g_netCfg.sessionName, 0x3f);
    }
    g_netCfg.votes = iniInt(path, "NetVotes", 1, 1) != 0;       /* (modern server features) */
    g_netCfg.voteTime = iniInt(path, "NetVoteTime", 30, 1);
    if (g_netCfg.voteTime < 5 || g_netCfg.voteTime > 300)
        g_netCfg.voteTime = 30;
    g_netCfg.voteCooldown = iniInt(path, "NetVoteCooldown", 60, 1);
    if (g_netCfg.voteCooldown < 0 || g_netCfg.voteCooldown > 3600)
        g_netCfg.voteCooldown = 60;
    g_netCfg.voteKick = iniInt(path, "NetVoteKick", 1, 1) != 0;
    g_netCfg.voteMap = iniInt(path, "NetVoteMap", 1, 1) != 0;
    g_netCfg.voteKickMin = iniInt(path, "NetVoteKickMin", 4, 1);
    if (g_netCfg.voteKickMin < 2 || g_netCfg.voteKickMin > 6)
        g_netCfg.voteKickMin = 4;
    g_netCfg.chatLog = iniInt(path, "NetChatLog", 1, 1) != 0;
    g_netCfg.carChoice = iniInt(path, "NetCarChoice", 1, 1) != 0;  /* (added 2026-11-15) */
    g_netCfg.steamProfile = iniInt(path, "SteamProfile", 1, 1) != 0;   /* (added 2026-12-29) */
    g_netCfg.upnp = iniInt(path, "NetUPnP", 1, 1) != 0;
    g_netCfg.serverList = iniInt(path, "NetServerList", 1, 1) != 0;    /* (added 2027-01-02) */
    g_netCfg.discordJoin = iniInt(path, "NetDiscordJoin", 1, 1) != 0;
    g_netCfg.discordAutoAccept = iniInt(path, "NetDiscordAutoAccept", 1, 1) != 0;
    {   /* ChatKey: a letter, a digit, F1 .. F12, Enter or Tab (default Z) */
        static const char letters[] = "QWERTYUIOPASDFGHJKLZXCVBNM";
        static const unsigned char codes[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1e, 0x1f, 0x20,
                                              0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x32};
        char k[16];
        const char *f;
        modernIniGet("ChatKey", "", k, sizeof(k), path);
        if (!k[0]) {
            lstrcpyA(k, "Z");
            modernIniPut("ChatKey", k, path);
        }
        g_netCfg.chatKey = 0x2c;
        g_netCfg.chatKeyChar = 'z';
        lstrcpynA(g_netCfg.chatKeyName, "Z", sizeof(g_netCfg.chatKeyName));
        if (k[0] && !k[1] && (f = strchr(letters, toupper((unsigned char)k[0]))) != NULL) {
            g_netCfg.chatKey = codes[f - letters];
            g_netCfg.chatKeyChar = (char)tolower((unsigned char)k[0]);
        } else if (k[0] >= '0' && k[0] <= '9' && !k[1]) {
            g_netCfg.chatKey = k[0] == '0' ? 0x0b : 0x02 + (k[0] - '1');
            g_netCfg.chatKeyChar = k[0];
        } else if ((k[0] == 'F' || k[0] == 'f') && atoi(k + 1) >= 1 && atoi(k + 1) <= 12) {
            int n = atoi(k + 1);
            g_netCfg.chatKey = n <= 10 ? 0x3b + n - 1 : n == 11 ? 0x57 : 0x58;
            g_netCfg.chatKeyChar = 0;
        } else if (!_stricmp(k, "Enter")) {
            g_netCfg.chatKey = 0x1c;
            g_netCfg.chatKeyChar = '\r';    /* (the opening Enter's own '\r' is swallowed) */
        } else if (!_stricmp(k, "Tab")) {
            g_netCfg.chatKey = 0x0f;
            g_netCfg.chatKeyChar = '\t';
        }
        if (g_netCfg.chatKey != 0x2c || toupper((unsigned char)k[0]) == 'Z') {     /* the hint's key name */
            lstrcpynA(g_netCfg.chatKeyName, k, sizeof(g_netCfg.chatKeyName));
            if (!k[1])
                g_netCfg.chatKeyName[0] = (char)toupper((unsigned char)k[0]);
        }
    }
    netIds();                       /* modern (server features): the client id and the hardware fingerprints */
    if ((e = getenv("RCCARSRE_NETBIND")) != NULL && *e)
        setBind(e);
    if ((e = getenv("RCCARSRE_NETLOSS")) != NULL)
        g_netCfg.simLoss = atoi(e) < 0 ? 0 : atoi(e) > 100 ? 100 : atoi(e);
    if ((e = getenv("RCCARSRE_NETDELAY")) != NULL)
        g_netCfg.simDelay = atoi(e) < 0 ? 0 : atoi(e) > 5000 ? 5000 : atoi(e);
    if ((e = getenv("RCCARSRE_NETJITTER")) != NULL)
        g_netCfg.simJitter = atoi(e) < 0 ? 0 : atoi(e) > 5000 ? 5000 : atoi(e);
    if ((e = getenv("RCCARSRE_NETAUTO")) != NULL)
        lstrcpynA(g_netCfg.autoMode, e, sizeof(g_netCfg.autoMode));
    if (g_netCfg.instance) {                /* the instance's overlay */
        char ov[MAX_PATH], disp[32];
        int n = g_netCfg.instance;
        exeDir(ov);
        _snprintf(ov + strlen(ov), 32, "RcCarsRe.inst%i.ini", n);
        modernIniGet("Display", "", disp, sizeof(disp), ov);
        if (!disp[0]) {
            lstrcpyA(disp, "window");
            modernIniPut("Display", disp, ov);
        }
        g_modern.display = !_stricmp(disp, "borderless") ? DISPLAY_BORDERLESS :
                           !_stricmp(disp, "fullscreen") ? DISPLAY_FULLSCREEN : DISPLAY_WINDOW;
        g_modern.width = iniInt(ov, "Width", 960, 1);
        g_modern.height = iniInt(ov, "Height", 540, 1);
        g_netCfg.winX = iniInt(ov, "WindowX", ((n - 1) & 1) * 970, 1);
        g_netCfg.winY = iniInt(ov, "WindowY", ((n - 1) >> 1) * 580, 1);
        {   /* the instance's own PlayerName (empty: the base ini's, else "<profile> N" from instance 2 on) */
            char raw[0x100];
            iniStr(ov, "PlayerName", raw, sizeof(raw), 1);
            if (raw[0])
                safeName(raw, g_netCfg.playerName, 10);
            modernIniGet("Language", "", raw, sizeof(raw), ov);     /* (not written) */
            if (raw[0])
                lstrcpynA(g_modern.language, raw, sizeof(g_modern.language));
        }
        logMsg("Network: instance %i: game port %i, log %s, overlay %s (%s %ix%i at %i,%i)", n, netGamePort(),
               s_logName, ov, disp, g_modern.width, g_modern.height, g_netCfg.winX, g_netCfg.winY);
    }
    logMsg("Network: NetPort=%i NetDiscoveryPort=%i PlayerName=\"%s\" PlayerName2=\"%s\" NetSessionName=\"%s\" NetBind=%s%s%s",
           g_netCfg.port, g_netCfg.discoveryPort, g_netCfg.playerName, g_netCfg.playerName2, g_netCfg.sessionName,
           g_netCfg.bindLoopback ? "loopback" : g_netCfg.bindAddr[0] ? g_netCfg.bindAddr : "any",
           g_netCfg.autoMode[0] ? ", test aid RCCARSRE_NETAUTO=" : "", g_netCfg.autoMode);
}
