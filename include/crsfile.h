/* RCCars.crs, the configuration file (src\core\crsfile.c): read into a document that keeps the file's order, written
 * back by the port of 0x403f40. */
#ifndef CRSFILE_H
#define CRSFILE_H

typedef struct CRSVAR {
    char name[0x20];                /* +0x00 */
    unsigned short type;            /* +0x20 1 dword, 2 string, 3 binary, 4 dword, 5 / 6 data */
    unsigned short size;            /* +0x22 the data's bytes (a string: with its zero) */
    unsigned cap;                   /* +0x2c (a string: its room) */
    unsigned char *data;            /* +0x24 the value (types 1 / 4: 4 bytes) */
    struct CRSVAR *next;            /* +0x3c */
} CRSVAR;

typedef struct CRSSECT {
    char name[0x20];                /* +0x00 */
    CRSVAR *vars;                   /* +0x20 */
    struct CRSSECT *next;           /* +0x28 */
} CRSSECT;

typedef struct CRSDOC {
    unsigned version;               /* the second dword (0x20000) */
    char title[0x80];               /* +0x04 */
    char comment[0x80];             /* +0x84 */
    CRSSECT *sects;                 /* +0x104 */
} CRSDOC;

CRSDOC *crsParse(const unsigned char *d, unsigned size);    /* NULL when it is not a CSRC file */
unsigned char *crsWrite(const CRSDOC *doc, unsigned *size); /* 0x403f40's bytes (malloc'ed) */
void crsFree(CRSDOC *doc);
CRSSECT *crsSection(CRSDOC *doc, const char *name, int create);
CRSVAR *crsVar(CRSDOC *doc, const char *sect, const char *name, int create);
int crsSetData(CRSVAR *v, unsigned type, const void *data, unsigned size);

#endif
