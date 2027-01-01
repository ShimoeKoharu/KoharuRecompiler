/* The Mii maker: nn::mii::CreateMii / EditMii open the console's own program, which a recompiled game does not have. This is
 * one of our own, drawn over the game like the on-screen keyboard (osk.c), with the Mii drawn live from the console's Mii
 * parts (miirender.c). Controllers, the PC keyboard and the mouse all work it.
 *
 * Controller: the d-pad / stick moves and chooses at once, L / R change the page, ZL / ZR turn the head, A goes on (or
 * presses the button), X the name, Y a random Mii, + done, B / - leave. PC keyboard: arrows, Tab = next page, Enter = A, Esc = leave.
 *
 * TEST ONLY, SSBU_MIIMAKER=<keys>: played by itself, one key each 250 ms: ^ v < > the arrows, ] the next page, ! Enter, ~ Esc,
 * * a picture (miimaker_<n>.bmp in SSBU_SHOT_DIR), anything else typed. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "runtime.h"
#include "hostrt.h"
#include "sdklift.h"
#include "osk_canvas.h"
#include "miirender.h"

int mii_make_random(Ctx *c, uint8_t *charinfo);    /* nnmore.c */
int osk_run(const wchar_t *header, const wchar_t *guide, const wchar_t *initial, int max_len, int min_len, int password, wchar_t *out);
int osk_message(const wchar_t *msg, int question);
int osk_key(UINT msg, WPARAM w);
int nnpad_glyph_style(void);                       /* nnpad_sdl.c: 2 = player 1 is on the keyboard */
const char *nnfontll_key_text(int target, char *b);      /* nnfontll.c: the key bound to a pad target */

enum { B_A = 0, B_B, B_X, B_Y, B_LS, B_RS, B_L, B_R, B_ZL, B_ZR, B_PLUS, B_MINUS, B_LEFT, B_UP, B_RIGHT, B_DOWN };
#define PARTS "../sysdata/0100000000000802"

/* ---------------------------------------------------------------- the SDK's colours (its own functions, lifted) */
static Ctx *g_c;
static int g_gamma;
static const float *sdk_colour(int what, int index, int gamma) {
    static const char *const name[MIIC_N] = {
        "_ZN2nn3mii12GetSkinColorENS0_13FacelineColorENS0_9GammaTypeE", "_ZN2nn3mii14GetCommonColorENS0_11CommonColorENS0_9GammaTypeE",
        "_ZN2nn3mii16GetFavoriteColorENS0_13FavoriteColorENS0_9GammaTypeE", "_ZN2nn3mii14GetEyeRedColorENS0_9GammaTypeE",
        "_ZN2nn3mii16GetEyeGreenColorENS0_9GammaTypeE", "_ZN2nn3mii15GetEyeBlueColorENS0_11CommonColorENS0_9GammaTypeE",
        "_ZN2nn3mii16GetMouthRedColorENS0_11CommonColorENS0_9GammaTypeE", "_ZN2nn3mii18GetMouthGreenColorENS0_11CommonColorENS0_9GammaTypeE",
        "_ZN2nn3mii17GetMouthBlueColorENS0_9GammaTypeE", "_ZN2nn3mii15GetWrinkleColorENS0_9GammaTypeE",
        "_ZN2nn3mii12GetMoleColorENS0_9GammaTypeE", "_ZN2nn3mii16GetNoselineColorENS0_9GammaTypeE"};
    static ImportFn fn[MIIC_N];
    if (!fn[what]) fn[what] = sdk_lifted(name[what]);
    if (!fn[what]) return NULL;
    int indexed = what != MIIC_EYE_R && what != MIIC_EYE_G && what != MIIC_MOUTH_B && what != MIIC_WRINKLE && what != MIIC_MOLE && what != MIIC_NOSELINE;
    g_c->x[0] = (uint64_t)(indexed ? index : gamma); g_c->x[1] = (uint64_t)gamma;
    fn[what](g_c);
    return (const float *)(uintptr_t)g_c->x[0];
}
static void colour(int what, int index, float rgb[3]) {
    const float *p = sdk_colour(what, index, g_gamma);
    if (p) memcpy(rgb, p, 12); else rgb[0] = rgb[1] = rgb[2] = .5f;
}
static int rotate(int brow, int type) {
    static ImportFn fn[2];
    if (!fn[brow]) fn[brow] = sdk_lifted(brow ? "_ZN2nn3mii6detail22GetEyebrowRotateOffsetENS0_11EyebrowTypeE" : "_ZN2nn3mii6detail18GetEyeRotateOffsetENS0_7EyeTypeE");
    if (!fn[brow]) return 0;
    g_c->x[0] = (uint64_t)type;
    fn[brow](g_c);
    return (int)(int32_t)g_c->x[0];
}

/* ---------------------------------------------------------------- the pages */
enum { GRID, COLOUR, SLIDE, SLIDE_Y };             /* SLIDE_Y: a place on the face, counted from the top: shown upwards */
typedef struct { int kind; const wchar_t *name; int field, max, colours; } Item;
typedef struct { const wchar_t *name; float x, y, span, yaw; Item it[7]; } Page;
static const Page k_page[] = {
    {L"Face", 0, 27, 72, 0, {{GRID, L"Shape", MII_FACE, 11}, {GRID, L"Wrinkles", MII_WRINKLE, 11}, {GRID, L"Makeup", MII_MAKEUP, 11}, {COLOUR, L"Skin", MII_SKIN, 9, MIIC_SKIN}}},
    {L"Hair", 0, 33, 112, .4f, {{GRID, L"Style", MII_HAIR, 131}, {COLOUR, L"Color", MII_HAIR_COLOR, 99, MIIC_COMMON}, {GRID, L"Side", MII_HAIR_FLIP, 1}}},
    {L"Brows", 0, 34, 42, 0, {{GRID, L"Style", MII_BROW, 23}, {COLOUR, L"Color", MII_BROW_COLOR, 99, MIIC_COMMON}, {SLIDE, L"Size", MII_BROW_SCALE, 8}, {SLIDE, L"Stretch", MII_BROW_ASPECT, 6},
        {SLIDE, L"Turn", MII_BROW_ROTATE, 11}, {SLIDE, L"Apart", MII_BROW_X, 12}, {SLIDE_Y, L"Height", MII_BROW_Y, 18}}},
    {L"Eyes", 0, 30, 42, 0, {{GRID, L"Style", MII_EYE, 59}, {COLOUR, L"Color", MII_EYE_COLOR, 99, MIIC_COMMON}, {SLIDE, L"Size", MII_EYE_SCALE, 7}, {SLIDE, L"Stretch", MII_EYE_ASPECT, 6},
        {SLIDE, L"Turn", MII_EYE_ROTATE, 7}, {SLIDE, L"Apart", MII_EYE_X, 12}, {SLIDE_Y, L"Height", MII_EYE_Y, 18}}},
    {L"Nose", 0, 24, 36, .35f, {{GRID, L"Style", MII_NOSE, 17}, {SLIDE, L"Size", MII_NOSE_SCALE, 8}, {SLIDE_Y, L"Height", MII_NOSE_Y, 18}}},
    {L"Mouth", 0, 13, 36, 0, {{GRID, L"Style", MII_MOUTH, 35}, {COLOUR, L"Color", MII_MOUTH_COLOR, 99, MIIC_MOUTH_G}, {SLIDE, L"Size", MII_MOUTH_SCALE, 8}, {SLIDE, L"Stretch", MII_MOUTH_ASPECT, 6},
        {SLIDE_Y, L"Height", MII_MOUTH_Y, 18}}},
    {L"Beard", 0, 14, 54, .2f, {{GRID, L"Mustache", MII_MUSTACHE, 5}, {GRID, L"Beard", MII_BEARD, 5}, {COLOUR, L"Color", MII_BEARD_COLOR, 99, MIIC_COMMON}, {SLIDE, L"Mustache size", MII_MUSTACHE_SCALE, 8},
        {SLIDE_Y, L"Mustache height", MII_MUSTACHE_Y, 16}}},
    {L"Glasses", 0, 28, 66, 0, {{GRID, L"Style", MII_GLASS, 19}, {COLOUR, L"Color", MII_GLASS_COLOR, 99, MIIC_COMMON}, {SLIDE, L"Size", MII_GLASS_SCALE, 7}, {SLIDE_Y, L"Height", MII_GLASS_Y, 20}}},
    {L"Mole", 0, 27, 72, 0, {{GRID, L"Mole", MII_MOLE, 1}, {SLIDE, L"Size", MII_MOLE_SCALE, 8}, {SLIDE, L"Left / right", MII_MOLE_X, 16}, {SLIDE_Y, L"Height", MII_MOLE_Y, 30}}},
    {L"Body", 0, 30, 90, 0, {{COLOUR, L"Favorite color", MII_FAVORITE, 11, MIIC_FAVORITE}, {SLIDE, L"Height", MII_HEIGHT, 127}, {SLIDE, L"Build", MII_BUILD, 127}, {SLIDE, L"Woman / man", MII_GENDER, 1}}},
};
enum { PAGES = sizeof k_page / sizeof k_page[0], COLS = 12, ROWS = 4, CELL = 94, SWATCH = 45, SWATCHES = 25, X0 = 740, Y0 = 132, WIDE = COLS * CELL };
enum { BT_NAME, BT_RANDOM, BT_LEAVE, BT_DONE, BT_N };
enum { C_BACK = 0x141416, C_PANEL = 0x1f1f23, C_CELL = 0x2c2c32, C_EDGE = 0x3a3a42, C_PINK = 0xffb0f1, C_WHITE = 0xf4f4f6, C_GREY = 0x9a9aa4, C_DARK = 0x1a1420 };

typedef struct { uint8_t m[MII_SIZE]; int page, item, button, named; float yaw; } Maker;      /* item: the one in use; = items(page): the buttons */
static int items(int page) { int n = 0; while (n < 7 && k_page[page].it[n].name) n++; return n; }

/* where things are: the same walk draws and finds what the mouse is on */
typedef struct { int x, y, w, h; } Box;
static int grid_rows(const Item *t) { int r = t->max / COLS + 1; return r > ROWS ? ROWS : r; }
static void layout(int page, Box *at) {            /* of each item, without its title (30 above it; a slider's is inside) */
    int y = Y0, col = 0, n = items(page);
    for (int i = 0; i < n; i++) {
        const Item *t = &k_page[page].it[i];
        if (t->kind == GRID) { at[i] = (Box){X0, y + 32, WIDE, grid_rows(t) * CELL}; y += 32 + at[i].h + 10; }
        else if (t->kind == COLOUR) { at[i] = (Box){X0, y + 32, WIDE, (t->max / SWATCHES + 1) * SWATCH}; y += 32 + at[i].h + 12; }
        else { at[i] = (Box){X0 + col * (WIDE / 2 + 8), y, WIDE / 2 - 8, 54}; if (col || i == n - 1) { y += 62; col = 0; } else col = 1; }
    }
}
static Box button_at(int i) { static const int x[BT_N] = {40, 360, 1228, 1554}; return (Box){x[i], 984, i < 2 ? 300 : 314, 64}; }
static Box tab_at(int i) { int w = WIDE / PAGES; return (Box){X0 + i * w, 40, w - 6, 62}; }
static int inside(Box b, float x, float y) { return x >= (float)b.x && x < (float)(b.x + b.w) && y >= (float)b.y && y < (float)(b.y + b.h); }

static uint32_t rgb_of(int what, int index) {
    float c[3];
    colour(what, index, c);
    uint32_t v = 0;
    for (int e = 0; e < 3; e++) v = v << 8 | (uint32_t)((c[e] < 0 ? 0 : c[e] > 1 ? 1 : c[e]) * 255 + .5f);
    return v;
}
static void name_of(const uint8_t *m, wchar_t *out) { int i = 0; for (; i < 10; i++) { uint16_t ch; memcpy(&ch, m + MII_NAME + i * 2, 2); if (!ch) break; out[i] = (wchar_t)ch; } out[i] = 0; }

/* the small pictures of a grid, kept until the Mii changes in something else; made a few at a time between two frames
 * (thumbs_work), so that a slider moves at once: until its turn a cell shows what it had */
static struct { uint8_t m[MII_SIZE], ok[COLS * ROWS]; int page, first; uint32_t px[COLS * ROWS][(CELL - 8) * (CELL - 8)]; } *g_thumb;
static int thumbs_work(const Maker *k, int ms) {   /* 1 = something new to show */
    const Page *p = &k_page[k->page];
    const int s = CELL - 8, per = COLS * ROWS;
    ULONGLONG end = GetTickCount64() + (ULONGLONG)ms;
    int did = 0;
    for (int item = 0, n = items(k->page); item < n; item++) {
        const Item *t = &p->it[item];
        if (t->kind != GRID) continue;
        int first = k->m[t->field] / per * per;
        uint8_t m[MII_SIZE];
        memcpy(m, k->m, MII_SIZE);
        m[t->field] = 0;
        memset(m + MII_NAME, 0, 22);
        if (g_thumb[item].page != k->page || g_thumb[item].first != first) {
            for (int i = 0; i < per * s * s; i++) g_thumb[item].px[0][i] = C_CELL;
            memset(g_thumb[item].ok, 0, sizeof g_thumb[item].ok);
            did = 1;
        } else if (memcmp(g_thumb[item].m, m, MII_SIZE)) memset(g_thumb[item].ok, 0, sizeof g_thumb[item].ok);
        memcpy(g_thumb[item].m, m, MII_SIZE);
        g_thumb[item].page = k->page; g_thumb[item].first = first;
        for (int i = 0; i < per && first + i <= t->max; i++) {
            if (g_thumb[item].ok[i]) continue;
            if (GetTickCount64() >= end) return did;
            MiiView v = {p->yaw, 0, p->x, p->y, p->span, C_CELL};
            m[t->field] = (uint8_t)(first + i);
            miirender_draw(m, &v, g_thumb[item].px[i], s, s, s);
            g_thumb[item].ok[i] = 1; did = 1;
        }
    }
    return did;
}
static void thumbs(const Maker *k, int item, Box at, int first) {
    const Item *t = &k_page[k->page].it[item];
    const int s = CELL - 8;
    for (int i = 0; i < COLS * ROWS && first + i <= t->max; i++) {
        int x = at.x + i % COLS * CELL, y = at.y + i / COLS * CELL, on = k->m[t->field] == first + i;
        cv_box(x + 1, y + 1, CELL - 2, CELL - 2, 16, C_CELL, on ? C_PINK : C_CELL, on ? 4 : 1);
        uint32_t *o = cv_pixels();
        int in = on ? 2 : 0;
        for (int yy = in; yy < s - in; yy++) memcpy(o + (size_t)(y + 4 + yy) * CV_W + x + 4 + in, g_thumb[item].px[i] + yy * s + in, (size_t)(s - 2 * in) * 4);
    }
}
/* A button in the hints: its letter, or on the keyboard the key bound to it. */
static const wchar_t *hint_name(int target, int keys, wchar_t out[12]) {
    static const wchar_t *const pad[] = {L"A", L"B", L"X", L"Y", L"LS", L"RS", L"L", L"R", L"ZL", L"ZR", L"+", L"-"};
    static const wchar_t *const sign[] = {L"", L"Enter", L"Space", L"Back", L"Tab", L"Left", L"Up", L"Right", L"Down", L"LMB", L"RMB", L"MMB"};
    char b[16];
    const char *k = keys ? nnfontll_key_text(target, b) : NULL;
    if (!k || !k[0]) return pad[target];
    if ((unsigned char)k[0] <= 11) return sign[(int)k[0]];
    int i = 0;
    for (; k[i] && i < 11; i++) out[i] = (wchar_t)(unsigned char)k[i];
    out[i] = 0;
    return out;
}
static void draw(const Maker *k) {
    const Page *p = &k_page[k->page];
    wchar_t s[40];
    cv_fill(0, 0, CV_W, CV_H, C_BACK);
    cv_box(40, 40, 660, 920, 30, C_PANEL, C_PANEL, 1);
    /* the Mii: the head, and under it how tall and how wide the body is */
    {   uint32_t fav = rgb_of(MIIC_FAVORITE, k->m[MII_FAVORITE]);
        static uint32_t head[620 * 640];           /* kept while the Mii stays as it is */
        static uint8_t drawn[MII_SIZE]; static float yaw; static int have;
        MiiView v = {k->yaw, 0, 0, 30, 112, C_PANEL};
        int tall = 110 + k->m[MII_HEIGHT] * 90 / 127, wide = 120 + k->m[MII_BUILD] * 130 / 127;
        if (!have || yaw != k->yaw || memcmp(drawn, k->m, MII_SIZE)) { have = miirender_draw(k->m, &v, head, 620, 640, 620); yaw = k->yaw; memcpy(drawn, k->m, MII_SIZE); }
        if (have) { uint32_t *o = cv_pixels(); for (int y = 0; y < 640; y++) memcpy(o + (size_t)(56 + y) * CV_W + 60, head + y * 620, 620 * 4); }
        cv_box(370 - wide / 2, 660, wide, tall, 90, fav, fav, 1);
        name_of(k->m, s);
        cv_text(44, 1, C_WHITE, 60, 880, 620, 60, s, CV_CENTER); }
    for (int i = 0; i < PAGES; i++) {
        Box b = tab_at(i);
        int on = i == k->page;
        cv_box(b.x, b.y, b.w, b.h, 18, on ? C_PINK : C_PANEL, on ? C_PINK : C_EDGE, 1);
        cv_text(24, 1, on ? C_DARK : C_GREY, b.x, b.y, b.w, b.h, k_page[i].name, CV_CENTER);
    }
    Box at[7];
    layout(k->page, at);
    for (int i = 0, n = items(k->page); i < n; i++) {
        const Item *t = &p->it[i];
        int on = k->item == i, val = k->m[t->field], lit = on ? C_PINK : C_GREY;
        Box b = at[i];
        if (t->kind == GRID || t->kind == COLOUR) cv_text(24, 1, (uint32_t)lit, b.x + 4, b.y - 32, 500, 30, t->name, CV_LEFT);
        if (t->kind == GRID) {
            int per = COLS * ROWS, first = val / per * per;
            thumbs(k, i, b, first);
            if (t->max >= per) { char c[32]; int l = snprintf(c, sizeof c, "<   %d / %d   >", first / per + 1, t->max / per + 1); for (s[l] = 0; l-- > 0;) s[l] = (wchar_t)c[l];
                cv_text(24, 1, (uint32_t)lit, b.x + b.w - 300, b.y - 32, 296, 30, s, CV_RIGHT); }
        } else if (t->kind == COLOUR) {
            for (int c = 0; c <= t->max; c++) {
                uint32_t v = rgb_of(t->colours, c);
                cv_box(b.x + c % SWATCHES * SWATCH + 3, b.y + c / SWATCHES * SWATCH + 3, SWATCH - 6, SWATCH - 6, 12, v, c == val ? C_WHITE : v, c == val ? 4 : 1);
            }
        } else {
            int span = b.w - 260, v = t->kind == SLIDE_Y ? t->max - val : val, x = b.x + 220;
            cv_box(b.x, b.y, b.w, b.h, 16, C_PANEL, on ? C_PINK : C_PANEL, on ? 3 : 1);
            cv_text(24, 1, on ? C_PINK : C_WHITE, b.x + 18, b.y, 200, b.h, t->name, CV_LEFT);
            cv_box(x, b.y + 23, span, 8, 8, C_EDGE, C_EDGE, 1);
            cv_box(x + v * span / t->max - 13, b.y + 14, 26, 26, 26, on ? C_PINK : C_GREY, on ? C_PINK : C_GREY, 1);
        }
    }
    static const wchar_t *const what[BT_N] = {L"Name", L"Random", L"Cancel", L"Done"};
    const int keys = nnpad_glyph_style() == 2;
    wchar_t bn[BT_N][40], hint[120], k1[12], k2[12];
    for (int i = 0; i < BT_N; i++) {
        static const int8_t t[BT_N] = {B_X, B_Y, -1, B_PLUS};
        if (t[i] < 0) swprintf(bn[i], 40, L"%ls", what[i]); else swprintf(bn[i], 40, L"%ls (%ls)", what[i], hint_name(t[i], keys, k1));
    }
    for (int i = 0; i < BT_N; i++) {
        Box b = button_at(i);
        int on = k->item == items(k->page) && k->button == i, main = i == BT_DONE;
        cv_box(b.x, b.y, b.w, b.h, 22, main ? C_PINK : C_PANEL, on ? C_WHITE : main ? C_PINK : C_EDGE, on ? 5 : 1);
        cv_text(28, 1, main ? C_DARK : C_WHITE, b.x, b.y, b.w, b.h, bn[i], CV_CENTER);
    }
    wchar_t k3[12], k4[12];
    swprintf(hint, 120, L"%ls / %ls  page      %ls / %ls  turn the head", hint_name(B_L, keys, k1), hint_name(B_R, keys, k2), hint_name(B_ZL, keys, k3), hint_name(B_ZR, keys, k4));
    cv_text(20, 0, C_GREY, 720, 984, 500, 32, hint, CV_CENTER);
    swprintf(hint, 120, L"Arrows  choose      %ls  next", hint_name(B_A, keys, k1));
    cv_text(20, 0, C_GREY, 720, 1016, 500, 32, hint, CV_CENTER);
    cv_show();
}

/* ---------------------------------------------------------------- working it */
static int ask_name(Maker *k) {
    wchar_t now[12], out[520];
    name_of(k->m, now);
    int r = osk_run(L"What is this Mii called?", L"Name", k->named ? now : L"", 10, 1, 0, out);
    if (r != 1) return 0;
    memset(k->m + MII_NAME, 0, 22);
    for (int i = 0; i < 10 && out[i]; i++) { uint16_t ch = (uint16_t)out[i]; memcpy(k->m + MII_NAME + i * 2, &ch, 2); }
    k->m[MII_REGION] = 0;
    k->named = 1;
    return 1;
}
static void page_to(Maker *k, int page) { k->page = (page + PAGES) % PAGES; k->item = 0; }
static void step(Maker *k, int dx, int dy) {       /* the arrows */
    int n = items(k->page);
    if (k->item == n) {
        if (dy < 0) k->item = n - 1;
        k->button = (k->button + dx + BT_N) % BT_N;
        return;
    }
    const Item *t = &k_page[k->page].it[k->item];
    int v = k->m[t->field];
    if (t->kind == SLIDE || t->kind == SLIDE_Y) {
        v += t->kind == SLIDE_Y ? -dx : t->max > 100 ? dx * 4 : dx;
        k->item += dy;
    } else {
        int per = t->kind == GRID ? COLS : SWATCHES, w = v + dx + dy * per;
        if (dy > 0 && w > t->max) { if (v / per == t->max / per) k->item++; else v = t->max; }
        else if (dy < 0 && w < 0) k->item--;
        else v = w;
    }
    if (k->item < 0) k->item = 0;
    k->m[t->field] = (uint8_t)(v < 0 ? 0 : v > t->max ? t->max : v);
}
static int press(Maker *k, int b, Ctx *c) {        /* a button: 0 = go on, 1 = done, -1 = leave */
    if (b == BT_NAME) ask_name(k);
    else if (b == BT_RANDOM) {
        uint8_t keep[22], id[16], m[MII_SIZE];
        memcpy(id, k->m, 16); memcpy(keep, k->m + MII_NAME, 22);
        if (mii_make_random(c, m)) { memcpy(k->m, m, MII_SIZE); memcpy(k->m, id, 16); memcpy(k->m + MII_NAME, keep, 22); }
    } else if (b == BT_DONE) return k->named || ask_name(k);
    else if (osk_message(L"Leave the Mii maker? This Mii will not be kept.", 1) != 0) return -1;
    return 0;
}
static int click(Maker *k, float x, float y, int fresh, Ctx *c) {      /* the left button is down; fresh: just now */
    static int drag = -1;
    Box at[7];
    layout(k->page, at);
    if (fresh) {
        drag = -1;
        for (int i = 0; i < PAGES; i++) if (inside(tab_at(i), x, y)) { page_to(k, i); return 0; }
        for (int i = 0; i < BT_N; i++) if (inside(button_at(i), x, y)) { k->item = items(k->page); k->button = i; return press(k, i, c); }
        for (int i = 0, n = items(k->page); i < n; i++) {
            const Item *t = &k_page[k->page].it[i];
            Box b = at[i];
            int per = COLS * ROWS, v = k->m[t->field];
            if (t->kind == GRID && t->max >= per && y >= (float)(b.y - 32) && y < (float)b.y && x >= (float)(b.x + b.w - 300)) {      /* < 1 / 3 > */
                int pg = v / per + (x < (float)(b.x + b.w - 90) ? -1 : 1), last = t->max / per;
                k->item = i; k->m[t->field] = (uint8_t)((pg < 0 ? last : pg > last ? 0 : pg) * per);
                return 0;
            }
            if (!inside(b, x, y)) continue;
            k->item = i;
            if (t->kind == GRID) v = v / per * per + (int)(y - (float)b.y) / CELL * COLS + (int)(x - (float)b.x) / CELL;
            else if (t->kind == COLOUR) { int cx = (int)(x - (float)b.x) / SWATCH; if (cx >= SWATCHES) return 0; v = (int)(y - (float)b.y) / SWATCH * SWATCHES + cx; }
            else drag = i;
            if (v <= t->max) k->m[t->field] = (uint8_t)v;
        }
    }
    if (drag >= 0 && drag < items(k->page)) {
        const Item *t = &k_page[k->page].it[drag];
        float v = (x - (float)at[drag].x - 220) * (float)t->max / (float)(at[drag].w - 260) + .5f;
        int q = v < 0 ? 0 : v > (float)t->max ? t->max : (int)v;
        k->m[t->field] = (uint8_t)(t->kind == SLIDE_Y ? t->max - q : q);
    }
    return 0;
}
static DWORD WINAPI test_keys(LPVOID p) {
    int shot = 0;
    for (const char *s = p; *s; s++) {
        static const struct { char c; WPARAM k; } map[] = {{'^', VK_UP}, {'v', VK_DOWN}, {'<', VK_LEFT}, {'>', VK_RIGHT}, {']', VK_TAB}};
        Sleep(250);
        if (*s == '*') { char f[400]; const char *d = getenv("SSBU_SHOT_DIR"); snprintf(f, sizeof f, "%s/miimaker_%d.bmp", d ? d : ".", shot++); cv_dump(f); continue; }
        size_t i = 0;
        for (; i < 5; i++) if (*s == map[i].c) { osk_key(WM_KEYDOWN, map[i].k); break; }
        if (i == 5) osk_key(WM_CHAR, *s == '!' ? 13 : *s == '~' ? 27 : (WPARAM)(unsigned char)*s);
    }
    return 0;
}

/* The Mii in `charinfo` (a start for a new one) is changed in place: 1 = done, 0 = left. */
int miimaker_run(Ctx *c, uint8_t *charinfo, int is_new) {
    Ctx was = *c;                                  /* (the colours are asked with this thread's registers) */
    MiiColours col = {colour, rotate};
    Maker k = {.named = !is_new, .button = BT_DONE};
    g_c = c; g_gamma = 0;
    memcpy(k.m, charinfo, MII_SIZE);
    const char *test = getenv("SSBU_MIIMAKER");
    if (test) CloseHandle(CreateThread(NULL, 0, test_keys, (LPVOID)test, 0, NULL));
    if (!miirender_open(PARTS, &col)) { printf("miimaker: the console's Mii parts are not there (%s): answered as closed\n", PARTS);
        osk_message(L"The Mii maker needs the Mii parts of your console, and they are not there. Put a cartridge image (.xci) of any game, or a dump of "
                    L"your console's firmware, into Downloads and build the game again.", 0);
        *c = was; return 0; }
    {   const float *a = sdk_colour(MIIC_SKIN, 2, 0); float a1 = a ? a[1] : 0; const float *b = sdk_colour(MIIC_SKIN, 2, 1);
        g_gamma = b && b[1] > a1; }                /* of the two forms the brighter one is for the screen, the other for light sums */
    if (!g_thumb && !(g_thumb = calloc(4, sizeof *g_thumb))) return 0;
    for (int i = 0; i < 4; i++) g_thumb[i].page = -1;
    if (!cv_open()) { printf("miimaker: nothing can show it here: answered as closed\n"); *c = was; return 0; }
    thumbs_work(&k, 150);
    printf("miimaker: open (%s)\n", is_new ? "a new Mii" : "an existing Mii"); fflush(stdout);
    draw(&k);
    uint64_t prev = ~0ull;                         /* what is held when it opens counts only once let go */
    ULONGLONG since[16] = {0}, last[16] = {0};
    int end = 0, mprev = -1;
    float mx0 = 0;
    while (!end) {
        uint64_t b = cv_wait(), fire = b & ~prev;
        ULONGLONG now = GetTickCount64();
        int dirty = thumbs_work(&k, 12), modal = 0;
        unsigned msg, key;
        for (int i = B_LEFT; i <= B_DOWN; i++) {
            if (fire >> i & 1) since[i] = last[i] = now;
            else if ((b & prev) >> i & 1 && now - since[i] > 350 && now - last[i] > 60) { fire |= 1ull << i; last[i] = now; }
        }
        prev = b;
        while (!(fire & 0xffff) && cv_key(&msg, &key)) {      /* (the arrows here; a key that may open another page waits for its turn) */
            if (msg == WM_KEYDOWN) {
                dirty = 1;
                if (key == VK_TAB) page_to(&k, k.page + 1);
                else step(&k, (key == VK_RIGHT) - (key == VK_LEFT), (key == VK_DOWN) - (key == VK_UP));
            } else if (key == 13) fire |= 1ull << B_A;
            else if (key == 27) fire |= 1ull << B_MINUS;
        }
        if (b >> B_ZL & 1) { k.yaw -= .05f; dirty = 1; }
        if (b >> B_ZR & 1) { k.yaw += .05f; dirty = 1; }
        fire &= 0xffff & ~(1ull << B_ZL | 1ull << B_ZR | 1ull << B_LS | 1ull << B_RS);
        if (fire) dirty = 1;
        if (fire >> B_L & 1) page_to(&k, k.page - 1);
        if (fire >> B_R & 1) page_to(&k, k.page + 1);
        int dx = (int)(fire >> B_RIGHT & 1) - (int)(fire >> B_LEFT & 1), dy = (int)(fire >> B_DOWN & 1) - (int)(fire >> B_UP & 1);
        if (dx || dy) step(&k, dx, dy);
        modal = 0;
        if (fire >> B_A & 1) { if (k.item == items(k.page)) { end = press(&k, k.button, c); modal = 1; } else { k.item++; k.button = BT_DONE; } }
        else if (fire >> B_X & 1) { end = press(&k, BT_NAME, c); modal = 1; }
        else if (fire >> B_Y & 1) end = press(&k, BT_RANDOM, c);
        else if (fire >> B_PLUS & 1) { end = press(&k, BT_DONE, c); modal = 1; }
        else if (fire & (1ull << B_B | 1ull << B_MINUS)) { end = press(&k, BT_LEAVE, c); modal = 1; }
        float x, y;
        int mb;
        if (!end && !modal && cv_mouse(&x, &y, &mb)) {
            int fresh = (mb & 1) && mprev >= 0 && !(mprev & 1);
            static int turning;
            if (fresh) turning = x < 700 && y < 960;
            if ((mb & 1) && mprev >= 0) {
                if (turning) { if (!fresh) k.yaw += (x - mx0) * .008f; } else end = click(&k, x, y, fresh, c);
                dirty = 1;
            }
            mx0 = x; mprev = mb;
        } else mprev = -1;
        if (modal) { prev = ~0ull; mprev = -1; }   /* (the button that closed the keyboard) */
        if (!end && dirty) draw(&k);
    }
    cv_close();
    *c = was;
    if (end > 0) memcpy(charinfo, k.m, MII_SIZE);
    printf("miimaker: closed: %s\n", end > 0 ? "done" : "left without a Mii"); fflush(stdout);
    return end > 0;
}
