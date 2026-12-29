/* Discord Rich Presence (RcCarsRe.ini [Discord] Discord / DiscordAppId / DiscordLanguage; not in the original).
 * src\modern\discord.c talks to the Discord desktop client over its local IPC pipe (\\.\pipe\discord-ipc-0 .. 9) on
 * a worker thread; src\modern\discordmsg.c builds and reads the frames and their JSON (plain C, no Windows calls,
 * tested by harness\discordtest.c). See rebuild\README.md (Discord). */
#ifndef DISCORD_H
#define DISCORD_H

/* the IPC opcodes */
enum { DC_OP_HANDSHAKE = 0, DC_OP_FRAME = 1, DC_OP_CLOSE = 2, DC_OP_PING = 3, DC_OP_PONG = 4 };

#define DC_FRAME_HEADER 8               /* little-endian {int32 opcode, int32 length} before the UTF-8 JSON */
#define DC_TEXT_MAX 128                 /* Discord's limit of an activity string */

/* one activity; empty strings / zero values are left out of the JSON */
typedef struct DCACTIVITY {
    char details[DC_TEXT_MAX * 2];      /* UTF-8 (a Cyrillic letter is 2 bytes; Discord counts characters) */
    char state[DC_TEXT_MAX * 2];
    char largeImage[32], largeText[DC_TEXT_MAX * 2];
    char smallImage[32], smallText[DC_TEXT_MAX * 2];
    long long startTime;                /* timestamps.start, Unix seconds (0: none) */
    /* the network game (NetDiscordJoin): its session as the party, the join secret (netupnp.c's "rcre1:...") */
    char partyId[64];                   /* party.id */
    int partySize, partyMax;            /* party.size [size, max] (0: none) */
    char joinSecret[64];                /* secrets.join */
    char matchSecret[64];               /* secrets.match */
    int instance;                       /* "instance": true while in a network session */
} DCACTIVITY;

/* ---- discordmsg.c (pure) ---- */
/* a frame: the header and the payload into out; the frame's size, 0 when it does not fit */
int dcFrameEncode(unsigned char *out, int cap, int opcode, const char *json, int len);
/* the header of in[0 .. 7]: 1 with *opcode / *len */
int dcFrameHeader(const unsigned char *in, int *opcode, int *len);
/* a JSON string literal (quoted, escaped) of the UTF-8 text appended at out[*pos]; 0 when it does not fit */
int dcJsonString(char *out, int cap, int *pos, const char *text);
/* {"v":1,"client_id":"<id>"}; its length, 0 when it does not fit */
int dcHandshakeJson(char *out, int cap, const char *clientId);
/* {"cmd":"SET_ACTIVITY","args":{"pid":<pid>,"activity":{...}},"nonce":"<nonce>"}; a NULL activity clears it */
int dcActivityJson(char *out, int cap, const DCACTIVITY *a, unsigned pid, unsigned nonce);
/* {"cmd":"SUBSCRIBE","args":{},"evt":"<evt>","nonce":"<nonce>"} */
int dcSubscribeJson(char *out, int cap, const char *evt, unsigned nonce);
/* an "Ask to join" answered: SEND_ACTIVITY_JOIN_INVITE (accept) or CLOSE_ACTIVITY_JOIN_REQUEST with the user id */
int dcJoinReplyJson(char *out, int cap, int accept, const char *userId, unsigned nonce);
/* the first value of "key": a string's text (unescaped as far as \" \\ \/ go) or a bare token (number, null,
 * true); 1 when found */
int dcJsonGet(const char *json, const char *key, char *out, int cap);

/* ---- discord.c ---- */
void discordInit(void);                 /* after the language table (crsLoadLanguage); nothing with Discord=0 */
void discordTick(void);                 /* once a frame (gmFrameTick): the presence from the game's state */
void discordTerm(void);                 /* before the log closes: the worker stops, the pipe closes */
int discordJoinAnswer(const void *param);   /* the lobby's box answer (0x266): 1 when it was the "Ask to join" box */

#endif
