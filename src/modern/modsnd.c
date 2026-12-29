/* Mod sounds (not in the original game; src\modern\modfs.c): any accepted sound file as the RIFF WAVE PCM the game's
 * DirectSound loader takes (snd.c waveLoad: WAVE_FORMAT_PCM, played as it is). Read here: RIFF WAVE with PCM of 8 /
 * 16 / 24 / 32 bits, IEEE float of 32 / 64 bits, WAVE_FORMAT_EXTENSIBLE of those, any number of channels,
 * Microsoft ADPCM (mono / stereo, decoded here: Media Foundation has no decoder for it); Sun / NeXT
 * .au (.snd: mu-law, A-law, 8 .. 32-bit PCM, float); Ogg Vorbis (src\sound\oggdec.c, third_party\stb\stb_vorbis.c);
 * everything else (MP3, other WAVE codecs, WMA, AAC ..) through Media Foundation's source reader (Windows' own
 * decoders). No length limit. The result: 16-bit PCM, mono or stereo (more channels are mixed down: the odd ones
 * to the left, the even ones to the right, a centre channel to both, the LFE left out), at the file's rate when
 * DirectSound takes it (100 .. 200000 Hz), else resampled to 48000 Hz. A WAVE that already is 8 / 16-bit mono /
 * stereo PCM of such a rate comes back byte for byte. */
#define COBJMACROS
#include <windows.h>
#ifdef _WIN32
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#else
/* (Linux) the formats Media Foundation decodes on Windows: MP3 through dr_mp3 (its implementation is in
 * src\sound\musmix.c), other WAVE codecs (IMA ADPCM, mu-law, A-law ...) through dr_wav; WMA / AAC are not read */
#include "dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#endif
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "mem.h"
#include "modconv.h"

static int s_mfStarted;

static void setErr(char *err, int size, const char *msg, unsigned long v)
{
    if (err && size > 0) {
        _snprintf(err, (size_t)size, msg, v);
        err[size - 1] = 0;
    }
}

static unsigned rd16(const unsigned char *p)
{
    return p[0] | p[1] << 8;
}

static unsigned rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static unsigned be32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static void wr16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void wr32(unsigned char *p, unsigned v)
{
    wr16(p, v & 0xffff);
    wr16(p + 2, v >> 16);
}

/* 16-bit PCM WAVE of float samples (frames x ch interleaved, -1 .. 1) */
static void *makeWave(const float *s, size_t frames, int ch, unsigned rate, unsigned *outSize, char *err, int errSize)
{
    int oc = ch > 2 ? 2 : ch, i;
    unsigned orate = rate >= 100 && rate <= 200000 ? rate : 48000;
    size_t oframes = rate == orate ? frames : (size_t)((double)frames * orate / rate), f, bytes;
    unsigned char *w;
    short *d;
    if (ch < 1 || !rate) {
        setErr(err, errSize, "no channels or no rate", 0);
        return NULL;
    }
    bytes = oframes * (size_t)oc * 2;
    if (bytes > 0x7ffffff0u - 64 || !(w = (unsigned char *)memAlloc(44 + bytes + 1))) {
        setErr(err, errSize, "too long for memory", 0);
        return NULL;
    }
    memcpy(w, "RIFF", 4);
    wr32(w + 4, (unsigned)(36 + bytes));
    memcpy(w + 8, "WAVEfmt ", 8);
    wr32(w + 16, 16);
    wr16(w + 20, 1);
    wr16(w + 22, (unsigned)oc);
    wr32(w + 24, orate);
    wr32(w + 28, orate * (unsigned)oc * 2);
    wr16(w + 32, (unsigned)oc * 2);
    wr16(w + 34, 16);
    memcpy(w + 36, "data", 4);
    wr32(w + 40, (unsigned)bytes);
    w[44 + bytes] = 0;
    d = (short *)(w + 44);
    for (f = 0; f < oframes; f++) {
        double pos = rate == orate ? (double)f : (double)f * rate / orate;
        size_t a = (size_t)pos, b = a + 1 < frames ? a + 1 : a;
        double t = pos - (double)a;
        float out[2] = {0.0f, 0.0f};
        for (i = 0; i < ch; i++) {
            float v = (float)(s[a * ch + i] * (1.0 - t) + s[b * ch + i] * t);
            if (ch <= 2)
                out[i] = v;
            else if (i == 2)                /* centre */
                out[0] += v * 0.7071f, out[1] += v * 0.7071f;
            else if (i == 3)                /* LFE */
                ;
            else if (i < 2)
                out[i] += v;
            else
                out[i & 1] += v * 0.7071f;
        }
        for (i = 0; i < oc; i++) {
            float v = out[i] * 32767.0f;
            d[f * oc + i] = (short)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int)floorf(v + 0.5f));
        }
    }
    *outSize = (unsigned)(44 + bytes);
    return w;
}

/* a sample of a PCM / float layout as -1 .. 1 */
static float sampleOf(const unsigned char *p, int bits, int isFloat)
{
    if (isFloat)
        return bits == 64 ? (float)*(const double *)p : *(const float *)p;
    switch (bits) {
    case 8: return ((int)p[0] - 128) / 128.0f;
    case 16: return (short)rd16(p) / 32768.0f;
    case 24: return (float)((int)((unsigned)p[0] << 8 | (unsigned)p[1] << 16 | (unsigned)p[2] << 24) >> 8) / 8388608.0f;
    case 32: return (float)((double)(int)rd32(p) / 2147483648.0);
    }
    return 0.0f;
}

/* a Microsoft ADPCM WAVE (format 2, 4 bits a sample: Windows' own sounds and many sound packs; Media Foundation
 * has no decoder for it) into floats: per block and channel a predictor, a delta and the two first samples, then
 * nibbles (the high one first, channels interleaved) predicted by the coefficient pair and adapted by the table */
static void *fromMsAdpcm(const unsigned char *fmt, size_t fmtLen, const unsigned char *pcm, size_t pcmLen,
                         unsigned *outSize, char *err, int errSize)
{
    static const int adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
    static const int defCoef[7][2] = {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};
    unsigned ch = rd16(fmt + 2), rate = rd32(fmt + 4), align = rd16(fmt + 12), spb, nCoef, c, k;
    int coef[32][2];
    size_t blocks, frames, f = 0, b;
    float *out;
    void *w;
    if (ch < 1 || ch > 2 || !rate || align < 7 * ch) {
        setErr(err, errSize, "unsupported MS ADPCM layout (%lu channels)", ch);
        return NULL;
    }
    spb = fmtLen >= 20 ? rd16(fmt + 18) : (align - 7 * ch) * 2 / ch + 2;
    nCoef = fmtLen >= 22 ? rd16(fmt + 20) : 7;
    if (nCoef > 32)
        nCoef = 32;
    for (k = 0; k < nCoef; k++) {
        if (fmtLen >= 22 + 4 * (k + 1)) {
            coef[k][0] = (short)rd16(fmt + 22 + 4 * k);
            coef[k][1] = (short)rd16(fmt + 24 + 4 * k);
        } else {
            coef[k][0] = defCoef[k < 7 ? k : 0][0];
            coef[k][1] = defCoef[k < 7 ? k : 0][1];
        }
    }
    blocks = (pcmLen + align - 1) / align;
    frames = blocks * spb;
    if (!(out = (float *)memAlloc(frames * ch * sizeof(float) + 4))) {
        setErr(err, errSize, "out of memory", 0);
        return NULL;
    }
    for (b = 0; b < blocks; b++) {
        const unsigned char *q = pcm + b * align;
        size_t len = pcmLen - b * align < align ? pcmLen - b * align : align, i;
        int pred[2], delta[2], s1[2], s2[2], nib = 0;
        unsigned n;
        if (len < 7 * ch)
            break;
        for (c = 0; c < ch; c++) {
            pred[c] = q[c] < nCoef ? q[c] : 0;
            delta[c] = (short)rd16(q + ch + 2 * c);
            s1[c] = (short)rd16(q + 3 * ch + 2 * c);
            s2[c] = (short)rd16(q + 5 * ch + 2 * c);
        }
        for (c = 0; c < ch; c++)            /* the two first samples: the second one first */
            out[f * ch + c] = (float)s2[c] / 32768.0f, out[(f + 1) * ch + c] = (float)s1[c] / 32768.0f;
        f += 2;
        n = 0;
        for (i = 7 * ch; i < len && f < frames; i++)
            for (nib = 0; nib < 2; nib++) {
                int v = nib == 0 ? q[i] >> 4 : q[i] & 15, sv = v >= 8 ? v - 16 : v, p;
                c = n % ch;
                p = (s1[c] * coef[pred[c]][0] + s2[c] * coef[pred[c]][1]) / 256 + sv * delta[c];
                p = p > 32767 ? 32767 : p < -32768 ? -32768 : p;
                s2[c] = s1[c];
                s1[c] = p;
                delta[c] = adapt[v] * delta[c] / 256;
                if (delta[c] < 16)
                    delta[c] = 16;
                out[f * ch + c] = (float)p / 32768.0f;
                if (++n % ch == 0)
                    f++;
                if (f >= frames)
                    break;
            }
    }
    w = makeWave(out, f, (int)ch, rate, outSize, err, errSize);
    memFree(out);
    return w;
}

static void *fromWave(const unsigned char *d, size_t n, unsigned *outSize, int *converted, int *other, char *err,
                      int errSize)
{
    const unsigned char *fmt = NULL, *pcm = NULL, *p;
    size_t pcmLen = 0, fmtLen = 0;
    unsigned tag, ch, rate, bits, align;
    int isFloat;
    for (p = d + 12; p + 8 <= d + n;) {
        size_t len = rd32(p + 4);
        if (len > (size_t)(d + n - p - 8))
            len = (size_t)(d + n - p - 8);
        if (!memcmp(p, "fmt ", 4) && len >= 16) {
            fmt = p + 8;
            fmtLen = len;
        } else if (!memcmp(p, "data", 4)) {
            pcm = p + 8;
            pcmLen = len;
        }
        p += 8 + ((len + 1) & ~(size_t)1);
    }
    if (!fmt || !pcm) {
        setErr(err, errSize, "a WAVE without fmt / data", 0);
        return NULL;
    }
    tag = rd16(fmt);
    ch = rd16(fmt + 2);
    rate = rd32(fmt + 4);
    align = rd16(fmt + 12);
    bits = rd16(fmt + 14);
    if (tag == 0xfffe && rd16(fmt + 16) >= 22)
        tag = rd16(fmt + 24);               /* the sub format's first word: 1 PCM, 3 float */
    if (tag == 2)                           /* Microsoft ADPCM: decoded here */
        return fromMsAdpcm(fmt, fmtLen, pcm, pcmLen, outSize, err, errSize);
    if (tag != 1 && tag != 3) {
        *other = 1;                         /* another codec: Media Foundation */
        return NULL;
    }
    isFloat = tag == 3;
    if (!ch || !rate || !align || (isFloat ? bits != 32 && bits != 64 : bits != 8 && bits != 16 && bits != 24 &&
                                                                       bits != 32) || align < ch * bits / 8) {
        setErr(err, errSize, "unsupported WAVE layout (%lu bits)", bits);
        return NULL;
    }
    if (rd16(fmt) == 1 && !isFloat && (bits == 8 || bits == 16) && ch <= 2 && rate >= 100 && rate <= 200000 &&
        align == ch * bits / 8) {           /* the game's own kind: unchanged */
        unsigned char *c = (unsigned char *)memAlloc(n + 1);
        if (!c) {
            setErr(err, errSize, "out of memory", 0);
            return NULL;
        }
        memcpy(c, d, n);
        c[n] = 0;
        *outSize = (unsigned)n;
        *converted = 0;
        return c;
    }
    {
        size_t frames = pcmLen / align, f;
        float *s = (float *)memAlloc(frames * ch * sizeof(float) + 4);
        void *w;
        unsigned c;
        if (!s) {
            setErr(err, errSize, "out of memory", 0);
            return NULL;
        }
        for (f = 0; f < frames; f++)
            for (c = 0; c < ch; c++)
                s[f * ch + c] = sampleOf(pcm + f * align + c * (bits / 8), (int)bits, isFloat);
        w = makeWave(s, frames, (int)ch, rate, outSize, err, errSize);
        memFree(s);
        return w;
    }
}

static float ulaw(unsigned char u)
{
    int t;
    u = (unsigned char)~u;
    t = ((u & 0x0f) << 3) + 0x84;
    t <<= (u & 0x70) >> 4;
    return (float)((u & 0x80) ? 0x84 - t : t - 0x84) / 32768.0f;
}

static float alaw(unsigned char a)
{
    int t, seg;
    a ^= 0x55;
    t = (a & 0x0f) << 4;
    seg = (a & 0x70) >> 4;
    if (seg == 0)
        t += 8;
    else if (seg == 1)
        t += 0x108;
    else
        t = (t + 0x108) << (seg - 1);
    return (float)((a & 0x80) ? t : -t) / 32768.0f;
}

/* Sun / NeXT .au: big-endian header (magic, data offset, size, encoding, rate, channels) */
static void *fromSunAu(const unsigned char *d, size_t n, unsigned *outSize, char *err, int errSize)
{
    unsigned off = be32(d + 4), size = be32(d + 8), enc = be32(d + 12), rate = be32(d + 16), ch = be32(d + 20);
    unsigned bytes;
    size_t frames, f;
    float *s;
    unsigned c;
    void *w;
    switch (enc) {
    case 1: case 2: case 27: bytes = 1; break;
    case 3: bytes = 2; break;
    case 4: bytes = 3; break;
    case 5: case 6: bytes = 4; break;
    case 7: bytes = 8; break;
    default:
        setErr(err, errSize, ".au encoding %lu is not supported", enc);
        return NULL;
    }
    if (off < 24 || off > n || !ch || ch > 64 || !rate) {
        setErr(err, errSize, "a damaged .au header", 0);
        return NULL;
    }
    if (size == 0xffffffffu || size > n - off)
        size = (unsigned)(n - off);
    frames = size / (bytes * ch);
    if (!(s = (float *)memAlloc(frames * ch * sizeof(float) + 4))) {
        setErr(err, errSize, "out of memory", 0);
        return NULL;
    }
    for (f = 0; f < frames; f++)
        for (c = 0; c < ch; c++) {
            const unsigned char *p = d + off + (f * ch + c) * bytes;
            float v;
            switch (enc) {
            case 1: v = ulaw(p[0]); break;
            case 27: v = alaw(p[0]); break;
            case 2: v = (signed char)p[0] / 128.0f; break;
            case 3: v = (short)(p[0] << 8 | p[1]) / 32768.0f; break;
            case 4: v = (float)((int)((unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8) >> 8) / 8388608.0f; break;
            case 5: v = (float)((double)(int)be32(p) / 2147483648.0); break;
            case 6: { unsigned u = be32(p); float x; memcpy(&x, &u, 4); v = x; break; }
            default: {
                unsigned char b[8];
                double x;
                int k;
                for (k = 0; k < 8; k++)
                    b[k] = p[7 - k];
                memcpy(&x, b, 8);
                v = (float)x;
            }
            }
            s[f * ch + c] = v;
        }
    w = makeWave(s, frames, (int)ch, rate, outSize, err, errSize);
    memFree(s);
    return w;
}

static void *fromOgg(const unsigned char *d, size_t n, unsigned *outSize, char *err, int errSize)
{
    short *pcm = NULL;
    int ch = 0, rate = 0, frames = oggDecode(d, (int)n, &ch, &rate, &pcm);
    float *s;
    size_t i;
    void *w;
    if (frames < 0 || !pcm) {
        setErr(err, errSize, "not a decodable Ogg Vorbis stream", 0);
        return NULL;
    }
    if (!(s = (float *)memAlloc((size_t)frames * ch * sizeof(float) + 4))) {
        oggFree(pcm);
        setErr(err, errSize, "out of memory", 0);
        return NULL;
    }
    for (i = 0; i < (size_t)frames * ch; i++)
        s[i] = pcm[i] / 32768.0f;
    oggFree(pcm);
    w = makeWave(s, (size_t)frames, ch, (unsigned)rate, outSize, err, errSize);
    memFree(s);
    return w;
}

#ifndef _WIN32
/* (Linux) dr_wav for a WAVE fromWave does not read, else dr_mp3 */
static void *fromMf(const unsigned char *d, size_t n, const char *ext, unsigned *outSize, char *err, int errSize)
{
    float *pcm = NULL;
    unsigned ch = 0, rate = 0;
    unsigned long long frames = 0;
    void *w;
    int isMp3 = 0;
    if (n >= 12 && !memcmp(d, "RIFF", 4)) {
        drwav_uint64 fr = 0;
        pcm = drwav_open_memory_and_read_pcm_frames_f32(d, n, &ch, &rate, &fr, NULL);
        frames = fr;
    } else {
        drmp3_config cfg;
        drmp3_uint64 fr = 0;
        memset(&cfg, 0, sizeof(cfg));
        pcm = drmp3_open_memory_and_read_pcm_frames_f32(d, n, &cfg, &fr, NULL);
        ch = cfg.channels;
        rate = cfg.sampleRate;
        frames = fr;
        isMp3 = 1;
    }
    if (!pcm || !ch || !rate || !frames) {
        setErr(err, errSize, "not a sound file this build reads (%lu)", 0);
        (void)ext;
        if (pcm) {
            if (isMp3)
                drmp3_free(pcm, NULL);
            else
                drwav_free(pcm, NULL);
        }
        return NULL;
    }
    w = makeWave(pcm, (size_t)frames, (int)ch, rate, outSize, err, errSize);
    if (isMp3)
        drmp3_free(pcm, NULL);
    else
        drwav_free(pcm, NULL);
    return w;
}
#else
/* Media Foundation: the first audio stream decoded to 16-bit PCM */
static void *fromMf(const unsigned char *d, size_t n, const char *ext, unsigned *outSize, char *err, int errSize)
{
    HGLOBAL mem = NULL;
    IStream *st = NULL;
    IMFByteStream *bs = NULL;
    IMFAttributes *at = NULL;
    IMFSourceReader *rd = NULL;
    IMFMediaType *mt = NULL, *cur = NULL;
    UINT32 ch = 0, rate = 0, bits = 0;
    unsigned char *pcm = NULL;
    size_t len = 0, cap = 0;
    HRESULT hr, co;
    void *w = NULL;
    co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (!s_mfStarted) {
        if (FAILED(hr = MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
            setErr(err, errSize, "Media Foundation is not available (0x%08lx)", (unsigned long)hr);
            goto done;
        }
        s_mfStarted = 1;
    }
    if (!(mem = GlobalAlloc(GMEM_MOVEABLE, n ? n : 1))) {
        setErr(err, errSize, "out of memory", 0);
        goto done;
    }
    memcpy(GlobalLock(mem), d, n);
    GlobalUnlock(mem);
    if (FAILED(hr = CreateStreamOnHGlobal(mem, TRUE, &st))) {
        GlobalFree(mem);
        setErr(err, errSize, "no memory stream (0x%08lx)", (unsigned long)hr);
        goto done;
    }
    if (FAILED(hr = MFCreateMFByteStreamOnStream(st, &bs))) {
        setErr(err, errSize, "no byte stream (0x%08lx)", (unsigned long)hr);
        goto done;
    }
    if (SUCCEEDED(IMFByteStream_QueryInterface(bs, &IID_IMFAttributes, (void **)&at))) {
        WCHAR nm[16];
        _snwprintf(nm, 16, L"mod.%hs", ext);
        nm[15] = 0;
        IMFAttributes_SetString(at, &MF_BYTESTREAM_ORIGIN_NAME, nm);   /* the file type hint for the resolver */
        if (!_stricmp(ext, "mp3"))
            IMFAttributes_SetString(at, &MF_BYTESTREAM_CONTENT_TYPE, L"audio/mpeg");
        else if (!_stricmp(ext, "wav") || !_stricmp(ext, "au"))
            IMFAttributes_SetString(at, &MF_BYTESTREAM_CONTENT_TYPE, L"audio/wav");
    }
    if (FAILED(hr = MFCreateSourceReaderFromByteStream(bs, NULL, &rd))) {
        setErr(err, errSize, "Media Foundation can't read it (0x%08lx)", (unsigned long)hr);
        goto done;
    }
    if (FAILED(hr = MFCreateMediaType(&mt)) ||
        FAILED(hr = IMFMediaType_SetGUID(mt, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio)) ||
        FAILED(hr = IMFMediaType_SetGUID(mt, &MF_MT_SUBTYPE, &MFAudioFormat_PCM)) ||
        FAILED(hr = IMFMediaType_SetUINT32(mt, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16)) ||
        FAILED(hr = IMFSourceReader_SetCurrentMediaType(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, NULL, mt)) ||
        FAILED(hr = IMFSourceReader_GetCurrentMediaType(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &cur))) {
        setErr(err, errSize, "no PCM decoder for it (0x%08lx)", (unsigned long)hr);
        goto done;
    }
    IMFMediaType_GetUINT32(cur, &MF_MT_AUDIO_NUM_CHANNELS, &ch);
    IMFMediaType_GetUINT32(cur, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    IMFMediaType_GetUINT32(cur, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    if (!ch || !rate || bits != 16) {
        setErr(err, errSize, "the decoder gives no 16-bit PCM", 0);
        goto done;
    }
    for (;;) {
        DWORD flags = 0, blen = 0;
        IMFSample *smp = NULL;
        IMFMediaBuffer *buf = NULL;
        BYTE *p;
        if (FAILED(hr = IMFSourceReader_ReadSample(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &flags,
                                                   NULL, &smp))) {
            setErr(err, errSize, "decoding failed (0x%08lx)", (unsigned long)hr);
            goto done;
        }
        if (smp && SUCCEEDED(IMFSample_ConvertToContiguousBuffer(smp, &buf)) &&
            SUCCEEDED(IMFMediaBuffer_Lock(buf, &p, NULL, &blen))) {
            if (len + blen > cap) {
                size_t nc = (cap ? cap * 2 : 1 << 20);
                unsigned char *g;
                while (nc < len + blen)
                    nc *= 2;
                if (!(g = (unsigned char *)memRealloc(pcm, nc))) {
                    IMFMediaBuffer_Unlock(buf);
                    IMFMediaBuffer_Release(buf);
                    IMFSample_Release(smp);
                    setErr(err, errSize, "out of memory", 0);
                    goto done;
                }
                pcm = g;
                cap = nc;
            }
            memcpy(pcm + len, p, blen);
            len += blen;
            IMFMediaBuffer_Unlock(buf);
        }
        if (buf)
            IMFMediaBuffer_Release(buf);
        if (smp)
            IMFSample_Release(smp);
        if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))
            break;
    }
    if (!len) {
        setErr(err, errSize, "no samples decoded", 0);
        goto done;
    }
    {
        size_t frames = len / (2 * ch), i;
        float *s = (float *)memAlloc(frames * ch * sizeof(float) + 4);
        if (!s) {
            setErr(err, errSize, "out of memory", 0);
            goto done;
        }
        for (i = 0; i < frames * ch; i++)
            s[i] = (short)rd16(pcm + i * 2) / 32768.0f;
        w = makeWave(s, frames, (int)ch, rate, outSize, err, errSize);
        memFree(s);
    }
done:
    memFree(pcm);
    if (cur)
        IMFMediaType_Release(cur);
    if (mt)
        IMFMediaType_Release(mt);
    if (rd)
        IMFSourceReader_Release(rd);
    if (at)
        IMFAttributes_Release(at);
    if (bs)
        IMFByteStream_Release(bs);
    if (st)
        IStream_Release(st);
    if (SUCCEEDED(co))
        CoUninitialize();
    return w;
}
#endif

void *sndMakeWave(const unsigned char *data, size_t size, const char *ext, unsigned *outSize, int *converted,
                  char *err, int errSize)
{
    int other = 0;
    void *w;
    *converted = 1;
    if (size >= 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WAVE", 4)) {
        w = fromWave(data, size, outSize, converted, &other, err, errSize);
        if (w || !other)
            return w;
        *converted = 1;
        return fromMf(data, size, "wav", outSize, err, errSize);
    }
    if (size >= 24 && !memcmp(data, ".snd", 4))
        return fromSunAu(data, size, outSize, err, errSize);
    if (size >= 4 && !memcmp(data, "OggS", 4))
        return fromOgg(data, size, outSize, err, errSize);
    return fromMf(data, size, ext, outSize, err, errSize);
}

void sndConvTerm(void)
{
#ifdef _WIN32
    if (s_mfStarted) {
        MFShutdown();
        s_mfStarted = 0;
    }
#endif
}
