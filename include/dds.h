/* DirectDraw Surface (.dds) reader for mod textures (src\modern\dds.c). Not in the original game: a modern
 * addition. Every format is decoded to 32-bit B, G, R, A bytes (the renderer's upload format, csiToBGRA). */
#ifndef DDS_H
#define DDS_H

#include <stddef.h>

#define DDS_MAX_MIPS 16

typedef struct DDSIMAGE {
    int width, height;              /* of level 0 */
    int mips;                       /* levels kept, 1 .. DDS_MAX_MIPS */
    int faces;                      /* 1, or 6 for a cube map (+X, -X, +Y, -Y, +Z, -Z) */
    const char *format;             /* a name for the log ("BC1", "BC7", "A8R8G8B8" ..) */
    unsigned char *level[6][DDS_MAX_MIPS];  /* B, G, R, A rows of max(1, w >> i) x max(1, h >> i) pixels */
} DDSIMAGE;

/* 1 ok; 0 not a DDS file or an unsupported format (err: why) */
int ddsDecode(const unsigned char *buf, size_t size, DDSIMAGE *out, char *err, int errSize);
void ddsFree(DDSIMAGE *img);

/* one 4 x 4 block to 16 R, G, B, A pixels (for the tests): kind 1 BC1, 2 BC2, 3 BC3, 4 BC4, 5 BC5, 7 BC7 */
void ddsDecodeBlock(int kind, const unsigned char *block, unsigned char rgba[64]);

#endif
