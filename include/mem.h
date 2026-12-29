/* Memory wrappers (0x402aa0 - 0x402b00). */
#ifndef MEM_H
#define MEM_H

#include <stddef.h>

void *memAlloc(size_t size);
void *memCalloc(size_t n, size_t size);
void memFree(void *p);
void *memRealloc(void *p, size_t size);
char *memStrdup(const char *s);

#endif
