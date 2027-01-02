/* The mouse as a finger on a touch screen: pointing at a button selects it, a click presses it, holding drags it.
 *
 * Miitopia came from a console with a touch screen and its menus still take a touch: the button group's update gets a
 * position and whether the finger went down, lets go or repeats. The Switch version never fills these in. Two controls feed
 * a group (0x710099efc0 and 0x7100ca4d70); both take them from the controller's record: +8 went down, +12 let go, +16 repeats
 * (bit 15 = the finger), +20 bit 0 a position is there, +280 / +284 the position in the layout's units from its top left
 * corner. They are filled in for the time of the call only. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"

int hook_install(uint64_t addr, void (*repl)(Ctx *, void *), void *user, ImportFn *orig);      /* fighter_sdk/hook_host.c */
int nnhid_finger(float xy[2], int *down);          /* nnhid.c: the mouse in 1280x720, 0 = not in use; down = the left button */

static ImportFn g_ctl_a, g_ctl_b;
static int debug(void) { static int d = -1; if (d < 0) d = getenv("TOMO_MOUSE_DEBUG") != NULL; return d; }

static float rdf32(uint64_t a) { uint32_t u = rd32(a); float f; memcpy(&f, &u, 4); return f; }
static void wrf32(uint64_t a, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(a, u); }
static uint64_t ask(Ctx *c, uint64_t fn, uint64_t a0, uint64_t a1) {      /* a function of the game, the registers kept */
    Ctx save = *c;
    c->x[0] = a0; c->x[1] = a1;
    call_guest(c, fn);
    uint64_t r = c->x[0];
    *c = save;
    return r;
}

/* ---- what every control of one frame sees of the mouse */
static struct { float x, y; int down, in; uint32_t moved, press, release; DWORD press_at, moved_at; } g_m;      /* the serials count moves, presses, releases */
static volatile LONG g_plain_at, g_place_at;      /* when a plain button was under the mouse or selected / a place of the map under it */
static volatile LONG g_over_at, g_menu_at;         /* when a control last had a button under the mouse / a selected button */
static DWORD ticks(void) { return GetTickCount(); }
static void mouse_look(void) {
    float xy[2]; int down = 0, clicks;
    int display_mouse_clicks(void);
    const int in = nnhid_finger(xy, &down);
    clicks = display_mouse_clicks();               /* (a click shorter than one frame of the game is not lost) */
    if (!in) { if (g_m.down) { g_m.down = 0; g_m.release++; } g_m.in = 0; return; }
    if (g_m.in && (fabsf(xy[0] - g_m.x) >= 1.0f || fabsf(xy[1] - g_m.y) >= 1.0f)) { g_m.moved++; g_m.moved_at = ticks(); }
    if (!g_m.in || fabsf(xy[0] - g_m.x) >= 1.0f || fabsf(xy[1] - g_m.y) >= 1.0f) { g_m.x = xy[0]; g_m.y = xy[1]; }
    if (down && !g_m.down) { g_m.press++; g_m.press_at = ticks(); clicks = 0; }
    else if (!down && !g_m.down && clicks) { g_m.press++; g_m.release++; g_m.press_at = ticks(); }
    if (!down && g_m.down) g_m.release++;
    g_m.in = 1; g_m.down = down;
}
/* The left button's own binding (nnhid.c key_for): nothing while it is a finger on a menu: over a button, or beside the
 * buttons of a menu that waits for a choice. Elsewhere (a text to go on with, the walk) it stays what it is bound to. Decided when it goes down. */
int mousetouch_takes_left(int down) {
    static int was, take;
    if (down && !was) { const DWORD t = ticks(); take = t - (DWORD)g_over_at < 150 || t - (DWORD)g_menu_at < 150; }
    was = down;
    return down && take;
}

/* Steps of the d-pad for the wheel, a list (pointed at, dragged, its arrows), and an A on the row that is chosen (nnhid.c, once a
 * pad read): bits 0 up, 1 down, 2 left, 3 right, 4 A */
static volatile LONG g_steps[5];
static void step(int dir, int n) { if (n > 0) InterlockedExchangeAdd(&g_steps[dir], n); }
int mousetouch_steps(void) {
    static int dir = -1, up; static DWORD since; const DWORD now = GetTickCount();      /* (pressed for a read and 20 ms at least, let go as long: see g_keys_till) */
    if (dir < 0) { for (int i = 0; i < 5; i++) if (g_steps[i] > 0) { dir = i; up = 0; since = now; break; } if (dir < 0) return 0; return 1 << dir; }
    if (!up) { if (now - since < 24) return 1 << dir; up = 1; since = now; return 0; }
    if (now - since >= 24) { InterlockedDecrement(&g_steps[dir]); dir = -1; }
    return 0;
}

/* Buttons pressed for the mouse (a click on a hint that shows them), held for a few pad reads: bits as in HINT_BITS below */
static volatile LONG g_keys, g_keys_left = 0;
static volatile LONG g_keys_till;                  /* (one game reads the pad once a frame, another 800 times a second: five reads and 60 ms at least) */
static void press_keys(int bits) { InterlockedExchange(&g_keys, bits); InterlockedExchange(&g_keys_till, (LONG)(GetTickCount() + 60)); InterlockedExchange(&g_keys_left, 5); }
int mousetouch_keys(void) { if (g_keys_left <= 0 && (LONG)GetTickCount() - g_keys_till >= 0) return 0; if (g_keys_left > 0) InterlockedDecrement(&g_keys_left); return g_keys; }
static int steps_left(void) { return g_steps[0] + g_steps[1] + g_steps[2] + g_steps[3] > 0; }

/* ---- Miitopia. A button (Nintendo's nn::ui2d ButtonBase) has a pane that takes the touch, which here is a small spot in its
 * middle whatever its size. So the mouse is tested against what is drawn of it, and the game is given that spot's middle. */
#define B_STATE 56                                 /* of a button: 0 off, 1 going on, 2 going off, 3 on, 4.. pressed */
#define B_FLAGS 64
#define F_LIVE 0x20010u                            /* both: takes input */
#define F_DRAG 0x400u
#define F_DOWN_AT_ONCE 0x200u
#define T_PLAIN 0xf46010u                          /* function tables: a plain button, a list's row */
#define T_ROW 0xf45d00u
typedef struct { float l, t, r, b; } Rect;         /* 1280x720 */
typedef struct { uint64_t self; uint32_t moved, press, release; DWORD at; uint64_t hover; } Seen;
static Seen *seen_of(uint64_t self, int *fresh) {
    static Seen t[256]; const DWORD now = ticks(); Seen *old = &t[0];
    for (int i = 0; i < 256; i++) {
        if (t[i].self == self) { *fresh = now - t[i].at > 250; t[i].at = now; return &t[i]; }
        if (!t[i].self || (old->self && now - t[i].at > now - old->at)) old = &t[i];
    }
    old->self = self; old->at = now; *fresh = 1;
    return old;
}
static void method(Ctx *c, uint64_t obj, int slot) { ask(c, rd64(rd64(obj) + (uint64_t)slot), obj, 0); }

/* panes: +24 the one above, +32 its children (a ring through +8 of each), +80 size, +88 bit 0 shown, +89 alpha, +91 what its
 * position means, +112 the matrix on the screen (centre 0, up +), +176 the name, +216 (a text) its letters */
static const char *pane_name(uint64_t p) { return (const char *)(uintptr_t)(p + 176); }
static int named(uint64_t p, const char *start) { return !strncmp(pane_name(p), start, strlen(start)); }
static uint64_t child(uint64_t p, uint64_t before) { const uint64_t e = rd64(before ? before + 8 : p + 32); return e && e != p + 32 ? e - 8 : 0; }
static int shown(uint64_t p) { for (int i = 0; p && i < 32; i++, p = rd64(p + 24)) if (!(rd8(p + 88) & 1) || !rd8(p + 89)) return 0; return 1; }
static Rect raw_rect(uint64_t p, float lw, float lh) {
    const float w = fabsf(rdf32(p + 80) * rdf32(p + 112)) * 0.5f, h = fabsf(rdf32(p + 84) * rdf32(p + 132)) * 0.5f;
    const int base = rd8(p + 91), bx = base & 3, by = base >> 2 & 3;
    float x = rdf32(p + 124), y = rdf32(p + 140);
    x += bx == 1 ? w : bx == 2 ? -w : 0; y += by == 1 ? -h : by == 2 ? h : 0;
    const float kx = 1280.0f / lw, ky = 720.0f / lh;
    return (Rect){(x - w + lw * 0.5f) * kx, (lh * 0.5f - y - h) * ky, (x + w + lw * 0.5f) * kx, (lh * 0.5f - y + h) * ky};
}
static Rect pane_rect(uint64_t p, float lw, float lh) {
    /* What a capture pane holds is drawn to a picture of its own first, upside down and around its middle (so are the matrices of
     * it all): the picture then stands where the capture pane is in the one above it (+48 its place there). */
    Rect r = raw_rect(p, lw, lh);
    if (rdf32(p + 132) >= 0) return r;
    uint64_t cap = p; for (int i = 0; i < 24; i++) { const uint64_t up = rd64(cap + 24); if (!up) return r; if (rdf32(up + 132) >= 0) break; cap = up; }
    const uint64_t up = rd64(cap + 24); const float kx = 1280.0f / lw, ky = 720.0f / lh;
    const float cx = (rdf32(up + 124) + rdf32(up + 112) * rdf32(cap + 48)) * kx, cy = -(rdf32(up + 140) + rdf32(up + 132) * rdf32(cap + 52)) * ky;
    const float t = r.t, b = r.b;
    r.l += cx; r.r += cx; r.t = 720 - b + cy; r.b = 720 - t + cy;
    return r;
}
static int in_rect(Rect r, float x, float y) { return x >= r.l && x <= r.r && y >= r.t && y <= r.b; }
static void largest(uint64_t p, int depth, float lw, float lh, Rect *best, float *area) {      /* the largest picture or frame drawn in a pane */
    if (depth > 8 || !(rd8(p + 88) & 1)) return;
    const char *n = pane_name(p);
    if ((((n[0] == 'W' || n[0] == 'P') && n[1] == '_') || !strncmp(n, "WinFrame", 8)) && rd8(p + 89)) { const Rect r = pane_rect(p, lw, lh); const float a = (r.r - r.l) * (r.b - r.t); if (a > *area && r.r - r.l < 1000) { *area = a; *best = r; } }
    int k = 0; for (uint64_t q = child(p, 0); q && k < 100; q = child(p, q), k++) largest(q, depth + 1, lw, lh, best, area);
}
static uint64_t part_of(uint64_t pane) {           /* the part a button's touch pane belongs to */
    uint64_t p = rd64(pane + 24);
    for (int i = 0; p && i < 4; i++, p = rd64(p + 24)) if (named(p, "Pt") || named(p, "L_")) return p;
    return 0;
}
static Rect button_rect(uint64_t b, float lw, float lh) {
    const uint64_t pane = rd64(b + 88), part = part_of(pane);
    Rect r = pane_rect(pane, lw, lh); float a = (r.r - r.l) * (r.b - r.t);
    if (part) { Rect q = r; float qa = a; largest(part, 0, lw, lh, &q, &qa); if (qa > a) { r.l = fminf(r.l, q.l); r.t = fminf(r.t, q.t); r.r = fmaxf(r.r, q.r); r.b = fmaxf(r.b, q.b); } }
    const float gx = 44 - (r.r - r.l), gy = 44 - (r.b - r.t);      /* (a place on the map is a dot) */
    if (gx > 0) { r.l -= gx * 0.5f; r.r += gx * 0.5f; }
    if (gy > 0) { r.t -= gy * 0.5f; r.b += gy * 0.5f; }
    return r;
}

/* A fight's "Pick a target!": the targets are buttons far outside the picture, with the same names as the labels under the
 * enemies. While such buttons are up, the labels on screen are noted; the one nearest to the mouse is its button. */
static struct { uint16_t text[24]; float x, y; int enemy; uint64_t self; DWORD at; } g_label[48];
static DWORD g_far_at;                             /* when buttons outside the picture were last seen */
static int len16(const uint16_t *t) { int n = 0; while (n < 23 && t[n]) n++; return n; }
static int text_of(uint64_t p, int depth, uint16_t out[24]) {      /* the first text in a pane */
    if (depth > 8) return 0;
    if (named(p, "T_")) { const uint64_t q = rd64(p + 216); if (q > 0x10000) { int i = 0; for (; i < 23 && rd16(q + 2ull * (uint64_t)i); i++) out[i] = rd16(q + 2ull * (uint64_t)i); out[i] = 0; if (i) return 1; } }
    int k = 0; for (uint64_t q = child(p, 0); q && k < 100; q = child(p, q), k++) if (text_of(q, depth + 1, out)) return 1;
    return 0;
}
static void labels(uint64_t self, uint64_t p, uint64_t root, int depth, float lw, float lh) {
    if (depth > 12 || (depth && (!(rd8(p + 88) & 1) || !rd8(p + 89)))) return;
    if (named(p, "T_enemyName") || named(p, "T_MiiName")) {
        const int enemy = pane_name(p)[2] == 'e'; const Rect r = pane_rect(enemy ? root : p, lw, lh); const float x = (r.l + r.r) * 0.5f, y = (r.t + r.b) * 0.5f;
        if (x > 0 && x < 1280 && y > 0 && y < 760) {
            int at = 0; const DWORD now = ticks();
            for (int i = 0; i < 48; i++) { if (g_label[i].self == p) { at = i; break; } if (now - g_label[i].at > now - g_label[at].at) at = i; }
            if (text_of(p, 0, g_label[at].text)) { g_label[at].self = p; g_label[at].x = x; g_label[at].y = y; g_label[at].enemy = enemy; g_label[at].at = now; }
        }
    }
    int k = 0; for (uint64_t q = child(p, 0); q && k < 200; q = child(p, q), k++) labels(self, q, root, depth + 1, lw, lh);
}
static int number_of(uint64_t part) { const char *n = pane_name(part); int k = 0, v = 0; while (k < 23 && n[k] && !(n[k] >= '0' && n[k] <= '9')) k++; for (; n[k] >= '0' && n[k] <= '9' && k < 24; k++) v = v * 10 + n[k] - '0'; return v; }
static float far_button(uint64_t b, uint64_t group) {      /* how far the mouse is from the target that is this button; -1 = not near */
    uint16_t t[24]; const uint64_t part = part_of(rd64(b + 88)); const DWORD now = ticks(); float best = -1;
    if (!part) return -1;
    const int text = text_of(part, 0, t), enemy = strstr(pane_name(part), "Enemy") != NULL; int rank = 0;
    if (!text)                                     /* (the enemies' have no text: in the order of their numbers, from the left) */
        for (uint64_t e = rd64(group + 16); e != group + 8; e = rd64(e + 8)) {
            const uint64_t o = e - 8, q = rd64(o + 88) ? part_of(rd64(o + 88)) : 0;
            if (o != b && q && (rd32(o + B_FLAGS) & F_LIVE) == F_LIVE && shown(rd64(o + 88)) && !strncmp(pane_name(q), pane_name(part), 5) && number_of(q) < number_of(part)) rank++;
        }
    for (int i = 0; i < 48; i++) {
        if (!g_label[i].self || now - g_label[i].at > 150 || g_label[i].enemy != enemy) continue;
        if (text) { if (memcmp(t, g_label[i].text, sizeof t[0] * (size_t)(len16(t) + 1))) continue; }
        else { int left = 0; for (int j = 0; j < 48; j++) if (g_label[j].self && now - g_label[j].at <= 150 && g_label[j].enemy == enemy && g_label[j].x < g_label[i].x) left++; if (left != rank) continue; }
        const float dx = fabsf(g_m.x - g_label[i].x), dy = g_m.y - g_label[i].y;
        const int in = enemy ? dx < 170 && dy > -460 && dy < 70 : dx < 90 && dy > -60 && dy < 130;
        if (in && (best < 0 || dx < best)) best = dx;
    }
    return best;
}

/* a list's arrows ("PtArrowBtnDown", "...Up", and their like to the sides) */
static int arrow_at(uint64_t p, int depth, float lw, float lh) {
    if (depth > 8 || !(rd8(p + 88) & 1) || (depth && !rd8(p + 89))) return -1;
    if (named(p, "PtArrowBtn")) {
        const Rect r = pane_rect(p, lw, lh); const float x = (r.l + r.r) * 0.5f, y = (r.t + r.b) * 0.5f; const char *d = pane_name(p) + 10;
        if (fabsf(g_m.x - x) < 42 && fabsf(g_m.y - y) < 30) return *d == 'U' ? 0 : *d == 'D' ? 1 : *d == 'L' ? 2 : *d == 'R' ? 3 : -1;
        return -1;
    }
    int k = 0; for (uint64_t q = child(p, 0); q && k < 100; q = child(p, q), k++) { const int a = arrow_at(q, depth + 1, lw, lh); if (a >= 0) return a; }
    return -1;
}

static void dump(uint64_t self);
static void control(Ctx *c, ImportFn orig, uint64_t self, uint64_t pad) {
    const uint64_t layout = rd64(self + 40), group = rd64(self + 48);
    if (!pad || !(ask(c, rd64(rd64(self) + 32), self, 0) & 1)) { orig(c); return; }      /* (not its turn) */
    const float lw = rdf32(layout + 40), lh = rdf32(layout + 44);
    const DWORD now = ticks();
    if (now - g_far_at < 250) labels(self, rd64(layout + 24), rd64(layout + 24), 0, lw, lh);
    if (rd64(group + 16) == group + 8) { orig(c); return; }      /* (no buttons) */
    int fresh; Seen *s = seen_of(self, &fresh);
    if (fresh) { s->moved = g_m.moved; s->press = g_m.press; s->release = g_m.release; s->hover = 0; }
    const int moved = s->moved != g_m.moved, press = s->press != g_m.press, release = s->release != g_m.release;
    s->moved = g_m.moved; s->press = g_m.press; s->release = g_m.release;
    const uint64_t held = rd64(group + 48);        /* a button that is being dragged */
    uint64_t hit = 0, on = 0; int chosen = 0, rows = 0, above = 0, below = 0; float near_by = 1e9f;
    static float row[32][2];                       /* a list's rows: where; the group leaves the chosen one out of what can be touched */
    uint64_t row_on = 0, row_hit = 0; float onx = 0, ony = 0, hx = 0, hy = 0;
    if (!rd8(group + 68))
        for (uint64_t e = rd64(group + 16); e != group + 8; e = rd64(e + 8)) {
            const uint64_t b = e - 8, pane = rd64(b + 88), kind = rd64(b) - GUEST_BASE;
            if ((rd32(b + B_FLAGS) & F_LIVE) != F_LIVE || !pane || !shown(pane)) continue;
            int off = 0; const int n = (int)rd32(group + 72); const uint64_t list = rd64(group + 80);
            for (int i = 0; i < n && i < 64; i++) if (rd32(rd64(list + 8ull * (uint32_t)i)) == rd32(b + 68)) off = 1;
            if (off && kind != T_ROW) continue;
            const int st = rd8(b + B_STATE); const Rect r = button_rect(b, lw, lh);
            const float x = (r.l + r.r) * 0.5f, y = (r.t + r.b) * 0.5f; float d = -1;
            if (x > 2000 || x < -700 || y < -1400 || y > 2100) { g_far_at = now; if (g_m.in) d = far_button(b, group); }
            else if (x < 0 || x > 1280 || y < 0 || y > 720) continue;
            else if (g_m.in && in_rect(r, g_m.x, g_m.y)) d = fabsf(g_m.x - x) / (r.r - r.l + 1) + fabsf(g_m.y - y) / (r.b - r.t + 1);
            if (st == 1 || st == 3) { on = b; if (kind == T_PLAIN) InterlockedExchange(&g_plain_at, (LONG)now); }
            if (st == 1 || st == 3 || off || kind != T_PLAIN) chosen = 1;      /* (a place on the map, a room of the inn wait for a choice without one marked) */
            if (kind == T_ROW) {
                if (rows < 32) { row[rows][0] = x; row[rows][1] = y; rows++; }
                if (off || ((st == 1 || st == 3) && !row_on)) { row_on = b; onx = x; ony = y; }
                if (d >= 0 && (!row_hit || d < near_by)) { row_hit = b; hx = x; hy = y; near_by = d; }
            } else if (d >= 0 && d < near_by) { near_by = d; hit = b; row_hit = 0; InterlockedExchange(kind == T_PLAIN ? &g_plain_at : &g_place_at, (LONG)now); }
            if (debug() && press) {
                uint16_t t[24] = {0}; char a[24]; const uint64_t part = part_of(pane); if (part) text_of(part, 0, t); for (int i = 0; i < 24; i++) a[i] = t[i] < 127 ? (char)t[i] : '?';
                printf("touch:   button %llx %.20s > %.20s > %.20s, text '%s', area %.0f,%.0f..%.0f,%.0f, distance %.2f%s\n", (unsigned long long)b, pane_name(pane), pane_name(rd64(pane + 24)), pane_name(rd64(rd64(pane + 24) + 24)), a, r.l, r.t, r.r, r.b, d, b == row_on ? " CHOSEN" : "");
            }
        }
    if (row_hit) hit = 0;
    if (chosen) InterlockedExchange(&g_menu_at, (LONG)now);
    if (hit || row_hit || held) InterlockedExchange(&g_over_at, (LONG)now);
    /* A list: pointing at a row walks the selection there, a click then is an A on it (when the button is let go: a drag scrolls) */
    static DWORD rows_at, arrow_next, want_till; static uint64_t drag_self, drag_row, want; static float drag_y, drag_x; static int dragged, arrow = -1;
    float pitch = 0; int side = 0;
    for (int i = 1; i < rows; i++) { const float dx = fabsf(row[i][0] - row[0][0]), dy = fabsf(row[i][1] - row[0][1]), g = fmaxf(dx, dy); if (g > 4 && (!pitch || g < pitch)) { pitch = g; side = dx > dy; } }
    if (!pitch) pitch = 64;
    if (rows) {
        rows_at = now;
        if (row_on) for (int i = 0; i < rows; i++) { const float g = side ? row[i][0] - onx : row[i][1] - ony; if (g > 4) below++; else if (g < -4) above++; }
        if (press) { arrow = arrow_at(rd64(layout + 24), 0, lw, lh); if (arrow >= 0) { step(arrow, 1); arrow_next = now + 350; InterlockedExchange(&g_over_at, (LONG)now); } }
        if (!g_m.down) arrow = -1;
        else if (arrow >= 0 && (int)(now - arrow_next) > 0) { step(arrow, 1); arrow_next = now + 90; }
        if (press && row_hit && arrow < 0) { drag_self = self; drag_row = row_hit; drag_x = g_m.x; drag_y = g_m.y; dragged = 0; }
        int go = moved && row_hit && row_hit != s->hover && !g_m.down;
        if (drag_self == self) {
            const float d = side ? g_m.x - drag_x : g_m.y - drag_y; const int n = (int)(fabsf(d) / pitch + 0.35f);
            if (n) {                               /* (the list moves with the mouse once its selection is at the edge) */
                step((side ? 2 : 0) + (d < 0), n + (dragged ? 0 : d < 0 ? below : above)); dragged = 1;
                const float by = d < 0 ? -pitch * (float)n : pitch * (float)n; if (side) drag_x += by; else drag_y += by;
            }
            if (release || !g_m.down) { drag_self = 0; if (!dragged && row_hit && row_hit == drag_row) { want = row_hit; want_till = now + 900; go = row_hit != row_on; } }
        }
        if (go && row_on && row_hit != row_on && !steps_left()) { const float d = side ? hx - onx : hy - ony; step((side ? 2 : 0) + (d > 0), (int)(fabsf(d) / pitch + 0.5f)); }
        if (want && (int)(now - want_till) > 0) want = 0;
        if (want && want == row_on && !steps_left()) { want = 0; step(4, 1); }
        if (moved || press) s->hover = row_hit ? row_hit : hit;
    }
    if (on || rows) if (rows || now - rows_at > 150) { int display_mouse_wheel(void), nnhid_test_wheel(void); const int w = display_mouse_wheel() + nnhid_test_wheel(); if (w) step((side ? 2 : 0) + (w < 0), abs(w)); }
    if (debug() && press) {
        printf("touch: PRESS at %.0f,%.0f, control %llx, button %llx %.20s, a choice %d, rows %d, arrow %d\n", g_m.x, g_m.y, (unsigned long long)self, (unsigned long long)(hit ? hit : row_hit), hit && part_of(rd64(hit + 88)) ? pane_name(part_of(rd64(hit + 88))) : "", chosen, rows, arrow);
        dump(self);
        for (int i = 0; i < 48; i++) if (g_label[i].self && now - g_label[i].at < 300) { char a[24]; for (int j = 0; j < 24; j++) a[j] = g_label[i].text[j] < 127 ? (char)g_label[i].text[j] : '?'; printf("touch:   label '%s' at %.0f,%.0f\n", a, g_label[i].x, g_label[i].y); }
    }
    const int point = hit && ((moved && hit != s->hover) || press);
    if (!rows && (moved || press)) s->hover = hit;
    if (!point && !held) { orig(c); return; }
    /* the finger for this one call, on the spot that takes it */
    uint8_t keep[16]; uint64_t was;
    memcpy(keep, (void *)(uintptr_t)(pad + 8), 16); memcpy(&was, (void *)(uintptr_t)(pad + 280), 8);
    const uint32_t flags = hit ? rd32(hit + B_FLAGS) : 0;
    const int st = hit ? rd8(hit + B_STATE) : 0;
    float px = g_m.x * lw / 1280.0f, py = g_m.y * lh / 720.0f;
    if (point) {
        float pos[2] = {px - lw * 0.5f, lh * 0.5f - py};
        if (!(ask(c, rd64(rd64(hit) + 256), hit, (uint64_t)(uintptr_t)pos) & 1)) { const Rect r = raw_rect(rd64(hit + 88), lw, lh); px = (r.l + r.r) * 0.5f * lw / 1280.0f; py = (r.t + r.b) * 0.5f * lh / 720.0f; }
    }
    if (point && !press) wr32(hit + B_FLAGS, flags & ~(F_DRAG | F_DOWN_AT_ONCE));      /* pointing only selects */
    wr32(pad + 8, (rd32(pad + 8) & ~0x8000u) | (point ? 0x8000u : 0));
    wr32(pad + 12, (rd32(pad + 12) & ~0x8000u) | (held && (release || !g_m.down) ? 0x8000u : 0));
    wr32(pad + 20, rd32(pad + 20) | 1);
    wrf32(pad + 280, px); wrf32(pad + 284, py);
    orig(c);
    memcpy((void *)(uintptr_t)(pad + 8), keep, 16); memcpy((void *)(uintptr_t)(pad + 280), &was, 8);
    if (point && !press) wr32(hit + B_FLAGS, (rd32(hit + B_FLAGS) & ~(F_DRAG | F_DOWN_AT_ONCE)) | (flags & (F_DRAG | F_DOWN_AT_ONCE)));
    if (press && hit && !(flags & (F_DOWN_AT_ONCE | F_DRAG)) && st < 4) method(c, hit, 56);      /* a click presses it, as A does */
    if (!rd64(group + 48)) wr64(group + 40, 0);    /* the finger is gone, the selection stays (else the group takes it back) */
}
static void dump_pane(uint64_t p, int depth, float lw, float lh) {      /* TOMO_MOUSE_DEBUG=2, at a press: a layout's visible panes */
    if (depth > 12 || (depth && !(rd8(p + 88) & 1))) return;
    char nm[25] = ""; for (int i = 0; i < 24; i++) { char ch = (char)rd8(p + 0xb0 + (uint64_t)i); nm[i] = ch >= 32 && ch < 127 ? ch : 0; if (!nm[i]) break; }
    printf("pane: %*s%s alpha %d at %.0f,%.0f size %.0fx%.0f\n", depth * 2, "", nm, rd8(p + 89), (rdf32(p + 124) + lw * 0.5f) * 1280 / lw, (lh * 0.5f - rdf32(p + 140)) * 720 / lh, rdf32(p + 80) * rdf32(p + 112) * 1280 / lw, rdf32(p + 84) * rdf32(p + 132) * 720 / lh);
    if (!strncmp(nm, "Txt", 3)) { const uint64_t q = rd64(p + 216); if (q >> 32) { printf("pane: text of %s:", nm); if (getenv("TOMO_TEXT_DUMP")) { for (int o = 216; o < 400; o += 4) { const uint32_t u = rd32(p + (uint64_t)o); const float f = rdf32(p + (uint64_t)o); if (fabsf(f) > 0.01f && fabsf(f) < 5000) printf(" +%d=%.2f", o, f); else if (u && u < 0x10000) printf(" +%d=%x", o, u); } printf(" base %x ", rd8(p + 91)); } for (int i = 0; i < 60; i++) { const uint16_t u = *(uint16_t *)(uintptr_t)(q + 2u * (unsigned)i); if (!u) break; if (u > 31 && u < 127) printf("%c", u); else printf("<%x>", u); } printf("\n"); } }
    for (uint64_t e = rd64(p + 32), n = 0; e && e != p + 32 && n < 200; e = rd64(e), n++) dump_pane(e - 8, depth + 1, lw, lh);
}
static void dump(uint64_t self) {
    static uint32_t done; static int n;
    if (done != g_m.press) { done = g_m.press; n = 0; }
    const char *e = getenv("TOMO_MOUSE_DEBUG");
    if (!e || atoi(e) < 2 || n++ > 40) return;
    const uint64_t layout = rd64(self + 40);
    printf("pane: == control %llx layout %llx\n", (unsigned long long)self, (unsigned long long)layout);
    dump_pane(rd64(layout + 24), 0, rdf32(layout + 40), rdf32(layout + 44));
}
static void control_a(Ctx *c, void *user) { (void)user; control(c, g_ctl_a, c->x[0], rd64(c->x[0] + 88)); }
static void control_b(Ctx *c, void *user) { (void)user; control(c, g_ctl_b, c->x[0], ask(c, rd64(rd64(c->x[0]) + 56), c->x[0], 0)); }

/* The scenes' own touches (who gets a dish, a swipe along the table, ...) ask the same record through three functions: finger down, x, y */
static ImportFn g_m_down, g_m_x, g_m_y, g_m_meal;
static void m_ret(Ctx *c, float f) { memset(&c->v[0], 0, sizeof c->v[0]); memcpy(&c->v[0], &f, 4); }
static void m_who(uint64_t from) {      /* debug: which scenes ask */
    static uint64_t seen[32]; static int n; if (!debug()) return;
    for (int i = 0; i < n; i++) if (seen[i] == from) return;
    if (n < 32) { seen[n++] = from; printf("touch: a scene asks for the finger at %llx\n", (unsigned long long)(from - GUEST_BASE)); }
}
static void m_down(Ctx *c, void *user) { (void)user; m_who(c->x[30]); g_m_down(c); if (g_m.in && g_m.down) c->x[0] = 1; }
static void m_x(Ctx *c, void *user) { (void)user; g_m_x(c); if (g_m.in) m_ret(c, g_m.x / 4); }
static void m_y(Ctx *c, void *user) { (void)user; g_m_y(c); if (g_m.in) m_ret(c, g_m.y / 3); }
/* Who gets a dish: a touch on a Mii is still understood, but where they sit (+1000 left, bottom, right, top, from the middle, 320x240)
 * was never filled in. Each has a sign on the table in front of them (+168); they sit above it. */
static void m_meal(Ctx *c, void *user) {
    (void)user; const uint64_t self = c->x[0]; const int n = (int)rd32(self + 824), chosen = (int)rd32(self + 832); int at = -1;
    static uint32_t moved;
    for (int i = 0; (c->x[1] & 1) && i < n && i < 10; i++) {
        const uint64_t m = rd64(self + 728 + 8 * (uint64_t)i), sign = m ? rd64(m + 168) : 0, l = sign ? rd64(sign + 40) : 0, layout = l ? rd64(l + 40) : 0, root = layout ? rd64(layout + 24) : 0;
        if (!root) continue;
        const Rect r = raw_rect(root, rdf32(layout + 40), rdf32(layout + 44)); const float x = (r.l + r.r) * 0.5f, y = (r.t + r.b) * 0.5f;
        if (debug() && moved != g_m.moved) printf("touch: meal %d of %d (chosen %d) sign at %.0f,%.0f\n", i, n, chosen, x, y);
        wrf32(m + 1000, (x - 105) / 4 - 160); wrf32(m + 1008, (x + 105) / 4 - 160); wrf32(m + 1004, 120 - (y + 40) / 3); wrf32(m + 1012, 120 - (y - 260) / 3);
        if (g_m.in && fabsf(g_m.x - x) < 105 && g_m.y > y - 260 && g_m.y < y + 40) at = i;
    }
    if (at >= 0) { g_over_at = ticks(); if (moved != g_m.moved && at != chosen) step(at > chosen ? 3 : 2, abs(at - chosen)); }
    /* A dish dragged from the table and let go over a Mii is given to them: the press that took it is still held when this begins */
    static uint32_t held, rel; static float hx, hy; static int on, drop; static DWORD seen; const DWORD now = ticks();
    if (c->x[1] & 1) {
        if (!on || now - seen > 250) { on = 1; drop = 0; held = g_m.down ? g_m.press : 0; rel = g_m.release; hx = g_m.x; hy = g_m.y; }
        seen = now;
        if (held && held != g_m.press) held = 0;
        if (held && rel != g_m.release) { held = 0; drop = at >= 0 && hypotf(g_m.x - hx, g_m.y - hy) > 40 ? 30 : 0; }
        if (drop && at < 0) drop = 0;
        if (drop && at == chosen) { drop = 0; step(4, 1); if (debug()) printf("touch: the dish is let go over meal %d\n", at); }
        else if (drop) drop--;                       /* (the choice is still on its way there) */
    } else on = 0;
    if (c->x[1] & 1) moved = g_m.moved;
    g_m_meal(c);
}

/* The map: 0x71001f5ee0 answers with the place the stick points to (-1 none). +76 the place they stand on, +84 how many, +184 the
 * places (480 bytes, the first field its object: +4400 where it is), +34024 the four roads of each {place, -}, +36072 the Mii, +36136
 * the picture's middle; all in 1920x1080, up +. A click on a place walks there road by road; on the Mii itself it is an A. */
static ImportFn g_m_road;
static void m_road(Ctx *c, void *user) {
    (void)user; const uint64_t s = c->x[0]; static uint32_t press; static int goal = -1, at; static DWORD since;
    g_m_road(c);
    const int now = (int)rd32(s + 76), n = (int)rd32(s + 84); const DWORD t = ticks();
    if (n < 1 || n > 64 || now < 0 || now >= n) return;
    if (t - (DWORD)g_plain_at < 100) { press = g_m.press; goal = -1; return; }      /* (the "Menu" below, or that menu is open) */
    const float cx = rdf32(s + 36136), cy = rdf32(s + 36140), hx = 640 + (rdf32(s + 36072) - cx) / 1.5f, hy = 360 - (rdf32(s + 36076) - cy) / 1.5f;
    int way[64], list[64], k = 0, m = 0; for (int i = 0; i < 64; i++) way[i] = -1;      /* the first step to each place that can be reached */
    way[now] = now; list[m++] = now;
    while (k < m) { const int p = list[k++]; for (int r = 0; r < 4; r++) { const int q = (int)rd32(s + 34024 + (uint64_t)p * 32 + (uint64_t)r * 8); if (q >= 0 && q < n && way[q] < 0) { way[q] = p == now ? q : way[p]; list[m++] = q; } } }
    float best = 80, turn = 0.75f; int near_to = -1, toward = -1;
    for (int i = 1; i < m; i++) {
        const uint64_t o = rd64(s + 184 + 480 * (uint64_t)list[i]); if (!o) continue;
        const float x = 640 + (rdf32(o + 4400) - cx) / 1.5f, y = 360 - (rdf32(o + 4404) - cy) / 1.5f, d = hypotf(g_m.x - x, g_m.y - y);
        if (d < best) { best = d; near_to = list[i]; }
        const float ax = x - hx, ay = y - hy, bx = g_m.x - hx, by = g_m.y - hy, f = (ax * bx + ay * by) / (hypotf(ax, ay) * hypotf(bx, by) + 1e-3f);
        if (way[list[i]] == list[i] && f > turn) { turn = f; toward = list[i]; }      /* (a road that leads out of the picture) */
    }
    const int own = best > 45 && fabsf(g_m.x - hx) < 60 && g_m.y > hy - 130 && g_m.y < hy + 40;      /* (a place behind them comes first) */
    if (g_m.in) InterlockedExchange(&g_over_at, (LONG)t);
    static uint32_t fresh;
    if (press != g_m.press && fresh != g_m.press) fresh = g_m.press;      /* (the menus see a click first: it may be theirs) */
    else if (press != g_m.press) {
        press = g_m.press; goal = -1;
        if (g_m.in && own && t - g_m.press_at < 300 && t - (DWORD)g_place_at > 100) step(4, 1);
        else if (g_m.in && !own && t - g_m.press_at < 300) {
            goal = near_to >= 0 ? near_to : toward;
            at = now; since = t;
            if (debug()) printf("touch: the map: from place %d to %d\n", now, goal);
        }
    }
    if ((int)c->x[0] != -1 || goal == now) { goal = -1; return; }
    if (at != now) { at = now; since = t; }
    if (goal >= 0 && t - since > 700) goal = -1;      /* (that road is not open) */
    if (goal >= 0 && way[goal] >= 0) c->x[0] = (uint64_t)(uint32_t)way[goal];
}

/* nvn_vk / nnhid: once a frame of the game, before its menus run: the pad's own read */
/* ---- Super Mario 3D World. Its menus (pause, options, title, game over, level choice, online) are groups of buttons that take a touch
 * themselves; pointing at one is added here, with the game's own step from button to button (so with its sound and its animation).
 * A group: +8 how many, +16 the buttons, +280 / +288 the links of each {button, up, down, left, right}, +552 the chosen one, +560 one is
 * being touched. A button: +8 its layout; slot 160 of its table = cannot be chosen now. */
#define W_GROUP 0x15ff00u
#define W_MOVE 0x161b40u                           /* (group, 0 up 1 down 2 left 3 right) */
static ImportFn g_w_group, g_w_layout;
static uint64_t find_pane(uint64_t p, const char *name, int depth) {
    if (!p || depth > 14) return 0;
    if (!strcmp(pane_name(p), name)) return p;
    int i = 0; for (uint64_t q = child(p, 0); q && i < 200; q = child(p, q), i++) { const uint64_t f = find_pane(q, name, depth + 1); if (f) return f; }
    return 0;
}
/* A button's layout: its slot 1 gives the keeper, +16 of that the layout. Its touch pane is "Hit"; some rows (options) have none: then what is drawn of them */
static int w_over(Ctx *c, uint64_t b) {
    const uint64_t keep = ask(c, rd64(rd64(b + 8) + 8), b + 8, 0), lay = keep ? rd64(keep + 16) : 0, root = lay ? rd64(lay + 24) : 0;
    if (!root) return 0;
    const float lw = 1280, lh = 720; const uint64_t hit = find_pane(root, "Hit", 0);
    if (hit) return shown(hit) && in_rect(pane_rect(hit, lw, lh), g_m.x, g_m.y);
    Rect r = {0, 0, 0, 0}; float area = 0; largest(root, 0, lw, lh, &r, &area);
    if (area <= 0) { const uint64_t cur = find_pane(root, "CursorPosition", 0); if (cur) { r = pane_rect(cur, lw, lh); area = 1; } }
    return area > 0 && in_rect(r, g_m.x, g_m.y);
}
static void w_group(Ctx *c, void *user) {
    (void)user;
    const uint64_t g = c->x[0]; const int n = (int)rd32(g + 8); uint64_t over = 0; const DWORD now = ticks(); int fresh; Seen *s = seen_of(g, &fresh);
    if (fresh) { s->moved = g_m.moved; s->hover = 0; }
    InterlockedExchange(&g_menu_at, (LONG)now);
    if (g_m.in && n > 0 && n < 64) {
        for (int i = 0; i < n && !over; i++) {
            const uint64_t b = rd64(rd64(g + 16) + 8ull * (uint32_t)i);
            if (b && !(ask(c, rd64(rd64(b) + 160), b, 0) & 1) && w_over(c, b)) over = b;
        }
    }
    if (over) InterlockedExchange(&g_over_at, (LONG)now);
    const uint64_t cur = rd64(g + 552);
    if (over && s->moved != g_m.moved && over != s->hover && cur && over != cur && !rd8(g + 560)) {
        uint64_t link = 0; const int m = (int)rd32(g + 280);
        for (int i = 0; i < m && i < 64; i++) { const uint64_t l = rd64(rd64(g + 288) + 8ull * (uint32_t)i); if (l && rd64(l) == cur) { link = l; break; } }
        if (link) { const uint64_t up = rd64(link + 8); wr64(link + 8, over); ask(c, GUEST_BASE + W_MOVE, g, 0); wr64(link + 8, up); }
        if (debug()) printf("touch: group %llx, %d buttons, pointed at %llx, chosen was %llx, now %llx\n", (unsigned long long)g, n, (unsigned long long)over, (unsigned long long)cur, (unsigned long long)rd64(g + 552));
    }
    s->moved = g_m.moved; s->hover = over;
    g_w_group(c);
}
/* The button signs in a text (the console's own letters): which button, as a bit: A B X Y L R ZL ZR + - up down left right; -1 = no sign */
static int sign_bit(uint16_t u) {
    const int k = u >= 0xe0e0 && u <= 0xe0f0 ? u - 0xe0e0 : u >= 0xe0a0 && u <= 0xe0a7 ? u - 0xe0a0 : -1;
    static const signed char bit[17] = {0, 1, 2, 3, 4, 5, 6, 7, -1, -1, -1, 10, 11, 12, 13, 8, 9};
    return k < 0 ? -1 : bit[k];
}
static float letter_width(uint16_t u) {            /* about, in the size of the letters */
    if (u >= 0xe000 && u < 0xf900) return 1.15f;
    if (u >= 0x1100) return 1.0f;
    if (u > 127) return 0.58f;
    return u == ' ' ? 0.28f : strchr("ijlI.,:;'!|()", (int)u) ? 0.3f : strchr("mwMW", (int)u) ? 0.85f : u >= 'A' && u <= 'Z' ? 0.66f : 0.55f;
}
/* A text with button signs ("(B) Back   (A) OK"): the buttons of the piece under the mouse, 0 = none there */
static int hint_at(uint64_t p, float lw, float lh) {
    const uint64_t q = rd64(p + 216); if (!(q >> 32)) return 0;
    const uint16_t *t = (const uint16_t *)(uintptr_t)q; int n = 0, any = 0;
    while (n < 120 && t[n]) { if (t[n] == '\n' || t[n] == 14) return 0; if (sign_bit(t[n]) >= 0) any = 1; n++; }
    if (!any || n >= 120) return 0;
    const Rect r = pane_rect(p, lw, lh); if (g_m.y < r.t - 8 || g_m.y > r.b + 8) return 0;
    const float size = rdf32(p + 248) * fabsf(rdf32(p + 112)) * 1280.0f / lw, gap = rdf32(p + 288); float w = 0;
    for (int i = 0; i < n; i++) w += letter_width(t[i]) * size + gap;
    const int side = rd8(p + 91) & 3; float x = side == 1 ? r.l : side == 2 ? r.r - w : (r.l + r.r - w) * 0.5f;
    if (g_m.x < x - 14 || g_m.x > x + w + 14) return 0;
    /* pieces: signs (with + or spaces between) and the words up to the next sign */
    int bits = 0, words = 0;
    for (int i = 0; i < n; i++) {
        const int k = sign_bit(t[i]);
        if (k >= 0) { if (words) { bits = 0; words = 0; } bits |= 1 << k; }
        else if (t[i] != ' ' && t[i] != '+' && t[i] != '/' && t[i] != 0x3000) words = 1;
        x += letter_width(t[i]) * size + gap;
        if (g_m.x <= x + (i == n - 1 ? 14 : 0)) {      /* (on the sign itself: what follows may belong to it) */
            if (!words) for (int j = i + 1; j < n; j++) { const int m = sign_bit(t[j]); if (m >= 0) bits |= 1 << m; else if (t[j] != ' ' && t[j] != '+' && t[j] != '/') break; }
            return bits;
        }
    }
    return 0;
}
static int keys_at(uint64_t p, int depth, float lw, float lh, int *title) {      /* the buttons for what is under the mouse in a layout */
    if (depth > 14 || !(rd8(p + 88) & 1) || !rd8(p + 89)) return 0;
    const char *nm = pane_name(p); int k = 0;
    if (nm[0] == 'T' && nm[1] == 'x' && nm[2] == 't') { if ((k = hint_at(p, lw, lh))) return k; }
    else if (!strncmp(nm, "PicArrow", 8) && (nm[8] == 'L' || nm[8] == 'R') && !nm[9]) { Rect r = pane_rect(p, lw, lh); r.l -= 22; r.r += 22; r.t -= 22; r.b += 22; if (in_rect(r, g_m.x, g_m.y)) return nm[8] == 'L' ? 1 << 12 : 1 << 13; }
    else if (!strcmp(nm, "3DWorldInfo") && rd8(p + 89) > 200) *title = 1;
    else if (!strcmp(nm, "SingleModeInfo") && rd8(p + 89) > 200) *title = 2;
    int i = 0; for (uint64_t q = child(p, 0); q && i < 200; q = child(p, q), i++) if ((k = keys_at(q, depth + 1, lw, lh, title))) return k;
    return 0;
}
static void w_layout(Ctx *c, void *user) {         /* every layout that is drawn */
    (void)user;
    static int dumps = -1; if (dumps < 0) { const char *d = getenv("TOMO_MOUSE_DEBUG"); dumps = d && atoi(d) >= 2; }
    const uint64_t layout = c->x[0], root = rd64(layout + 24);
    if (root && g_m.in) {
        static uint32_t done = 0, dumped; static int n; int title = 0; const float lw = rdf32(layout + 40), lh = rdf32(layout + 44);
        int k = lw > 1 && lh > 1 ? keys_at(root, 0, lw, lh, &title) : 0;
        if (!k && title) k = title == 1 ? (g_m.x > 930 ? 1 << 13 : 1) : g_m.x < 350 ? 1 << 12 : 1;      /* the first page: the picture is "OK", the edge of the other one goes there */
        if (k) {
            InterlockedExchange(&g_over_at, (LONG)ticks());
            if (done != g_m.press) { if (ticks() - g_m.press_at < 200) { press_keys(k); if (debug()) printf("touch: a hint at %.0f,%.0f: buttons %x\n", g_m.x, g_m.y, k); } done = g_m.press; }
        }
        if (dumps && g_m.press) { if (dumped != g_m.press) { dumped = g_m.press; n = 0; } if (n++ < 60) { printf("pane: == layout %llx\n", (unsigned long long)layout); dump_pane(root, 0, lw, lh); } }
    }
    g_w_layout(c);
}

/* ---- Super Mario RPG (Unity). Its menus listen to the pad alone; all of them show the choice with one kind of finger
 * (UI_Component.FingerCursor: +32 its object, +56 how far its way is done, 1 = there). */
#define P_ACTIVE 0x179b6f0u                        /* GameObject.activeInHierarchy */
#define P_TRANSFORM 0x179b4c0u                     /* GameObject.transform */
#define P_POSITION 0x17a78c0u                      /* Transform.position (out) */
#define P_PARENT 0x17a7620u
#define P_SCALE 0x17a8770u                         /* Transform.localScale (out) */
#define P_INVERSE 0x17aa340u                       /* Transform.InverseTransformPoint (in, out) */
static ImportFn g_p_finger, g_p_updown, g_p_leftright;
static uint64_t ask3(Ctx *c, uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2) { Ctx save = *c; c->x[0] = a0; c->x[1] = a1; c->x[2] = a2; c->x[3] = 0; call_guest(c, fn); const uint64_t r = c->x[0]; *c = save; return r; }
/* Where an object stands on the screen (1280x720): in the units of its canvas (1920x1080 from the middle), which is the one above it that is scaled down to the size of the world */
static int p_place(Ctx *c, uint64_t tr, float xy[2]) {
    float w[4] = {0}, l[4] = {0}, k[4] = {0}, t[4] = {0};
    ask(c, GUEST_BASE + P_POSITION, tr, (uint64_t)(uintptr_t)w);
    for (int i = 0; tr && i < 24; i++) {
        ask(c, GUEST_BASE + P_SCALE, tr, (uint64_t)(uintptr_t)k);
        if (fabsf(k[0]) > 0.0002f && fabsf(k[0]) < 0.1f) {
            ask3(c, GUEST_BASE + P_INVERSE, tr, (uint64_t)(uintptr_t)w, (uint64_t)(uintptr_t)l);
            xy[0] = 640 + l[0] / 1.5f; xy[1] = 360 - l[1] / 1.5f;
            return 1;
        }
        const uint64_t up = ask(c, GUEST_BASE + P_PARENT, tr, 0);
        if (!up) ask(c, GUEST_BASE + P_POSITION, tr, (uint64_t)(uintptr_t)t);
        tr = up;
    }
    if (t[0] < 100 || t[1] < 100) return 0;        /* a canvas laid over the picture: in its pixels, from the bottom left, itself in the middle */
    xy[0] = w[0] * 640 / t[0]; xy[1] = 720 - w[1] * 360 / t[1];
    return 1;
}
static uint32_t g_p_click; static DWORD g_p_click_till, g_hint_at;      /* a click that waits for the finger to arrive; the last click on a button's sign */
static struct { uint64_t self; float x, y; DWORD at, still; } g_fin;      /* the finger that is shown */
/* A list as it is called from one place: where the finger was for which choice, and so how far apart they are */
typedef struct { uint64_t from; int side, at, n, tried; float pitch, x, y; DWORD seen, since; uint32_t moved; } List;
static List g_list[48];
static List *volatile g_list_now;
static DWORD g_updown_at, g_value_at;              /* the last call for rows; and for the value of a row (left and right within rows: a setting) */
static List *list_of(uint64_t from, int side) {
    List *old = &g_list[0];
    for (int i = 0; i < 48; i++) { if (g_list[i].from == from && g_list[i].side == side) return &g_list[i]; if (!g_list[i].from) { old = &g_list[i]; break; } if (g_list[i].seen < old->seen) old = &g_list[i]; }
    memset(old, 0, sizeof *old); old->from = from; old->side = side; old->at = -1;
    return old;
}
#define P_TOPMENU 0x215e9c8u
static float list_width(const List *l) { return l->from == GUEST_BASE + P_TOPMENU ? 215.0f : l->from >= GUEST_BASE + 0x1ec8000u && l->from < GUEST_BASE + 0x1ed6000u ? 300.0f : 600.0f; }      /* (the lists in a battle) */
/* Is the mouse at the choice the finger points at? */
static int p_over(void) {
    const DWORD now = ticks(); const List *l = g_list_now; if (!g_m.in || now - g_fin.at > 100) return 0;
    const int listed = l && now - l->seen < 100;
    if (now - g_value_at < 100) return 0;          /* (a click on a setting is the list's own affair) */
    const float dx = g_m.x - g_fin.x, dy = g_m.y - g_fin.y, pitch = listed && l->pitch > 0 ? l->pitch : 0;
    if (listed && l->side) return dx > -35 && dx < (pitch ? pitch - 35 : 215) && fabsf(dy) < 34;
    return dx > -50 && dx < (listed ? list_width(l) : 420) && fabsf(dy) < (pitch ? pitch * 0.5f + 2 : 26);
}
static void p_finger(Ctx *c, void *user) {         /* FingerCursor.Update, once a frame and finger */
    (void)user;
    const uint64_t self = c->x[0];
    g_p_finger(c);
    const uint64_t go = rd64(self + 32); float xy[2];
    if (!go || !(ask(c, GUEST_BASE + P_ACTIVE, go, 0) & 1)) return;
    const uint64_t tr = ask(c, GUEST_BASE + P_TRANSFORM, go, 0);
    if (!tr || !p_place(c, tr, xy)) return;
    const DWORD now = ticks(); const int there = rdf32(self + 56) == 1.0f;
    if (!there || self != g_fin.self || fabsf(xy[0] - g_fin.x) > 1 || fabsf(xy[1] - g_fin.y) > 1) {
        g_fin.still = now;
        if (debug() && there) printf("touch: finger %llx at %.0f,%.0f\n", (unsigned long long)self, xy[0], xy[1]);
    }
    g_fin.self = self; g_fin.x = xy[0]; g_fin.y = xy[1]; g_fin.at = now;
    InterlockedExchange(&g_menu_at, (LONG)now);
    { int display_mouse_wheel(void), nnhid_test_wheel(void); const int w = display_mouse_wheel() + nnhid_test_wheel(); if (w && g_list_now && !g_list_now->side && now - g_list_now->seen < 100) step(w < 0, abs(w)); }      /* the wheel: row by row */
    /* a click: the button A, once the finger is at what is under the mouse */
    static uint32_t click;
    if (click != g_m.press) { click = g_m.press; g_p_click = click; g_p_click_till = now + 700; }
    if (g_p_click && ((int)(now - g_p_click_till) > 0 || now - g_hint_at < 150)) g_p_click = 0;
    const List *l = g_list_now; const int waits = l && l->n > 1 && now - l->seen < 100 && l->moved != g_m.moved;
    if (g_p_click && there && now - g_fin.still > 30 && !waits && p_over()) { g_p_click = 0; press_keys(1); if (debug()) printf("touch: click at %.0f,%.0f, finger %.0f,%.0f\n", g_m.x, g_m.y, g_fin.x, g_fin.y); }
}
/* A button's sign on the screen (keyunity.c, from the text's own update): a click on it or on the words beside it presses it. which: A B X Y L R ZL ZR */
void mousetouch_badge(Ctx *c, uint64_t text, int which) {
    float xy[2]; if (!g_p_finger || !g_m.in || which < 0 || which > 7) return;
    const uint64_t tr = ask(c, GUEST_BASE + 0x1799d40, text, 0); if (!tr || !p_place(c, tr, xy)) return;      /* (Component.transform) */
    const float dx = g_m.x - xy[0], dy = g_m.y - xy[1]; const int tab = which >= 4;
    static uint32_t done; static float told[8][2];
    if (debug() && (fabsf(told[which][0] - xy[0]) > 3 || fabsf(told[which][1] - xy[1]) > 3)) { told[which][0] = xy[0]; told[which][1] = xy[1]; printf("touch: sign %d at %.0f,%.0f\n", which, xy[0], xy[1]); }
    if (fabsf(dy) > 24 || dx < -26 || dx > (tab ? 26 : 130)) return;
    InterlockedExchange(&g_over_at, (LONG)ticks());
    if (done != g_m.press) { done = g_m.press; if (ticks() - g_m.press_at < 200) { g_hint_at = ticks(); press_keys(1 << which); if (debug()) printf("touch: the sign of button %d clicked\n", which); } }
}
static void p_list(Ctx *c, ImportFn orig, int side) {      /* Menu.MenuListUpDown / MenuListLeftRight (direction 1 up 2 down 3 left 4 right, chosen, how many, ...): the one chosen then. Asked every frame */
    const int dir = (int)c->x[0], at = (int)c->x[1], n = (int)c->x[2]; const DWORD now = ticks(); List *l = list_of(c->x[30], side);
    if (!side) g_updown_at = now;
    else if (now - g_updown_at < 60) {             /* the value of the row: only a click changes it, on its arrows or (the next one) on itself */
        g_value_at = now;
        const float dx = g_m.x - g_fin.x, dy = g_m.y - g_fin.y;
        if (!dir && g_p_click && now - g_fin.at < 100 && now - g_fin.still > 30 && fabsf(dy) < 34) {
            const int by = dx > -60 && dx < -5 ? 3 : dx >= -5 && dx < 360 ? 4 : 0;
            if (by) { g_p_click = 0; c->x[0] = (uint64_t)by; if (by == 4 && dx < 290 && at == n - 1) { c->x[0] = 3; c->x[1] = 1; }      /* (on the value itself: round to the first again) */
                if (debug()) printf("touch: value %s by a click at %.0f,%.0f\n", by == 3 ? "left" : "right", g_m.x, g_m.y); }
        }
        orig(c);
        return;
    }
    if (now - l->seen > 200) { l->at = -1; l->moved = g_m.moved; l->tried = 0; }
    l->seen = now; l->n = n; g_list_now = l;
    if (l->at != at) { l->at = at; l->since = now; }
    const int still = now - g_fin.at < 100 && now - g_fin.still > 30 && now - l->since > 50;
    if (still) {                                   /* (the finger stands at the choice) */
        static List *before; static int b_at; static float bx, by;
        if (before == l && b_at != at) { const float p = (side ? g_fin.x - bx : g_fin.y - by) / (float)(at - b_at); if (p > 12 && p < 400) l->pitch = p; }
        before = l; b_at = at; bx = g_fin.x; by = g_fin.y;
    }
    if (!dir && still && n > 1 && g_m.in && l->moved != g_m.moved && !g_m.down) {
        const float dx = g_m.x - g_fin.x, dy = g_m.y - g_fin.y; int by = 0;
        const int close_by = side ? fabsf(dy) < 40 : dx > (now - g_value_at < 100 ? -500 : -50) && dx < list_width(l);      /* (a setting's name stands to the left) */
        if (close_by && side) by = l->pitch > 0 ? (int)floorf((dx + 35) / l->pitch) : dx < -35 ? -1 : dx > 215 ? 1 : 0;
        else if (close_by) by = l->pitch > 0 ? (int)floorf(dy / l->pitch + 0.5f) : dy < -20 ? -1 : dy > 20 ? 1 : 0;
        const int to = at + by;
        if (!by || to < 0 || to >= n || l->tried > 12) { l->moved = g_m.moved; l->tried = 0; }
        else {
            l->tried++; c->x[0] = (uint64_t)((side ? 3 : 1) + (by > 0)); c->x[1] = (uint64_t)(uint32_t)(to - (by > 0 ? 1 : -1));
            if (debug()) printf("touch: list %llx: the mouse at %.0f,%.0f, finger %.0f,%.0f, %d -> %d of %d (pitch %.0f)\n", (unsigned long long)(l->from - GUEST_BASE), g_m.x, g_m.y, g_fin.x, g_fin.y, at, to, n, l->pitch);
            orig(c);
            return;
        }
    }
    orig(c);
}
static void p_updown(Ctx *c, void *user) { (void)user; p_list(c, g_p_updown, 0); }
static void p_leftright(Ctx *c, void *user) { (void)user; p_list(c, g_p_leftright, 1); }

/* The hints at the bottom right while walking about (Items, Special, Menu): their words are the texts "guide_Text" in "hud_guide001" to "003"; called for every text, every frame */
void mousetouch_text(Ctx *c, uint64_t text) {
    static uint32_t done; float xy[2];
    if (!g_p_finger || !g_m.in || g_m.y < 592 || g_m.y > 626 || g_m.x < 800) return;
    if (ticks() - (DWORD)g_menu_at < 150) { done = g_m.press; return; }
    const uint64_t tr = ask(c, GUEST_BASE + 0x1799d40, text, 0); if (!tr || !p_place(c, tr, xy) || fabsf(xy[1] - 589) > 8 || g_m.x < xy[0] - 64 || g_m.x > xy[0] + 50) return;
    const uint64_t up = ask(c, GUEST_BASE + P_PARENT, tr, 0), name = up ? ask(c, GUEST_BASE + 0x179fc20, up, 0) : 0; static const char want[] = "hud_guide00";      /* (Object.name) */
    if (!name || rd32(name + 16) != 12) return;      /* (the text's point lies 20 above its letters) */
    for (int i = 0; i < 11; i++) if (rd16(name + 20 + 2 * (uint64_t)i) != (uint8_t)want[i]) return;
    const int which = (int)rd16(name + 42) - '1'; if (which < 0 || which > 2) return;
    InterlockedExchange(&g_over_at, (LONG)ticks());
    if (done != g_m.press) { done = g_m.press; if (ticks() - g_m.press_at < 200) { press_keys(which == 0 ? 4 : which == 1 ? 8 : 256); if (debug()) printf("touch: hint %d clicked\n", which); } }
}

/* A battle's targets: BattleUI +24 is the list of those pointed at (TARGET: +16 the character); GetTargetUIPos(character) tells where one stands. The
 * lists of those who can be chosen: BattleJoinCharacterList.get_can_targetting_chara (foes, friends). Up = the one before, down = the next */
static ImportFn g_p_target, g_p_join;
static uint64_t g_join[4];
static void p_join(Ctx *c, void *user) {
    (void)user; static int next; const uint64_t self = c->x[0]; int i = 0;
    while (i < 4 && g_join[i] != self) i++;
    if (i == 4) { g_join[next] = self; next = (next + 1) & 3; }
    g_p_join(c);
}
static void p_where(Ctx *c, uint64_t who, float xy[2]) {
    Ctx save = *c; c->x[0] = who; c->x[1] = 0; call_guest(c, GUEST_BASE + 0x1d94cb0);
    memcpy(xy, &c->v[0], 4); memcpy(xy + 1, &c->v[1], 4); *c = save;
    xy[0] /= 1.5f; xy[1] = 720 - xy[1] / 1.5f;
}
static void p_target(Ctx *c, void *user) {         /* BattleUI.Update, every frame of a battle */
    (void)user; const uint64_t self = c->x[0];
    g_p_target(c);
    const uint64_t shown_now = rd64(self + 24); const int count = shown_now ? (int)rd32(shown_now + 24) : 0;
    if (count < 1) return;
    const uint64_t first = rd64(rd64(shown_now + 16) + 32), who = first ? rd64(first + 16) : 0; if (!who) return;
    static uint64_t was; static DWORD seen, since; static uint32_t click, moved; static int tried; const DWORD now = ticks(); const int many = count > 1;
    if (now - seen > 200) { click = g_m.press; moved = g_m.moved; was = 0; tried = 0; }
    if (was != who) { was = who; since = now; }
    seen = now; InterlockedExchange(&g_menu_at, (LONG)now);
    if (!g_m.in) return;
    Ctx save = *c; float xy[2]; p_where(c, who, xy); const float dist = hypotf(g_m.x - xy[0], g_m.y - xy[1]);
    int waits = 0;
    if (!many && moved != g_m.moved && now - since > 60) {
        uint64_t items = 0; int n = 0, at = -1, to = -1; float best = 110;
        for (int j = 0; j < 4 && at < 0; j++) {
            const uint64_t l = g_join[j] ? ask(c, GUEST_BASE + 0x21c6560, g_join[j], 0) : 0; if (!l) continue;
            items = rd64(l + 16); n = (int)rd32(l + 24);
            for (int i = 0; items && i < n && i < 16; i++) if (rd64(items + 32 + 8 * (uint64_t)i) == who) at = i;
        }
        if (at >= 0) for (int i = 0; i < n && i < 16; i++) { float p[2]; p_where(c, rd64(items + 32 + 8 * (uint64_t)i), p); const float d = hypotf(g_m.x - p[0], g_m.y - p[1]); if (d < best) { best = d; to = i; } }
        if (to < 0 || to == at || tried > 12) { moved = g_m.moved; tried = 0; }
        else { waits = 1; tried++; since = now; step(to > at ? 1 : 0, 1); if (debug()) printf("touch: target %d -> %d of %d\n", at, to, n); }
    }
    if (click != g_m.press && !waits) {
        click = g_m.press;
        if (ticks() - g_m.press_at < 700 && (dist < 110 || many)) { press_keys(1); if (debug()) printf("touch: target clicked at %.0f,%.0f (it stands at %.0f,%.0f)\n", g_m.x, g_m.y, xy[0], xy[1]); }
    }
    *c = save;
}

/* The world map: a click on a place walks there (to one beside his own); on the place where Mario stands it goes in.
 * WorldMap: +48 the place, +64 the next one (0: he stands), +72 Mario; a place: +56 its object, four ways of {place, flag} */
static ImportFn g_p_world;
static int p_seen(Ctx *c, uint64_t transform, float xy[2]) {      /* where the camera has it on the screen */
    const uint64_t cam = ask(c, GUEST_BASE + 0x166b0a0, 0, 0); float w[4] = {0}, v[4] = {0};
    if (!cam || !transform) return 0;
    ask(c, GUEST_BASE + P_POSITION, transform, (uint64_t)(uintptr_t)w);
    Ctx save = *c; c->x[0] = cam; c->x[1] = (uint64_t)(uintptr_t)w; c->x[2] = 2; c->x[3] = (uint64_t)(uintptr_t)v; call_guest(c, GUEST_BASE + 0x1669f60); *c = save;
    if (v[2] <= 0) return 0;
    xy[0] = v[0] / 1.5f; xy[1] = 720 - v[1] / 1.5f;
    return 1;
}
static void p_world(Ctx *c, void *user) {          /* WorldMap.WorldInput: every frame he stands at a place */
    (void)user;
    const uint64_t self = c->x[0], here = rd64(self + 48); const DWORD now = ticks();
    static uint32_t click; static float to[2]; static int walks; static DWORD last; float me[2], best = 1e9f;
    static const int way[4] = {128, 148, 88, 108};
    if (now - last > 3000) { walks = 0; click = g_m.press; }
    last = now;
    InterlockedExchange(&g_menu_at, (LONG)now);
    if (here && p_seen(c, ask(c, GUEST_BASE + P_TRANSFORM, rd64(here + 56), 0), me)) {
        if (click != g_m.press) { click = g_m.press; to[0] = g_m.x; to[1] = g_m.y; walks = 1; if (debug()) printf("touch: map: click at %.0f,%.0f, he stands at %.0f,%.0f\n", to[0], to[1], me[0], me[1]); }
        if (walks > 0) {
            const float left = hypotf(to[0] - me[0], to[1] - me[1]); int id = -1, flag = 0;
            if (left < 55) { press_keys(1); walks = 0; }
            else for (int i = 0; i < 4; i++) {
                float xy[2]; const int n = (int)rd32(here + (uint64_t)way[i]);
                const uint64_t sym = n > 0 ? ask(c, GUEST_BASE + 0x20a3a20, self, (uint64_t)(uint32_t)n) : 0;
                if (!sym || !p_seen(c, ask(c, GUEST_BASE + P_TRANSFORM, rd64(sym + 56), 0), xy)) continue;
                const float d = hypotf(to[0] - xy[0], to[1] - xy[1]);
                if (debug()) printf("touch: map: way %d to %d at %.0f,%.0f\n", i, n, xy[0], xy[1]);
                if (d < best && d < left - 8) { best = d; id = n; flag = (int)rd32(here + (uint64_t)way[i] + 4); }
            }
            if (id > 0) { walks--; Ctx save = *c; c->x[0] = self; c->x[1] = (uint64_t)(uint32_t)id; c->x[2] = (uint64_t)(uint32_t)flag; c->x[3] = 0; call_guest(c, GUEST_BASE + 0x20a3910); *c = save; if (rd64(self + 64)) return; walks = 0; }
            else walks = 0;
        }
    }
    g_p_world(c);
}

void mousetouch_frame(void) { if (g_main.text_size != 0x25ce6a0 && g_main.text_size != 0x256d250) mouse_look(); }

void mousetouch_install(void) {
    if (g_main.text_size == 0xcaf9e0) {
        const int a = hook_install(GUEST_BASE + 0x99efc0, control_a, NULL, &g_ctl_a), b = hook_install(GUEST_BASE + 0xca4d70, control_b, NULL, &g_ctl_b) && hook_install(GUEST_BASE + 0x1f5ee0, m_road, NULL, &g_m_road) && hook_install(GUEST_BASE + 0x6c70f0, m_down, NULL, &g_m_down) && hook_install(GUEST_BASE + 0x6c89b0, m_x, NULL, &g_m_x) && hook_install(GUEST_BASE + 0x6c89f0, m_y, NULL, &g_m_y) && hook_install(GUEST_BASE + 0x54e950, m_meal, NULL, &g_m_meal);
        printf("mousetouch: the menus take the mouse as a finger: %s\n", a && b ? "yes" : "NO");
    } else if (g_main.text_size == 0x9c4a90) {
        const int a = hook_install(GUEST_BASE + W_GROUP, w_group, NULL, &g_w_group), b = hook_install(GUEST_BASE + 0x68a780, w_layout, NULL, &g_w_layout);
        printf("mousetouch: the menus take the mouse as a finger: %s\n", a && b ? "yes" : "NO");
    } else if (g_main.text_size == 0x2323df8) {
        printf("mousetouch: the menus take the mouse as a finger: %s\n", hook_install(GUEST_BASE + 0x212ff00, p_finger, NULL, &g_p_finger) && hook_install(GUEST_BASE + 0x1cfe380, p_updown, NULL, &g_p_updown) && hook_install(GUEST_BASE + 0x1cfe4e0, p_leftright, NULL, &g_p_leftright) && hook_install(GUEST_BASE + 0x20a2870, p_world, NULL, &g_p_world) && hook_install(GUEST_BASE + 0x1d91030, p_target, NULL, &g_p_target) && hook_install(GUEST_BASE + 0x21c6560, p_join, NULL, &g_p_join) ? "yes" : "NO");
    }
}

/* ---- The games that read the touch screen themselves (Super Mario 3D World, Super Mario RPG): TouchScreenState<n> = time, count and n
 * touches of 40 bytes (time, attributes, finger, x, y, size x, y, angle). The finger is down while the left button is. */
void mousetouch_screen(uint64_t out, int n) {
    static volatile LONG64 time, finger; static int was;
    memset((void *)(uintptr_t)out, 0, 16 + 40 * (size_t)n);
    wr64(out, (uint64_t)InterlockedIncrement64(&time));
    static uint32_t press; static int hold, quiet;
    if (g_main.text_size == 0x25ce6a0 || g_main.text_size == 0x256d250) return;      /* (Tomodachi Life has its hand) */
    /* (a quick click is a touch of a few reads; in play, without a menu, a click that is only a button of the game touches nothing: the mouse has not been moved for it) */
    if (press != g_m.press) { press = g_m.press; hold = 4; quiet = ticks() - (DWORD)g_menu_at > 300 && ticks() - g_m.moved_at > 700; }
    int down = g_m.in && !quiet && (g_m.down || hold > 0); const float xy[2] = {g_m.x, g_m.y}; if (hold > 0) hold--;
    if (down && !was) finger++;
    if (debug() && down != was) printf("touch: screen %s at %.0f,%.0f\n", down ? "touched" : "let go", xy[0], xy[1]);
    was = down;
    if (!down) return;
    wr32(out + 8, 1); wr64(out + 16, 16000000); wr32(out + 16 + 12, (uint32_t)(finger & 15));
    wr32(out + 16 + 16, (uint32_t)(xy[0] < 15 ? 15 : xy[0] > 1265 ? 1265 : xy[0])); wr32(out + 16 + 20, (uint32_t)(xy[1] < 15 ? 15 : xy[1] > 705 ? 705 : xy[1]));
    wr32(out + 16 + 24, 20); wr32(out + 16 + 28, 20);
}
