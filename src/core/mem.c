/* Memory wrappers of the game (0x402aa0 - 0x402b00) over the C runtime heap. */
#include <stdlib.h>
#include <string.h>
#include "rc_base.h"
#include "mem.h"

/* @ 0x402aa0 */
void *memAlloc(size_t size)
{
    return malloc(size);
}

/* @ 0x402ab0 */
void *memCalloc(size_t n, size_t size)
{
    return calloc(n, size);
}

/* @ 0x402ad0 */
void memFree(void *p)
{
    free(p);
}

/* @ 0x402ae0 */
void *memRealloc(void *p, size_t size)
{
    return realloc(p, size);
}

/* @ 0x402b00 */
char *memStrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)memAlloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}
