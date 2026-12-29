/* The original's C runtime qsort (0x54645f), for the sorts whose order among equal elements is visible; see
 * src\core\crtsort.c. */
#ifndef CRTSORT_H
#define CRTSORT_H

#include <stddef.h>

typedef int (__cdecl *CRTSORTCMP)(const void *, const void *);

void crtQsort(void *base, size_t num, size_t width, CRTSORTCMP cmp);    /* 0x54645f */

#endif
