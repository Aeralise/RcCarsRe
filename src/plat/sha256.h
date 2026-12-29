/* SHA-256 in portable C (new code, 2026-11-17; src\plat\sha256.c) */
#ifndef SHA256_H
#define SHA256_H
void sha256(const void *data, unsigned size, unsigned char out[32]);
#endif
