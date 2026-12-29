/* The original's C runtime qsort (Visual C++ 6.0 CRT, 0x54645f with its helpers 0x5465b3 / 0x546601), ported from
 * the disassembly. The sort is not stable, so where the comparator returns 0 the order of the result depends on the
 * algorithm: callers whose result is visible (the blended objects' draw order, src\render\rend.c blendSort) use
 * this instead of the build's own qsort. Compared with the original on random arrays full of ties in
 * harness\objtest.c. */
#include <stddef.h>
#include "crtsort.h"

#define CUTOFF 8                    /* 0x5464aa: up to 8 elements go to the short sort */

/* @ 0x546601  swap two elements byte by byte (nothing when they are the same element) */
static void swapBytes(char *a, char *b, size_t width)
{
    char t;
    if (a == b)
        return;
    while (width--) {
        t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

/* @ 0x5465b3  selection sort: the largest of lo .. hi (the first one of equals: a later element replaces the
 * maximum only when it compares greater) is swapped to hi, then hi moves down */
static void shortSort(char *lo, char *hi, size_t width, CRTSORTCMP cmp)
{
    char *p, *max;
    while (hi > lo) {
        max = lo;
        for (p = lo + width; p <= hi; p += width)
            if (cmp(p, max) > 0)
                max = p;
        swapBytes(max, hi, width);
        hi -= width;
    }
}

/* @ 0x54645f  qsort(base, num, width, cmp) */
void crtQsort(void *base, size_t num, size_t width, CRTSORTCMP cmp)
{
    char *lo, *hi, *mid, *loguy, *higuy;
    char *lostk[30], *histk[30];    /* ebp - 0xf8, ebp - 0x80 */
    size_t size;
    int stkptr = 0;                 /* ebp - 4 */

    if (num < 2 || width == 0)
        return;
    lo = (char *)base;
    hi = (char *)base + width * (num - 1);
    for (;;) {
        size = (size_t)(hi - lo) / width + 1;
        if (size <= CUTOFF) {
            shortSort(lo, hi, width, cmp);
        } else {
            mid = lo + (size / 2) * width;
            swapBytes(mid, lo, width);      /* the middle element is the pivot, kept at lo */
            loguy = lo;
            higuy = hi + width;
            for (;;) {
                do
                    loguy += width;
                while (loguy <= hi && cmp(loguy, lo) <= 0);
                do
                    higuy -= width;
                while (higuy > lo && cmp(higuy, lo) >= 0);
                if (higuy < loguy)
                    break;
                swapBytes(loguy, higuy, width);
            }
            swapBytes(lo, higuy, width);
            /* 0x54653b: the larger part is put on the stack, the smaller one is sorted next */
            if ((ptrdiff_t)(higuy - 1 - lo) >= (ptrdiff_t)(hi - loguy)) {
                if (lo + width < higuy) {
                    lostk[stkptr] = lo;
                    histk[stkptr] = higuy - width;
                    stkptr++;
                }
                if (loguy < hi) {
                    lo = loguy;
                    continue;
                }
            } else {
                if (loguy < hi) {
                    lostk[stkptr] = loguy;
                    histk[stkptr] = hi;
                    stkptr++;
                }
                if (lo + width < higuy) {
                    hi = higuy - width;
                    continue;
                }
            }
        }
        if (--stkptr < 0)                   /* 0x5464bd */
            return;
        lo = lostk[stkptr];
        hi = histk[stkptr];
    }
}
