/* Ogg Vorbis for mod sounds (not in the original game; src\modern\modsnd.c): third_party\stb\stb_vorbis.c (v1.24,
 * Sean Barrett, public domain / MIT; downloaded with the user's approval 2026-11-15, the file is not edited) built
 * as this translation unit, with its own warnings silenced here so the game build stays warning-free. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#pragma warning(push)
#pragma warning(disable : 4244 4245 4456 4457 4701 4703 4100 4127 4189 4204 4267 4305 4996)
#include "../../third_party/stb/stb_vorbis.c"
#pragma warning(pop)
#include "modconv.h"

int oggDecode(const unsigned char *data, int size, int *channels, int *rate, short **out)
{
    *out = NULL;
    return stb_vorbis_decode_memory(data, size, channels, rate, out);
}

void oggFree(void *p)
{
    free(p);
}
