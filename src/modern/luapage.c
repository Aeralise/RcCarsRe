/* API 1.30: native menu pages for Lua mods. The page and its items are Lua userdata in a private per-state
 * registry table. Their memory counts against the mod's budget. Only copied values reach the widgets.
 * Lua calls can replace a definition or even disable the script. Only luaPagesFrame changes the screen stack. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "gmrvsb.h"
#include "gmr.h"
#include "gamefont.h"
#include "gminput.h"
#include "race.h"
#include "racelogic.h"
#include "luamod.h"
#include "luapage.h"
#include "lauxlib.h"

#define ITEMS 8
#define BUTTONS 8
#define ROWS 100
#define COLS 6
#define VALUES 32
#define DEPTH 8
#define BAR_CLASS GMP_FOURCC('&', 'V', 'S', 'B')
#define ROW_Y 0.175f
#define ROW_H 0.036f
#define ROW_STEP 0.05f
#define BAR_W 0.04f

enum { TEXT, CHOICE, SLIDER, LIST, BUTTON };
enum { PRESS = 1, SELECT_ROW, CHANGE, BACK, FIRST_ITEM };
static const char *const callbacks[] = {NULL, "onPress", "onSelect", "onChange", "onBack"};
typedef char LABEL[4][64];

typedef struct ITEM {
    char id[32];
    int type, disabled, value, min, max, step;
    char text[4][256];
} ITEM;

typedef struct CHOICES {
    ITEM item;
    int count;
    LABEL labels[VALUES];
} CHOICES;

typedef struct LISTDATA {
    ITEM item;
    int cols, rows;
    LABEL titles[COLS];
    float widths[COLS];
    unsigned align[COLS], colors[ROWS];
    char cells[ROWS][COLS][63 * 4 + 1];  /* keep UTF-8 for reopening under another language */
} LISTDATA;

typedef struct PAGE {
    lua_State *L;
    char id[32];
    LABEL title;
    int count, items, list;
    ITEM *item[ITEMS + BUTTONS];
} PAGE;

/* GMP addresses must be unique even across hidden screens. Give each stack slot its own range. */
typedef struct VIEW {
    PAGE *page;
    GMPGROUP *group;
    int base, rebuild;
    unsigned dirty;
} VIEW;

enum { TITLE, OK_BUTTON, BACK_BUTTON, BAR, FIRST_WIDGET };
static VIEW views[DEPTH];
static VIEW *building;
static char pagesKey;

/* rc calls may run on a coroutine. Only the state's main thread outlives the registration. */
static lua_State *owner(lua_State *L)
{
    lua_State *main;
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
    main = lua_tothread(L, -1);
    lua_pop(L, 1);
    return main;
}

enum { OPEN_PAGE, CLOSE_PAGE, SHOW_BOX };
static struct {
    GMPGROUP *source;
    lua_State *L;
    int action;
    PAGE *page;
} request;
static struct {
    lua_State *L;
    GMPGROUP *group;
    char text[256], yes[30], no[30];
    int result, ref;
} box;

static VIEW *viewOf(GMPGROUP *g)
{
    int i;
    for (i = 0; g && i < DEPTH; i++)
        if (views[i].group == g)
            return &views[i];
    return NULL;
}

static int result(lua_State *L, int ok)
{
    lua_pushboolean(L, ok);
    return 1;
}

/* Raw reads avoid running a table's __index halfway through a definition change. */
static int field(lua_State *L, int idx, const char *key)
{
    idx = lua_absindex(L, idx);
    lua_pushstring(L, key);
    if (lua_rawget(L, idx) != LUA_TNIL)
        return 1;
    lua_pop(L, 1);
    return 0;
}

static int number(lua_State *L, int idx, const char *key, int def)
{
    lua_Integer v;
    if (!field(L, idx, key))
        return def;
    v = luaL_checkinteger(L, -1);
    if (v < -1000000 || v > 1000000)
        luaL_error(L, "%s is outside -1000000..1000000", key);
    lua_pop(L, 1);
    return (int)v;
}

static int length(lua_State *L, int limit, const char *what)
{
    size_t n;
    luaL_checktype(L, -1, LUA_TTABLE);
    n = lua_rawlen(L, -1);
    if (n > (size_t)limit)
        luaL_error(L, "page allows at most %d %s", limit, what);
    return (int)n;
}

static void readId(lua_State *L, int idx, char id[32])
{
    const char *s;
    if (!field(L, idx, "id"))
        luaL_error(L, "page, item or button needs an id");
    s = luaL_checkstring(L, -1);
    if (!*s || lua_rawlen(L, -1) > 31 ||
        strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != lua_rawlen(L, -1))
        luaL_error(L, "page ids require 1..31 letters, digits, dot, dash or underscore");
    strcpy(id, s);
    lua_pop(L, 1);
}

static void label(lua_State *L, LABEL dst)
{
    int i;
    for (i = 0; i < 4; i++)
        luaPageText(L, -1, dst[i], 64, i);
}

static void readList(lua_State *L, int idx, LISTDATA *t)
{
    int i, j;
    if (field(L, idx, "columns")) {
        int n = length(L, COLS, "columns");
        double sum = 0;
        if (!n || (t->cols && n != t->cols))
            luaL_error(L, "a list needs columns with a fixed count");
        t->cols = n;
        for (i = 0; i < n; i++) {
            double w = 1;
            lua_rawgeti(L, -1, i + 1);
            luaL_checktype(L, -1, LUA_TTABLE);
            if (!field(L, -1, "text"))
                luaL_error(L, "column needs text");
            label(L, t->titles[i]);
            lua_pop(L, 1);
            if (field(L, -1, "width")) {
                w = luaL_checknumber(L, -1);
                if (!(w > 0 && w <= 1))
                    luaL_error(L, "column width must be a positive fraction");
                lua_pop(L, 1);
            }
            t->widths[i] = (float)w;
            sum += w;
            t->align[i] = FONT_VCENTER | FONT_PROP | FONT_ELLIPSIS;
            if (field(L, -1, "align")) {
                const char *s = luaL_checkstring(L, -1);
                if (!strcmp(s, "right"))
                    t->align[i] |= FONT_RIGHT;
                else if (!strcmp(s, "center"))
                    t->align[i] |= FONT_HCENTER;
                else if (strcmp(s, "left"))
                    luaL_error(L, "expected left, center or right");
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        for (i = 0; i < n; i++)
            t->widths[i] = (float)(t->widths[i] / sum);
        lua_pop(L, 1);
    }
    if (!t->cols)
        luaL_error(L, "list requires columns");
    if (field(L, idx, "rows")) {
        t->rows = length(L, ROWS, "rows");
        for (i = 0; i < t->rows; i++) {
            int n;
            lua_rawgeti(L, -1, i + 1);
            luaL_checktype(L, -1, LUA_TTABLE);
            t->colors[i] = 0xffffffffu;
            if (field(L, -1, "color")) {
                t->colors[i] = (unsigned)luaL_checkinteger(L, -1) | 0xff000000u;
                lua_pop(L, 1);
            }
            if (!field(L, -1, "cells"))
                luaL_error(L, "row needs cells");
            n = length(L, t->cols, "cells per row");
            for (j = 0; j < t->cols; j++) {
                t->cells[i][j][0] = 0;
                if (j < n) {
                    char check[64];
                    lua_rawgeti(L, -1, j + 1);
                    luaL_checktype(L, -1, LUA_TSTRING);
                    luaPageText(L, -1, check, sizeof(check), luaLangIndex());
                    if (lua_rawlen(L, -1) >= sizeof(t->cells[i][j]))
                        luaL_error(L, "list cell exceeds 63 characters");
                    strcpy(t->cells[i][j], lua_tostring(L, -1));
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 2);
        }
        lua_pop(L, 1);
    }
    i = number(L, idx, "selected", t->item.value);
    t->item.value = !t->rows ? 0 : i < 1 ? 1 : i > t->rows ? t->rows : i;
}

static size_t itemSize(int type)
{
    return type == LIST ? sizeof(LISTDATA) : type == CHOICE ? sizeof(CHOICES) : sizeof(ITEM);
}

static void readFields(lua_State *L, int idx, ITEM *it)
{
    int i;
    if (field(L, idx, "disabled")) {
        luaL_checktype(L, -1, LUA_TBOOLEAN);
        it->disabled = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    if (it->type == LIST) {
        readList(L, idx, (LISTDATA *)it);
        return;
    }
    if (field(L, idx, "text")) {
        int size = it->type == TEXT ? 256 : it->type == BUTTON ? 128 : 64;
        for (i = 0; i < 4; i++)
            luaPageText(L, -1, it->text[i], size, i);
        lua_pop(L, 1);
    }
    if (it->type == CHOICE) {
        CHOICES *c = (CHOICES *)it;
        if (field(L, idx, "values")) {
            c->count = length(L, VALUES, "choice values");
            for (i = 0; i < c->count; i++) {
                lua_rawgeti(L, -1, i + 1);
                label(L, c->labels[i]);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        if (!c->count)
            luaL_error(L, "choice needs values");
        it->min = 1;
        it->max = c->count;
    } else if (it->type == SLIDER) {
        it->min = number(L, idx, "min", it->min);
        it->max = number(L, idx, "max", it->max);
        it->step = number(L, idx, "step", it->step);
        if (it->min >= it->max || it->step < 1 || it->step > it->max - it->min)
            luaL_error(L, "invalid slider range or step");
        /* GMR_Slider draws a sprite at every tick. */
        if (it->max - it->min > 1000 * it->step)
            luaL_error(L, "slider exceeds 1000 steps");
    } else
        return;
    i = number(L, idx, "value", it->value);
    it->value = i < it->min ? it->min : i > it->max ? it->max : i;
}

/* The userdata's first four user values hold the callbacks, the rest its individual items.
 * A failed registration or update leaves the last good definition in place. */
static int itemIndex(const PAGE *p, const char *id)
{
    int i;
    for (i = 0; i < p->count; i++)
        if (!strcmp(p->item[i]->id, id))
            return i;
    return -1;
}

static void readItems(lua_State *L, PAGE *p, int page, int buttons)
{
    static const char *const types[] = {"text", "choice", "slider", "list", NULL};
    int i, n;
    if (!field(L, 1, buttons ? "buttons" : "items"))
        return;
    n = length(L, buttons ? BUTTONS : ITEMS, buttons ? "buttons" : "items");
    for (i = 0; i < n; i++) {
        int idx, type = BUTTON;
        ITEM *it;
        lua_rawgeti(L, -1, i + 1);
        idx = lua_gettop(L);
        luaL_checktype(L, idx, LUA_TTABLE);
        if (!buttons) {
            if (!field(L, idx, "type"))
                luaL_error(L, "item needs a type");
            type = luaL_checkoption(L, -1, NULL, types);
            lua_pop(L, 1);
            if (type == LIST) {
                if (p->list >= 0)
                    luaL_error(L, "only one list per page");
                p->list = i;
            }
        }
        it = (ITEM *)lua_newuserdatauv(L, itemSize(type), 0);
        memset(it, 0, itemSize(type));
        it->type = type;
        it->max = 100;
        it->step = 1;
        readId(L, idx, it->id);
        if (itemIndex(p, it->id) >= 0)
            luaL_error(L, "duplicate page item id %s", it->id);
        readFields(L, idx, it);
        lua_setiuservalue(L, page, FIRST_ITEM + p->count);
        p->item[p->count++] = it;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

/* Leave the requested page (or nil) on the stack. */
static PAGE *findPage(lua_State *L, const char *id)
{
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &pagesKey) == LUA_TNIL)
        return NULL;
    lua_getfield(L, -1, id);
    lua_remove(L, -2);
    return (PAGE *)lua_touserdata(L, -1);
}

int luaRegisterPage(lua_State *L)
{
    int i, idx;
    PAGE *p, *old;
    luaL_checktype(L, 1, LUA_TTABLE);
    p = (PAGE *)lua_newuserdatauv(L, sizeof(PAGE), FIRST_ITEM - 1 + ITEMS + BUTTONS);
    idx = lua_gettop(L);
    memset(p, 0, sizeof(*p));
    p->L = owner(L);
    p->list = -1;
    readId(L, 1, p->id);
    if (field(L, 1, "title")) {
        label(L, p->title);
        lua_pop(L, 1);
    } else
        for (i = 0; i < 4; i++)
            strcpy(p->title[i], p->id);
    for (i = PRESS; i <= BACK; i++)
        if (field(L, 1, callbacks[i])) {
            luaL_checktype(L, -1, LUA_TFUNCTION);
            lua_setiuservalue(L, idx, i);
        }
    readItems(L, p, idx, 0);
    p->items = p->count;
    readItems(L, p, idx, 1);
    old = findPage(L, p->id);
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &pagesKey) == LUA_TNIL) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &pagesKey);
    }
    lua_pushvalue(L, idx);
    lua_setfield(L, -2, p->id);
    if (old) {
        for (i = 0; i < DEPTH; i++)
            if (views[i].page == old) {
                views[i].page = p;
                views[i].rebuild = 1;
            }
        if (request.page == old)
            request.page = p;
    }
    return result(L, 1);
}

int luaUpdatePage(lua_State *L)
{
    const char *id = luaL_checkstring(L, 1), *item = luaL_checkstring(L, 2);
    PAGE *p;
    ITEM *copy;
    int idx, k, i;
    luaL_checktype(L, 3, LUA_TTABLE);
    p = findPage(L, id);
    if (!p || (k = itemIndex(p, item)) < 0)
        return result(L, 0);
    idx = lua_gettop(L);
    copy = (ITEM *)lua_newuserdatauv(L, itemSize(p->item[k]->type), 0);
    memcpy(copy, p->item[k], itemSize(p->item[k]->type));
    readFields(L, 3, copy);
    lua_setiuservalue(L, idx, FIRST_ITEM + k);
    p->item[k] = copy;
    for (i = 0; i < DEPTH; i++)
        if (views[i].page == p)
            views[i].dirty |= 1u << k;
    return result(L, 1);
}

int luaPageIsMenu(GMPGROUP *g)
{
    return g && g->addr && g->addr->proc == gmrDialogProc && !gmRaceScreen() &&
           !gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0) &&
           !gmpFindAddress(GMP_FOURCC('G', 'U', 'N', 'L'), 0);
}

static int enqueue(lua_State *L, int action, PAGE *p)
{
    GMPGROUP *g = gmpGetTopScreen();
    if (request.L || !luaPageIsMenu(g))
        return 0;
    request.L = owner(L);
    request.source = g;
    request.action = action;
    request.page = p;
    return 1;
}

int luaOpenPage(lua_State *L)
{
    PAGE *p = findPage(L, luaL_checkstring(L, 1));
    int i, freeSlot = 0;
    if (!p)
        return result(L, 0);
    for (i = 0; i < DEPTH; i++) {
        if (views[i].page == p)
            return result(L, 0);
        if (!views[i].group)
            freeSlot = 1;
    }
    return result(L, freeSlot && enqueue(L, OPEN_PAGE, p));
}

int luaClosePage(lua_State *L)
{
    VIEW *v = viewOf(gmpGetTopScreen());
    return result(L, v && v->page && v->page->L == owner(L) && enqueue(L, CLOSE_PAGE, NULL));
}

int luaMessageBox(lua_State *L)
{
    int ref = LUA_NOREF;
    luaL_checktype(L, 1, LUA_TTABLE);
    if (box.group || request.L || !luaPageIsMenu(gmpGetTopScreen()))
        return result(L, 0);
    if (!field(L, 1, "text"))
        return luaL_error(L, "messageBox requires text");
    luaPageText(L, -1, box.text, sizeof(box.text), luaLangIndex());
    lua_pop(L, 1);
    box.yes[0] = box.no[0] = 0;
    if (field(L, 1, "yes")) {
        luaPageText(L, -1, box.yes, sizeof(box.yes), luaLangIndex());
        lua_pop(L, 1);
    }
    if (field(L, 1, "no")) {
        luaPageText(L, -1, box.no, sizeof(box.no), luaLangIndex());
        lua_pop(L, 1);
    }
    if (field(L, 1, "onAnswer")) {
        luaL_checktype(L, -1, LUA_TFUNCTION);
        ref = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    box.L = owner(L);
    box.ref = ref;
    return result(L, enqueue(L, SHOW_BOX, NULL));
}

static GMPADDR *widget(VIEW *v, int i)
{
    return gmpGroupFind(v->group, 0, v->base + FIRST_WIDGET + i);
}

static GMPADDR *scrollBar(VIEW *v)
{
    return gmpGroupFind(v->group, BAR_CLASS, v->base + BAR);
}

static void sliderLabel(GMPADDR *a, const ITEM *it)
{
    char buf[128];
    sprintf(buf, "%s: %d", it->text[luaLangIndex()], it->value);
    gmrSliderSetup(a, (UINT_PTR)buf, g_fontSmash20, 0.55f);
}

/* Equal-height rows. Reuse the table and scrollbar, restoring the viewport after replacing the cells.
 * The bar sends clicks to the dialog so it can also keep the selected row on screen. */
static void fillList(VIEW *v, GMPADDR *a, LISTDATA *t, int create)
{
    int i, j, lang = luaLangIndex(), visible, selected = t->item.value - 1;
    GMPADDR *bar = scrollBar(v);
    int top = bar ? gmrVsbGetPos(bar) : 0;
    float r[4], h;
    gmpGetRect(a, r);
    h = ROW_STEP / (r[3] - r[1]);
    if (create) {
        if (!gmrTableSetup(a, NULL, t->cols, t->widths, 0x500000, 1) || !gmrTableSetHeader(a, h, 0))
            return;
    } else {
        gmrTableClear(a);
        gmrTableSetWidths(a, t->widths);
    }
    for (j = 0; j < t->cols; j++)
        gmrTableSetHeadCell(a, j, g_fontSmash20, t->align[j], 0xffffffffu, 0, (UINT_PTR)"%s", t->titles[j][lang]);
    for (i = 0; i < t->rows; i++) {
        if (gmrTableAddRow(a, h, NULL) < 0)
            break;
        for (j = 0; j < t->cols; j++) {
            char cell[64];
            luaTextToGame(t->cells[i][j], cell, sizeof(cell));
            gmrTableSetCell(a, i, j, g_fontSmash20, t->align[j], t->colors[i], 0, (UINT_PTR)"%s", cell);
        }
    }
    visible = gmrTableVisibleRows(a);
    if (create) {
        float arrow = 38.0f / ((r[3] - r[1] - ROW_STEP) * 600.0f);
        gmrTableAddScrollBar(a, v->base + BAR, BAR_W);
        bar = scrollBar(v);
        gmrVsbSetOwner(bar, v->group->addr, arrow, 1.0f - arrow);
    }
    if (bar) {
        gmrVsbSetPage(bar, visible > 0 ? visible : 1);
        gmpShowAddress(bar, t->rows > visible && !t->item.disabled);
    }
    if (selected < top)
        top = selected;
    else if (selected >= top + visible)
        top = selected - visible + 1;
    gmrTableSelect(a, selected);
    gmrTableSetFirst(a, top);
}

static void fillItem(VIEW *v, int i, int create)
{
    ITEM *it = v->page->item[i];
    GMPADDR *a = widget(v, i);
    int k, lang = luaLangIndex(), enabled = !it->disabled;
    const char *text = it->text[lang];
    if (!a)
        return;
    switch (it->type) {
    case TEXT:
        gmrStaticSetStyle(a, g_fontSmash20, FONT_PROP | FONT_ELLIPSIS, enabled ? 0xffffff : 0x909090, 0);
        gmrStaticSetText(a, (UINT_PTR)"%s", text);
        return;
    case BUTTON:
        gmrButtonSetText(a, (UINT_PTR)text);
        break;
    case SLIDER:
        sliderLabel(a, it);
        /* The native bar's mouse calculation starts at zero even for a nonzero minimum. */
        gmrSliderSetRange(a, 0, it->max - it->min, it->step);
        gmrSliderSet(a, it->value - it->min);
        break;
    case CHOICE: {
        CHOICES *c = (CHOICES *)it;
        gmrEnumClear(a);
        gmrEnumSetup(a, (UINT_PTR)text, g_fontSmash20, 0.55f, 1);
        gmrEnumSetValueWidth(a, 0.9f);
        gmrEnumSetFit(a, 1);
        for (k = 0; k < c->count; k++)
            gmrEnumAdd(a, (UINT_PTR)c->labels[k][lang], k + 1);
        gmrEnumSelect(a, it->value - 1, 0);
        break;
    }
    case LIST:
        fillList(v, a, (LISTDATA *)it, create);
        enabled = enabled && it->value > 0;
        break;
    }
    gmpGroupSetSelectable(v->group, a, enabled);
    if (enabled)
        a->flags &= ~GMPA_DISABLED;
    else
        a->flags |= GMPA_DISABLED;
}

static int build(VIEW *v)
{
    static const unsigned classes[] = {GMR_STT, GMR_ENM, GMR_SLD, GMR_TBL};
    PAGE *p = v->page;
    GMPGROUP *g = v->group;
    GMPADDR *focus = NULL;
    float y = ROW_Y;
    int i, lang = luaLangIndex();
    gmrDialogHeader(g, (UINT_PTR)p->title[lang], v->base + TITLE, 0x2710, v->base + OK_BUTTON,
                    0x2713, v->base + BACK_BUTTON);
    for (i = 0; i < p->count; i++) {
        ITEM *it = p->item[i];
        int id = v->base + FIRST_WIDGET + i;
        GMPADDR *a;
        if (it->type == BUTTON) {
            if (!gmrDialogButton(g, i - p->items, (UINT_PTR)it->text[lang], id, 1, 0, 0))
                return 0;
            a = widget(v, i);
        } else {
            float r[4] = {0.105f, y, 0.675f, y + ROW_H};
            a = gmpGroupCreateMember(g, classes[it->type], id, it->type == TEXT ? 6 : 0x2006);
            if (!a)
                return 0;
            if (it->type == LIST) {
                r[2] -= BAR_W;
                r[3] = 0.83f - (p->items - i - 1) * ROW_STEP;
            }
            gmpSetRect(a, r);
            y = r[3] + ROW_STEP - ROW_H;
        }
        fillItem(v, i, 1);
        if (!focus && a && (a->flags & GMPA_SELECTABLE))
            focus = a;
    }
    if (focus)
        gmpGroupSetFocus(g, focus);
    v->dirty = v->rebuild = 0;
    return 1;
}

/* Once luaPageCall starts, neither the page nor the item is safe to dereference again. */
static int emit(PAGE *p, int event, ITEM *it)
{
    lua_State *L = p->L;
    int args = 0;
    findPage(L, p->id);
    if (lua_getiuservalue(L, -1, event) != LUA_TFUNCTION) {
        lua_pop(L, 2);
        return 0;
    }
    lua_remove(L, -2);
    if (it) {
        lua_pushstring(L, it->id);
        args++;
        if (event != PRESS) {
            lua_pushinteger(L, it->value);
            args++;
        }
    }
    return luaPageCall(L, args, event == BACK, callbacks[event]);
}

static void notify(VIEW *v, GMPADDR *a, int press)
{
    PAGE *p = v->page;
    int id = a->nmb - v->base, i = id - FIRST_WIDGET, value;
    ITEM *it;
    if (!(a->flags & GMPA_SELECTABLE))
        return;
    if (id == OK_BUTTON || id == BACK_BUTTON) {
        if (!emit(p, BACK, NULL) && v->page && !request.L)
            enqueue(v->page->L, CLOSE_PAGE, NULL);
        return;
    }
    if (i < 0 || i >= p->count || (v->dirty & (1u << i)))
        return;
    it = p->item[i];
    if (it->disabled)
        return;
    if (it->type == BUTTON || (press && it->type == LIST && it->value)) {
        emit(p, PRESS, it);
        return;
    }
    if (it->type == SLIDER)
        value = it->min + gmrSliderGet(a);
    else if (it->type == CHOICE)
        value = gmrEnumGetIndex(a) + 1;
    else if (it->type == LIST)
        value = gmrTableGetSelected(a) + 1;
    else
        return;
    if (value == it->value)
        return;
    it->value = value;
    if (it->type == SLIDER)
        sliderLabel(a, it);
    emit(p, it->type == LIST ? SELECT_ROW : CHANGE, it);
}

static void scroll(VIEW *v, int delta, int barClick)
{
    int i = v->page->list, top, visible, n, row;
    GMPADDR *a, *bar;
    if (i < 0 || gmpGroupIsBusy(v->group))
        return;
    a = widget(v, i);
    bar = scrollBar(v);
    if (!a || !bar || !(a->flags & GMPA_SELECTABLE) || (v->dirty & (1u << i)))
        return;
    visible = gmrTableVisibleRows(a);
    n = gmrTableRowCount(a);
    if (visible <= 0 || n <= visible)
        return;
    top = gmrVsbGetPos(bar) + (barClick ? 0 : delta);
    top = top < 0 ? 0 : top > n - visible ? n - visible : top;
    gmrTableSetFirst(a, top);
    row = gmrTableGetSelected(a);
    if (row < top || row >= top + visible) {
        gmrTableSelect(a, row < top ? top : top + visible - 1);
        notify(v, a, 0);
    }
}

int luaPageProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const float frame[4] = {0.075f, 0.15f, 0.7f, 0.855f};
    GMPGROUP *g = (GMPGROUP *)user;
    VIEW *v = viewOf(g);
    if (msg == GMP_INIT_DIALOG) {
        if (!building)
            return 0;
        building->group = g;
        /* A partial group must go through GMP_TERM_DIALOG so all allocated members are freed. */
        if (!build(building))
            building->page = NULL;
        return 1;
    }
    if (!v)
        return 1;
    if (msg == GMP_TERM_DIALOG) {
        if (request.source == g)
            request.source = NULL;
        memset(v, 0, sizeof(*v));
        return 1;
    }
    if (!v->page || v->rebuild)
        return 1;
    if (msg == 0x265) {
        gmrPanelFrame(frame, 1, 0xffffffffu, 4);
        return 1;
    }
    if (g != gmpGetTopScreen() || request.source == g)
        return 1;
    switch (msg) {
    case GMP_NOTIFY:
    case 0x7a:
        if (from && from->group == g)
            notify(v, from, msg == 0x7a);
        return 0;
    case 0x8c: {
        const INPUTMAP *m = (const INPUTMAP *)param;
        GMPADDR *a = gmpGroupGetFocus(g, NULL, NULL);
        if (a && a->id == GMR_TBL && inpFired(m, INP_ENTER)) {
            notify(v, a, 1);
            return 0;
        }
        break;
    }
    case GMP_WHEEL:
    case 0x274:
        if (param)
            scroll(v, -*(const int *)param, msg == 0x274);
        return 0;
    }
    return 1;
}

static void finishBox(void)
{
    lua_State *L = box.L;
    int ref = box.ref, answer = box.result;
    memset(&box, 0, sizeof(box));
    if (!L || ref == LUA_NOREF)
        return;
    if (answer == 1 || answer == -1) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        lua_pushboolean(L, answer == 1);
        luaPageCall(L, 1, 0, "onAnswer");
    } else
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
}

void luaPagesDrop(lua_State *L)
{
    int i;
    if (request.L == L)
        memset(&request, 0, sizeof(request));
    if (box.L == L) {
        luaL_unref(L, LUA_REGISTRYINDEX, box.ref);
        box.L = NULL;
    }
    for (i = 0; i < DEPTH; i++)
        if (views[i].page && views[i].page->L == L)
            views[i].page = NULL;
    lua_pushnil(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &pagesKey);
}

static void openPage(PAGE *p)
{
    int i;
    for (i = 0; i < DEPTH; i++)
        if (!views[i].group) {
            building = &views[i];
            building->base = 0x30000 + 32 * i;
            building->page = p;
            if (!gmpPushScreen(gmrDialogProc, (void *)luaPageProc, 6)) {
                logWarn("Lua: could not open page %s", p->id);
                memset(building, 0, sizeof(*building));
            }
            building = NULL;
            return;
        }
}

void luaPagesFrame(void)
{
    GMPGROUP *g;
    VIEW *v;
    int i;
    /* Drop orphaned screens here, never from closeState in the middle of a widget's notification. */
    if (box.group && !box.L && !box.result && box.group == gmpGetTopScreen())
        gmpPopScreen(box.group, 1, 1, 1);
    if (box.group && box.result)
        finishBox();
    while ((v = viewOf(gmpGetTopScreen())) != NULL && !v->page)
        if (!gmpPopScreen(v->group, 1, 1, 1))
            break;
    if (request.L) {
        g = gmpGetTopScreen();
        if (g == request.source && luaPageIsMenu(g)) {
            if (gmrDialogHandler(g) == menuMainProc && request.action != CLOSE_PAGE)
                gmpKillTimer(g->addr, 0x26d);   /* no idle demo while a page or question covers Main */
            if (request.action == OPEN_PAGE)
                openPage(request.page);
            else if (request.action == CLOSE_PAGE)
                gmpPopScreen(g, 1, 1, 1);
            else
                box.group = gmrMessageBoxResult(box.text, box.yes[0] ? box.yes : NULL,
                                                box.no[0] ? box.no : NULL, &box.result);
        }
        if (request.action == SHOW_BOX && !box.group)
            finishBox();
        memset(&request, 0, sizeof(request));
    }
    v = viewOf(gmpGetTopScreen());
    if (!v || !v->page)
        return;
    if (v->rebuild) {
        g = v->group;
        /* A pressed button makes its group busy until its animation ends and it says so itself. Destroyed before
         * that, it would leave the screen busy for good. */
        if (gmpGroupIsBusy(g))
            return;
        while (g->count)
            gmpDestroyAddressPtr(g->items[g->count - 1]);
        if (build(v))
            gmpGroupBroadcast(g, 0x267, NULL, 0, g->addr);
        else
            gmpPopScreen(g, 1, 1, 1);
    } else if (v->dirty) {
        for (i = 0; i < v->page->count; i++)
            if (v->dirty & (1u << i))
                fillItem(v, i, 0);
        v->dirty = 0;
    }
}
