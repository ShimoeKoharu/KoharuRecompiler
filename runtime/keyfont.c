/* Keyboard keys in the button icons of a game whose fonts are pictures (Nintendo's BFFNT: Miitopia, Super Mario 3D World).
 *
 * Such a font is one file in memory: "FFNT", tables (which character is which cell, how wide it is), and the cells as a BC4
 * texture array inside it. Its button icons are characters of the private area (U+E0E0 A, U+E0E1 B ..). When the player has
 * no controller (nnpad_glyph_style 2) each of those cells is drawn again as the key bound to the button, with the font's own
 * letters, in the game's memory before the texture is uploaded; a controller that is connected brings the game's own cells
 * back. Nothing here is a picture of ours and nothing is written to a file. (Fonts of outlines, as in Tomodachi Life:
 * nnfontll.c key_icon.) Render thread only. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"
#include "tex_decode.h"

int nnpad_glyph_style(void);                       /* nnpad_sdl.c */
int nnpad_kb_serial(void);                         /* nnpad_sdl.c: moves when the keyboard's bindings change */
const char *nnfontll_key_text(int target, char *b);      /* nnfontll.c: what is printed on the key bound to a pad target; a byte 1..11: a sign */
int nnfontll_key_sign(int sign, double cx, double cy, double r, uint8_t **bits, int *w, int *h, int *lo_x, int *hi_y);

typedef struct { uint32_t at; uint8_t was[8], now[8]; } Blk;      /* at: byte offset in the layer's rows of blocks */
typedef struct { int layer, n, cap; Blk *b; } Sheet;
typedef struct Font {
    struct Font *next;
    uint8_t *file, *texels;
    size_t size;
    int cw, ch, cols, rows, sheets, sw, sh;
    int style, serial;                             /* what the memory holds now: 2 = keys */
    Sheet s[16]; int ns;
} Font;
static Font *g_fonts;

static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t u16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static int can_read(const void *p, size_t n) {
    uint8_t b[64]; SIZE_T got = 0;
    for (size_t o = 0; o < n; o += sizeof b) { size_t k = n - o < sizeof b ? n - o : sizeof b; if (!ReadProcessMemory(GetCurrentProcess(), (const uint8_t *)p + o, b, k, &got) || got != k) return 0; }
    return 1;
}

/* ---- the file's tables */
static const uint8_t *section(const Font *f, const char *name, const uint8_t *after) {
    const uint8_t *p = after ? after + u32(after + 4) : f->file + u16(f->file + 6);
    for (const uint8_t *end = f->texels; p + 8 <= end || p > f->texels; p += u32(p + 4)) {      /* (the tables after the picture too) */
        if (p + 8 > f->file + f->size || u32(p + 4) < 8) return NULL;
        if (!memcmp(p, name, 4)) return p;
    }
    return NULL;
}
static int cell_of(const Font *f, uint32_t code) {
    for (const uint8_t *m = section(f, "CMAP", NULL); m; m = section(f, "CMAP", m)) {
        uint32_t a = u32(m + 8), b = u32(m + 12), kind = u16(m + 16);
        if (code < a || code > b) continue;
        if (kind == 0) return (int)(u16(m + 24) + (code - a));
        if (kind == 1) { uint32_t g = u16(m + 24 + (code - a) * 2); if (g != 0xffff) return (int)g; continue; }
        for (uint32_t i = 0, n = u16(m + 24); i < n; i++) if (u32(m + 28 + i * 8) == code) return (int)u16(m + 32 + i * 8);
    }
    return -1;
}
static void width_of(const Font *f, int cell, int *left, int *ink, int *advance) {
    *left = 0; *ink = *advance = f->cw;
    for (const uint8_t *m = section(f, "CWDH", NULL); m; m = section(f, "CWDH", m)) {
        int a = (int)u16(m + 8), b = (int)u16(m + 10);
        if (cell >= a && cell <= b) { const uint8_t *w = m + 16 + (cell - a) * 3; *left = (int8_t)w[0]; *ink = w[1]; *advance = w[2]; return; }
    }
}

/* ---- BC4 */
static void bc4_read(const uint8_t *b, uint8_t o[16]) {
    int a = b[0], c = b[1], p[8] = {a, c};
    uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
    if (a > c) for (int i = 1; i < 7; i++) p[i + 1] = ((7 - i) * a + i * c) / 7;
    else { for (int i = 1; i < 5; i++) p[i + 1] = ((5 - i) * a + i * c) / 5; p[6] = 0; p[7] = 255; }
    for (int i = 0; i < 16; i++) o[i] = (uint8_t)p[bits >> (3 * i) & 7];
}
static void bc4_write(const uint8_t v[16], uint8_t *b) {
    int hi = 0, lo = 255;
    for (int i = 0; i < 16; i++) { if (v[i] > hi) hi = v[i]; if (v[i] < lo) lo = v[i]; }
    uint64_t bits = 0;
    if (hi > lo) for (int i = 0; i < 16; i++) {
        int q = ((hi - v[i]) * 14 + (hi - lo)) / (2 * (hi - lo));      /* 0 (hi) .. 7 (lo) */
        bits |= (uint64_t)(q == 0 ? 0 : q == 7 ? 1 : q + 1) << (3 * i);
    }
    b[0] = (uint8_t)hi; b[1] = (uint8_t)lo;
    for (int i = 0; i < 6; i++) b[2 + i] = (uint8_t)(bits >> (8 * i));
}
/* A texel of a sheet, y from the top: the sheets are stored bottom row first. */
static uint8_t *block_at(const Font *f, uint8_t *lin, int x, int y, int *k) {
    y = f->sh - 1 - y;
    *k = (y & 3) * 4 + (x & 3);
    return lin + ((size_t)(y / 4) * (size_t)((f->sw + 3) / 4) + (size_t)(x / 4)) * 8;
}
static void cell_read(const Font *f, uint8_t *lin, int cell, uint8_t *o) {      /* (cw + 1) x (ch + 1) */
    int in = cell % (f->cols * f->rows), x0 = in % f->cols * (f->cw + 1), y0 = in / f->cols * (f->ch + 1), k;
    uint8_t v[16];
    for (int y = 0; y <= f->ch; y++) for (int x = 0; x <= f->cw; x++) {
        if (x0 + x >= f->sw || y0 + y >= f->sh) { o[y * (f->cw + 1) + x] = 0; continue; }
        bc4_read(block_at(f, lin, x0 + x, y0 + y, &k), v);
        o[y * (f->cw + 1) + x] = v[k];
    }
}
static void cell_write(const Font *f, uint8_t *lin, int cell, const uint8_t *o) {
    int in = cell % (f->cols * f->rows), x0 = in % f->cols * (f->cw + 1), y0 = in / f->cols * (f->ch + 1), k;
    for (int by = y0 / 4 - 1; by <= (y0 + f->ch) / 4 + 1; by++) for (int bx = x0 / 4; bx <= (x0 + f->cw) / 4; bx++) {
        uint8_t v[16], *b = NULL;
        int any = 0;
        for (int i = 0; i < 16; i++) {
            int x = bx * 4 + i % 4, y = f->sh - 1 - ((f->sh - 1 - by * 4) / 4 * 4 + i / 4);      /* this block's rows, from the top */
            if (x < 0 || y < 0 || x >= f->sw || y >= f->sh) continue;
            uint8_t *q = block_at(f, lin, x, y, &k);
            if (!b) { b = q; bc4_read(b, v); }
            if (x < x0 || x > x0 + f->cw || y < y0 || y > y0 + f->ch) continue;
            uint8_t n = o[(y - y0) * (f->cw + 1) + x - x0];
            if (v[k] != n) { v[k] = n; any = 1; }
        }
        if (b && any) bc4_write(v, b);
    }
}

/* ---- the drawing: coverages of one cell, 0..1 */
typedef struct { const Font *f; uint8_t *lin[16]; int w, h, outlined; float *cap, *edge, *label; } Draw;
static float round_box(double x, double y, double h, double c) {      /* distance to a square of half side h with corners of radius c */
    double ax = fabs(x) - (h - c), ay = fabs(y) - (h - c);
    return (float)(hypot(ax > 0 ? ax : 0, ay > 0 ? ay : 0) + (ax > ay ? (ax < 0 ? ax : 0) : (ay < 0 ? ay : 0)) - c);
}
static float unit(double v) { return v < 0 ? 0 : v > 1 ? 1 : (float)v; }
static void letters(Draw *d, const char *t, double cx, double cy, double r) {      /* the word in the font's letters, put together at their size, then scaled */
    const Font *f = d->f;
    int n = (int)strlen(t), W = (n + 1) * (f->cw + 1), H = f->ch + 1, pen = f->cw / 2;
    float *w = calloc((size_t)W * (size_t)H, sizeof *w);
    uint8_t *one = malloc((size_t)(f->cw + 1) * (size_t)H);
    for (int i = 0; w && one && i < n; i++) {
        int c = cell_of(f, (uint8_t)t[i]), left, ink, adv, s = c < 0 ? -1 : c / (f->cols * f->rows);
        if (s < 0 || s >= f->sheets || s >= 16 || !d->lin[s]) goto out;
        cell_read(f, d->lin[s], c, one);
        width_of(f, c, &left, &ink, &adv);
        for (int y = 0; y < H; y++) for (int x = 0; x <= f->cw; x++) {
            float v = d->outlined ? unit((one[y * (f->cw + 1) + x] - 140) / 115.0) : one[y * (f->cw + 1) + x] / 255.f;
            int X = pen + left + x;
            if (v > 0 && X >= 0 && X < W && w[y * W + X] < v) w[y * W + X] = v;
        }
        pen += adv;
    }
    if (w && one) {
        int x0 = W, x1 = -1, y0 = H, y1 = -1, e = cell_of(f, 'H'), top = H, bottom = -1;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (w[y * W + x] > .5f) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        if (x1 < x0) goto out;
        if (e >= 0 && e / (f->cols * f->rows) < 16 && d->lin[e / (f->cols * f->rows)]) {
            cell_read(f, d->lin[e / (f->cols * f->rows)], e, one);
            for (int y = 0; y < H; y++) for (int x = 0; x <= f->cw; x++) if (one[y * (f->cw + 1) + x] > 200) { if (y < top) top = y; if (y > bottom) bottom = y; }
        }
        double tall = bottom > top ? bottom - top + 1 : f->ch * .6, k = 1.02 * r / tall, wide = n > 1 ? 1.5 * r : 1.25 * r;
        if ((x1 - x0 + 1) * k > wide) k = wide / (x1 - x0 + 1);
        double mx = (x0 + x1 + 1) / 2.0, my = (y0 + y1 + 1) / 2.0;
        for (int y = 0; y < d->h; y++) for (int x = 0; x < d->w; x++) {
            double sum = 0;
            for (int j = 0; j < 16; j++) {         /* 4 x 4 places inside the texel */
                double sx = (x + (j % 4 + .5) / 4 - cx) / k + mx - .5, sy = (y + (j / 4 + .5) / 4 - cy) / k + my - .5;
                int ix = (int)floor(sx), iy = (int)floor(sy);
                if (ix < 0 || iy < 0 || ix + 1 >= W || iy + 1 >= H) continue;
                double fx = sx - ix, fy = sy - iy;
                const float *q = w + iy * W + ix;
                sum += (q[0] * (1 - fx) + q[1] * fx) * (1 - fy) + (q[W] * (1 - fx) + q[W + 1] * fx) * fy;
            }
            if (sum / 16 > d->label[y * d->w + x]) d->label[y * d->w + x] = (float)(sum / 16);
        }
    }
out:
    free(w); free(one);
}
static void key(Draw *d, double cx, double cy, double r, double rim, const char *t) {      /* y from the top */
    for (int y = 0; y < d->h; y++) for (int x = 0; x < d->w; x++) {
        float q = round_box(x + .5 - cx, y + .5 - cy, .95 * r, .3 * r), c = unit(.5 - q), e = unit(.5 - (q - rim));
        if (c > d->cap[y * d->w + x]) d->cap[y * d->w + x] = c;
        if (e > d->edge[y * d->w + x]) d->edge[y * d->w + x] = e;
    }
    if ((uint8_t)t[0] > 11) { letters(d, t, cx, cy, r); return; }
    uint8_t *bits; int w, h, lx, hy;
    if (!nnfontll_key_sign(t[0], cx, -cy, r, &bits, &w, &h, &lx, &hy)) return;      /* (its y goes up: texel row k there is row -k - 1 here) */
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int x = lx + i, y = -(hy - j) - 1;
        if (x >= 0 && y >= 0 && x < d->w && y < d->h && bits[j * w + i] / 255.f > d->label[y * d->w + x]) d->label[y * d->w + x] = bits[j * w + i] / 255.f;
    }
    free(bits);
}

/* The pad targets an icon stands for, in nnpad_kb_vk's order; 12 / 16 / 20: all four of the d-pad / left / right stick; -1: not a button. */
static int target_of(const Font *f, uint32_t code, int own) {
    static const int8_t face[8] = {0, 1, 2, 3, 6, 7, 8, 9}, pos[4] = {0, 1, 2, 3}, pad[4] = {13, 15, 12, 14};
    (void)f;
    if (code >= 0xe0e0 && code <= 0xe0e7) return face[code - 0xe0e0];
    if (code >= 0xe0a0 && code <= 0xe0a7) return face[code - 0xe0a0];
    if (code >= 0xe0ab && code <= 0xe0ae) return pos[code - 0xe0ab];      /* the button at the right, below, above, at the left */
    if (code >= 0xe0eb && code <= 0xe0ee) return pad[code - 0xe0eb];
    if (own && code >= 0xe000 && code <= 0xe002) return (int)(code - 0xe000);      /* Miitopia: its A, B, X */
    switch (code) {
    case 0xe0ef: case 0xe0b3: return 10;
    case 0xe0f0: case 0xe0b4: return 11;
    case 0xe0d0: case 0xe0f1: case 0xe07e: return 32;      /* the whole d-pad */
    case 0xe100: case 0xe101: return 16;
    case 0xe102: return 20;
    case 0xe103: case 0xe104: return 4;
    case 0xe105: return 5;
    }
    return -1;
}
static int draw_icon(Draw *d, uint32_t code, int target, uint8_t *cell) {
    const char *s[4];
    char b[4][16];
    int whole = target == 16 || target == 20 || target == 32, n = whole ? 4 : 1, first = target == 32 ? 12 : target;
    for (int i = 0; i < n; i++) if (!(s[i] = nnfontll_key_text(first + i, b[i])) || !s[i][0]) return 0;      /* no key bound: the game's icon stays */
    int x0 = d->w, x1 = -1, y0 = d->h, y1 = -1, X0 = d->w, X1 = -1, grey = 0, white = 0;
    for (int y = 0; y < d->h; y++) for (int x = 0; x < d->w; x++) {
        int v = cell[y * d->w + x];
        if (v > 200) { white++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        if (v > 60) { if (x < X0) X0 = x; if (x > X1) X1 = x; }
        if (v > 100 && v < 156) grey++;
    }
    if (x1 <= x0) return 0;
    d->outlined = grey * 6 > white;                /* white with a grey rim and a grey letter, as Miitopia's */
    double cx = (x0 + x1 + 1) / 2.0, cy = (y0 + y1 + 1) / 2.0, r = (x1 - x0 + 1) / 2.0, rim = d->outlined ? (X1 - X0 - (x1 - x0)) / 2.0 : 0;
    memset(d->cap, 0, sizeof *d->cap * (size_t)(d->w * d->h)); memset(d->edge, 0, sizeof *d->edge * (size_t)(d->w * d->h)); memset(d->label, 0, sizeof *d->label * (size_t)(d->w * d->h));
    if (n == 1) key(d, cx, cy, r, rim, s[0]);
    else {
        static const double at[4][2] = {{-.72, .37}, {0, -.37}, {.72, .37}, {0, .37}};      /* left, up, right, down: as the keys lie */
        for (int i = 0; i < 4; i++) key(d, cx + at[i][0] * r, cy + at[i][1] * r, r * .36, rim * .6, s[i]);
    }
    for (int i = 0; i < d->w * d->h; i++) {
        float c = d->cap[i] * (1 - d->label[i]), v = d->outlined ? 128 * d->edge[i] + 127 * c : 255 * c;
        cell[i] = (uint8_t)(v + .5f);
    }
    (void)code;
    return 1;
}

/* ---- the font's memory */
static uint8_t *layer_ptr(const Font *f, const TexLayout *L, int layer) { return (uint8_t *)tex_level_ptr(L, f->texels, 0, layer); }
static void put_blocks(Font *f, const TexLayout *L, int keys) {
    uint8_t *lin = malloc(L->lvl_linear_size[0]);
    for (int i = 0; lin && i < f->ns; i++) {
        tex_deswizzle_level(L, 0, layer_ptr(f, L, f->s[i].layer), lin);
        for (int k = 0; k < f->s[i].n; k++) memcpy(lin + f->s[i].b[k].at, keys ? f->s[i].b[k].now : f->s[i].b[k].was, 8);
        tex_swizzle_level(L, 0, lin, layer_ptr(f, L, f->s[i].layer));
    }
    free(lin);
}
static void forget(Font *f) { for (int i = 0; i < f->ns; i++) free(f->s[i].b); f->ns = 0; }
static int make_keys(Font *f, const TexLayout *L) {          /* the changed blocks of every sheet with icons (the memory holds the game's own) */
    Draw d = {f};
    int per = f->cols * f->rows, icons = 0, own = cell_of(f, 0xe0e0) < 0;
    size_t px;
    d.w = f->cw + 1; d.h = f->ch + 1; px = (size_t)(d.w * d.h);
    d.cap = malloc(px * sizeof(float)); d.edge = malloc(px * sizeof(float)); d.label = malloc(px * sizeof(float));
    uint8_t *cell = malloc(px), *out[16] = {0};
    static const char need[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-=,./;'[]\\`hiftscrlgpUnD";
    for (const char *c = need; *c; c++) {          /* the sheets with the letters */
        int k = cell_of(f, (uint8_t)*c), s = k < 0 ? -1 : k / per;
        if (s >= 0 && s < 16 && s < f->sheets && !d.lin[s] && (d.lin[s] = malloc(L->lvl_linear_size[0]))) tex_deswizzle_level(L, 0, layer_ptr(f, L, s), d.lin[s]);
    }
    for (uint32_t code = 0xe000; code <= 0xe140; code++) {
        int t = target_of(f, code, own), k = t < 0 ? -1 : cell_of(f, code), s = k < 0 ? -1 : k / per;
        if (s < 0 || s >= f->sheets || s >= 16) continue;
        if (!d.lin[s] && (d.lin[s] = malloc(L->lvl_linear_size[0]))) tex_deswizzle_level(L, 0, layer_ptr(f, L, s), d.lin[s]);
        if (!out[s] && d.lin[s] && (out[s] = malloc(L->lvl_linear_size[0]))) memcpy(out[s], d.lin[s], L->lvl_linear_size[0]);
        if (!out[s]) continue;
        cell_read(f, d.lin[s], k, cell);
        if (draw_icon(&d, code, t, cell)) { cell_write(f, out[s], k, cell); icons++; }
    }
    for (int s = 0; s < 16; s++) {
        if (out[s]) {
            Sheet *q = &f->s[f->ns++];
            memset(q, 0, sizeof *q); q->layer = s;
            for (size_t o = 0; o + 8 <= L->lvl_linear_size[0]; o += 8) if (memcmp(out[s] + o, d.lin[s] + o, 8)) {
                if (q->n == q->cap) { q->cap = q->cap ? q->cap * 2 : 1024; q->b = realloc(q->b, (size_t)q->cap * sizeof *q->b); }
                q->b[q->n].at = (uint32_t)o; memcpy(q->b[q->n].was, d.lin[s] + o, 8); memcpy(q->b[q->n].now, out[s] + o, 8); q->n++;
            }
        }
        free(out[s]); free(d.lin[s]);
    }
    free(d.cap); free(d.edge); free(d.label); free(cell);
    return icons;
}
static int holds_keys(const Font *f, const TexLayout *L) {   /* the memory has our blocks (the same font made into a texture again) */
    int same = 1;
    uint8_t *lin = malloc(L->lvl_linear_size[0]);
    for (int i = 0; lin && same && i < f->ns; i++) {
        tex_deswizzle_level(L, 0, layer_ptr(f, L, f->s[i].layer), lin);
        for (int k = 0; same && k < f->s[i].n; k++) same = !memcmp(lin + f->s[i].b[k].at, f->s[i].b[k].now, 8);
    }
    free(lin);
    return f->ns && same;
}

/* A BC4 texture array whose memory is the picture of such a font? Called once for a texture, before its first upload. */
void *keyfont_find(uint8_t *texels, const TexLayout *L, size_t size) {
    static const int back[][2] = {{0x1000, 0x1000}, {0x1000, 0x2000}, {0x2000, 0x1000}, {0x1000, 0x3000}};      /* texels after "BNTX", "BNTX" after "FFNT" */
    uint8_t *file = NULL;
    for (size_t i = 0; i < sizeof back / sizeof back[0] && !file; i++) {
        uint8_t *bntx = texels - back[i][0], *ffnt = bntx - back[i][1];
        if (can_read(bntx, 16) && !memcmp(bntx, "BNTX", 4) && can_read(ffnt, 64) && !memcmp(ffnt, "FFNT", 4)) file = ffnt;
    }
    if (!file || u16(file + 4) != 0xfeff) return NULL;
    size_t whole = u32(file + 12);
    if (whole < (size_t)(texels - file) + size || whole > (256u << 20) || !can_read(file, (size_t)(texels - file)) || !can_read(texels + size, whole - (size_t)(texels - file) - size)) return NULL;
    Font *f = g_fonts;
    while (f && f->file != file) f = f->next;
    if (!f) { f = calloc(1, sizeof *f); if (!f) return NULL; f->next = g_fonts; g_fonts = f; }
    Font n = *f;
    n.file = file; n.texels = texels; n.size = whole;
    const uint8_t *t = section(&n, "TGLP", NULL);
    if (!t) return NULL;
    n.cw = t[8]; n.ch = t[9]; n.sheets = t[10]; n.cols = (int)u16(t + 20); n.rows = (int)u16(t + 22); n.sw = (int)u16(t + 24); n.sh = (int)u16(t + 26);
    if (!n.cw || !n.ch || !n.cols || !n.rows || n.sw != L->lvl_w[0] || n.sh != L->lvl_h[0] || n.sheets > L->layers) return NULL;
    int again = f->style == 2 && f->texels == texels && f->sw == n.sw && f->sh == n.sh && f->sheets == n.sheets && holds_keys(f, L);
    if (!again) { forget(f); n.ns = 0; n.style = 0; n.serial = 0; }
    *f = n;
    return f;
}
/* Before every look at the texture's memory: 1 when it was written here (the icons follow the player's controller). */
int keyfont_sync(void *font, const TexLayout *L) {
    static unsigned calls; static int style, serial;
    Font *f = font;
    if (!(calls++ & 31)) { style = nnpad_glyph_style() == 2 ? 2 : 0; serial = nnpad_kb_serial(); }
    if (f->style == style && (style != 2 || f->serial == serial)) return 0;
    if (f->style == 2) put_blocks(f, L, 0);        /* the game's own cells */
    if (style == 2) {
        if (!f->ns || f->serial != serial) {
            forget(f);
            int n = make_keys(f, L);
            printf("keyfont: font with %d sheets of %dx%d: %d button icons drawn as keys\n", f->sheets, f->sw, f->sh, n);
        }
        put_blocks(f, L, 1);
    } else printf("keyfont: font with %d sheets of %dx%d: the game's own button icons\n", f->sheets, f->sw, f->sh);
    f->style = style; f->serial = serial;
    return 1;
}
