/* RCCars.crs (src\core\crsfile.c): the game's own configuration files, written by the original's 0x403f40, are read
 * and written again by the rebuild: the bytes must come back unchanged (the files are only read). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crsfile.h"

int test_crs(int iters)
{
    static const char *files[] = {"..\\..\\RCCars.crs", "..\\..\\RCCars.crs.bak",
                                  "F:\\SteamLibrary\\steamapps\\common\\RCCars\\RCCars.crs",
                                  "F:\\SteamLibrary\\steamapps\\common\\RCCars\\RCCars.crs.bak"};
    long calls = 0, bad = 0;
    int i;
    (void)iters;
    for (i = 0; i < (int)(sizeof(files) / sizeof(files[0])); i++) {
        FILE *f = fopen(files[i], "rb");
        unsigned char *d, *w;
        unsigned n, wn = 0;
        long size;
        CRSDOC *doc;
        if (!f)
            continue;
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        d = (unsigned char *)malloc((size_t)size + 1);
        n = (unsigned)fread(d, 1, (size_t)size, f);
        fclose(f);
        calls++;
        doc = crsParse(d, n);
        w = doc ? crsWrite(doc, &wn) : NULL;
        if (!w || wn != n || memcmp(w, d, n)) {
            printf("  %s: %u bytes written again as %u, or different\n", files[i], n, wn);
            bad++;
        }
        /* a value changed and written: read back the same */
        if (doc) {
            CRSVAR *v = crsVar(doc, "Player", "Name", 1);
            unsigned char *w2;
            unsigned n2;
            CRSDOC *back;
            crsSetData(v, 2, "Tester", 7);
            w2 = crsWrite(doc, &n2);
            back = w2 ? crsParse(w2, n2) : NULL;
            v = back ? crsVar(back, "Player", "Name", 0) : NULL;
            calls++;
            if (!v || v->type != 2 || v->size != 7 || strcmp((const char *)v->data, "Tester"))
                bad++;
            crsFree(back);
            free(w2);
        }
        crsFree(doc);
        free(w);
        free(d);
    }
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", "crsWrite (0x403f40)", calls, calls - bad, bad,
           bad || !calls ? "FAIL" : "ok");
    return bad || !calls ? 1 : 0;
}
