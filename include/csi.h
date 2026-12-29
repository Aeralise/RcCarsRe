/* CREAT Studio images (.csi): csi* functions of RCCARS.exe (0x4414a0 - 0x445320, exported C++ names). */
#ifndef CSI_H
#define CSI_H

#define CSI_MAGIC 0x4353494du       /* 'MISC' as read little-endian */
#define CSI_MAX_MIPS 10

/* pixel formats (table 0x561188): id, bytes per pixel, channels, names, bit ranges */
enum {
    CSI_ARGB8888, CSI_ARGB4444, CSI_RGB888, CSI_A8, CSI_RGB332, CSI_RGB565, CSI_ARGB8332, CSI_ARGB1555,
    CSI_I8, CSI_AI44, CSI_AI88, CSI_FORMATS
};

/* modern: a mod's decoded picture without see-through pixels (modimg.c imgMakeCsi; reserved04 is 0 in the game's files) */
#define CSI_MOD_OPAQUE 0x5141504fu

typedef struct csiHEADER {          /* 0xa0 bytes, the file header */
    unsigned magic;                 /* +0x00 CSI_MAGIC */
    unsigned reserved04;
    unsigned headerSize;            /* +0x08 0xa0 */
    unsigned dataOffset;            /* +0x0c header + palette */
    unsigned width;                 /* +0x10 */
    unsigned height;                /* +0x14 */
    unsigned bpp;                   /* +0x18 bytes per pixel */
    unsigned mips;                  /* +0x1c 1..10, each a quarter of the one before */
    unsigned channels;              /* +0x20 */
    unsigned char names[8];         /* +0x24 'A' 'R' 'G' 'B' 'I' '1' '2' '3', most significant first */
    unsigned short ranges[8];       /* +0x2c low bit | high bit << 8, 0xffff = none */
    unsigned char reserved3c[0x64];
} csiHEADER;

typedef struct csiPICTURE {         /* 0xd0 bytes in the 32-bit original */
    csiHEADER h;                    /* +0x00 */
    unsigned paletteSize;           /* +0xa0 */
    unsigned char *palette;         /* +0xa4 */
    unsigned char *mip[CSI_MAX_MIPS]; /* +0xa8 */
} csiPICTURE;

typedef struct imPIXEL {            /* r, g, b, a in 0..1 */
    float r, g, b, a;
} imPIXEL;

csiPICTURE *csiCreateImage(const csiHEADER *h);                                 /* 0x4414a0 */
csiPICTURE *csiDuplicateImage(const csiPICTURE *p);                             /* 0x441550 */
void csiDestroyImage(csiPICTURE *p);                                            /* 0x441650 */
unsigned char *csiGetMipmap(csiPICTURE *p, int mip);                            /* 0x4416b0 */
int csiHeaderCheckFormat(const csiHEADER *h);                                   /* 0x4416e0 */
int csiGetRequestMem(const csiHEADER *h, int align);                            /* 0x441c20 */
void csiHeaderApplyFormat(csiHEADER *h, int format);                            /* 0x441cb0 */
void csiFillRect(csiPICTURE *p, int mip, int x, int y, int w, int h, const imPIXEL *px);  /* 0x442390 */
void csiFill(csiPICTURE *p, int mip, const imPIXEL *px);                        /* 0x442470 */
void csiGetImPixel(const csiPICTURE *p, int x, int y, int mip, imPIXEL *px);    /* 0x444230 */
unsigned csiHeaderMakePixelDWord(const csiHEADER *h, const imPIXEL *px);        /* 0x4448f0 */
csiPICTURE *csiLoadPicture(const char *path);                                   /* 0x444c50 */
csiPICTURE *csiLoadPictureMem(const unsigned char *buf, unsigned size);         /* its reading part */
int csiLoadHeader(const char *path, csiHEADER *h);                              /* 0x445140 */

/* for the renderer: one mip level as 32-bit B, G, R, A bytes (the driver's upload format) */
int csiToBGRA(const csiPICTURE *p, int mip, unsigned char *out, int pitch);

extern int g_csiError;              /* 0x57dcc0 */

#endif
