/* Keyboard keys in the button icons of Super Mario RPG (Unity), which has them in three forms:
 *   - one picture with twelve icons in a row (A B X Y L R - + ZL ZR and the two sticks; white with the letter cut out, bottom
 *     row first). keystrip_find knows it by its shape, keystrip_make draws the same row as keys (nvn_vk_draw.c write_region
 *     and strips_sync put the one or the other into the texture);
 *   - one picture an icon, in several sizes: keyicon_make knows them by their likeness to the icons of that row;
 *   - in battle, a text of one letter on a coloured disc (TextMesh Pro). text_hook changes that text.
 * Both follow the player's device (nnpad_glyph_style 2: player 1 has no controller). The letters are strokes drawn here: the
 * game's own fonts are distance fields without an outline to take them from. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"

int nnpad_glyph_style(void);                       /* nnpad_sdl.c */
int nnpad_kb_serial(void);                         /* nnpad_sdl.c: moves when the keyboard's bindings change */
const char *nnfontll_key_text(int target, char *b);      /* nnfontll.c: what is printed on the key bound to a pad target; a byte 1..11: a sign */
int nnfontll_key_sign(int sign, double cx, double cy, double r, uint8_t **bits, int *w, int *h, int *lo_x, int *hi_y);
int hook_install(uint64_t addr, void (*repl)(Ctx *, void *), void *user, ImportFn *orig);      /* fighter_sdk/hook_host.c */

/* ---- letters: lines through points of a grid, x 0..8 and y 0..C (12), written as pairs; a blank begins a new line */
static const struct { char c; const char *s; } k_letter[] = {
    {'A', "004C80 1575"}, {'B', "000C5C7B7856 0656758482715000"}, {'C', "8A6C2C0A02206082"}, {'D', "000C5C8984835000"}, {'E', "7C0C0070 0666"}, {'F', "7C0C00 0666"},
    {'G', "8A6C2C0A022060828656"}, {'H', "000C 808C 0686"}, {'I', "404C 2060 2C6C"}, {'J', "7C72503012"}, {'K', "000C 8C05 3780"}, {'L', "0C0070"}, {'M', "000C468C80"},
    {'N', "000C808C"}, {'O', "2C6C8A826020020A2C"}, {'P', "000C6C8A886606"}, {'Q', "2C6C8A826020020A2C 4490"}, {'R', "000C6C8A886606 4680"}, {'S', "8A6C2C0A0826668482602002"},
    {'T', "0C8C 4C40"}, {'U', "0C022060828C"}, {'V', "0C408C"}, {'W', "0C2049608C"}, {'X', "0C80 8C00"}, {'Y', "0C468C 4640"}, {'Z', "0C8C0080"},
    {'0', "2C6C8A826020020A2C"}, {'1', "194C40 1070"}, {'2', "0A2C6C8A880080"}, {'3', "0A2C6C8A886636 668482602002"}, {'4', "606C0383"}, {'5', "7C1C07678582602002"},
    {'6', "7C4C080220608285672705"}, {'7', "0C8C30"}, {'8', "2C6C8A886626080A2C 2604022060828466"}, {'9', "1040848A6C2C0A07256587"},
    {'-', "1676"}, {'=', "1878 1474"}, {'+', "0686 4A42"}, {',', "4230"}, {'.', "4041"}, {'/', "007C"}, {';', "4849 4230"}, {'\'', "4C49"}, {'[', "6C3C3060"}, {']', "2C5C5020"},
    {'\\', "1C70"}, {'`', "3C5A"},
};
static int grid(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'C' ? c - 'A' + 10 : -1; }
static const char *strokes(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (size_t i = 0; i < sizeof k_letter / sizeof k_letter[0]; i++) if (k_letter[i].c == c) return k_letter[i].s;
    return NULL;
}
/* The distance from (x, y) to the letter's lines, in grid units. */
static double letter_far(const char *s, double x, double y) {
    double best = 1e9, px = 0, py = 0;
    int have = 0;
    for (; *s; s += 2) {
        if (*s == ' ') { have = 0; s--; continue; }
        double qx = grid(s[0]), qy = grid(s[1]), ax = have ? px : qx, ay = have ? py : qy, dx = qx - ax, dy = qy - ay, l = dx * dx + dy * dy;
        double t = l > 0 ? ((x - ax) * dx + (y - ay) * dy) / l : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        double d = hypot(x - ax - t * dx, y - ay - t * dy);
        if (d < best) best = d;
        px = qx; py = qy; have = 1;
    }
    return best;
}
static void letter_span(const char *s, double *lo, double *hi) {
    *lo = 99; *hi = -1;
    for (; *s; s += 2) { if (*s == ' ') { s--; continue; } double x = grid(s[0]); if (x < *lo) *lo = x; if (x > *hi) *hi = x; }
}

/* ---- one key: coverage, y from the top */
static float unit(double v) { return v < 0 ? 0 : v > 1 ? 1 : (float)v; }
static double round_box(double x, double y, double h, double c) {      /* distance to a square of half side h with corners of radius c */
    double ax = fabs(x) - (h - c), ay = fabs(y) - (h - c);
    return hypot(ax > 0 ? ax : 0, ay > 0 ? ay : 0) + (ax > ay ? (ax < 0 ? ax : 0) : (ay < 0 ? ay : 0)) - c;
}
static int g_label_only;                           /* key(): what is printed on the key, without the key */
static void key(float *o, int n, double cx, double cy, double r, const char *t) {
    int len = (int)strlen(t), sign = (uint8_t)t[0] <= 11, sw = 0, sh = 0, sx = 0, sy = 0;
    uint8_t *bits = NULL;
    const char *g[8];
    double lo[8], hi[8], at[8], wide = 0, thick = 1.15;
    if (sign) { if (!nnfontll_key_sign(t[0], cx, -cy, r, &bits, &sw, &sh, &sx, &sy)) bits = NULL; len = 0; }
    if (len > 8) len = 8;
    for (int i = 0; i < len; i++) {
        if (!(g[i] = strokes(t[i]))) { len = i; break; }
        letter_span(g[i], &lo[i], &hi[i]);
        at[i] = wide + (i ? 4 : 0) - lo[i]; wide = at[i] + hi[i];
    }
    double k = 1.0 * r / 12;                       /* texels a grid unit: the letter as high as the icon's half */
    if (len > 1 && wide + 2 * thick > 1.62 * r / k) k = 1.62 * r / (wide + 2 * thick);
    if (len == 1) thick = 1.3;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float cap = 0, label = 0;
        for (int j = 0; j < 16; j++) {             /* 4 x 4 places inside the texel */
            double px = x + (j % 4 + .5) / 4 - cx, py = y + (j / 4 + .5) / 4 - cy;
            if (round_box(px, py, .95 * r, .3 * r) > 0) continue;
            cap += 1 / 16.f;
            for (int i = 0; i < len; i++) if (letter_far(g[i], px / k + wide / 2 - at[i], 6 - py / k) < thick) { label += 1 / 16.f; break; }
        }
        int bx = x - sx, by = sy - (-y - 1);       /* (the sign's y goes up: texel row v there is row -v - 1 here) */
        if (bits && bx >= 0 && by >= 0 && bx < sw && by < sh) label = bits[by * sw + bx] / 255.f;
        float v = g_label_only ? label : unit(cap - label);
        if (v > o[y * n + x]) o[y * n + x] = v;
    }
    free(bits);
}

static const int8_t k_target[12] = {0, 1, 2, 3, 6, 7, 11, 10, 8, 9, 16, 20};      /* nnpad_kb_vk's numbers; 16, 20: the four ways of a stick */
/* The row of icons? px: RGBA, bottom row first, w x h. */
int keystrip_find(const uint8_t *px, int w, int h) {
    if (h < 24 || h > 256 || w != 12 * h) return 0;
    for (int i = 0; i < 12; i++) {
        int solid = 0, hole = 0;
        for (int y = 0; y < h; y++) for (int x = 0; x < h; x++) {
            const uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)(i * h + x)) * 4;
            if (p[3] > 200) { solid++; if (p[0] < 200 || p[1] < 200 || p[2] < 200) return 0; }      /* all white */
            else if (p[3] < 50 && abs(2 * x - h) < h / 2 && abs(2 * y - h) < h / 2) hole++;            /* the letter */
        }
        if (solid * 4 < h * h || !hole) return 0;
    }
    return 1;
}
void keystrip_make(uint8_t *px, int w, int h) {
    const int8_t *target = k_target;
    static const double at[4][2] = {{-.66, .36}, {0, -.36}, {.66, .36}, {0, .36}};    /* left, up, right, down: as the keys lie */
    float *o = malloc((size_t)(h * h) * sizeof *o);
    for (int i = 0; o && i < 12; i++) {
        char b[4][16];
        const char *s[4];
        int n = target[i] >= 16 ? 4 : 1, ok = 1;
        for (int k = 0; k < n; k++) { s[k] = nnfontll_key_text(target[i] + k, b[k]); if (!s[k] || !s[k][0]) ok = 0; }
        if (!ok) continue;                         /* no key bound: the game's icon stays */
        memset(o, 0, (size_t)(h * h) * sizeof *o);
        double c = h / 2.0, r = h * .47;
        if (n == 1) key(o, h, c, c, r, s[0]);
        else for (int k = 0; k < 4; k++) key(o, h, c + at[k][0] * r, c + at[k][1] * r, r * .36, s[k]);
        for (int y = 0; y < h; y++) for (int x = 0; x < h; x++) {
            uint8_t *p = px + ((size_t)(h - 1 - y) * (size_t)w + (size_t)(i * h + x)) * 4;
            p[0] = p[1] = p[2] = 255; p[3] = (uint8_t)(o[y * h + x] * 255 + .5f);
        }
    }
    free(o);
}

/* ---- icons that are a picture each. What an icon looks like is learnt from the row (the game's own, in memory). */
#define TN 24
static float g_look[12][TN * TN];
static int g_looks;
/* The opaque part of a square of side n, brought to TN x TN; box: its left, top, right, bottom. 0: nothing there. */
static int look_of(const uint8_t *px, size_t stride, int n, float *o, int box[4]) {
    int x0 = n, x1 = -1, y0 = n, y1 = -1;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) if (px[(size_t)y * stride + (size_t)x * 4 + 3] > 127) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    if (x1 - x0 < 16 || y1 - y0 < 16) return 0;
    for (int i = 0; i < TN * TN; i++) {
        int sum = 0;
        for (int j = 0; j < 16; j++) {
            int x = x0 + (int)((i % TN + (j % 4 + .5) / 4) * (x1 - x0 + 1) / TN), y = y0 + (int)((i / TN + (j / 4 + .5) / 4) * (y1 - y0 + 1) / TN);
            sum += px[(size_t)y * stride + (size_t)x * 4 + 3];
        }
        o[i] = (float)sum / (16 * 255);
    }
    box[0] = x0; box[1] = y0; box[2] = x1 + 1; box[3] = y1 + 1;
    return 1;
}
void keystrip_learn(const uint8_t *px, int w, int h) {
    int box[4];
    g_looks = 1;
    for (int i = 0; i < 12; i++) if (!look_of(px + (size_t)i * (size_t)h * 4, (size_t)w * 4, h, g_look[i], box)) g_looks = 0;
}
/* 0: not an icon; 1: could be one (white with a hole), the row is not known yet or keys is 0; 2: px (RGBA, bottom row first) is a key now. */
int keyicon_make(uint8_t *px, int w, int h, int keys) {
    float look[TN * TN];
    int box[4], hole = 0, best = -1;
    if (w != h || w < 28 || w > 128) return 0;
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) { const uint8_t *p = px + i * 4; if (p[3] > 200 && (p[0] < 200 || p[1] < 200 || p[2] < 200)) return 0; }
    if (!look_of(px, (size_t)w * 4, w, look, box)) return 0;
    for (int y = TN / 4; y < TN * 3 / 4; y++) for (int x = TN / 4; x < TN * 3 / 4; x++) if (look[y * TN + x] < .3f) hole++;
    if (hole < 6 || abs((box[2] - box[0]) - (box[3] - box[1])) > 3) return 0;
    if (!g_looks) return 1;
    double e1 = 9, e2 = 9;
    for (int i = 0; i < 12; i++) {
        double e = 0;
        for (int k = 0; k < TN * TN; k++) e += fabs(look[k] - g_look[i][k]);
        e /= TN * TN;
        if (e < e1) { e2 = e1; e1 = e; best = i; } else if (e < e2) e2 = e;
    }
    if (e1 > .13 || e2 < 1.3 * e1 || best >= 10) return 0;
    if (!keys) return 1;
    char b[16];
    const char *t = nnfontll_key_text(k_target[best], b);
    float *o = t && t[0] ? calloc((size_t)w * (size_t)h, sizeof *o) : NULL;
    if (!o) return 1;
    key(o, w, (box[0] + box[2]) / 2.0, h - (box[1] + box[3]) / 2.0, (box[3] - box[1]) / 2.0, t);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint8_t *p = px + ((size_t)(h - 1 - y) * (size_t)w + (size_t)x) * 4; p[0] = p[1] = p[2] = 255; p[3] = (uint8_t)(o[y * w + x] * 255 + .5f); }
    free(o);
    return 2;
}

/* A disc of one colour with a button's letter cut out (Miitopia's "A Battle!" in a fight and the sign over a person to talk to:
 * pictures, where its other prompts are characters of the font, keyfont.c). Top row first; returns as keyicon_make. */
int keydisc_make(uint8_t *px, int w, int h, int keys) {
    static const struct { char c; int8_t target; } k_face[] = {{'A', 0}, {'B', 1}, {'X', 2}, {'Y', 3}, {'L', 6}, {'R', 7}};
    if (g_main.text_size != 0xcaf9e0 || w < 28 || w > 160 || h < 28 || h > 160) return 0;
    int x0 = w, x1 = -1, y0 = h, y1 = -1, X0 = w, X1 = -1, Y0 = h, Y1 = -1;
#define ALPHA(x, y) px[((size_t)(y) * (size_t)w + (size_t)(x)) * 4 + 3]
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (ALPHA(x, y) > 127) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    if (x1 - x0 < 20 || abs((x1 - x0) - (y1 - y0)) > 2) return 0;
    double cx = (x0 + x1 + 1) / 2.0, cy = (y0 + y1 + 1) / 2.0, r = (x1 - x0 + 1) / 2.0;
    const uint8_t *mid = px + ((size_t)cy * (size_t)w + (size_t)(x0 + 2)) * 4;
    uint8_t rgb[3] = {mid[0], mid[1], mid[2]};
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {      /* a disc: solid near its edge, nothing outside, one colour */
        double q = hypot(x + .5 - cx, y + .5 - cy) / r;
        const uint8_t *p = &ALPHA(x, y) - 3;
        if (q > 1.06 ? p[3] > 60 : q > .78 && q < .94 && p[3] < 200) return 0;
        if (p[3] > 200 && abs(p[0] - rgb[0]) + abs(p[1] - rgb[1]) + abs(p[2] - rgb[2]) > 24) return 0;
        if (q < .8 && p[3] < 128) { if (x < X0) X0 = x; if (x > X1) X1 = x; if (y < Y0) Y0 = y; if (y > Y1) Y1 = y; }
    }
    if (Y1 - Y0 < .7 * r || X1 - X0 < .4 * r) return 0;
    double e1 = 9, e2 = 9; int best = -1;
    for (int i = 0; i < (int)(sizeof k_face / sizeof k_face[0]); i++) {      /* the hole against each letter, laid over it */
        const char *s = strokes(k_face[i].c);
        double lo, hi, thick = 1.0, e = 0; int n = 0;
        letter_span(s, &lo, &hi); lo -= thick; hi += thick;
        for (int y = Y0; y <= Y1; y++) for (int x = X0; x <= X1; x++, n++)
            e += fabs((ALPHA(x, y) < 128) - (letter_far(s, lo + (x + .5 - X0) * (hi - lo) / (X1 - X0 + 1), 12 + thick - (y + .5 - Y0) * (12 + 2 * thick) / (Y1 - Y0 + 1)) < thick));
        e /= n;
        if (e < e1) { e2 = e1; e1 = e; best = i; } else if (e < e2) e2 = e;
    }
#undef ALPHA
    if (e1 > .2 || e2 < 1.4 * e1) return 0;
    if (!keys) return 1;
    char b[16];
    const char *t = nnfontll_key_text(k_face[best].target, b);
    int n = w > h ? w : h;
    float *o = t && t[0] ? calloc((size_t)n * (size_t)n, sizeof *o) : NULL;
    if (!o) return 1;
    key(o, n, cx, cy, r, t);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4; memcpy(p, rgb, 3); p[3] = (uint8_t)(o[y * n + x] * 255 + .5f); }
    free(o);
    return 2;
}

/* The same for the sign over a person to talk to: a white "A" with its shadow below, by itself (the balloon is another picture). */
int keyletter_make(uint8_t *px, int w, int h, int keys) {
    if (g_main.text_size != 0xcaf9e0 || w < 64 || w > 160 || h < 64 || h > 160) return 0;
    int x0 = w, x1 = -1, y0 = h, y1 = -1, white = 0, dark = 0, low = 0;
    uint8_t shade[3] = {0, 0, 0};
#define PX(x, y) (px + ((size_t)(y) * (size_t)w + (size_t)(x)) * 4)
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const uint8_t *p = PX(x, y);
        if (p[3] < 128) continue;
        if (p[0] > 200 && p[1] > 200 && p[2] > 200) { white++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        else { dark++; if (p[3] > 240 && p[0] < 80) { memcpy(shade, p, 3); low = y; } }
    }
    int W = x1 - x0 + 1, H = y1 - y0 + 1, drop = low - y1;
    if (white < 400 || dark * 20 < white || dark > white || H < 30 || W * 10 < H * 7 || W * 10 > H * 13 || drop < 2 || drop > H / 4) return 0;
    const char *s = strokes('A');
    double e = 0;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        const uint8_t *p = PX(x, y);
        e += fabs((p[3] > 127 && p[0] > 128) - (letter_far(s, -1 + (x + .5 - x0) * 10 / W, 13 - (y + .5 - y0) * 14 / H) < 1.1));
    }
    if (e / (W * H) > .2) return 0;
    if (!keys) return 1;
    char b[16];
    const char *t = nnfontll_key_text(0, b);
    int n = w > h ? w : h, one = t && (uint8_t)t[0] > 11 && !t[1];
    float *o = t && t[0] ? calloc((size_t)n * (size_t)n, sizeof *o) : NULL;
    if (!o) return 1;
    g_label_only = 1; key(o, n, (x0 + x1 + 1) / 2.0, (y0 + y1 + 1) / 2.0, one ? H : .62 * (W > H ? W : H) * (w > 130 ? 1.5 : 1.0), t); g_label_only = 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float a = o[y * n + x], below = 0;
        for (int k = 1; k <= drop && k <= y; k++) if (o[(y - k) * n + x] > below) below = o[(y - k) * n + x];
        uint8_t *p = PX(x, y);
        float all = a + below * (1 - a);
        for (int k = 0; k < 3; k++) p[k] = all > 0 ? (uint8_t)((255 * a + shade[k] * below * (1 - a)) / all + .5f) : 255;
        p[3] = (uint8_t)(all * 255 + .5f);
    }
#undef PX
    free(o);
    return 2;
}

/* ---- the texts of one letter. TMPro.TextMeshProUGUI::InternalUpdate runs once a frame for every text that is shown; this (x0)
 * has its string at +0xd0 (a C# string: class, monitor, length at +0x10, UTF-16 from +0x14) and set_text makes it anew. The
 * strings put in are ours and stay, so a text that holds one tells which button it was. */
typedef struct { uint64_t cls, monitor; int32_t len; uint16_t s[41]; } Str;
#define NB 8
static Str g_str[2][NB];                           /* [1]: the key; [0]: the button's letter again */
static volatile LONG64 g_badge_at[NB];              /* when each button was last on the screen */
int keyunity_back_shown(void) { return g_badge_at[1] && (LONG64)GetTickCount64() - g_badge_at[1] < 200; }      /* "B" is: a menu or the battle's commands (nnhid.c esc_goes) */
static ImportFn g_update;
static uint64_t g_set_text;
static void str_put(Str *d, uint64_t cls, const char *s) {
    int n = 0;
    d->cls = cls; d->monitor = 0;
    for (; s[n] && n < 40; n++) d->s[n] = (uint16_t)(uint8_t)s[n];
    d->s[n] = 0; d->len = n;
}
/* A button's letter, or a line of speech that is being written and has come as far as its first letter ("A" of "Anyway")? A
 * text that was ever longer is speech; any other is a button once its letter has stood for a few updates. (A place in memory
 * is given out again: a letter that stands for long is a button's whatever was there before.) */
static int is_badge(uint64_t self, int letter) {
    static struct { uint64_t self; int16_t letter, n; uint8_t speech, badge; } seen[1024];
    size_t h = (size_t)((self >> 4) * 0x9E3779B97F4A7C15ull >> 54);
    if (seen[h].self != self) { if (letter < 0) return 0; memset(&seen[h], 0, sizeof seen[h]); seen[h].self = self; seen[h].letter = -1; }      /* (one that loses its place is counted again) */
    if (letter < 0) { seen[h].speech = 1; seen[h].badge = 0; seen[h].letter = -1; return 0; }
    if (seen[h].badge) return 1;
    if (seen[h].letter != letter) { seen[h].letter = (int16_t)letter; seen[h].n = 0; }
    if (++seen[h].n < (seen[h].speech ? 180 : 8)) return 0;
    seen[h].badge = 1; seen[h].speech = 0;
    return 1;
}
static void text_hook(Ctx *c, void *user) {
    static const char *const name[NB] = {"A", "B", "X", "Y", "L", "R", "ZL", "ZR"};
    static const int8_t target[NB] = {0, 1, 2, 3, 6, 7, 8, 9};
    static unsigned calls; static int style = -1, serial, made = -1;
    (void)user;
    if (!(calls++ & 63)) { style = nnpad_glyph_style() == 2; serial = nnpad_kb_serial(); }
    uint64_t self = c->x[0], s = rd64(self + 0xd0);
    int at = -1, own = -1;
    { void mousetouch_text(Ctx *c, uint64_t text); mousetouch_text(c, self); }
    if (s >= (uint64_t)(uintptr_t)g_str && s < (uint64_t)(uintptr_t)(g_str + 2)) { int i = (int)((s - (uint64_t)(uintptr_t)g_str) / sizeof(Str)); own = i / NB; at = i % NB; }
    else if (style == 1 && s) {
        const Str *t = (const Str *)(uintptr_t)s;
        if (t->len == 1) { for (int i = 0; i < 6; i++) if (t->s[0] == name[i][0]) at = i; }
        else if (t->len == 2 && t->s[0] == 'Z' && (t->s[1] == 'L' || t->s[1] == 'R')) at = t->s[1] == 'L' ? 6 : 7;
        if (t->len > 0 && !is_badge(self, at)) at = -1;
    }
    if (at >= 0) { void mousetouch_badge(Ctx *c, uint64_t text, int which); InterlockedExchange64(&g_badge_at[at], (LONG64)GetTickCount64()); mousetouch_badge(c, self, at); }
    if (at >= 0 && (own != style || (style == 1 && made != serial))) {
        static const char *const sign[] = {"", "Enter", "Space", "Back", "Tab", "Left", "Up", "Right", "Down", "LMB", "RMB", "MMB"};
        if (made != serial) {
            uint64_t cls = rd64(s);
            int n = 0;
            for (int i = 0; i < NB; i++) {
                char b[16], out[41];
                const char *k = nnfontll_key_text(target[i], b);
                if (!k || !k[0]) k = name[i];
                if ((uint8_t)k[0] <= 11) k = sign[(int)k[0]];
                int len = (int)strlen(k);
                if (len > 1) snprintf(out, sizeof out, "<nobr><size=%d%%>%s</size></nobr>", len > 4 ? 35 : len > 3 || strchr(k, 'M') ? 42 : 58, k); else snprintf(out, sizeof out, "%s", k);      /* (a word in the room of a letter) */
                str_put(&g_str[1][i], cls, out); str_put(&g_str[0][i], cls, name[i]);
                n++;
            }
            made = serial;
            printf("keyunity: %d button letters have the keys' names\n", n);
        }
        Ctx save = *c;
        if (own == style) wr64(self + 0xd0, (uint64_t)(uintptr_t)&g_str[0][at]);      /* (set_text does nothing for the same text) */
        c->x[1] = (uint64_t)(uintptr_t)&g_str[style][at]; c->x[2] = 0;
        call_guest(c, g_set_text);
        *c = save;
    }
    g_update(c);
}
void keyunity_install(void) {
    if (g_main.text_size != 0x2323df8) return;     /* Super Mario RPG 1.0.1 */
    g_set_text = GUEST_BASE + 0x1a6fc30;
    if (!hook_install(GUEST_BASE + 0x1ff75a0, text_hook, NULL, &g_update)) printf("keyunity: the text hook is not installed (the battle's buttons keep their letters)\n");
}
