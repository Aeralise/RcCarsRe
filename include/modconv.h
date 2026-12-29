/* The format converters of the mod support (not in the original game): src\modern\modimg.c (pictures to .csi),
 * src\modern\modsnd.c (sounds to RIFF WAVE PCM), src\sound\oggdec.c (Ogg Vorbis through third_party\stb). */
#ifndef MODCONV_H
#define MODCONV_H

#include <stddef.h>

/* a PNG (or any picture WIC reads) as w x h B, G, R, A bytes (memAlloc'ed); 1 ok */
int imgWicDecode(const void *data, size_t size, int *w, int *h, unsigned char **bgra, char *err, int errSize);
/* 1 a Radiance .hdr, 2 an OpenEXR .exr (by the first bytes), 0 neither */
int imgIsHdr(const void *data, size_t size);
/* a high dynamic range picture (.hdr, .exr) as w x h B, G, R, A bytes (memAlloc'ed): automatic exposure, a soft
 * shoulder, sRGB (src\modern\modimg.c); 1 ok */
int imgHdrDecode(const void *data, size_t size, int *w, int *h, unsigned char **bgra, char *err, int errSize);
/* a .csi file (ARGB8888) of the levels (level i: max(1, w >> i) x max(1, h >> i) B, G, R, A pixels); the levels
 * the file has fewer of than the .csi can hold are made by a 2 x 2 box filter. memAlloc'ed, *size its bytes */
void *imgMakeCsi(int w, int h, unsigned char *const *levels, int nLevels, unsigned *size);

/* any accepted sound (RIFF WAVE of any PCM / float layout, Sun .au, MP3 / WMA / AAC .. through Media Foundation,
 * Ogg Vorbis) as a RIFF WAVE PCM the game's DirectSound loader plays (8 / 16 bit, 1 / 2 channels, 100 .. 200000 Hz);
 * a file that is already such a WAVE comes back unchanged (*converted 0). memAlloc'ed, NULL with err set */
void *sndMakeWave(const unsigned char *data, size_t size, const char *ext, unsigned *outSize, int *converted,
                  char *err, int errSize);
void sndConvTerm(void);

/* Ogg Vorbis to interleaved 16-bit samples (malloc'ed, free with oggFree): the frames, -1 on failure */
int oggDecode(const unsigned char *data, int size, int *channels, int *rate, short **out);
void oggFree(void *p);

#endif
