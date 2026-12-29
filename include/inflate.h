/* A small raw DEFLATE (RFC 1951) decoder and CRC-32, for the mods' .zip files (src\modern\modfs.c). Not in the
 * original game: a modern addition (no downloaded library). */
#ifndef INFLATE_H
#define INFLATE_H

#include <stddef.h>

/* the raw deflate stream src (srcLen bytes) into dst (dstLen bytes of room); *outLen = the bytes written.
 * 1 ok (the final block was reached), 0 a damaged stream or not enough room */
int infRaw(const unsigned char *src, size_t srcLen, unsigned char *dst, size_t dstLen, size_t *outLen);

/* CRC-32 (the zip / PNG polynomial 0xedb88320), crc = 0 for a new sum */
unsigned infCrc32(unsigned crc, const void *data, size_t len);

/* the fixed Huffman codes and the CRC table built (otherwise at their first use): call it before more than one
 * thread inflates (src\modern\texpar.c) */
void infInit(void);

#endif
