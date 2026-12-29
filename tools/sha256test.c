/* Test of src\plat\sha256.c (new code, 2026-11-17): the FIPS 180-4 example vectors and, on Windows, BCrypt's
 * SHA-256 of messages of every length 0 .. 300 (the padding's edge cases). Build: tools\build_sha256test.bat. */
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include "../src/plat/sha256.h"

static int check(const char *msg, const char *hex)
{
    unsigned char h[32];
    char s[65];
    int i;
    sha256(msg, (unsigned)strlen(msg), h);
    for (i = 0; i < 32; i++)
        sprintf(s + 2 * i, "%02x", h[i]);
    printf("%s  \"%.20s\"\n", strcmp(s, hex) ? "FAIL" : "ok  ", msg);
    return !strcmp(s, hex);
}

int main(void)
{
    int ok = 1, n, fails = 0;
    unsigned char buf[300], a[32], b[32];
    BCRYPT_ALG_HANDLE alg = NULL;
    ok &= check("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    ok &= check("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    ok &= check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0);
    for (n = 0; n < 300; n++) {
        buf[n] = (unsigned char)(n * 37 + 11);
        sha256(buf, (unsigned)n, a);
        BCryptHash(alg, NULL, 0, buf, (ULONG)n, b, 32);
        if (memcmp(a, b, 32))
            fails++;
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    printf("lengths 0 .. 299 against BCrypt: %d differ\n", fails);
    return ok && !fails ? 0 : 1;
}
