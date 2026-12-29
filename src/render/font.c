/* Bitmap fonts (0x46fcf0 - 0x471210), see font.h. The original's x87 float-to-int conversions (__ftol) truncate
 * toward zero, like the C casts here. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "rend.h"
#include "rhw.h"
#include "font.h"
#include "modern.h"

#define FTOL(x) ((int)(x))

/* FONT.scale (+0x0c4, 1.0 in the original); modern: 0 (every font made by fontCreate) = the current UiScale factor,
 * read at each use (a fixed UiScale's value, or UiScale=auto's factor of the render size; a dev-mode `set UiScale`
 * reaches every font too), else the value itself (temporary: raceresults.c origWidth's 1.0, luamod.c's HUD texts) */
static float fscale(const FONT *f)
{
    return f->scale > 0.0f ? f->scale : g_modern.uiScale;
}

/* @ 0x46fcf0 */
static int spacing(const FONT *f, unsigned flags)
{
    return FTOL((double)((flags & FONT_PROP) ? f->spacingProp : f->spacingFixed) * fscale(f));
}

/* @ 0x46fd20 */
static int spaceWidth(const FONT *f, unsigned flags)
{
    return FTOL((double)((flags & FONT_PROP) ? f->spaceProp : f->cellW) * fscale(f));
}

/* @ 0x46fcf0  the space between letters */
int fontSpacing(const FONT *f, unsigned flags)
{
    return spacing(f, flags);
}

/* @ 0x46fd80  the cell's width */
int fontCellWidth(const FONT *f)
{
    return FTOL((double)f->cellW * fscale(f));
}

/* @ 0x46fd60 */
int fontLineHeight(const FONT *f)
{
    return FTOL((double)f->lineH * fscale(f));
}

/* @ 0x46fda0  -1 end of the text, -2 a line break */
int fontCharWidth(const FONT *f, unsigned char c, unsigned flags)
{
    if (!c)
        return -1;
    if (c == '\n' || c == '\r')
        return -2;
    if (c == ' ')
        return spaceWidth(f, flags);
    if (f->glyph[c].page == -1) {
        c = f->defChar;
        if (f->glyph[c].page == -1)
            return spaceWidth(f, flags);
    }
    if (flags & FONT_PROP)
        return FTOL((double)f->glyph[c].w * fscale(f));
    return FTOL((double)f->cellW * fscale(f));
}

/* @ 0x46fe80  the width of the first line */
int fontTextWidth(const FONT *f, const char *s, unsigned flags)
{
    int w, sp, n;
    if (!f || !s || (w = fontCharWidth(f, (unsigned char)s[0], flags)) < 0)
        return 0;
    sp = spacing(f, flags);
    for (n = fontCharWidth(f, (unsigned char)s[1], flags); n >= 0; n = fontCharWidth(f, (unsigned char)s[1], flags)) {
        w += n + sp;
        s++;
    }
    return w;
}

/* @ 0x46ff00  the width of the first n characters */
int fontTextWidthN(const FONT *f, const char *s, int n, unsigned flags)
{
    int w, sp, next, i;
    if (!f || !s || n < 1 || (w = fontCharWidth(f, (unsigned char)s[0], flags)) < 0)
        return 0;
    sp = spacing(f, flags);
    next = fontCharWidth(f, (unsigned char)s[1], flags);
    for (i = 1; next >= 0 && i < n; i++) {
        w += next + sp;
        next = fontCharWidth(f, (unsigned char)s[i + 1], flags);
    }
    return w;
}

/* @ 0x470480 */
static void fontMetrics(FONT *f)
{
    if (f) {
        f->lineH = (unsigned short)(f->bottom - f->top + 1);
        f->lineH2 = (unsigned short)(f->bottom - f->top2 + 1);
    }
}

/* @ 0x46ffa0 */
FONT *fontCreate(unsigned flags, const char *name, int spacingProp, int spacingFixed, int lineGap, int spaceProp,
                 int cellW, int cellH, int p9, int p10, int top, int top2, int base, int bottom)
{
    FONT *f;
    int i;
    cellH &= 0xffff;
    p9 &= 0xffff, p10 &= 0xffff, top &= 0xffff, top2 &= 0xffff, base &= 0xffff, bottom &= 0xffff;
    if (!name || bottom > cellH - 1 || base > bottom || p9 > base || p10 > base || top > p9 || top2 > p10)
        return NULL;
    f = (FONT *)memCalloc(1, sizeof(FONT));
    if (!f)
        return NULL;
    f->flags = flags;
    lstrcpynA(f->name, name, sizeof(f->name));
    f->spacingProp = spacingProp;
    f->spacingFixed = spacingFixed;
    f->lineGap = lineGap;
    f->spaceProp = spaceProp;
    f->cellW = (unsigned short)cellW;
    f->cellH = (unsigned short)cellH;
    f->top = (unsigned short)top;
    f->top2 = (unsigned short)top2;
    f->p9 = (unsigned short)p9;
    f->p10 = (unsigned short)p10;
    f->bottom = (unsigned short)bottom;
    f->base = (unsigned short)base;
    f->scale = 0.0f;                /* 1.0 in the original; modern: 0 = the live UiScale factor (fscale; 1.0 with
                                     * UiScale=1, so the original's numbers) */
    for (i = 0; i < 256; i++) {
        f->glyph[i].page = -1;
        f->glyph[i].x0 = f->glyph[i].w = f->glyph[i].cellX = f->glyph[i].cellY = 0;
    }
    f->defChar = 0;
    fontMetrics(f);
    return f;
}

/* @ 0x470150 */
void fontFree(FONT *f)
{
    int i;
    if (!f)
        return;
    fontFreeHd(f);                  /* modern */
    for (i = 0; i < 4; i++) {
        if (f->pic[i] && !f->shared[i]) {
            csiDestroyImage(f->pic[i]);
            texDestroy(f->tex[i]);
        }
        f->pic[i] = NULL;
        f->tex[i] = NULL;
        f->shared[i] = 0;
    }
    memFree(f);
}

/* @ 0x4704c0  the glyph of c in cell idx: its ink columns are the pixels that differ from bg */
static int glyphScan(FONT *f, const csiPICTURE *pic, int cols, int cells, int idx, unsigned char c, int page,
                     const imPIXEL *bg)
{
    FONTGLYPH *g = &f->glyph[c];
    int cw = f->cellW, cellX, cellY, minX = cw - 1, maxX = 0, x, y;
    imPIXEL px;
    if (idx < 0 || idx >= cells)
        return 0;
    cellY = (idx / cols) * f->cellH;
    cellX = (idx % cols) * cw;
    for (y = 0; y < (int)f->cellH; y++)
        for (x = 0; x < (int)f->cellW; x++) {
            csiGetImPixel(pic, x + cellX, y + cellY, 0, &px);
            if (fabsf(bg->r - px.r) >= 0.0001f || fabsf(bg->g - px.g) >= 0.0001f || fabsf(bg->b - px.b) >= 0.0001f ||
                fabsf(bg->a - px.a) >= 0.0001f) {
                if (x < minX)
                    minX = x;
                if (x > maxX)
                    maxX = x;
            }
        }
    g->page = page;
    g->cellX = (unsigned short)cellX;
    g->cellY = (unsigned short)(f->top + cellY);
    if (maxX < minX) {
        g->x0 = 0;
        g->w = 0;
        return 1;
    }
    g->w = (unsigned short)(maxX - minX + 1);
    g->x0 = (unsigned short)minX;
    return 1;
}

/* @ 0x4701a0  a page: from a texture of the texture manager with its picture kept (fromTexture), or from a
 * picture file; chars lists the characters in cell order (a space skips a cell, a line break restarts at cell 0) */
int fontLoad(FONT *f, const char *texName, const char *chars, int fromTexture)
{
    static const imPIXEL bg = {0.0f, 0.0f, 0.0f, 0.0f};
    csiPICTURE *pic;
    TEXTURE *t;
    int page = 0, cols, cells, idx, k, n;
    if (!f || f->pic[3] || !texName || !*texName || !chars || !*chars)
        return 0;
    while (f->pic[page])
        if (++page > 3)
            return 0;
    if (!fromTexture) {
        char base[MAX_PATH], *s;
        pic = csiLoadPicture(texName);
        if (!pic)
            return 0;
        s = (char *)strrchr(texName, '\\');   /* tfsGetName + tfsAddExt: the file's name without its extension */
        lstrcpynA(base, s ? s + 1 : texName, sizeof(base));
        s = strrchr(base, '.');
        if (s)
            *s = 0;
        t = texCreate(base, 0, 0);
        if (t) {
            if (texSetPicture(t, pic, 0) && (!rhwIsActive() || texLoad(t, NULL))) {
                f->pic[page] = pic;
                f->tex[page] = t;
                f->shared[page] = 0;
                goto scan;
            }
            texDestroy(t);
        }
        csiDestroyImage(pic);
        return 0;
    }
    t = texFind(texName);
    if (!t || !t->pic)
        return 0;
    f->tex[page] = t;
    f->pic[page] = t->pic;
    f->shared[page] = 1;
scan:
    pic = f->pic[page];
    cols = (int)(pic->h.width / f->cellW);
    cells = (int)(pic->h.height / f->cellH) * cols;
    if (cells <= 0)
        return 0;
    idx = 0;
    n = (int)strlen(chars);
    for (k = 0; k < n; k++) {
        unsigned char c = (unsigned char)chars[k];
        if (c == ' ')
            idx++;
        else if (c == '\n' || c == '\r')
            idx = 0;
        else {
            if (!glyphScan(f, pic, cols, cells, idx, c, page, &bg))
                break;
            idx++;
        }
    }
    f->invW[page] = 1.0f / (float)pic->h.width;
    f->invH[page] = 1.0f / (float)pic->h.height;
    f->halfInvW[page] = f->invW[page] * 0.5f;
    f->halfInvH[page] = f->invH[page] * 0.5f;
    return 1;
}

/* @ 0x470450  every page's texture is on the hardware */
int fontReady(const FONT *f)
{
    int i;
    for (i = 0; i < 4; i++)
        if (f->tex[i] && !(f->tex[i]->state & TEXS_UPLOADED))
            return 0;
    return 1;
}

/* @ 0x470660 */
void fontSetDefaultChar(FONT *f, unsigned char c)
{
    if (c && f->glyph[c].page == -1) {
        f->defChar = 0;
        return;
    }
    f->defChar = c;
}

/* @ 0x470d80  box clipped to rect: 0x1000 outside, 1 / 2 / 0x10 / 0x20 left / right / top / bottom cut */
static unsigned clipBox(const int *rect, const int *box, int *out)
{
    unsigned r;
    if (box[2] < rect[0] || box[3] < rect[1] || rect[2] < box[0] || rect[3] < box[1]) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return 0x1000;
    }
    out[0] = box[0];
    out[1] = box[1];
    out[2] = box[2];
    out[3] = box[3];
    r = out[0] < rect[0];
    if (r)
        out[0] = rect[0];
    if (rect[2] < out[2]) {
        out[2] = rect[2];
        r |= 2;
    }
    if (out[1] < rect[1]) {
        out[1] = rect[1];
        r |= 0x10;
    }
    if (rect[3] < out[3]) {
        out[3] = rect[3];
        r |= 0x20;
    }
    return r;
}

/* @ 0x470b70  one character at (x, y): 1 with a quad, 0 without (a space, no glyph, outside); *cw its advance */
static int glyphPlace(const FONT *f, unsigned char c, unsigned color, const int *rect, unsigned flags, FONTQUAD *q,
                      int x, int y, int *cw)
{
    const FONTGLYPH *g;
    int box[4], cl[4], w, dl, dt, dw, dh;
    unsigned clip;
    w = fontCharWidth(f, c, flags);
    if (w < 1) {
        *cw = 0;
        return 0;
    }
    *cw = w;
    if (c == ' ')
        return 0;
    if (f->glyph[c].page == -1) {
        if (f->glyph[f->defChar].page == -1)
            return 0;
        c = f->defChar;
    }
    box[0] = x;
    box[1] = y;
    box[2] = w - 1 + x;
    box[3] = fontLineHeight(f) - 1 + y;
    clip = clipBox(rect, box, cl);
    if (clip & 0x1000)
        return 0;
    g = &f->glyph[c];
    q->color = color;
    q->page = g->page;
    q->pic = f->pic[g->page];
    if (clip & 1) {
        q->x0 = cl[0];
        dl = cl[0] - x;
    } else {
        q->x0 = x;
        dl = 0;
    }
    if (clip & 0x10) {
        q->y0 = cl[1];
        dt = cl[1] - y;
    } else {
        q->y0 = y;
        dt = 0;
    }
    dw = cl[2] - cl[0];
    dh = cl[3] - cl[1];
    q->sy0 = FTOL((double)dt / fscale(f)) + g->cellY;
    q->sy1 = FTOL((double)dh / fscale(f)) + q->sy0;
    q->sx0 = FTOL((double)dl / fscale(f)) + g->cellX;
    if (flags & FONT_PROP)
        q->sx0 += g->x0;
    q->sx1 = FTOL((double)dw / fscale(f)) + q->sx0;
    q->x1 = q->x0 + dw;
    q->y1 = q->y0 + dh;
    return 1;
}

/* @ 0x4706a0  lays out text in rect (inclusive pixels): lines split at '\n', aligned by the flags; one colour per
 * character from colors (the line breaks count), then color */
int fontLayout(const FONT *f, const char *text, const int *rect, unsigned flags, unsigned color, int nColors,
               const unsigned *colors, FONTQUAD *out, int max, int *count, int dx, int dy)
{
    static char copy[0x400], tmp[0x400], cut[256][0x200];
    char *lines[256], *p;
    int nLines = 1, nCut = 0, i, k, x, y, n = 0, ci = 0, sp, total, space;
    if (!f || !text || !rect || !count || !out || max < 1 || !f->pic[0] || !*text) {
        if (count)
            *count = 0;
        return 0;
    }
    lstrcpynA(copy, text, sizeof(copy));
    lines[0] = copy;
    for (p = strchr(copy, '\n'); p && nLines <= 0xff; p = strchr(p + 1, '\n')) {
        *p = 0;
        lines[nLines++] = p + 1;
    }
    if ((flags & FONT_ELLIPSIS) && f->glyph['.'].page != -1)
        for (i = 0; i < nLines; i++) {
            const char *line = lines[i];
            if (fontTextWidth(f, line, flags) < rect[2] - rect[0] || !*line)
                continue;
            for (k = 0;; k++) {
                strncpy(tmp, line, (size_t)k + 1);
                tmp[k + 1] = tmp[k + 2] = tmp[k + 3] = '.';
                tmp[k + 4] = 0;
                if (rect[2] - rect[0] <= fontTextWidth(f, tmp, flags)) {
                    tmp[k] = '.';
                    tmp[k + 3] = 0;
                    lstrcpynA(cut[nCut], tmp, sizeof(cut[0]));
                    lines[i] = cut[nCut++];
                    break;
                }
                if (!line[k + 1])
                    break;
            }
        }
    total = FTOL((double)(nLines * f->lineH + (nLines - 1) * f->lineGap) * fscale(f));
    space = rect[3] - rect[1];
    if (flags & FONT_BOTTOM)
        y = space - total;
    else if (flags & FONT_VCENTER)
        y = (space - total) / 2;
    else
        y = 0;
    y += rect[1] + dy;
    sp = spacing(f, flags);
    for (i = 0; i < nLines; i++) {
        const char *s = lines[i];
        int lineW = fontTextWidth(f, s, flags), cw;
        if (lineW > 0) {
            space = rect[2] - rect[0];
            if (flags & FONT_RIGHT)
                x = space - lineW;
            else if (flags & FONT_HCENTER)
                x = (space - lineW) / 2;
            else
                x = 0;
            x += rect[0] + dx;
            for (; *s; s++) {
                unsigned c = color;
                if (colors && ci < nColors)
                    c = colors[ci++];
                if (glyphPlace(f, (unsigned char)*s, c, rect, flags, &out[n], x, y, &cw) && ++n == max) {
                    *count = n;
                    return 1;
                }
                x += cw + sp;
                if (x > rect[2])
                    break;
            }
        }
        y += FTOL((double)(f->lineGap + f->lineH) * fscale(f));
        if (y > rect[3])
            break;
        ci++;
    }
    *count = n;
    return 1;
}

static RENDMAT s_glyphMat;          /* 0x147c238 the material of the last glyph */
static int s_glyphMatInit;          /* 0x147c298 */
static RENDVERTEX s_glyphQuad[4];   /* 0x14768e8 */

/* @ 0x471210  a pixel-exact screen quad (Direct3D 8 pixel centres) with the current material */
static void quadUV(float x0, float y0, float u0, float v0, float x1, float y1, float u1, float v1, unsigned color)
{
    RENDVERTEX *v = s_glyphQuad;
    v[0].x = x0 - 0.5f, v[0].y = y0 - 0.5f, v[0].color = color, v[0].u0 = u0, v[0].v0 = v0;
    v[1].x = x0 - 0.5f, v[1].y = y1 - 0.5f, v[1].color = color, v[1].u0 = u0, v[1].v0 = v1;
    v[2].x = x1 - 0.5f, v[2].y = y1 - 0.5f, v[2].color = color, v[2].u0 = u1, v[2].v0 = v1;
    v[3].x = x1 - 0.5f, v[3].y = y0 - 0.5f, v[3].color = color, v[3].u0 = u1, v[3].v0 = v0;
    rendPoly(4, v, NULL);
}

/* @ 0x471070  f NULL: forget the last material */
static void drawGlyph(const FONT *f, const FONTQUAD *q, unsigned color)
{
    RENDMAT m;
    float u0, v0, u1, v1;
    if (!s_glyphMatInit) {
        s_glyphMatInit = 1;
        memset(&s_glyphMat, 0, sizeof(s_glyphMat));
    }
    if (!f) {
        memset(&s_glyphMat, 0, sizeof(s_glyphMat));
        return;
    }
    memset(&m, 0, sizeof(m));
    m.flags = RENDF_SCREEN | RENDF_BLEND | RENDF_BLEND_ALPHA;
    m.nLayers = 1;
    m.layer[0] = f->hd[q->page] ? f->hd[q->page] : f->tex[q->page];   /* modern: the HD page, same coordinates */
    m.slot[0] = 0;
    if (memcmp(&m, &s_glyphMat, sizeof(m))) {
        s_glyphMat = m;
        rendSetState(&m);
    }
    v1 = (float)((double)(q->sy1 + 1) * f->invH[q->page]);
    u1 = (float)((double)(q->sx1 + 1) * f->invW[q->page]);
    v0 = (float)((double)q->sy0 * f->invH[q->page]);
    u0 = (float)((double)q->sx0 * f->invW[q->page]);
    quadUV((float)q->x0, (float)q->y0, u0, v0, (float)q->x1 + 1.0f, (float)q->y1 + 1.0f, u1, v1, color);
}

/* @ 0x470fa0  drawn without filtering unless the font's flag 1 asks for it */
int fontDrawText(const FONT *f, const char *text, const int *rect, unsigned flags, unsigned color, int nColors,
                 const unsigned *colors, int dx, int dy)
{
    static FONTQUAD quads[0x200];   /* 0x1476a38 */
    int n, i;
    unsigned bilinear;
    if (!*text)
        return 1;
    if (!fontLayout(f, text, rect, flags, color, nColors, colors, quads, 0x200, &n, dx, dy) || n <= 0)
        return 0;
    drawGlyph(NULL, NULL, 0);
    bilinear = rhwGetOptions(RHWO_BILINEAR);
    rhwSetOptions(RHWO_BILINEAR, (f->flags & 1) || f->hd[0]);  /* modern: the HD pages filtered */
    for (i = 0; i < n; i++)
        drawGlyph(f, &quads[i], quads[i].color);
    rhwSetOptions(RHWO_BILINEAR, bilinear != 0);
    return 1;
}

/* @ 0x470e30  rect in pixels as floats */
int fontDrawTextF(const FONT *f, const char *text, const float *rect, unsigned flags, unsigned color)
{
    int r[4];
    if (!rect)
        return 0;
    r[0] = FTOL(rect[0]);
    r[1] = FTOL(rect[1]);
    r[2] = FTOL(rect[2]);
    r[3] = FTOL(rect[3]);
    return fontDrawText(f, text, r, flags, color, 0, NULL, 0, 0);
}

/* @ 0x470ea0  the same, moved by dx, dy pixels */
int fontDrawTextShiftF(const FONT *f, const char *text, const float *rect, unsigned flags, unsigned color, float dx,
                       float dy)
{
    int r[4];
    if (!rect)
        return 0;
    r[0] = FTOL(rect[0]);
    r[1] = FTOL(rect[1]);
    r[2] = FTOL(rect[2]);
    r[3] = FTOL(rect[3]);
    return fontDrawText(f, text, r, flags, color, 0, NULL, FTOL(dx), FTOL(dy));
}
