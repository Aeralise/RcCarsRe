/* Tests of the Discord Rich Presence's frames and JSON (src\modern\discordmsg.c; not a function of the original, so
 * checked against hand-written expected bytes / texts):
 *   dcFrameEncode  the handshake frame's header (opcode 0, the length, little-endian) and payload; a frame that does
 *                  not fit is refused; dcFrameHeader reads the header back
 *   dcJsonString   quotes, backslashes, control characters (\n, \u0001) escaped, UTF-8 bytes kept
 *   dcActivityJson a race activity (details, state, timestamps, assets) and a menu one, the exact text; the party and
 *                  secrets only when set; a NULL activity clears; too small a buffer fails
 *   dcJsonGet      READY / ERROR answers: cmd, evt, nonce, code, message */
#include <stdio.h>
#include <string.h>
#include "discord.h"

static int report(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", name, calls, calls - bad, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

static int same(const char *got, const char *want)
{
    if (!strcmp(got, want))
        return 1;
    printf("  got:  %s\n  want: %s\n", got, want);
    return 0;
}

int test_discord(int iters)
{
    unsigned char fr[256];
    char js[1024], v[64];
    DCACTIVITY a;
    long calls = 0, bad = 0;
    int fails = 0, n, op, len, pos;
    (void)iters;

    /* the frames */
    n = dcHandshakeJson(js, sizeof(js), "1571370043525038261");
    calls++, bad += !same(js, "{\"v\":1,\"client_id\":\"1571370043525038261\"}") || n != (int)strlen(js);
    n = dcFrameEncode(fr, sizeof(fr), DC_OP_HANDSHAKE, js, (int)strlen(js));
    calls++, bad += n != 8 + (int)strlen(js) || fr[0] || fr[1] || fr[2] || fr[3] || fr[4] != strlen(js) || fr[5] ||
                    fr[6] || fr[7] || memcmp(fr + 8, js, strlen(js));
    calls++, bad += !dcFrameHeader(fr, &op, &len) || op != 0 || len != (int)strlen(js);
    n = dcFrameEncode(fr, sizeof(fr), DC_OP_PONG, "x", 1);
    calls++, bad += n != 9 || fr[0] != 4 || fr[4] != 1 || fr[8] != 'x';
    fr[4] = 0x34, fr[5] = 0x12;
    calls++, bad += !dcFrameHeader(fr, &op, &len) || op != 4 || len != 0x1234;
    calls++, bad += dcFrameEncode(fr, 20, DC_OP_FRAME, js, 13) != 0;     /* 8 + 13 > 20 */
    fails += report("dcFrameEncode", calls, bad);

    /* escaping */
    calls = bad = 0;
    pos = 0;
    calls++, bad += !dcJsonString(js, sizeof(js), &pos, "a\"b\\c\nd\x01" "e \xc2\xb7 \xd0\x9a") ||
                    !same(js, "\"a\\\"b\\\\c\\nd\\u0001e \xc2\xb7 \xd0\x9a\"") || pos != (int)strlen(js);
    pos = 0;
    calls++, bad += dcJsonString(js, 5, &pos, "abcd") != 0;               /* "abcd" + quotes + 0 > 5 */
    fails += report("dcJsonString", calls, bad);

    /* activities */
    calls = bad = 0;
    memset(&a, 0, sizeof(a));
    strcpy(a.details, "Quick Race \xc2\xb7 VR");
    strcpy(a.state, "Surf \xc2\xb7 Lap 2/5 \xc2\xb7 Place 3/6");
    a.startTime = 1763200000;
    strcpy(a.largeImage, "beach_1");
    strcpy(a.largeText, "Surf");
    strcpy(a.smallImage, "icon");
    strcpy(a.smallText, "RC Cars");
    n = dcActivityJson(js, sizeof(js), &a, 1234, 7);
    calls++, bad += n != (int)strlen(js) ||
                    !same(js, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":1234,\"activity\":{\"details\":\"Quick Race "
                              "\xc2\xb7 VR\",\"state\":\"Surf \xc2\xb7 Lap 2/5 \xc2\xb7 Place 3/6\",\"timestamps\":"
                              "{\"start\":1763200000},\"assets\":{\"large_image\":\"beach_1\",\"large_text\":\"Surf\","
                              "\"small_image\":\"icon\",\"small_text\":\"RC Cars\"},\"instance\":false}},"
                              "\"nonce\":\"7\"}");
    memset(&a, 0, sizeof(a));
    strcpy(a.details, "In the menus");
    strcpy(a.largeImage, "icon");
    strcpy(a.largeText, "RC Cars");
    dcActivityJson(js, sizeof(js), &a, 1, 2);
    calls++, bad += !same(js, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":1,\"activity\":{\"details\":\"In the menus\","
                              "\"assets\":{\"large_image\":\"icon\",\"large_text\":\"RC Cars\"},\"instance\":false}},"
                              "\"nonce\":\"2\"}");
    strcpy(a.partyId, "p1");
    a.partySize = 2, a.partyMax = 4;
    strcpy(a.joinSecret, "j");
    dcActivityJson(js, sizeof(js), &a, 1, 3);
    calls++, bad += !strstr(js, ",\"party\":{\"id\":\"p1\",\"size\":[2,4]},\"secrets\":{\"join\":\"j\"},\"instance\"");
    a.instance = 1;
    dcActivityJson(js, sizeof(js), &a, 1, 3);
    calls++, bad += !strstr(js, "\"secrets\":{\"join\":\"j\"},\"instance\":true}}");
    a.instance = 0;
    dcActivityJson(js, sizeof(js), NULL, 9, 4);
    calls++, bad += !same(js, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":9},\"nonce\":\"4\"}");
    calls++, bad += dcActivityJson(js, 40, &a, 1, 5) != 0;
    fails += report("dcActivityJson", calls, bad);

    /* the join's commands */
    calls = bad = 0;
    n = dcSubscribeJson(js, sizeof(js), "ACTIVITY_JOIN", 5);
    calls++, bad += n != (int)strlen(js) ||
                    !same(js, "{\"cmd\":\"SUBSCRIBE\",\"args\":{},\"evt\":\"ACTIVITY_JOIN\",\"nonce\":\"5\"}");
    dcJoinReplyJson(js, sizeof(js), 1, "123456789", 6);
    calls++, bad += !same(js, "{\"cmd\":\"SEND_ACTIVITY_JOIN_INVITE\",\"args\":{\"user_id\":\"123456789\"},"
                              "\"nonce\":\"6\"}");
    dcJoinReplyJson(js, sizeof(js), 0, "42", 7);
    calls++, bad += !same(js, "{\"cmd\":\"CLOSE_ACTIVITY_JOIN_REQUEST\",\"args\":{\"user_id\":\"42\"},\"nonce\":\"7\"}");
    calls++, bad += dcSubscribeJson(js, 20, "ACTIVITY_JOIN", 1) != 0;
    strcpy(js, "{\"cmd\":\"DISPATCH\",\"data\":{\"secret\":\"rcre1:10.0.0.2:2302:0000abcd\"},\"evt\":\"ACTIVITY_JOIN\","
               "\"nonce\":null}");
    calls++, bad += !dcJsonGet(js, "secret", v, sizeof(v)) || !same(v, "rcre1:10.0.0.2:2302:0000abcd");
    strcpy(js, "{\"cmd\":\"DISPATCH\",\"data\":{\"user\":{\"id\":\"53908232506183680\",\"username\":\"Friend\","
               "\"discriminator\":\"0\",\"avatar\":null}},\"evt\":\"ACTIVITY_JOIN_REQUEST\",\"nonce\":null}");
    calls++, bad += !dcJsonGet(js, "id", v, sizeof(v)) || !same(v, "53908232506183680");
    calls++, bad += !dcJsonGet(js, "username", v, sizeof(v)) || !same(v, "Friend");
    fails += report("dcSubscribe/JoinReply", calls, bad);

    /* answers */
    calls = bad = 0;
    strcpy(js, "{\"cmd\":\"DISPATCH\",\"data\":{\"v\":1,\"config\":{\"cdn_host\":\"cdn.discordapp.com\"}},"
               "\"evt\":\"READY\",\"nonce\":null}");
    calls++, bad += !dcJsonGet(js, "cmd", v, sizeof(v)) || !same(v, "DISPATCH");
    calls++, bad += !dcJsonGet(js, "evt", v, sizeof(v)) || !same(v, "READY");
    calls++, bad += !dcJsonGet(js, "v", v, sizeof(v)) || !same(v, "1");
    calls++, bad += !dcJsonGet(js, "nonce", v, sizeof(v)) || !same(v, "null");
    calls++, bad += dcJsonGet(js, "missing", v, sizeof(v)) != 0;
    strcpy(js, "{\"cmd\":\"SET_ACTIVITY\",\"data\":{\"code\":4000,\"message\":\"child \\\"activity\\\" fails\"},"
               "\"evt\":\"ERROR\",\"nonce\":\"12\"}");
    calls++, bad += !dcJsonGet(js, "code", v, sizeof(v)) || !same(v, "4000");
    calls++, bad += !dcJsonGet(js, "message", v, sizeof(v)) || !same(v, "child \"activity\" fails");
    calls++, bad += !dcJsonGet(js, "nonce", v, sizeof(v)) || !same(v, "12");
    fails += report("dcJsonGet", calls, bad);
    return fails;
}
