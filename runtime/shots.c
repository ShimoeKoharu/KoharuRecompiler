/* shots.c: screenshots. The renderers hand over the picture that goes to the window, before the menu and its messages are drawn
 * on it (nvn_vk_menu.c, nvn_gl_menu.c); here it becomes a PNG in the game's own folder (KOHARU_SHOTS, scripts/games.py and the
 * launcher: <Koharu folder>/<game>/screenshots), and the Screenshots page (menu.cpp) gets its small copies. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shots.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb/stb_image.h"

int gfx_shot_key(void); void gfx_shot_key_set(int vk);      /* gfx_options.c */
static volatile LONG g_want, g_news;
static char g_news_name[SHOTS_NAME];
static SRWLOCK g_lk = SRWLOCK_INIT;

void shots_request(void) { InterlockedExchange(&g_want, 1); }
int shots_wanted(void) { return g_want && InterlockedExchange(&g_want, 0); }
int shots_key(void) { return gfx_shot_key(); }
void shots_key_set(int vk) { gfx_shot_key_set(vk); }
const char *shots_dir(void) {
    static char d[1024];
    if (!d[0]) {
        const char *e = getenv("KOHARU_SHOTS"), *u = getenv("SSBU_USERDATA");
        if (e && e[0]) snprintf(d, sizeof d, "%s", e);
        else if (u && u[0]) snprintf(d, sizeof d, "%s/screenshots", u);
        else snprintf(d, sizeof d, "screenshots");
    }
    return d;
}
void shots_path(const char *name, char *out, int n) {
#ifdef _WIN32
    snprintf(out, (size_t)n, "%s\\%s", shots_dir(), name);
#else
    snprintf(out, (size_t)n, "%s/%s", shots_dir(), name);
#endif
}
static void make_dirs(const char *dir) {
    char t[1024];
    snprintf(t, sizeof t, "%s", dir);
    for (char *p = t + 1; *p; p++) if ((*p == '/' || *p == '\\') && p[-1] != ':') { char c = *p; *p = 0; CreateDirectoryA(t, NULL); *p = c; }
    CreateDirectoryA(t, NULL);
}

/* ---- PNG: 24 bits, each row with the filter that leaves the least, deflate with fixed codes (a third of the raw size for a game's picture) */
typedef struct { uint8_t *p; size_t n, cap; uint64_t bits; int nb; } Out;
static void out_byte(Out *o, int b) { if (o->n < o->cap) o->p[o->n] = (uint8_t)b; o->n++; }
static void out_bits(Out *o, unsigned v, int n) {      /* least significant bit first */
    o->bits |= (uint64_t)v << o->nb; o->nb += n;
    while (o->nb >= 8) { out_byte(o, (int)(o->bits & 255)); o->bits >>= 8; o->nb -= 8; }
}
static unsigned turned(unsigned v, int n) { unsigned r = 0; while (n--) { r = r << 1 | (v & 1); v >>= 1; } return r; }
static void out_sym(Out *o, int s) {
    if (s < 144) out_bits(o, turned(0x30u + (unsigned)s, 8), 8);
    else if (s < 256) out_bits(o, turned(0x190u + (unsigned)s - 144, 9), 9);
    else if (s < 280) out_bits(o, turned((unsigned)s - 256, 7), 7);
    else out_bits(o, turned(0xc0u + (unsigned)s - 280, 8), 8);
}
static void deflate_all(Out *o, const uint8_t *d, size_t n) {
    static const short lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const char le[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const char de[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    enum { HB = 15, WIN = 32768 };
    int *head = (int *)malloc(sizeof(int) << HB), *prev = (int *)malloc(sizeof(int) * WIN);
    if (head) for (int i = 0; i < 1 << HB; i++) head[i] = -1;
    out_bits(o, 1, 1); out_bits(o, 1, 2);
    for (size_t i = 0; i < n;) {
        int best = 0, from = 0;
        if (head && prev && i + 4 <= n) {
            unsigned h = ((unsigned)d[i] | (unsigned)d[i + 1] << 8 | (unsigned)d[i + 2] << 16 | (unsigned)d[i + 3] << 24) * 2654435761u >> (32 - HB);
            int most = n - i < 258 ? (int)(n - i) : 258;
            for (int c = head[h], k = 0; c >= 0 && (int)i - c < WIN && k < 12; c = prev[c & (WIN - 1)], k++) {
                if (d[c + best] != d[i + best]) continue;
                int l = 0;
                while (l < most && d[c + l] == d[i + l]) l++;
                if (l > best) { best = l; from = (int)i - c; if (l == most) break; }
            }
            prev[i & (WIN - 1)] = head[h]; head[h] = (int)i;
        }
        if (best < 4) { out_sym(o, d[i++]); continue; }
        int a = 28, b = 29;
        while (lb[a] > best) a--;
        while (db[b] > from) b--;
        out_sym(o, 257 + a); out_bits(o, (unsigned)(best - lb[a]), le[a]);
        out_bits(o, turned((unsigned)b, 5), 5); out_bits(o, (unsigned)(from - db[b]), de[b]);
        for (size_t e = i + (size_t)best, k = i + 1; k < e; k++) if (k + 4 <= n) {      /* the bytes inside the match can be found later too */
            unsigned h = ((unsigned)d[k] | (unsigned)d[k + 1] << 8 | (unsigned)d[k + 2] << 16 | (unsigned)d[k + 3] << 24) * 2654435761u >> (32 - HB);
            prev[k & (WIN - 1)] = head[h]; head[h] = (int)k;
        }
        i += (size_t)best;
    }
    out_sym(o, 256);
    if (o->nb) out_bits(o, 0, 8 - o->nb);
    free(head); free(prev);
}
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 256; i-- > 0;) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0); t[i] = v; }
    for (c = ~c; n--; p++) c = t[(c ^ *p) & 255] ^ c >> 8;
    return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static int chunk(FILE *f, const char *type, const uint8_t *p, size_t n) {
    uint8_t h[8], e[4];
    be32(h, (uint32_t)n); memcpy(h + 4, type, 4);
    be32(e, crc(crc(0, h + 4, 4), p, n));
    return fwrite(h, 1, 8, f) == 8 && (!n || fwrite(p, 1, n, f) == n) && fwrite(e, 1, 4, f) == 4;
}
static int png_write(const char *path, const uint8_t *px, int w, int h, int bgr) {
    const size_t row = (size_t)w * 3, raw = (row + 1) * (size_t)h;
    uint8_t *d = (uint8_t *)malloc(raw), *rgb = (uint8_t *)calloc(2, row), *t = (uint8_t *)malloc(row * 5);
    Out o = {NULL, 0, raw + raw / 8 + 64, 0, 0};
    o.p = (uint8_t *)malloc(o.cap);
    int ok = 0;
    FILE *f = NULL;
    if (!d || !rgb || !t || !o.p) goto end;
    for (int y = 0; y < h; y++) {
        uint8_t *cur = rgb + (size_t)(y & 1) * row, *up = rgb + (size_t)(~y & 1) * row, *best = NULL;
        const uint8_t *s = px + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) { cur[x * 3] = s[x * 4 + (bgr ? 2 : 0)]; cur[x * 3 + 1] = s[x * 4 + 1]; cur[x * 3 + 2] = s[x * 4 + (bgr ? 0 : 2)]; }
        long least = 0;
        int kind = 0;
        for (int k = 0; k < 5; k++) {
            uint8_t *q = t + row * (size_t)k;
            long sum = 0;
            for (size_t i = 0; i < row; i++) {
                int a = i >= 3 ? cur[i - 3] : 0, b = up[i], c = i >= 3 ? up[i - 3] : 0, p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                int g = k == 0 ? 0 : k == 1 ? a : k == 2 ? b : k == 3 ? (a + b) / 2 : pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                q[i] = (uint8_t)(cur[i] - g);
                sum += abs((int8_t)q[i]);
            }
            if (!best || sum < least) { best = q; least = sum; kind = k; }
        }
        uint8_t *to = d + (row + 1) * (size_t)y;
        to[0] = (uint8_t)kind; memcpy(to + 1, best, row);
    }
    out_byte(&o, 0x78); out_byte(&o, 0x5e);
    deflate_all(&o, d, raw);
    {   uint32_t a = 1, b = 0;
        for (size_t i = 0; i < raw;) { size_t e = raw - i < 5000 ? raw : i + 5000; for (; i < e; i++) { a += d[i]; b += a; } a %= 65521; b %= 65521; }
        uint8_t z[4]; be32(z, b << 16 | a);
        for (int i = 0; i < 4; i++) out_byte(&o, z[i]); }
    if (o.n > o.cap || !(f = fopen(path, "wb"))) goto end;
    {   static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        uint8_t ih[13];
        be32(ih, (uint32_t)w); be32(ih + 4, (uint32_t)h); ih[8] = 8; ih[9] = 2; ih[10] = ih[11] = ih[12] = 0;
        ok = fwrite(sig, 1, 8, f) == 8 && chunk(f, "IHDR", ih, 13) && chunk(f, "IDAT", o.p, o.n) && chunk(f, "IEND", NULL, 0);
        ok = !fclose(f) && ok; }
    if (!ok) remove(path);
end:
    free(d); free(rgb); free(t); free(o.p);
    return ok;
}

typedef struct { uint8_t *px; int w, h, bgr; SYSTEMTIME at; } Job;
static DWORD WINAPI write_thread(LPVOID arg) {
    static SRWLOCK one = SRWLOCK_INIT;               /* two pictures of one second: two names */
    Job *j = (Job *)arg;
    char name[SHOTS_NAME], path[1200];
    AcquireSRWLockExclusive(&one);
    make_dirs(shots_dir());
    for (int k = 1; k < 100; k++) {
        int n = snprintf(name, sizeof name, "%04d-%02d-%02d %02d-%02d-%02d", j->at.wYear, j->at.wMonth, j->at.wDay, j->at.wHour, j->at.wMinute, j->at.wSecond);
        snprintf(name + n, sizeof name - (size_t)n, k > 1 ? " (%d).png" : ".png", k);
        shots_path(name, path, sizeof path);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) break;
    }
    int ok = png_write(path, j->px, j->w, j->h, j->bgr);
    ReleaseSRWLockExclusive(&one);
    printf("screenshot: %s %dx%d %s\n", path, j->w, j->h, ok ? "written" : "could NOT be written"); fflush(stdout);
    AcquireSRWLockExclusive(&g_lk);
    snprintf(g_news_name, sizeof g_news_name, "%s", name);
    ReleaseSRWLockExclusive(&g_lk);
    InterlockedExchange(&g_news, ok ? 1 : -1);
    free(j->px); free(j);
    return 0;
}
void shots_give(uint8_t *px, int w, int h, int bgr) {
    Job *j = (Job *)malloc(sizeof *j);
    if (!j) { free(px); return; }
    j->px = px; j->w = w; j->h = h; j->bgr = bgr;
    GetLocalTime(&j->at);
    HANDLE t = CreateThread(NULL, 0, write_thread, j, 0, NULL);
    if (t) CloseHandle(t); else write_thread(j);
}
int shots_news(char *name, int n) {
    if (!g_news) return 0;
    AcquireSRWLockShared(&g_lk); snprintf(name, (size_t)n, "%s", g_news_name); ReleaseSRWLockShared(&g_lk);
    return (int)InterlockedExchange(&g_news, 0);
}

/* ---- the page */
typedef struct { char name[SHOTS_NAME]; uint64_t at; } Item;
static int newest(const void *a, const void *b) { const Item *x = (const Item *)a, *y = (const Item *)b; return x->at < y->at ? 1 : x->at > y->at ? -1 : strcmp(y->name, x->name); }
int shots_list(char (*names)[SHOTS_NAME], int most) {
    char pat[1200];
    WIN32_FIND_DATAA fd;
    Item *it = (Item *)malloc(sizeof(Item) * SHOTS_MOST);
    int n = 0;
    shots_path("*.png", pat, sizeof pat);
    HANDLE h = it ? FindFirstFileA(pat, &fd) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || strlen(fd.cFileName) >= SHOTS_NAME || n == SHOTS_MOST) continue;
            strcpy(it[n].name, fd.cFileName);
            it[n++].at = (uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32 | fd.ftLastWriteTime.dwLowDateTime;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (n) qsort(it, (size_t)n, sizeof *it, newest);
    if (n > most) n = most;
    for (int i = 0; i < n; i++) strcpy(names[i], it[i].name);
    free(it);
    return n;
}
int shots_delete(const char *name) {
    char path[1200];
    if (strchr(name, '/') || strchr(name, '\\')) return 0;      /* (a file of the folder, nothing else) */
    shots_path(name, path, sizeof path);
    int ok = DeleteFileA(path) != 0;
    printf("screenshot: %s %s\n", path, ok ? "deleted" : "could NOT be deleted"); fflush(stdout);
    return ok;
}
static struct { char name[SHOTS_NAME]; int w, h, state; uint8_t *px; } g_slot[SHOTS_SLOTS];      /* state: 0 free, 1 asked, 2 ready, 3 handed out, -1 not readable */
static uint8_t *small_make(const char *name, int w, int h) {
    char path[1200];
    shots_path(name, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = n > 0 && n < 200000000 ? (uint8_t *)malloc((size_t)n) : NULL, *big = NULL, *o = NULL;
    int sw = 0, sh = 0, c = 0;
    if (b && fread(b, 1, (size_t)n, f) == (size_t)n) big = stbi_load_from_memory(b, (int)n, &sw, &sh, &c, 4);
    fclose(f); free(b);
    if (!big || sw < 1 || sh < 1 || !(o = (uint8_t *)malloc((size_t)w * (size_t)h * 4))) { stbi_image_free(big); return NULL; }
    for (int i = 0; i < w * h; i++) { o[i * 4] = o[i * 4 + 1] = o[i * 4 + 2] = 0; o[i * 4 + 3] = 255; }
    int dw = w, dh = (int)((double)sh * w / sw + .5);
    if (dh > h) { dh = h; dw = (int)((double)sw * h / sh + .5); }
    if (dw < 1) dw = 1; if (dh < 1) dh = 1;
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {      /* the mean of the pixels under each small one */
        int x0 = (int)((int64_t)x * sw / dw), x1 = (int)((int64_t)(x + 1) * sw / dw), y0 = (int)((int64_t)y * sh / dh), y1 = (int)((int64_t)(y + 1) * sh / dh);
        if (x1 <= x0) x1 = x0 + 1; if (y1 <= y0) y1 = y0 + 1;
        unsigned s[3] = {0, 0, 0}, k = (unsigned)((x1 - x0) * (y1 - y0));
        for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) { const uint8_t *q = big + ((size_t)v * (size_t)sw + (size_t)u) * 4; s[0] += q[0]; s[1] += q[1]; s[2] += q[2]; }
        uint8_t *q = o + ((size_t)(y + (h - dh) / 2) * (size_t)w + (size_t)(x + (w - dw) / 2)) * 4;
        for (int i = 0; i < 3; i++) q[i] = (uint8_t)((s[i] + k / 2) / k);
    }
    stbi_image_free(big);
    return o;
}
static DWORD WINAPI small_thread(LPVOID arg) {
    (void)arg;
    for (;;) {
        char name[SHOTS_NAME];
        int at = -1, w = 0, h = 0;
        AcquireSRWLockExclusive(&g_lk);
        if (g_slot[SHOTS_SLOTS - 1].state == 1) at = SHOTS_SLOTS - 1;      /* the big one first: someone waits for it */
        for (int i = 0; i < SHOTS_SLOTS && at < 0; i++) if (g_slot[i].state == 1) at = i;
        if (at >= 0) { strcpy(name, g_slot[at].name); w = g_slot[at].w; h = g_slot[at].h; }
        ReleaseSRWLockExclusive(&g_lk);
        if (at < 0) { Sleep(30); continue; }
        uint8_t *px = small_make(name, w, h);
        AcquireSRWLockExclusive(&g_lk);
        if (g_slot[at].state == 1 && !strcmp(g_slot[at].name, name)) { g_slot[at].px = px; g_slot[at].state = px ? 2 : -1; px = NULL; }
        ReleaseSRWLockExclusive(&g_lk);
        free(px);
    }
}
uint8_t *shots_small(int slot, const char *name, int w, int h, int *state) {
    static int started;
    uint8_t *px = NULL;
    *state = 0;
    if (slot < 0 || slot >= SHOTS_SLOTS) return NULL;
    if (!started) { started = 1; HANDLE t = CreateThread(NULL, 0, small_thread, NULL, 0, NULL); if (t) CloseHandle(t); }
    AcquireSRWLockExclusive(&g_lk);
    if (strcmp(g_slot[slot].name, name) || !g_slot[slot].state) {
        free(g_slot[slot].px); g_slot[slot].px = NULL;
        snprintf(g_slot[slot].name, SHOTS_NAME, "%s", name);
        g_slot[slot].w = w; g_slot[slot].h = h; g_slot[slot].state = 1;
    } else if (g_slot[slot].state == 2) { px = g_slot[slot].px; g_slot[slot].px = NULL; g_slot[slot].state = 3; *state = 1; }
    else *state = g_slot[slot].state == 3 ? 1 : g_slot[slot].state < 0 ? -1 : 0;
    ReleaseSRWLockExclusive(&g_lk);
    return px;
}
void shots_drop_px(uint8_t *px) { free(px); }
uint8_t *shots_png(const uint8_t *file, int bytes, int *w, int *h) { int c; return stbi_load_from_memory(file, bytes, w, h, &c, 4); }
