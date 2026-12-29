/* GMR_VSrollBar [sic] (`&VSB`, class proc 0x4bd600 with 0x4bd930 .. 0x4be1b0): the vertical scroll bar of the
 * tables. A table makes it with 0x4bc290 (gmrTableAddScrollBar: right of the table, below its header, the given
 * width) and tells it the rows (0x4bd970), the rows shown (0x4bd9b0) and the first row shown (0x4bda10); its
 * owner (0x4bd930) gets 0x274 with the step when the bar is clicked. The parts are four sprites of the texture
 * "scrollbar" (found at the class's message 0x69, written into the four tables 0x56e1a0 / 0x56e1f8 / 0x56e2a8 /
 * 0x56e250 that every bar copies at its create): the up and down arrows (states 0 inactive - every row fits -, 1
 * active, 2 under the mouse or just stepped), the track and the thumb (0x4bde60). A click on an arrow steps by one
 * row, on the track above / below the thumb by a page (at most to the ends), with the sound 2 and 0.2 s of the
 * arrow's pressed look; the key steps of the table come through 0x4bda50 / 0x4bdaa0 (gmrtable.c). The user data:
 * include\gmrvsb.h; the geometry: gmrvsbmath.c. */
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rhw.h"
#include "gmr.h"
#include "gmrvsb.h"

#define VSB_ID GMP_FOURCC('&', 'V', 'S', 'B')       /* 0x26565342 */

static VSBPART s_parts[4] = {       /* 0x56e1a0 the up arrow, 0x56e1f8 the down arrow, 0x56e250 the track,
                                     * 0x56e2a8 the thumb */
    {{0.0f, 0.0f, 1.0f, 1.0f}, NULL,
     {{0.0f, 0.0f, 0.125f, 0.59375f}, {0.125f, 0.0f, 0.25f, 0.59375f}, {0.25f, 0.0f, 0.375f, 0.59375f},
      {0.25f, 0.0f, 0.375f, 0.59375f}}, 0},
    {{0.0f, 0.0f, 1.0f, 1.0f}, NULL,
     {{0.375f, 0.40625f, 0.5f, 1.0f}, {0.5f, 0.40625f, 0.625f, 1.0f}, {0.625f, 0.40625f, 0.75f, 1.0f},
      {0.625f, 0.40625f, 0.75f, 1.0f}}, 0},
    {{0.0f, 0.0f, 1.0f, 1.0f}, NULL,
     {{0.0f, 0.59375f, 0.125f, 1.0f}, {0.125f, 0.59375f, 0.25f, 1.0f}, {0.9375f, 0.0f, 1.0f, 1.0f},
      {0.875f, 0.0f, 0.9375f, 1.0f}}, 0},
    {{0.0f, 0.0f, 1.0f, 1.0f}, NULL,
     {{0.75f, 0.0f, 0.875f, 1.0f}, {0.75f, 0.0f, 0.875f, 1.0f}, {0.75f, 0.0f, 0.875f, 1.0f},
      {0.75f, 0.0f, 0.875f, 1.0f}}, 0}};
static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};               /* 0x564830 */
static const float s_away[2] = {-1.0f, -1.0f};                          /* 0x56e300 / 0x56e308 */

static GMRVSB *rec(GMPADDR *a)
{
    return a && a->id == VSB_ID ? (GMRVSB *)a->user : NULL;
}

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

/* @ 0x4be1b0  the arrows' states for the mouse at pt (inactive when every row fits) */
static int hover(GMPADDR *a, const float *pt)
{
    GMRVSB *v = rec(a);
    if (!v || !pt)
        return 0;
    if (v->count <= v->page) {
        v->down.state = 0;
        v->up.state = 0;
        return 1;
    }
    v->down.state = r2dPointInRect(v->down.rect, pt) ? 2 : 1;
    v->up.state = r2dPointInRect(v->up.rect, pt) ? 2 : 1;
    return 1;
}

/* @ 0x4be120  one row up (the sound 2); 1 when it moved */
static int stepUp(GMPADDR *a)
{
    GMRVSB *v = a ? (GMRVSB *)a->user : NULL;
    int pos;
    if (!v)
        return 0;
    pos = v->pos;
    if (pos > 0) {
        v->pos = pos - 1;
        gmrPlaySound(2, a->nmb);
    }
    return pos > 0;
}

/* @ 0x4be160  one row down (the sound 2); 1 when it moved */
static int stepDown(GMPADDR *a)
{
    GMRVSB *v = a ? (GMRVSB *)a->user : NULL;
    int more;
    if (!v)
        return 0;
    more = v->pos < v->count - v->page;
    if (more) {
        v->pos++;
        gmrPlaySound(2, a->nmb);
    }
    return more;
}

/* @ 0x4bd930 */
int gmrVsbSetOwner(GMPADDR *a, GMPADDR *owner, float top, float bottom)
{
    GMRVSB *v;
    if (!a || !owner || !(v = rec(a)))
        return 0;
    v->owner = owner;
    v->top = top;
    v->bottom = bottom;
    return 1;
}

/* @ 0x4bd970  the rows (the arrows' states again, the mouse away) */
int gmrVsbSetCount(GMPADDR *a, int count)
{
    GMRVSB *v;
    if (!a || count < 0 || !(v = rec(a)))
        return 0;
    v->count = count;
    hover(a, s_away);
    return 1;
}

/* @ 0x4bd9b0  the rows shown (above 0) */
int gmrVsbSetPage(GMPADDR *a, int page)
{
    GMRVSB *v;
    if (!a || page <= 0 || !(v = rec(a)))
        return 0;
    v->page = page;
    hover(a, s_away);
    return 1;
}

/* @ 0x4bd9f0  (-1 for no bar) */
int gmrVsbGetPos(GMPADDR *a)
{
    GMRVSB *v = rec(a);
    return v ? v->pos : -1;
}

/* @ 0x4bda10  the first row shown: 0 .. count - 1 (0 with no rows) */
int gmrVsbSetPos(GMPADDR *a, int pos)
{
    GMRVSB *v = rec(a);
    if (!v)
        return 0;
    if ((v->count == 0 && pos == 0) || (pos >= 0 && pos < v->count)) {
        v->pos = pos;
        return 1;
    }
    return 0;
}

/* @ 0x4bda50  a step up by the table's keys: the up arrow pressed for 0.2 s; 1 also when it is at the top */
int gmrVsbStepUp(GMPADDR *a)
{
    GMRVSB *v = rec(a);
    if (!v)
        return 0;
    if (v->pos > 0) {
        if (!stepUp(a))
            return 0;
        v->press = kf(0x3e4ccccd);              /* 0.2 */
        v->flags = 0x100000;
    }
    return 1;
}

/* @ 0x4bdaa0  a step down by the table's keys */
int gmrVsbStepDown(GMPADDR *a)
{
    GMRVSB *v = rec(a);
    if (!v)
        return 0;
    if (v->pos < v->count - v->page) {
        if (!stepDown(a))
            return 0;
        v->press = kf(0x3e4ccccd);
        v->flags = 0x400000;
    }
    return 1;
}

/* @ 0x4bdc30  a part (0 up, 1 down, 2 thumb, 3 track) in the colour; the track in two halves split at the thumb's
 * middle (0.008 in at the sides, 0.02 out at the ends; the half on the side of a step is left out while it shows),
 * then the part with its state's uv */
static int drawPart(GMRVSB *v, int which, unsigned color)
{
    VSBPART *p;
    float rc[4], tr[4], a[4], b[4];
    int state, half = 3;
    if (!v || which < 0 || which > 3)
        return 0;
    p = which == 0 ? &v->up : which == 1 ? &v->down : which == 2 ? &v->thumb : &v->track;
    if (!p->tex)
        return 0;
    rc[0] = p->rect[0];
    rc[1] = p->rect[1];
    rc[2] = p->rect[2];
    rc[3] = p->rect[3];
    vsbThumbRect(v, tr);
    state = p->state;
    switch (which) {
    case 0:
        if (v->page < v->count && (v->flags & 0x100000))
            state = 2;
        break;
    case 1:
        if (v->page < v->count && (v->flags & 0x400000))
            state = 2;
        break;
    case 2:
        rc[0] = tr[0];
        rc[1] = tr[1];
        rc[2] = tr[2];
        rc[3] = tr[3];
        break;
    case 3:
        a[0] = (float)((double)rc[0] + (double)kf(0x3c03126f));    /* 0.008 */
        a[2] = (float)((double)rc[2] - (double)kf(0x3c03126f));
        a[1] = (float)((double)rc[1] - (double)kf(0x3ca3d70a));    /* 0.02 */
        b[3] = (float)((double)rc[3] + (double)kf(0x3ca3d70a));
        b[0] = a[0];
        b[2] = a[2];
        a[3] = b[1] = (float)(((double)tr[1] + (double)tr[3]) * (double)kf(0x3f000000));
        if (v->page < v->count && (v->flags & 0x100000)) {
            /* (stepped up: the upper half left out) */
        } else {
            if (v->page < v->count && (v->flags & 0x400000))
                half = 2;
            r2dSprite(a, p->tex, color, 4, p->uv[3]);
        }
        if (half != 2)
            r2dSprite(b, p->tex, color, 4, p->uv[half]);
        break;
    }
    r2dSprite(rc, p->tex, color, 4, p->uv[state]);
    return 1;
}

/* @ 0x4bdbd0  the track, the arrows, the thumb in the widget's alpha */
static int draw(GMPADDR *a)
{
    GMRVSB *v = rec(a);
    unsigned c;
    if (!v)
        return 0;
    c = gmpGetColor(a) | 0xffffff;
    drawPart(v, 3, c);
    drawPart(v, 0, c);
    drawPart(v, 1, c);
    drawPart(v, 2, c);
    return 1;
}

/* @ 0x4bdf60  a click: on an arrow one row, on the track above / below the thumb a page (to the ends); the owner
 * gets 0x274 with the step */
static int click(GMPADDR *a, const float *pt)
{
    GMRVSB *v;
    VSBPART *parts[4];
    float tr[4];
    int i, step = 0, m;
    if (!a || !pt || !(v = (GMRVSB *)a->user))
        return 0;
    parts[0] = &v->up;
    parts[1] = &v->down;
    parts[2] = &v->thumb;
    parts[3] = &v->track;
    for (i = 0; i < 4; i++)
        if (r2dPointInRect(parts[i]->rect, pt))
            break;
    switch (i) {
    case 0:
        if (!stepUp(a))
            return 1;
        step = -1;
        break;
    case 1:
        if (!stepDown(a))
            return 1;
        step = 1;
        break;
    case 2:
    case 3:
        vsbThumbRect(v, tr);
        if (!(pt[1] >= tr[1])) {                /* above the thumb (fcomp C0) */
            m = v->pos < v->page ? v->pos : v->page;
            step = m < 0 ? 0 : -m;
        } else if (pt[1] > tr[3]) {             /* below it */
            m = v->count - v->pos - v->page;
            if ((m < v->page ? m : v->page) < 0)
                return 1;
            step = m < v->page ? m : v->page;
        }
        if (!step)
            return 1;
        gmrPlaySound(2, a->nmb);
        v->pos += step;
        break;
    default:
        return 0;
    }
    if (step < 0) {
        v->press = kf(0x3e4ccccd);
        v->flags = 0x100000;
    } else if (step > 0) {
        v->press = kf(0x3e4ccccd);
        v->flags = 0x400000;
    }
    gmpSendMsg(v->owner, 0x274, &step, a);
    return 1;
}

/* @ 0x4bd600  GMR_VSrollBar */
int gmrVsbProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMRVSB *v = (GMRVSB *)user;
    int res = 0, i;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (((msg >= 0x71 && msg <= 0x74) || msg == 0x77) && v && param) {    /* the mouse's position */
        v->mouse[0] = ((const float *)param)[0];
        v->mouse[1] = ((const float *)param)[1];
    }
    switch (msg) {
    case GMP_CREATE:
        if (!(v = (GMRVSB *)memCalloc(1, sizeof(GMRVSB)))) {
            logLevel(0, "VSCROLL: No memory\n");
            return 0;
        }
        gmpSetUserData(self, v);
        gmpSetRect(self, s_full);
        gmpSetColor(self, 0xffffffffu);
        if (!s_parts[0].tex) {
            /* rebuild only: the texture looked up again when the class's 0x69 did not find it (the original's
             * 0x69 fails the start then, so it never gets here without it) */
            TEXTURE *t = texFind("scrollbar");
            for (i = 0; i < 4; i++)
                s_parts[i].tex = t;
        }
        v->up = s_parts[0];
        v->down = s_parts[1];
        v->track = s_parts[2];
        v->thumb = s_parts[3];
        return 1;
    case GMP_DESTROY:
        memFree(v);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_TIMER:                             /* the pressed look runs out */
        if (!v)                                 /* (the original reads it without a check) */
            return 1;
        if (v->press > kf(0x358637bd)) {        /* 1e-6 (fcomp: above, ordered) */
            v->press = (float)((double)v->press - (double)g_gmp.dt);
            return 1;
        }
        v->flags = 0;
        return 1;
    case 4:
    case GMP_SET_COLOR:
    case GMP_TIMER_CLASS:
    case 0x8c:
        return 1;
    case GMP_SET_FOCUS:                         /* the focus sound while it can scroll */
        if (v && v->count > v->page)            /* (the original reads it without a check) */
            gmrPlaySound(1, self ? self->nmb : 0);
        return 1;
    case GMP_INIT_APP: {                        /* 0x69: the texture of every bar */
        TEXTURE *t = texFind("scrollbar");
        for (i = 0; i < 4; i++)
            s_parts[i].tex = t;
        if (!t) {
            logLevel(0, "VSCROLL: Can't load texture: scrollbar\n");
            return 0;
        }
        return 1;
    }
    case 0x6a:
    case 0x6b:
    case 0x6c:
    case 0x6d:
    case 0x6e:
    case 0x71:
    case 0x74:
        return 1;
    case 0x72:                                  /* the mouse left or moved: the arrows' states */
    case 0x77:
        hover(self, (const float *)param);
        return 1;
    case 0x73:
        click(self, (const float *)param);
        return 1;
    case 0x265:                                 /* the parts from the rectangle, drawn */
        if (v) {
            float r[4];
            gmpGetRect(self, r);
            vsbLayout(v, r);
        }
        draw(self);
        return 1;
    case 0x267:
    case 0x26f:
        gmpAnimColor(self, 3, 0, 0xff, 0.5f, 0, 1);
        return 1;
    case 0x268:
    case 0x270:
        gmpAnimColor(self, 3, 0xff, 0, 0.5f, 0, 1);
        return 1;
    }
    return 0;
}
