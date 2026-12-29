/* Texture depth (RcCarsRe.ini [Surfaces] NormalMaps / NormalStrength / TyreNormalStrength, DetailTexture /
 * DetailStrength, Specular / SpecularStrength, Parallax / ParallaxScale; added 2026-11-17, the user's wish; not in the
 * original game, whose textures are flat colour under baked light maps and per-vertex car light). Every key is off
 * by default; with all of them off nothing here runs, no companion texture is made and the renderers compile and bind
 * exactly what they did before (d3d8emu.c d8TexDepthEnabled).
 *
 * - the companion (texDepthUpload, from drv.c texUpload 0x46b600): for every 2D texture of a 3D model (gmDbTexture
 *   marks them: the level's, the cars', the props'; not the menus', the fonts', the HUD's), at least 32 x 32, not a
 *   light map, a cube, a detail layer or a placeholder, not the sky's (sky*, *cloud*, *stars*, *flar*: the dome and
 *   the lens flare), not mostly see-through (more than 60 % of its texels with
 *   alpha < 128: foliage cut-outs, particles) and not flat (its luminance's deviation under 1.2 %), one B8G8R8A8
 *   texture of the same size and mip chain:
 *     r, g  the tangent space normal's x, y as 0.5 + 0.5 x (DirectX's convention: +y is the texture's v, down);
 *           from the luminance (0.299 r + 0.587 g + 0.114 b) blurred 3 x 3, its Sobel gradient times NM_BAKE
 *           (NM_TYRE on a tyre: its tread is fine and dark, so it is baked twice as deep);
 *     b     the height: that blurred luminance stretched between its 2nd and 98th percentile to 0 .. 1;
 *     a     the gloss: a guess from the colour (bright grey / blue texels shine, saturated and green ones and rough
 *           ones do not) and the texture's kind (water, metal and wet sand up; sand, gravel, tyres down);
 *   the smaller levels are 2 x 2 box averages of the one above (shorter normals there: a flatter, softer relief far
 *   away). The neighbours wrap, or clamp on the sides the texture clamps (its GLTX clamp bits, TEXTURE.state & 3).
 *   The companion lives and dies with the driver's texture (d8ReleaseTexture), so it is made once per upload.
 * - overrides (a mod, or the texture folders): when texFindFile finds <name>_n (a tangent space normal map, DirectX
 *   convention; r, g used) or <name>_h (a height map, its luminance), they are read through the game's own texture
 *   path (tio: the folders, RCCars.pack, and the mods layer modfs.c, which serves .png / .dds / .csi under that name
 *   and converts them) and used instead of the derived normal / height; the companion then has the override's size
 *   (the base texture resampled to it for the gloss). A loose .png in the game's own texture folder is not read
 *   (only through a mod), since the game's folders hold .csi only.
 * - the kinds (D8TD_*): a tyre / wheel by its name (tire, tyre, shina, whell, wheel, koleso; not *_shd, the wheels'
 *   shadow blob, nor upgr_*, the garage's pictures): TyreNormalStrength; the ground / track (parallax allowed) by the
 *   texture's surface bits (TEXTURE.surface, gltxSurfaceBits 0x4dfa20: wet sand 1, sand 2, dune sand 4, gravel 0x20,
 *   stone 0x80, asphalt 0x100 - the surfaces the car physics drives on, surfFromTexBits 0x5351d0) or its name (sand,
 *   asphalt, gravel, ground, road, dirt, mud, grass, beton); light maps are flagged too (the shader reads their
 *   brightness for the relief and the highlight).
 * - the light (texDepthLevel): the level's SUN_AF marker (the lens flare's sun, read by rtshadow.c), raised to 20 ..
 *   70 degrees, else ShadowAzimuth / ShadowElevation; with Shadows=realtime the shadow's own light every view
 *   (rtShadowView). Draws under Direct3D lighting (the cars' car light 0x507950) take their directional light
 *   instead (d3d8emu.c tdConstants). Inside a realtime shadow (Shadows=realtime) the sun's reach is that light's lit
 *   share: no sun relief and no highlight there, only the ambient relief (2026-12-12, the user: the shadow was lost
 *   on the surface with the depth options on - the sun's relief (a factor up to 1.8) and highlights were laid down
 *   inside the shadow too and lit it up: on beach_1's pier ramp the shadow's factor 0.66 became 0.75; the shaders
 *   now work the shadow out before the relief: d8d3d11.c psmain shLit, shaders\ps.frag the same).
 * - which draws: drv3d.c objDraw's passes that lay down a surface's own colour (the same as the point lights'),
 *   texDepthPass; the shader work is in d8d3d11.c (HLSL TDEPTH) and src\render\shaders\ps.frag (TDEPTH).
 * Test aid RCCARSRE_TDTOGGLE=<s>: the effects off and on every s seconds, the mean wall-clock frame time of each half
 * logged (the cost with one run, as RCCARSRE_PTLTOGGLE). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "csi.h"
#include "tex.h"
#include "d3d8emu.h"
#include "modern.h"
#include "rtshadow.h"
#include "texdepth.h"

#define NM_BAKE 5.0f                /* the Sobel slope (luminance per texel) to the stored normal */
#define NM_TYRE 10.0f               /* ... on a tyre: the tread's small, dark relief deeper */
#define MIN_SIDE 32

static int s_suspend;               /* RCCARSRE_TDTOGGLE: the effects are off for now */
static int s_made, s_skipped, s_overridden, s_tyres, s_ground;
static double s_ms;
static long long s_bytes;

static int ciHas(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

static double nowMs(void)
{
    return (double)platCounter() * 1000.0 / (double)platCounterFreq();
}

static float sat(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* the texture's kind from its name and surface bits */
static unsigned kindOf(const TEXTURE *t, int *water, int *metal, int *wet)
{
    static const char *const ground[] = {"sand", "asphalt", "gravel", "ground", "road", "dirt", "mud", "grass",
                                         "beton"};
    unsigned k = 0;
    size_t i;
    *water = ciHas(t->name, "sea") || ciHas(t->name, "water") || ciHas(t->name, "voda") || ciHas(t->name, "ocean");
    *metal = (t->surface & 0x200) || ciHas(t->name, "metal") || ciHas(t->name, "gelez") || ciHas(t->name, "zhelez") ||
             ciHas(t->name, "iron") || ciHas(t->name, "steel") || ciHas(t->name, "chrom");
    *wet = (t->surface & 1) != 0;
    if ((ciHas(t->name, "tire") || ciHas(t->name, "tyre") || ciHas(t->name, "shina") || ciHas(t->name, "whell") ||
         ciHas(t->name, "wheel") || ciHas(t->name, "koleso")) &&
        !ciHas(t->name, "_shd") && _strnicmp(t->name, "upgr_", 5))
        k |= D8TD_TYRE;
    if (t->surface & (0x1 | 0x2 | 0x4 | 0x20 | 0x80 | 0x100))
        k |= D8TD_GROUND;
    for (i = 0; i < sizeof(ground) / sizeof(ground[0]); i++)
        if (ciHas(t->name, ground[i]))
            k |= D8TD_GROUND;
    if (k & D8TD_TYRE)
        k &= ~(unsigned)D8TD_GROUND;
    return k;
}

/* a picture's level 0 as B, G, R, A (memAlloc'ed), its size; NULL when there is none */
static unsigned char *pictureBGRA(const char *name, const char *suffix, int *w, int *h)
{
    char n[0x40];
    const char *path;
    csiPICTURE *p;
    unsigned char *out = NULL;
    _snprintf(n, sizeof(n), "%s%s", name, suffix);
    n[sizeof(n) - 1] = 0;
    if (!(path = texFindFile(n, NULL)) || !(p = csiLoadPicture(path)))
        return NULL;
    *w = (int)p->h.width;
    *h = (int)p->h.height;
    if (*w >= 4 && *h >= 4 && *w <= 8192 && *h <= 8192 &&
        (out = (unsigned char *)memAlloc((size_t)*w * (size_t)*h * 4)) != NULL && !csiToBGRA(p, 0, out, *w * 4)) {
        memFree(out);
        out = NULL;
    }
    csiDestroyImage(p);
    if (out)
        logLevel(3, "texdepth: %s: companion picture %s (%ix%i)\n", name, n, *w, *h);
    return out;
}

/* src (sw x sh B, G, R, A) sampled bilinearly (wrapping) at the texel centres of a w x h picture */
static unsigned char *resample(const unsigned char *src, int sw, int sh, int w, int h)
{
    unsigned char *out = (unsigned char *)memAlloc((size_t)w * (size_t)h * 4);
    int x, y, c;
    if (!out)
        return NULL;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float fx = ((float)x + 0.5f) * (float)sw / (float)w - 0.5f, fy = ((float)y + 0.5f) * (float)sh / (float)h - 0.5f;
            int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
            float ax = fx - (float)x0, ay = fy - (float)y0;
            int xa = ((x0 % sw) + sw) % sw, xb = (xa + 1) % sw, ya = ((y0 % sh) + sh) % sh, yb = (ya + 1) % sh;
            for (c = 0; c < 4; c++) {
                float v = (1 - ay) * ((1 - ax) * src[((size_t)ya * sw + xa) * 4 + c] + ax * src[((size_t)ya * sw + xb) * 4 + c]) +
                          ay * ((1 - ax) * src[((size_t)yb * sw + xa) * 4 + c] + ax * src[((size_t)yb * sw + xb) * 4 + c]);
                out[((size_t)y * w + x) * 4 + c] = (unsigned char)(v + 0.5f);
            }
        }
    return out;
}

static float lumOf(const unsigned char *p)
{
    return (0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2]) * (1.0f / 255.0f);
}

/* the neighbour's index: wrapping, or clamped on a clamped side */
static int at(int x, int y, int w, int h, int clampU, int clampV)
{
    if (clampU)
        x = x < 0 ? 0 : x >= w ? w - 1 : x;
    else
        x = (x % w + w) % w;
    if (clampV)
        y = y < 0 ? 0 : y >= h ? h - 1 : y;
    else
        y = (y % h + h) % h;
    return y * w + x;
}

/* the companion's level 0 (w x h B, G, R, A): col the colour (w x h), hsrc the height source's colour (or col), nrm
 * an override normal map (or NULL); kind / water / metal / wet the texture's; NULL when it does not qualify */
static unsigned char *makeLevel0(const unsigned char *col, const unsigned char *hsrc, const unsigned char *nrm, int w,
                                 int h, int clampU, int clampV, unsigned kind, int water, int metal, int wet,
                                 int forced)
{
    size_t n = (size_t)w * (size_t)h, i;
    float *lum = (float *)memAlloc(n * sizeof(float)), *hb = (float *)memAlloc(n * sizeof(float));
    unsigned char *out = NULL;
    unsigned hist[256];
    double sum = 0.0, sum2 = 0.0;
    size_t clear = 0, acc;
    int x, y, p2 = 0, p98 = 255, k;
    float range, mean, dev, bake = (kind & D8TD_TYRE) ? NM_TYRE : NM_BAKE;
    if (!lum || !hb)
        goto done;
    for (i = 0; i < n; i++) {
        lum[i] = lumOf(hsrc + i * 4);
        if (col[i * 4 + 3] < 128)
            clear++;
    }
    /* the 3 x 3 blur (1 2 1) */
    memset(hist, 0, sizeof(hist));
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float v = 0.0f;
            int dx, dy;
            for (dy = -1; dy <= 1; dy++)
                for (dx = -1; dx <= 1; dx++)
                    v += lum[at(x + dx, y + dy, w, h, clampU, clampV)] * (float)((dx ? 1 : 2) * (dy ? 1 : 2));
            v *= 1.0f / 16.0f;
            hb[(size_t)y * w + x] = v;
            sum += v;
            sum2 += (double)v * v;
            hist[(int)(sat(v) * 255.0f + 0.5f)]++;
        }
    mean = (float)(sum / (double)n);
    dev = (float)sqrt(sum2 / (double)n - (double)mean * mean > 0.0 ? sum2 / (double)n - (double)mean * mean : 0.0);
    if (!forced && (clear * 10 > n * 6 || dev < 0.012f))
        goto done;                  /* mostly see-through, or flat */
    for (k = 0, acc = 0; k < 256; k++) {
        acc += hist[k];
        if (acc * 50 <= n)
            p2 = k;
        if (acc * 50 < n * 49)
            p98 = k + 1;
    }
    range = (float)(p98 - p2) / 255.0f;
    if (!(out = (unsigned char *)memAlloc(n * 4)))
        goto done;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            size_t o = (size_t)y * w + x;
            const unsigned char *c = col + o * 4;
            float gx = (hb[at(x + 1, y - 1, w, h, clampU, clampV)] + 2.0f * hb[at(x + 1, y, w, h, clampU, clampV)] +
                        hb[at(x + 1, y + 1, w, h, clampU, clampV)] - hb[at(x - 1, y - 1, w, h, clampU, clampV)] -
                        2.0f * hb[at(x - 1, y, w, h, clampU, clampV)] - hb[at(x - 1, y + 1, w, h, clampU, clampV)]) *
                       0.125f;
            float gy = (hb[at(x - 1, y + 1, w, h, clampU, clampV)] + 2.0f * hb[at(x, y + 1, w, h, clampU, clampV)] +
                        hb[at(x + 1, y + 1, w, h, clampU, clampV)] - hb[at(x - 1, y - 1, w, h, clampU, clampV)] -
                        2.0f * hb[at(x, y - 1, w, h, clampU, clampV)] - hb[at(x + 1, y - 1, w, h, clampU, clampV)]) *
                       0.125f;
            float nx, ny, nz, l, ht, r = c[2] / 255.0f, g = c[1] / 255.0f, b = c[0] / 255.0f, mx, mn, s, lm, gl,
                                                                   rough;
            if (nrm) {
                nx = nrm[o * 4 + 2] / 127.5f - 1.0f;
                ny = nrm[o * 4 + 1] / 127.5f - 1.0f;
            } else {
                nx = -gx * bake;
                ny = -gy * bake;
                nz = 1.0f;
                l = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
                nx *= l;
                ny *= l;
            }
            ht = range > 0.02f ? sat((hb[o] - (float)p2 / 255.0f) / range) : 0.5f;
            /* the gloss */
            mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
            mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
            s = mx > 0.001f ? (mx - mn) / mx : 0.0f;
            lm = 0.299f * r + 0.587f * g + 0.114f * b;
            rough = sat(sqrtf(gx * gx + gy * gy) * 8.0f);
            gl = 0.1f + 0.45f * (1.0f - s) * lm + 0.45f * sat((b - (r > g ? r : g)) * 4.0f);
            gl *= 1.0f - 0.85f * sat((g - (r > b ? r : b)) * 5.0f);    /* green: grass, leaves */
            gl *= 1.0f - 0.6f * rough;
            if (water)
                gl = gl > 0.75f ? gl : 0.75f;
            if (metal)
                gl = sat(gl + 0.3f);
            if (kind & D8TD_TYRE)       /* rubber: a soft sheen, more on the tread's tops */
                gl = 0.2f + 0.2f * ht;
            else if (wet)
                gl = sat(gl * 1.3f + 0.15f);
            else if (kind & D8TD_GROUND)
                gl *= 0.45f;
            out[o * 4 + 0] = (unsigned char)(ht * 255.0f + 0.5f);
            out[o * 4 + 1] = (unsigned char)(sat(ny * 0.5f + 0.5f) * 255.0f + 0.5f);
            out[o * 4 + 2] = (unsigned char)(sat(nx * 0.5f + 0.5f) * 255.0f + 0.5f);
            out[o * 4 + 3] = (unsigned char)(sat(gl) * 255.0f + 0.5f);
        }
done:
    memFree(lum);
    memFree(hb);
    return out;
}

/* level i + 1 from level i: 2 x 2 box averages (an odd last row / column repeats) */
static unsigned char *halve(const unsigned char *s, int sw, int sh, int *dw, int *dh)
{
    unsigned char *d;
    int x, y, c;
    *dw = sw > 1 ? sw >> 1 : 1;
    *dh = sh > 1 ? sh >> 1 : 1;
    if (!(d = (unsigned char *)memAlloc((size_t)*dw * (size_t)*dh * 4)))
        return NULL;
    for (y = 0; y < *dh; y++)
        for (x = 0; x < *dw; x++) {
            int x0 = x * 2 < sw ? x * 2 : sw - 1, x1 = x * 2 + 1 < sw ? x * 2 + 1 : sw - 1;
            int y0 = y * 2 < sh ? y * 2 : sh - 1, y1 = y * 2 + 1 < sh ? y * 2 + 1 : sh - 1;
            for (c = 0; c < 4; c++)
                d[((size_t)y * *dw + x) * 4 + c] =
                    (unsigned char)((s[((size_t)y0 * sw + x0) * 4 + c] + s[((size_t)y0 * sw + x1) * 4 + c] +
                                     s[((size_t)y1 * sw + x0) * 4 + c] + s[((size_t)y1 * sw + x1) * 4 + c] + 2) >> 2);
        }
    return d;
}

unsigned char *texDepthBake(TEXTURE *t, const unsigned char *bgra, int w, int h, unsigned *kindOut)
{
    int water, metal, wet;
    unsigned kind;
    if (!t || !bgra || (t->state & (0x10 | TEXS_CUBE | 0x40)) || texIsPlaceholder(t) || w < MIN_SIDE || h < MIN_SIDE)
        return NULL;
    if (!_strnicmp(t->name, "sky", 3) || ciHas(t->name, "cloud") || ciHas(t->name, "stars") || ciHas(t->name, "flar"))
        return NULL;
    kind = kindOf(t, &water, &metal, &wet);
    if (kindOut)
        *kindOut = kind;
    return makeLevel0(bgra, bgra, NULL, w, h, (t->state & 1) != 0, (t->state & 2) != 0, kind, water, metal, wet, 0);
}

#ifdef RC_NATIVE_RENDER
#include "material.h"
#include "../native/nsss.h"
#include "../native/njobs.h"
#include "../native/nsmoke.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nsun.h"
#endif

/* (native renderer, [Surfaces] Materials; 2026-12-28) a separable box blur of radius r (wrapping, or clamped on the sides the
 * texture clamps) of src into dst (w x h) */
static void boxBlur(const float *src, float *dst, float *tmp, int w, int h, int r, int clampU, int clampV)
{
    int x, y, k;
    float inv = 1.0f / (float)(2 * r + 1);
    /* (every sum adds the same values in the same order as a loop over k for each texel would, so the result is the
     * same to the bit; k outside lets the compiler add many texels at once: 8 times faster at r = 10) */
    for (y = 0; y < h; y++) {
        const float *in = src + (size_t)y * w;
        float *t = tmp + (size_t)y * w;
        for (x = 0; x < w; x++)
            t[x] = 0.0f;
        for (k = -r; k <= r; k++) {
            int a = k < 0 ? -k : 0, b = k > 0 ? w - k : w;      /* x + k inside for a <= x < b */
            if (a > w)
                a = w;
            if (b < a)
                b = a;
            for (x = 0; x < a; x++)
                t[x] += src[at(x + k, y, w, h, clampU, clampV)];
            {
                const float *s = in + k;
                for (x = a; x < b; x++)
                    t[x] += s[x];
            }
            for (x = b; x < w; x++)
                t[x] += src[at(x + k, y, w, h, clampU, clampV)];
        }
        for (x = 0; x < w; x++)
            t[x] *= inv;
    }
    for (y = 0; y < h; y++) {
        float *d = dst + (size_t)y * w;
        for (x = 0; x < w; x++)
            d[x] = 0.0f;
        for (k = -r; k <= r; k++) {
            const float *s = tmp + at(0, y + k, w, h, clampU, clampV);
            for (x = 0; x < w; x++)
                d[x] += s[x];
        }
        for (x = 0; x < w; x++)
            d[x] *= inv;
    }
}

/* the material's companion's level 0 (w x h B, G, R, A): b the height, r g the normal from it (or the _n override),
 * a the gloss (1 - roughness; the _r override's luminance is the roughness). The height is the colour's luminance
 * band-passed (the fine detail minus 0.85 x a wide blur: the painted light and large patches are not relief), then
 * stretched between its 2nd and 98th percentile; or the _h override's luminance */
static unsigned char *makeMatLevel0(const unsigned char *col, const unsigned char *hgt, const unsigned char *nrm,
                                    const unsigned char *rgh, int w, int h, int clampU, int clampV, const MATDEF *md)
{
    size_t n = (size_t)w * (size_t)h, i, acc;
    float *lum = (float *)memAlloc(n * sizeof(float)), *fine = (float *)memAlloc(n * sizeof(float));
    float *wide = (float *)memAlloc(n * sizeof(float)), *tmp = (float *)memAlloc(n * sizeof(float));
    unsigned char *out = NULL;
    unsigned hist[256];
    float lo, hi, mn = 1e30f, mx = -1e30f, bake = (md->flags & MATF_TYRE) ? NM_TYRE : 4.0f;
    int x, y, k, p2 = 0, p98 = 255, rw = (w < h ? w : h) / 24;
    if (!lum || !fine || !wide || !tmp)
        goto done;
    for (i = 0; i < n; i++)
        lum[i] = lumOf(hgt ? hgt + i * 4 : col + i * 4);
    boxBlur(lum, fine, tmp, w, h, 1, clampU, clampV);
    if (hgt)
        memcpy(wide, fine, n * sizeof(float));
    else {
        boxBlur(lum, wide, tmp, w, h, rw < 3 ? 3 : rw, clampU, clampV);
        for (i = 0; i < n; i++)
            fine[i] -= 0.85f * wide[i];
        memcpy(wide, fine, n * sizeof(float));
    }
    for (i = 0; i < n; i++) {
        mn = wide[i] < mn ? wide[i] : mn;
        mx = wide[i] > mx ? wide[i] : mx;
    }
    memset(hist, 0, sizeof(hist));
    for (i = 0; i < n; i++)
        hist[(int)(sat((wide[i] - mn) / (mx - mn > 1e-6f ? mx - mn : 1.0f)) * 255.0f + 0.5f)]++;
    for (k = 0, acc = 0; k < 256; k++) {
        acc += hist[k];
        if (acc * 50 <= n)
            p2 = k;
        if (acc * 50 < n * 49)
            p98 = k + 1;
    }
    lo = mn + (mx - mn) * (float)p2 / 255.0f;
    hi = mn + (mx - mn) * (float)p98 / 255.0f;
    for (i = 0; i < n; i++) {           /* (the stretched height in lum) */
        float v = hi - lo > 1e-6f ? sat((wide[i] - lo) / (hi - lo)) : 0.5f;
        lum[i] = (md->flags & MATF_INVHEIGHT) ? 1.0f - v : v;
    }
    if (!(out = (unsigned char *)memAlloc(n * 4)))
        goto done;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            size_t o = (size_t)y * w + x;
            float nx, ny, l, ht = lum[o], rough;
            if (nrm) {
                nx = nrm[o * 4 + 2] / 127.5f - 1.0f;
                ny = nrm[o * 4 + 1] / 127.5f - 1.0f;
            } else {
                float gx = (lum[at(x + 1, y - 1, w, h, clampU, clampV)] + 2.0f * lum[at(x + 1, y, w, h, clampU, clampV)] +
                            lum[at(x + 1, y + 1, w, h, clampU, clampV)] - lum[at(x - 1, y - 1, w, h, clampU, clampV)] -
                            2.0f * lum[at(x - 1, y, w, h, clampU, clampV)] - lum[at(x - 1, y + 1, w, h, clampU, clampV)]) *
                           0.125f;
                float gy = (lum[at(x - 1, y + 1, w, h, clampU, clampV)] + 2.0f * lum[at(x, y + 1, w, h, clampU, clampV)] +
                            lum[at(x + 1, y + 1, w, h, clampU, clampV)] - lum[at(x - 1, y - 1, w, h, clampU, clampV)] -
                            2.0f * lum[at(x, y - 1, w, h, clampU, clampV)] - lum[at(x + 1, y - 1, w, h, clampU, clampV)]) *
                           0.125f;
                nx = -gx * bake;
                ny = -gy * bake;
                l = 1.0f / sqrtf(nx * nx + ny * ny + 1.0f);
                nx *= l;
                ny *= l;
            }
            if (rgh)
                rough = lumOf(rgh + o * 4);
            else if (md->flags & MATF_WET)  /* (water stands in the dips: they shine more) */
                rough = md->rough - 0.2f * (0.5f - ht);
            else                            /* (the dips are dustier, the tops worn smoother) */
                rough = md->rough + 0.12f * (0.5f - ht);
            out[o * 4 + 0] = (unsigned char)(ht * 255.0f + 0.5f);
            out[o * 4 + 1] = (unsigned char)(sat(ny * 0.5f + 0.5f) * 255.0f + 0.5f);
            out[o * 4 + 2] = (unsigned char)(sat(nx * 0.5f + 0.5f) * 255.0f + 0.5f);
            out[o * 4 + 3] = (unsigned char)(sat(1.0f - rough) * 255.0f + 0.5f);
        }
done:
    memFree(lum);
    memFree(fine);
    memFree(wide);
    memFree(tmp);
    return out;
}

/* the material's values for the shaders (d8be.h D8TEXTURE.mat) */
static void matAttach(D8TEXTURE *hw, const MATDEF *md)
{
    float m[10];
    m[0] = md->normal;
    m[1] = (md->flags & MATF_PARALLAX) ? md->depth : 0.0f;
    m[2] = md->rough;
    m[3] = md->metal;
    m[4] = (float)md->detailKind;
    m[5] = md->detail;
    m[6] = md->detailScale;
    m[7] = (float)(md->flags | (md->deform > 0.0f ? MATF_DEFORM : 0));
    m[8] = md->wind;
    m[9] = 1.0f;
    d8TexMaterial(hw, m);
}

/* (LampLights) see texdepth.h; the last picture is kept, a level's lamps share few */
int texMatColour(const TEXTURE *t, float u, float v, float *rgb)
{
    static char have[0x40];
    static unsigned char *pic;
    static int w, h;
    float s[3] = {0, 0, 0}, mx;
    int x, y, cx, cy;
    if (!pic || strncmp(have, t->name, sizeof(have) - 1)) {
        if (pic)
            memFree(pic);
        pic = pictureBGRA(t->name, "", &w, &h);
        strncpy(have, t->name, sizeof(have) - 1);
    }
    if (!pic)
        return 0;
    cx = (int)((u - floorf(u)) * (float)w), cy = (int)((v - floorf(v)) * (float)h);
    for (y = -1; y <= 1; y++)
        for (x = -1; x <= 1; x++) {
            const unsigned char *p = pic + (((cy + y + h) % h) * w + (cx + x + w) % w) * 4;
            s[0] += p[2], s[1] += p[1], s[2] += p[0];
        }
    mx = s[0] > s[1] ? s[0] : s[1];
    mx = mx > s[2] ? mx : s[2];
    if (mx < 9.0f)
        return 0;
    for (x = 0; x < 3; x++)
        rgb[x] = s[x] / mx;
    return 1;
}

/* (DepthTracks) the height a texture's relief has: makeMatLevel0's of its picture (or its _h picture), so the tyre
 * and the tread it presses come from one source; w x h bytes (memAlloc'ed), NULL none. A tyre without a material (a
 * mod's name the table does not know) is taken as a tyre. */
unsigned char *texMatHeight(TEXTURE *t, int *w, int *h)
{
    MATDEF md;
    int hw = 0, hh = 0;
    unsigned char *col = pictureBGRA(t->name, "", w, h), *hgt, *lv;
    size_t i, n;
    if (!col)
        return NULL;
    if (!matOfTexture(t, &md) || !(md.flags & MATF_DEPTH)) {
        memset(&md, 0, sizeof(md));
        md.flags = MATF_DEPTH | MATF_TYRE;
        md.rough = 0.75f;
    }
    hgt = pictureBGRA(t->name, "_h", &hw, &hh);
    if (hgt) {                      /* (at the height picture's own size) */
        unsigned char *r = hw == *w && hh == *h ? NULL : resample(col, *w, *h, hw, hh);
        if (r) {
            memFree(col);
            col = r;
        }
        *w = hw, *h = hh;
    }
    lv = makeMatLevel0(col, hgt, NULL, NULL, *w, *h, (t->state & 1) != 0, (t->state & 2) != 0, &md);
    memFree(col);
    memFree(hgt);
    for (i = 0, n = lv ? (size_t)*w * (size_t)*h : 0; i < n; i++)
        lv[i] = lv[i * 4];          /* (b: the height) */
    return lv;
}

/* ---- (native renderer, 2026-12-29) a companion made by a worker while a level loads (src\native\njobs.c): the pictures are read and
 * the material looked up on the main thread, the pixels and the device's texture made by the job, the texture given it by
 * the main thread (texDepthCollect). The same functions as without workers. ---- */
typedef struct TDJOB {
    struct TDJOB *next;
    volatile long done;
    D8TEXTURE *hw, *dep;
    unsigned char *col, *hgt, *nrm, *rgh;       /* (its own) */
    int w, h, clampU, clampV, over;
    double ms;
    MATDEF md;
    char name[0x40];
} TDJOB;

static TDJOB *s_tdJobs;
static NJGROUP s_tdGroup;
static int s_tdAsync;

void texDepthAsync(int on)
{
    s_tdAsync = on && g_modern.texThreads != 1;     /* (TexThreads=1: one after the other) */
}

/* the companion's levels and texture; NULL none */
static D8TEXTURE *matCompanion(const unsigned char *col, const unsigned char *hgt, const unsigned char *nrm,
                               const unsigned char *rgh, int w, int h, int clampU, int clampV, const MATDEF *md)
{
    unsigned char *lv[16];
    int i, n, cw, ch, ok = 1;
    D8TEXTURE *dep;
    memset(lv, 0, sizeof(lv));
    lv[0] = makeMatLevel0(col, hgt, nrm, rgh, w, h, clampU, clampV, md);
    for (n = 1, cw = w, ch = h; lv[0] && (cw > 1 || ch > 1) && n < 16; n++)
        if (!(lv[n] = halve(lv[n - 1], cw, ch, &cw, &ch))) {
            ok = 0;
            break;
        }
    dep = lv[0] && ok ? d8CreateTexture(w, h, n, (const unsigned char *const *)lv) : NULL;
    for (i = 0; i < 16; i++)
        memFree(lv[i]);
    return dep;
}

static void matAttached(D8TEXTURE *hw, D8TEXTURE *dep, const char *name, const MATDEF *md, int w, int h, int over, double ms)
{
    unsigned kind = 0;
    if (!dep) {
        s_skipped++;
        return;
    }
    if (md->flags & MATF_TYRE)
        kind |= D8TD_TYRE;
    if (md->flags & MATF_GROUND)
        kind |= D8TD_GROUND;
    d8TexDepthAttach(hw, dep, kind);
    s_made++;
    s_overridden += over;
    s_tyres += (kind & D8TD_TYRE) != 0;
    s_ground += (kind & D8TD_GROUND) != 0;
    s_bytes += (long long)w * h * 4 * 4 / 3;
    s_ms += ms;
    logLevel(5, "texdepth: %s %ix%i material (%s) normal %.2f depth %.3f rough %.2f metal %.2f detail %s %.2f%s\n",
             name, w, h, (md->flags & MATF_MOD) ? "mod" : (md->flags & MATF_CURATED) ? "curated" : "fallback",
             (double)md->normal, (double)((md->flags & MATF_PARALLAX) ? md->depth : 0.0f), (double)md->rough,
             (double)md->metal, matDetailName(md->detailKind), (double)md->detail, over ? " override" : "");
}

static void tdJob(void *arg)
{
    TDJOB *j = (TDJOB *)arg;
    double t0 = nowMs();
    j->dep = matCompanion(j->col, j->hgt, j->nrm, j->rgh, j->w, j->h, j->clampU, j->clampV, &j->md);
    memFree(j->col);
    memFree(j->hgt);
    memFree(j->nrm);
    memFree(j->rgh);
    j->ms = nowMs() - t0;
    InterlockedExchange(&j->done, 1);
}

int texDepthCollect(int wait)
{
    TDJOB **p = &s_tdJobs;
    int n = 0;
    if (!s_tdJobs)
        return 0;
    if (wait)
        njobsWait(&s_tdGroup);
    while (*p) {
        TDJOB *j = *p;
        if (!j->done) {
            n++;
            p = &j->next;
            continue;
        }
        *p = j->next;
        matAttached(j->hw, j->dep, j->name, &j->md, j->w, j->h, j->over, j->ms);
        memFree(j);
    }
    return n;
}

/* [Surfaces] Materials: the companion of a texture that has a material (material.c), none for the others */
static void texMatUpload(TEXTURE *t, D8TEXTURE *hw, const unsigned char *base, int width, int height)
{
    MATDEF md;
    unsigned char *nrm, *hgt, *rgh, *col = NULL;
    int nw = 0, nh = 0, hw2 = 0, hh = 0, rw = 0, rh = 0, w, h, cu = (t->state & 1) != 0, cv = (t->state & 2) != 0;
    double t0 = nowMs();
    D8TEXTURE *dep;
    TDJOB *j;
    if (!matOfTexture(t, &md)) {
        s_skipped++;
        logLevel(6, "texdepth: %s: no material, no relief\n", t->name);
        return;
    }
    matAttach(hw, &md);
    if (!(md.flags & MATF_DEPTH))
        return;                     /* (foliage / grass only: the material, no companion) */
    nrm = pictureBGRA(t->name, "_n", &nw, &nh);
    hgt = pictureBGRA(t->name, "_h", &hw2, &hh);
    rgh = pictureBGRA(t->name, "_r", &rw, &rh);
    w = nrm ? nw : hgt ? hw2 : width;
    h = nrm ? nh : hgt ? hh : height;
    if (w != width || h != height)
        col = resample(base, width, height, w, h);
    if (hgt && (hw2 != w || hh != h)) {
        unsigned char *r = resample(hgt, hw2, hh, w, h);
        memFree(hgt);
        hgt = r;
    }
    if (rgh && (rw != w || rh != h)) {
        unsigned char *r = resample(rgh, rw, rh, w, h);
        memFree(rgh);
        rgh = r;
    }
    if (s_tdAsync && (j = (TDJOB *)memCalloc(1, sizeof(TDJOB))) != NULL) {
        if (!col && (col = (unsigned char *)memAlloc((size_t)w * (size_t)h * 4)) != NULL)
            memcpy(col, base, (size_t)w * (size_t)h * 4);
        if (col) {
            j->hw = hw;
            j->col = col, j->hgt = hgt, j->nrm = nrm, j->rgh = rgh;
            j->w = w, j->h = h, j->clampU = cu, j->clampV = cv;
            j->over = nw || hw2 || rw;
            j->md = md;
            strncpy(j->name, t->name, sizeof(j->name) - 1);
            j->next = s_tdJobs;
            s_tdJobs = j;
            njobsPush(NJ_HIGH, &s_tdGroup, tdJob, j);
            return;
        }
        memFree(j);
    }
    dep = matCompanion(col ? col : base, hgt, nrm, rgh, w, h, cu, cv, &md);
    memFree(col);
    memFree(nrm);
    memFree(hgt);
    memFree(rgh);
    matAttached(hw, dep, t->name, &md, w, h, nw || hw2 || rw, nowMs() - t0);
}
#endif

unsigned char *texDepthPicture(const char *name, const char *suffix, int *w, int *h)
{
    return pictureBGRA(name, suffix, w, h);
}

void texDepthUpload(TEXTURE *t, D8TEXTURE *hw, const unsigned char *const *levels, int width, int height, int mips)
{
    unsigned char *lv[16], *nrm, *hgt, *col = NULL, *hsrc = NULL;
    const unsigned char *base;
    int nw = 0, nh = 0, hw2 = 0, hh = 0, w, h, i, water, metal, wet, made;
    unsigned kind;
    double t0;
    D8TEXTURE *dep;
#ifdef RC_NATIVE_RENDER
    nsssTexture(t, hw);             /* (Subsurface) */
    nsmokeTexture(t, levels, width, height, mips);     /* (DepthParticles: the ground's mean colour) */
    if (g_modern.lampLights && t && hw && !(t->state & 0x10)) {     /* (LampLights: a lamp's glass shines itself) */
        MATDEF md;
        if (matOfTexture(t, &md) && (md.flags & MATF_LAMP)) {
            float l[8];
            memcpy(l, md.lampCol, 12);
            if (l[0] < 0.0f || l[0] + l[1] + l[2] <= 0.0f)
                l[0] = l[1] = l[2] = 1.0f;
            l[3] = md.flags & MATF_LAMPNIGHT ? md.lampDim - 1.0f : 1.0f - md.lampDim;  /* (below 0: at night only) */
            memcpy(&l[4], md.lampGlass, 16);
            d8TexLamp(hw, l);
        }
    }
#endif
    if (!d8TexDepthEnabled() || !t || !hw || !levels || !levels[0])
        return;
    if (t->state & 0x10) {          /* a light map: flagged only (its brightness for the shader) */
        d8TexDepthAttach(hw, NULL, D8TD_LIGHTMAP);
        return;
    }
    if (!texIsModel(t) || texIsPlaceholder(t) || (t->state & (TEXS_CUBE | 0x40)) || width < MIN_SIDE ||
        height < MIN_SIDE || mips < 1 || mips > 16)
        return;
    if (!_strnicmp(t->name, "sky", 3) || ciHas(t->name, "cloud") || ciHas(t->name, "stars") ||
        ciHas(t->name, "flar")) {   /* the sky dome, its stars, the lens flare: no relief */
        s_skipped++;
        return;
    }
#ifdef RC_NATIVE_RENDER
    if (g_modern.materials) {       /* (native renderer: only the textures with a material get relief) */
        texMatUpload(t, hw, levels[0], width, height);
        return;
    }
#endif
    t0 = nowMs();
    kind = kindOf(t, &water, &metal, &wet);
    base = levels[0];
    nrm = pictureBGRA(t->name, "_n", &nw, &nh);
    hgt = pictureBGRA(t->name, "_h", &hw2, &hh);
    w = nrm ? nw : hgt ? hw2 : width;
    h = nrm ? nh : hgt ? hh : height;
    if (w != width || h != height)
        col = resample(base, width, height, w, h);
    if (hgt && (hw2 != w || hh != h)) {
        hsrc = resample(hgt, hw2, hh, w, h);
        memFree(hgt);
        hgt = hsrc;
    }
    if (nrm && (nw != w || nh != h)) {  /* (never: nrm sets the size) */
        memFree(nrm);
        nrm = NULL;
    }
    memset(lv, 0, sizeof(lv));
    {
        const unsigned char *c0 = (w == width && h == height) ? base : col;
        lv[0] = c0 ? makeLevel0(c0, hgt ? hgt : c0, nrm, w, h, (t->state & 1) != 0, (t->state & 2) != 0, kind, water,
                                metal, wet, nrm || hgt)
                   : NULL;
    }
    made = 1;
    {   /* the chain: always a full one (2026-12-04: the parallax takes the height map's mean from its smallest mip,
         * ps.frag / d8d3d11.c; a base of a single level gave its companion one too) */
        int n = 1, cw = w, ch = h;
        (void)mips;
            while ((cw > 1 || ch > 1) && n < 16) {
                cw = cw > 1 ? cw >> 1 : 1;
                ch = ch > 1 ? ch >> 1 : 1;
                n++;
            }
        cw = w;
        ch = h;
        mips = n;                   /* (the companion's levels, for the log) */
        for (i = 1; lv[0] && i < n; i++)
            if (!(lv[i] = halve(lv[i - 1], cw, ch, &cw, &ch))) {
                made = 0;
                break;
            }
        dep = lv[0] && made ? d8CreateTexture(w, h, n, (const unsigned char *const *)lv) : NULL;
        for (i = 0; i < n; i++)
            memFree(lv[i]);
    }
    memFree(col);
    memFree(nrm);
    memFree(hgt);
    if (!dep) {
        s_skipped++;
        logLevel(6, "texdepth: %s %ix%i: no companion (see-through, flat or no memory)\n", t->name, width, height);
        return;
    }
    d8TexDepthAttach(hw, dep, kind);
    s_made++;
    s_overridden += nw || hw2;
    s_tyres += (kind & D8TD_TYRE) != 0;
    s_ground += (kind & D8TD_GROUND) != 0;
    s_bytes += (long long)w * h * 4 * 4 / 3;
    s_ms += nowMs() - t0;
    logLevel(5, "texdepth: %s %ix%i (%i levels) %s%s%s%s%s\n", t->name, w, h, mips, (kind & D8TD_TYRE) ? " tyre" : "",
             (kind & D8TD_GROUND) ? " ground" : "", water ? " water" : "", metal ? " metal" : "",
             (nw || hw2) ? " override" : "");
}

/* the emissive companion (the user's wish 2026-12-03: a mod gives a car a glowing texture, its lamps lit at night):
 * for a 3D model's texture (as above: not a light map, a cube, a detail layer or a placeholder) the picture
 * <name>_emit, else <name without its trailing digits>_emit (one for all of a car's paints: ps2half2_sk1 .. 3 ->
 * ps2half2_sk_emit), found through the game's texture path (a mod's .png / .dds / .csi); black does nothing, a colour
 * is added to the surface during a night race's lit pass (d3d8emu.c emConstants). Its own size, a full mip chain.
 * A second picture <name>_emitboost (the same two names; the user's wish 2026-12-04: the Redneck's beacons lit while
 * it boosts, as on the PS2) is lit only while the car boosts (night.c nightInstBoost): its colour goes into the
 * companion with alpha 0 there (the shaders: alpha 1 always lit, 0 only boosting), resampled to the _emit's size. */
static unsigned char *emitPicture(const TEXTURE *t, const char *suffix, int *w, int *h)
{
    char base[0x40];
    unsigned char *p = pictureBGRA(t->name, suffix, w, h);
    int k;
    if (p)
        return p;
    strncpy(base, t->name, sizeof(base) - 1);
    base[sizeof(base) - 1] = 0;
    k = (int)strlen(base);
    while (k > 0 && base[k - 1] >= '0' && base[k - 1] <= '9')
        base[--k] = 0;
    if (k == (int)strlen(t->name) || k == 0)
        return NULL;
    return pictureBGRA(base, suffix, w, h);
}

void texEmitUpload(TEXTURE *t, D8TEXTURE *hw)
{
    unsigned char *lv[16], *bo;
    int w = 0, h = 0, bw = 0, bh = 0, n, i, ok = 1, cw, ch;
    D8TEXTURE *em;
    if (!t || !hw || !texIsModel(t) || texIsPlaceholder(t) || (t->state & (TEXS_CUBE | 0x10 | 0x40)))
        return;
    memset(lv, 0, sizeof(lv));
    lv[0] = emitPicture(t, "_emit", &w, &h);
    bo = emitPicture(t, "_emitboost", &bw, &bh);
    if (!lv[0] && bo) {             /* (only the boost's: a black companion of its size) */
        w = bw, h = bh;
        if ((lv[0] = (unsigned char *)memAlloc((size_t)w * (size_t)h * 4)) != NULL)
            memset(lv[0], 0, (size_t)w * (size_t)h * 4);
    }
    if (!lv[0]) {
        memFree(bo);
        return;
    }
    for (i = 0; i < w * h; i++)     /* (the _emit's own texels: always lit) */
        lv[0][i * 4 + 3] = 255;
    if (bo && (bw != w || bh != h)) {
        unsigned char *r = resample(bo, bw, bh, w, h);
        memFree(bo);
        bo = r;
    }
    if (bo) {
        int lit = 0;
        for (i = 0; i < w * h; i++) {
            const unsigned char *b = bo + i * 4;
            unsigned char *d = lv[0] + i * 4;
            int c;
            if (b[0] <= 8 && b[1] <= 8 && b[2] <= 8)
                continue;
            for (c = 0; c < 3; c++)
                d[c] = b[c] > d[c] ? b[c] : d[c];
            d[3] = 0;
            lit++;
        }
        for (i = 0; i < w * h; i++)   /* (the black texels around them too: the smaller mips keep them dark) */
            if (bo[i * 4] > 8 || bo[i * 4 + 1] > 8 || bo[i * 4 + 2] > 8) {
                int x = i % w, y = i / w, dx, dy;
                for (dy = -4; dy <= 4; dy++)
                    for (dx = -4; dx <= 4; dx++) {
                        unsigned char *d = lv[0] + ((size_t)((y + dy + h) % h) * w + (x + dx + w) % w) * 4;
                        if (d[0] <= 8 && d[1] <= 8 && d[2] <= 8)
                            d[3] = 0;
                    }
            }
        memFree(bo);
        logLevel(3, "texture %s: emissive while boosting: %i texels\n", t->name, lit);
    }
    cw = w, ch = h;
    for (n = 1; (cw > 1 || ch > 1) && n < 16; n++)
        if (!(lv[n] = halve(lv[n - 1], cw, ch, &cw, &ch))) {
            ok = 0;
            break;
        }
    em = ok ? d8CreateTexture(w, h, n, (const unsigned char *const *)lv) : NULL;
    for (i = 0; i < 16; i++)
        memFree(lv[i]);
    if (em) {
        d8EmitAttach(hw, em);
        logLevel(3, "texture %s: emissive companion %ix%i\n", t->name, w, h);
    }
}

void texDepthLevel(void)
{
    float d[3], az, el;
    const char *from = "ShadowAzimuth / ShadowElevation";
    if (!d8TexDepthEnabled())
        return;
    az = g_modern.shadowAzimuth;
    el = g_modern.shadowElevation;
    if (rtShadowMarkerDir(d)) {     /* the level's sun marker, 20 .. 70 degrees high */
        az = atan2f(d[0], d[2]) * 57.29578f;
        el = asinf(d[1] < -1.0f ? -1.0f : d[1] > 1.0f ? 1.0f : d[1]) * 57.29578f;
        el = el < 20.0f ? 20.0f : el > 70.0f ? 70.0f : el;
#ifdef RC_NATIVE_RENDER
        if (g_modern.materials) {   /* (native renderer Materials: as high as the shadows' sun, so the relief, the ruts'
                                     * walls and the drawn shadows agree) */
            float lo = g_modern.shadows == SHADOWS_REALTIME ? g_modern.shadowMinElevation : 45.0f;
            el = el < lo ? lo : el;
        }
#endif
        from = "the level's SUN_AF marker";
    }
    d[0] = sinf(az * 0.017453292f) * cosf(el * 0.017453292f);
    d[1] = sinf(el * 0.017453292f);
    d[2] = cosf(az * 0.017453292f) * cosf(el * 0.017453292f);
#ifdef RC_NATIVE_RENDER
    if (nsunLevelDir(d))            /* (native renderer: the track's one sun, nsun.c) */
        from = "nsun.c instead of these angles";
#endif
    d8TexDepthLight(d);
    logMsg("texdepth: light azimuth %.1f elevation %.1f (%s); companions so far: %i made (%i tyre, %i ground, %i from "
           "overrides), %i skipped, %.1f MB, %.0f ms", az, el, from, s_made, s_tyres, s_ground, s_overridden,
           s_skipped, (double)s_bytes / 1048576.0, s_ms);
}

void texDepthPass(int on, int instance)
{
    d8TexDepthSurface(on && !s_suspend, instance);
}

void texDepthFrame(void)
{
    static int checked, toggle, logged = -1, seen = -1, quiet;
    static double last, winStart, sum;
    static int frames;
    double t, dt;
    if (!checked) {
        char v[32];
        checked = 1;
        toggle = platGetEnv("RCCARSRE_TDTOGGLE", v, sizeof(v)) ? atoi(v) : 0;
    }
    if (!d8TexDepthEnabled())
        return;
    if (s_made != seen) {           /* (the totals once the uploads have settled for 120 frames) */
        seen = s_made;
        quiet = 0;
    } else if (s_made != logged && ++quiet >= 120) {
        logMsg("texdepth: %i companions (%i tyre, %i ground, %i from overrides), %i textures skipped, %.1f MB, %.0f ms "
               "of CPU", s_made, s_tyres, s_ground, s_overridden, s_skipped, (double)s_bytes / 1048576.0, s_ms);
        logged = s_made;
    }
    if (!toggle)
        return;
    t = nowMs();
    dt = last > 0.0 ? t - last : 0.0;
    last = t;
    if (winStart <= 0.0) {
        winStart = t;
        sum = 0.0;
        frames = 0;
        return;
    }
    if (dt > 0.0 && dt < 500.0) {
        sum += dt;
        frames++;
    }
    if (t - winStart >= toggle * 1000.0) {
        logMsg("texdepth: effects %s for %.1f s: %i frames, mean frame time %.3f ms", s_suspend ? "OFF" : "on",
               (t - winStart) / 1000.0, frames, frames ? sum / frames : 0.0);
        winStart = t;
        sum = 0.0;
        frames = 0;
        s_suspend = !s_suspend;
    }
}
