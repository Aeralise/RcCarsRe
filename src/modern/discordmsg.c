/* Discord Rich Presence: the IPC frames and their JSON (not in the original; include\discord.h). Plain C without
 * Windows calls, so harness\discordtest.c checks it in the 32-bit harness.
 * A frame is a little-endian {int32 opcode, int32 length} header and `length` bytes of UTF-8 JSON (opcodes: 0
 * handshake, 1 frame, 2 close, 3 ping, 4 pong). The JSON written here is the minimum the client needs; the answers are
 * only searched for a few keys (dcJsonGet), no full parser. */
#include <stdio.h>
#include <string.h>
#include "discord.h"

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static unsigned get32(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

int dcFrameEncode(unsigned char *out, int cap, int opcode, const char *json, int len)
{
    if (!out || len < 0 || cap < DC_FRAME_HEADER || len > cap - DC_FRAME_HEADER)
        return 0;
    put32(out, (unsigned)opcode);
    put32(out + 4, (unsigned)len);
    if (len)
        memcpy(out + DC_FRAME_HEADER, json, (size_t)len);
    return DC_FRAME_HEADER + len;
}

int dcFrameHeader(const unsigned char *in, int *opcode, int *len)
{
    unsigned n;
    if (!in)
        return 0;
    n = get32(in + 4);
    if (n > 0x7fffffffu)
        return 0;
    if (opcode)
        *opcode = (int)get32(in);
    if (len)
        *len = (int)n;
    return 1;
}

/* the raw text appended (no escaping) */
static int put(char *out, int cap, int *pos, const char *s)
{
    size_t n = strlen(s);
    if (*pos < 0 || (size_t)(cap - *pos) <= n)
        return 0;
    memcpy(out + *pos, s, n + 1);
    *pos += (int)n;
    return 1;
}

int dcJsonString(char *out, int cap, int *pos, const char *text)
{
    static const char hex[] = "0123456789abcdef";
    const unsigned char *s = (const unsigned char *)(text ? text : "");
    int p = *pos;
    if (p < 0 || p >= cap)
        return 0;
#define ADD(c) do { if (p + 1 >= cap) return 0; out[p++] = (char)(c); } while (0)
    ADD('"');
    for (; *s; s++) {
        unsigned c = *s;
        if (c == '"' || c == '\\') {
            ADD('\\');
            ADD(c);
        } else if (c == '\n') {
            ADD('\\');
            ADD('n');
        } else if (c == '\r') {
            ADD('\\');
            ADD('r');
        } else if (c == '\t') {
            ADD('\\');
            ADD('t');
        } else if (c < 0x20) {
            ADD('\\');
            ADD('u');
            ADD('0');
            ADD('0');
            ADD(hex[c >> 4]);
            ADD(hex[c & 15]);
        } else
            ADD(c);                     /* UTF-8 bytes as they are */
    }
    ADD('"');
#undef ADD
    out[p] = 0;
    *pos = p;
    return 1;
}

int dcHandshakeJson(char *out, int cap, const char *clientId)
{
    int pos = 0;
    if (!out || cap < 1)
        return 0;
    out[0] = 0;
    if (!put(out, cap, &pos, "{\"v\":1,\"client_id\":") || !dcJsonString(out, cap, &pos, clientId) ||
        !put(out, cap, &pos, "}"))
        return 0;
    return pos;
}

/* ,"key":"text" when the text is not empty; *first: no comma yet */
static int field(char *out, int cap, int *pos, int *first, const char *key, const char *text)
{
    if (!text || !text[0])
        return 1;
    if (!*first && !put(out, cap, pos, ","))
        return 0;
    *first = 0;
    return put(out, cap, pos, "\"") && put(out, cap, pos, key) && put(out, cap, pos, "\":") &&
           dcJsonString(out, cap, pos, text);
}

static int number(char *out, int cap, int *pos, long long v)
{
    char s[24];
    sprintf(s, "%lld", v);
    return put(out, cap, pos, s);
}

static int activity(char *out, int cap, int *pos, const DCACTIVITY *a)
{
    int first = 1, f;
    if (!put(out, cap, pos, "{"))
        return 0;
    if (!field(out, cap, pos, &first, "details", a->details) || !field(out, cap, pos, &first, "state", a->state))
        return 0;
    if (a->startTime > 0) {
        if (!put(out, cap, pos, first ? "\"timestamps\":{\"start\":" : ",\"timestamps\":{\"start\":") ||
            !number(out, cap, pos, a->startTime) || !put(out, cap, pos, "}"))
            return 0;
        first = 0;
    }
    if (a->largeImage[0] || a->largeText[0] || a->smallImage[0] || a->smallText[0]) {
        if (!put(out, cap, pos, first ? "\"assets\":{" : ",\"assets\":{"))
            return 0;
        first = 0;
        f = 1;
        if (!field(out, cap, pos, &f, "large_image", a->largeImage) ||
            !field(out, cap, pos, &f, "large_text", a->largeText) ||
            !field(out, cap, pos, &f, "small_image", a->smallImage) ||
            !field(out, cap, pos, &f, "small_text", a->smallText) || !put(out, cap, pos, "}"))
            return 0;
    }
    if (a->partyId[0] || (a->partySize > 0 && a->partyMax > 0)) {     /* (the multiplayer: unused so far) */
        if (!put(out, cap, pos, first ? "\"party\":{" : ",\"party\":{"))
            return 0;
        first = 0;
        f = 1;
        if (!field(out, cap, pos, &f, "id", a->partyId))
            return 0;
        if (a->partySize > 0 && a->partyMax > 0) {
            if (!put(out, cap, pos, f ? "\"size\":[" : ",\"size\":[") || !number(out, cap, pos, a->partySize) ||
                !put(out, cap, pos, ",") || !number(out, cap, pos, a->partyMax) || !put(out, cap, pos, "]"))
                return 0;
        }
        if (!put(out, cap, pos, "}"))
            return 0;
    }
    if (a->joinSecret[0] || a->matchSecret[0]) {
        if (!put(out, cap, pos, first ? "\"secrets\":{" : ",\"secrets\":{"))
            return 0;
        first = 0;
        f = 1;
        if (!field(out, cap, pos, &f, "join", a->joinSecret) || !field(out, cap, pos, &f, "match", a->matchSecret) ||
            !put(out, cap, pos, "}"))
            return 0;
    }
    if (!put(out, cap, pos, first ? "\"instance\":" : ",\"instance\":") ||
        !put(out, cap, pos, a->instance ? "true}" : "false}"))
        return 0;
    return 1;
}

int dcActivityJson(char *out, int cap, const DCACTIVITY *a, unsigned pid, unsigned nonce)
{
    char s[24];
    int pos = 0;
    if (!out || cap < 1)
        return 0;
    out[0] = 0;
    sprintf(s, "%u", pid);
    if (!put(out, cap, &pos, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":") || !put(out, cap, &pos, s))
        return 0;
    if (a && (!put(out, cap, &pos, ",\"activity\":") || !activity(out, cap, &pos, a)))
        return 0;
    sprintf(s, "%u", nonce);
    if (!put(out, cap, &pos, "},\"nonce\":\"") || !put(out, cap, &pos, s) || !put(out, cap, &pos, "\"}"))
        return 0;
    return pos;
}

int dcSubscribeJson(char *out, int cap, const char *evt, unsigned nonce)
{
    char s[24];
    int pos = 0;
    if (!out || cap < 1)
        return 0;
    out[0] = 0;
    sprintf(s, "%u", nonce);
    if (!put(out, cap, &pos, "{\"cmd\":\"SUBSCRIBE\",\"args\":{},\"evt\":") || !dcJsonString(out, cap, &pos, evt) ||
        !put(out, cap, &pos, ",\"nonce\":\"") || !put(out, cap, &pos, s) || !put(out, cap, &pos, "\"}"))
        return 0;
    return pos;
}

int dcJoinReplyJson(char *out, int cap, int accept, const char *userId, unsigned nonce)
{
    char s[24];
    int pos = 0;
    if (!out || cap < 1)
        return 0;
    out[0] = 0;
    sprintf(s, "%u", nonce);
    if (!put(out, cap, &pos, accept ? "{\"cmd\":\"SEND_ACTIVITY_JOIN_INVITE\"" : "{\"cmd\":\"CLOSE_ACTIVITY_JOIN_REQUEST\"") ||
        !put(out, cap, &pos, ",\"args\":{\"user_id\":") || !dcJsonString(out, cap, &pos, userId) ||
        !put(out, cap, &pos, "},\"nonce\":\"") || !put(out, cap, &pos, s) || !put(out, cap, &pos, "\"}"))
        return 0;
    return pos;
}

int dcJsonGet(const char *json, const char *key, char *out, int cap)
{
    char pat[64];
    const char *p;
    int n = 0;
    if (!json || !key || !out || cap < 1 || strlen(key) > sizeof(pat) - 4)
        return 0;
    out[0] = 0;
    sprintf(pat, "\"%s\"", key);
    for (p = strstr(json, pat); p; p = strstr(p + 1, pat)) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
            q++;
        if (*q != ':')
            continue;                   /* a string value that happens to read "key" */
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
            q++;
        if (*q == '"') {
            for (q++; *q && *q != '"'; q++) {
                char c = *q;
                if (c == '\\' && q[1]) {
                    q++;
                    c = *q == 'n' ? '\n' : *q == 't' ? '\t' : *q == 'r' ? '\r' : *q;
                }
                if (n + 1 < cap)
                    out[n++] = c;
            }
        } else {
            while (*q && *q != ',' && *q != '}' && *q != ']' && *q != ' ') {
                if (n + 1 < cap)
                    out[n++] = *q;
                q++;
            }
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}
