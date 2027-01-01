/* The picture of a Mii's head, drawn in software from the console's own Mii parts (system title 0100000000000802, taken
 * from the player's files: tools/extract/sysdata.py). Used by the Mii maker (miimaker.c) for its preview and its choices.
 *
 * ShapeMid.dat ("NFSR"): header { magic, version, file size, max size [12], alignment [12] }, then 857 entries of 0x58 bytes
 * { file offset, size, packed size, flags, offset of positions / normals / uv / tangents / colours, the five sizes, offset of
 * the indices, their size in bytes, bounding box }, the hair's fittings (132 x 72 bytes) and the places of hair, nose and beard on
 * each face (12 x 36 bytes). Positions: half floats x y z 1; normals: 10:10:10:2; uv: half floats; indices: 16 bits.
 * NXTextureMidSRGB.dat ("NFTR"): { magic, version, file size, max size [11], alignment [11] }, then 327 entries of 0x1c bytes
 * { file offset, size, packed size, flags, alignment, width | height << 16, format | mip count << 8 }. Everything is zlib.
 * The face (eyes, brows, mouth ...) is composed in a 64 x 64 space and laid on the mask shape; the numbers of that layout are
 * the ones the games use. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tex_decode.h"
#include "miirender.h"

enum { SH_BEARD = 0, SH_FACE = 4, SH_MASK = 16, SH_ACCESSORY = 28, SH_FOREHEAD = 292, SH_HAIR = 556, SH_GLASS = 820, SH_NOSE = 821, SH_NOSELINE = 839, SH_N = 857 };
enum { TX_EYE = 132, TX_BROW = 194, TX_BEARD = 217, TX_WRINKLE = 220, TX_MAKEUP = 232, TX_GLASS = 244, TX_MOLE = 264, TX_MOUTH = 266, TX_MUSTACHE = 303, TX_NOSELINE = 309, TX_N = 327 };

typedef struct { float p[3], n[3], t[2]; } Vtx;
typedef struct { int nv, ni; Vtx *v; uint16_t *ix; int tried; } Shape;
typedef struct { int w, h, tried; uint8_t *px; } Tex;          /* R G B A */
static uint8_t *g_sh, *g_tx;
static size_t g_shn, g_txn;
static Shape g_shape[SH_N];
static Tex g_tex[TX_N];
static MiiColours g_col;

/* ---------------------------------------------------------------- zlib (RFC 1950 / 1951), no checksum */
typedef struct { const uint8_t *s, *e; uint32_t b; int n; uint8_t *o; size_t on, oc; int bad; } Inf;
typedef struct { uint16_t count[16], sym[288]; } Huff;
static int bits(Inf *z, int n) {
    while (z->n < n) { if (z->s >= z->e) { z->bad = 1; return 0; } z->b |= (uint32_t)*z->s++ << z->n; z->n += 8; }
    int v = (int)(z->b & ((1u << n) - 1));
    z->b >>= n; z->n -= n;
    return v;
}
static void huff(Huff *h, const uint8_t *len, int n) {
    int offs[16] = {0};
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (int i = 1; i < 16; i++) offs[i] = offs[i - 1] + h->count[i - 1];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (uint16_t)i;
}
static int sym(Inf *z, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16 && !z->bad; l++) {
        code |= bits(z, 1);
        int c = h->count[l];
        if (code - c < first) return h->sym[index + code - first];
        index += c; first = (first + c) << 1; code <<= 1;
    }
    z->bad = 1;
    return 0;
}
static int inflate_to(const uint8_t *src, size_t n, uint8_t *out, size_t cap) {
    static const uint16_t lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t lx[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t ord[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    Inf z = {src + 2, src + n, 0, 0, out, 0, cap, n < 6};
    for (int last = 0; !last && !z.bad;) {
        last = bits(&z, 1);
        int type = bits(&z, 2);
        if (type == 0) {
            z.b = 0; z.n = 0;
            if (z.e - z.s < 4) return 0;
            size_t l = z.s[0] | (size_t)z.s[1] << 8;
            z.s += 4;
            if ((size_t)(z.e - z.s) < l || z.oc - z.on < l) return 0;
            memcpy(z.o + z.on, z.s, l); z.on += l; z.s += l;
            continue;
        }
        if (type == 3) return 0;
        uint8_t len[320] = {0};
        int nl = 288, nd = 30;
        Huff L, D;
        if (type == 1) {
            for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            for (int i = 0; i < 30; i++) len[288 + i] = 5;
        } else {
            nl = bits(&z, 5) + 257; nd = bits(&z, 5) + 1;
            int nc = bits(&z, 4) + 4, i = 0;
            if (nl > 286 || nd > 30) return 0;
            uint8_t cl[19] = {0};
            for (int k = 0; k < nc; k++) cl[ord[k]] = (uint8_t)bits(&z, 3);
            huff(&L, cl, 19);
            while (i < nl + nd && !z.bad) {
                int s = sym(&z, &L), rep = 1, v = s;
                if (s == 16) { if (!i) return 0; v = len[i - 1]; rep = 3 + bits(&z, 2); }
                else if (s == 17) { v = 0; rep = 3 + bits(&z, 3); }
                else if (s == 18) { v = 0; rep = 11 + bits(&z, 7); }
                if (i + rep > nl + nd) return 0;
                while (rep--) len[i++] = (uint8_t)v;
            }
        }
        huff(&L, len, nl); huff(&D, len + nl, nd);
        while (!z.bad) {
            int s = sym(&z, &L);
            if (s == 256) break;
            if (s < 256) { if (z.on == z.oc) return 0; z.o[z.on++] = (uint8_t)s; continue; }
            if ((s -= 257) >= 29) return 0;
            int l = lb[s] + bits(&z, lx[s]), d = sym(&z, &D);
            if (d >= 30) return 0;
            size_t dist = db[d] + (size_t)(d < 4 ? 0 : bits(&z, d / 2 - 1));
            if (dist > z.on || z.oc - z.on < (size_t)l) return 0;
            for (; l--; z.on++) z.o[z.on] = z.o[z.on - dist];
        }
    }
    return !z.bad && z.on == cap;
}

/* ---------------------------------------------------------------- the packs */
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float f32(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static float half(const uint8_t *p) {
    uint16_t h; memcpy(&h, p, 2);
    int e = h >> 10 & 31, m = h & 1023;
    float v = e ? ldexpf((float)(m | 1024), e - 25) : ldexpf((float)m, -24);
    return h & 0x8000 ? -v : v;
}
static uint8_t *slurp(const char *dir, const char *name, size_t *n) {
    char p[600];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = l > 0 && l < (64 << 20) ? malloc((size_t)l) : NULL;
    if (b && fread(b, 1, (size_t)l, f) != (size_t)l) { free(b); b = NULL; }
    fclose(f);
    *n = b ? (size_t)l : 0;
    return b;
}
static uint8_t *unpack(const uint8_t *pack, size_t pn, const uint8_t *e, uint32_t *size) {
    uint32_t off = u32(e), un = u32(e + 4), cn = u32(e + 8);
    if (!un || un > (16u << 20) || off > pn || cn > pn - off) return NULL;
    uint8_t *o = malloc(un);
    if (o && !inflate_to(pack + off, cn, o, un)) { free(o); return NULL; }
    *size = un;
    return o;
}
int miirender_open(const char *dir, const MiiColours *col) {
    g_col = *col;
    if (g_sh && g_tx) return 1;
    free(g_sh); free(g_tx);
    g_sh = slurp(dir, "ShapeMid.dat", &g_shn);
    g_tx = slurp(dir, "NXTextureMidSRGB.dat", &g_txn);
    if (g_sh && g_tx && g_shn > 0x14dd4 && g_txn > 0x64 + TX_N * 0x1c && !memcmp(g_sh, "NFSR", 4) && !memcmp(g_tx, "NFTR", 4)) return 1;
    free(g_sh); free(g_tx); g_sh = g_tx = NULL;
    return 0;
}
static const Shape *shape(int i) {
    Shape *s = &g_shape[i];
    if (s->tried) return s->nv ? s : NULL;
    s->tried = 1;
    const uint8_t *e = g_sh + 0x6c + (size_t)i * 0x58;
    uint32_t n, op = u32(e + 16), on = u32(e + 20), ot = u32(e + 24), np = u32(e + 36), nn = u32(e + 40), nt = u32(e + 44), oi = u32(e + 56), ni = u32(e + 60) / 2;
    uint8_t *d = unpack(g_sh, g_shn, e, &n);
    if (!d) return NULL;
    uint32_t nv = np / 8;
    if (op <= n && np <= n - op && on <= n && nn <= n - on && nn >= nv * 4 && ot <= n && nt <= n - ot && (!nt || nt >= nv * 4) && oi <= n && ni <= (n - oi) / 2
        && (s->v = calloc(nv ? nv : 1, sizeof *s->v)) && (s->ix = malloc(ni * 2 + 2))) {
        for (uint32_t k = 0; k < nv; k++) {
            Vtx *v = &s->v[k];
            uint32_t q = u32(d + on + k * 4);
            for (int a = 0; a < 3; a++) { v->p[a] = half(d + op + k * 8 + a * 2); v->n[a] = (float)((int32_t)(q << (22 - 10 * a)) >> 22) / 511.0f; }
            if (nt) { v->t[0] = half(d + ot + k * 4); v->t[1] = half(d + ot + k * 4 + 2); }
        }
        memcpy(s->ix, d + oi, ni * 2);
        s->nv = (int)nv; s->ni = (int)(ni / 3 * 3);
        for (int k = 0; k < s->ni; k++) if (s->ix[k] >= nv) { s->nv = 0; break; }
    }
    free(d);
    return s->nv ? s : NULL;
}
static const Tex *tex(int i) {
    Tex *t = &g_tex[i];
    if (t->tried) return t->px ? t : NULL;
    t->tried = 1;
    const uint8_t *e = g_tx + 0x64 + (size_t)i * 0x1c;
    uint32_t n, wh = u32(e + 20), fm = u32(e + 24);
    uint8_t *d = unpack(g_tx, g_txn, e, &n);
    if (!d) return NULL;
    int w = (int)(wh & 0xffff), h = (int)(wh >> 16), fmt = (fm & 255) == 3 ? 0x49 : (fm & 255) == 4 ? 0x4b : (fm & 255) == 6 ? 0x79 : 0;
    TexLayout L;
    if (fmt && w > 0 && h > 0 && w <= 2048 && h <= 2048 && !tex_layout(&L, TEX_TARGET_2D, fmt, w, h, 1, (int)(fm >> 8 & 255), 0, 0, -1)) {
        uint8_t *lin = malloc(L.lvl_linear_size[0] + 64);
        if (lin && (t->px = calloc((size_t)w * h, 4))) {
            if (L.data_size <= n) { tex_deswizzle_level(&L, 0, d, lin); tex_decode_rgba8(fmt, lin, w, h, t->px); }
            else { printf("miirender: texture %d needs %zu bytes, has %u\n", i, L.data_size, n); free(t->px); t->px = NULL; }
        }
        free(lin);
    } else printf("miirender: texture %d: format %x not known\n", i, fm);
    free(d);
    t->w = w; t->h = h;
    return t->px ? t : NULL;
}

/* ---------------------------------------------------------------- sampling and the face in 2D */
static void sample(const Tex *t, float u, float v, int mirror, float o[4]) {
    if (mirror) { u = fabsf(u); u = fmodf(u, 2); if (u > 1) u = 2 - u; v = fabsf(v); v = fmodf(v, 2); if (v > 1) v = 2 - v; }
    float x = u * (float)t->w - .5f, y = v * (float)t->h - .5f;
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - (float)x0, fy = y - (float)y0;
    o[0] = o[1] = o[2] = o[3] = 0;
    for (int k = 0; k < 4; k++) {
        int xx = x0 + (k & 1), yy = y0 + (k >> 1);
        xx = xx < 0 ? 0 : xx >= t->w ? t->w - 1 : xx; yy = yy < 0 ? 0 : yy >= t->h ? t->h - 1 : yy;
        float w = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy) / 255.0f;
        const uint8_t *p = t->px + ((size_t)yy * t->w + xx) * 4;
        for (int c = 0; c < 4; c++) o[c] += w * p[c];
    }
}
/* how a texture becomes colour: ALPHA one colour, covered by red; LAYER three colours mixed by red, green and blue, covered
 * by alpha; GLASS one colour darkened by red, covered by green; PLAIN as it is */
enum { M_ALPHA, M_LAYER, M_GLASS, M_PLAIN };
static void shade(int mode, float t[4], float col[3][3], float o[4]) {
    float a = mode == M_LAYER || mode == M_PLAIN ? t[3] : mode == M_GLASS ? t[1] : t[0];
    for (int c = 0; c < 3; c++) {
        o[c] = mode == M_LAYER ? t[0] * col[0][c] + t[1] * col[1][c] + t[2] * col[2][c] : mode == M_GLASS ? col[0][c] * t[0] : mode == M_PLAIN ? t[c] : col[0][c];
        if (o[c] > 1) o[c] = 1;
    }
    o[3] = a;
}
static void over(float *d, const float s[4]) {      /* d: colour multiplied by its alpha */
    for (int c = 0; c < 3; c++) d[c] = d[c] * (1 - s[3]) + s[c] * s[3];
    d[3] = d[3] * (1 - s[3]) + s[3];
}
typedef struct { float x, y, w, h, rot; int side; } Quad;      /* side: 0 in the middle, 1 grows to the left of x, 2 to the right (mirrored) */
static void quad(float *m, int N, const Tex *t, Quad q, int mode, float col[3][3]) {
    if (!t || q.w <= 0 || q.h <= 0) return;
    float a = q.rot * (float)(M_PI / 180), ca = cosf(a), sa = sinf(a), k = 64.0f / (float)N;
    float bx = q.side == 1 ? -1.0f : q.side == 2 ? 0.0f : -.5f, r = hypotf(q.w, q.h) * 1.05f;
    int x0 = (int)((q.x - r) / k), x1 = (int)((q.x + r) / k) + 1, y0 = (int)((q.y - r) / k), y1 = (int)((q.y + r) / k) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > N) x1 = N;
    if (y1 > N) y1 = N;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        float px = (((float)x + .5f) * k - q.x) / .8896146f, py = (((float)y + .5f) * k - q.y) / .9276675f;
        float u = (px * ca + py * sa) / q.w - bx, v = (-px * sa + py * ca) / q.h + .5f, c[4], o[4];
        if (u < 0 || u > 1 || v < 0 || v > 1) continue;
        sample(t, q.side == 2 ? 1 - u : u, v, 0, c);
        shade(mode, c, col, o);
        over(m + ((size_t)y * N + x) * 4, o);
    }
}
static void face2d(const uint8_t *m, float *px, int N) {
    float c[3][3];
    memset(px, 0, (size_t)N * N * 16);
#define SP(v) ((float)(v) * 1.0760943f)
#define SC(v) ((float)(v) * .4f + 1)
#define AS(v) ((float)(v) * .12f + .64f)
    if (m[MII_MUSTACHE]) {
        float s = SC(m[MII_MUSTACHE_SCALE]), y = SP(m[MII_MUSTACHE_Y]) + 31.763554f;
        g_col.get(MIIC_COMMON, m[MII_BEARD_COLOR], c[0]);
        quad(px, N, tex(TX_MUSTACHE + m[MII_MUSTACHE]), (Quad){32, y, s * 4.5f, s * 9, 0, 1}, M_ALPHA, c);
        quad(px, N, tex(TX_MUSTACHE + m[MII_MUSTACHE]), (Quad){32, y, s * 4.5f, s * 9, 0, 2}, M_ALPHA, c);
    }
    {   float s = SC(m[MII_MOUTH_SCALE]);
        g_col.get(MIIC_MOUTH_R, m[MII_MOUTH_COLOR], c[0]); g_col.get(MIIC_MOUTH_G, m[MII_MOUTH_COLOR], c[1]); g_col.get(MIIC_MOUTH_B, 0, c[2]);
        quad(px, N, tex(TX_MOUTH + m[MII_MOUTH]), (Quad){32, SP(m[MII_MOUTH_Y]) + 29.25885f, s * 6.1875f, s * 4.5f * AS(m[MII_MOUTH_ASPECT]), 0, 0}, M_LAYER, c); }
    if (m[MII_BROW] < 23) {
        float s = SC(m[MII_BROW_SCALE]), dx = (float)m[MII_BROW_X] * .88961464f, y = SP(m[MII_BROW_Y]) + 16.549807f, h = s * 4.5f * AS(m[MII_BROW_ASPECT]);
        float r = (float)((m[MII_BROW_ROTATE] + g_col.rotate(1, m[MII_BROW])) & 31) * 11.25f;
        g_col.get(MIIC_COMMON, m[MII_BROW_COLOR], c[0]);
        quad(px, N, tex(TX_BROW + m[MII_BROW]), (Quad){32 - dx, y, s * 5.0625f, h, r, 1}, M_ALPHA, c);
        quad(px, N, tex(TX_BROW + m[MII_BROW]), (Quad){32 + dx, y, s * 5.0625f, h, 360 - r, 2}, M_ALPHA, c);
    }
    {   float s = SC(m[MII_EYE_SCALE]), dx = (float)m[MII_EYE_X] * .88961464f, y = SP(m[MII_EYE_Y]) + 18.451523f, h = s * 4.5f * AS(m[MII_EYE_ASPECT]);
        float r = (float)((m[MII_EYE_ROTATE] + g_col.rotate(0, m[MII_EYE])) & 31) * 11.25f;
        g_col.get(MIIC_EYE_R, 0, c[0]); g_col.get(MIIC_EYE_G, 0, c[1]); g_col.get(MIIC_EYE_B, m[MII_EYE_COLOR], c[2]);
        quad(px, N, tex(TX_EYE + m[MII_EYE]), (Quad){32 - dx, y, s * 5.34375f, h, r, 1}, M_LAYER, c);
        quad(px, N, tex(TX_EYE + m[MII_EYE]), (Quad){32 + dx, y, s * 5.34375f, h, 360 - r, 2}, M_LAYER, c); }
    if (m[MII_MOLE]) {
        float s = SC(m[MII_MOLE_SCALE]);
        g_col.get(MIIC_MOLE, 0, c[0]);
        quad(px, N, tex(TX_MOLE + 1), (Quad){(float)m[MII_MOLE_X] * 1.7792293f + 17.766165f, SP(m[MII_MOLE_Y]) + 17.959862f, s, s, 0, 0}, M_ALPHA, c);
    }
}

/* ---------------------------------------------------------------- the head in 3D */
typedef struct { float *px; float *z; int w, h; float cx, cy, k, sy, cy_, sx, cx_; } View;
typedef struct { const Shape *s; float at[3], scale; int flip, unlit; float col[3]; const Tex *t[3]; float tc[3][3]; const float *mask; int N, mode; } Part;
static void part(const View *V, const Part *P) {
    const Shape *s = P->s;
    if (!s) return;
    float (*o)[6] = malloc(sizeof *o * (size_t)s->nv);
    if (!o) return;
    for (int i = 0; i < s->nv; i++) {
        float p[3], n[3];
        for (int a = 0; a < 3; a++) { p[a] = s->v[i].p[a] * P->scale + P->at[a]; n[a] = s->v[i].n[a]; }
        if (P->flip) { p[0] = P->at[0] * 2 - p[0]; n[0] = -n[0]; }
        float x = p[0] * V->cy_ + p[2] * V->sy, z = p[2] * V->cy_ - p[0] * V->sy, nx = n[0] * V->cy_ + n[2] * V->sy, nz = n[2] * V->cy_ - n[0] * V->sy;
        float y = (p[1] - 32) * V->cx_ - z * V->sx, z2 = (p[1] - 32) * V->sx + z * V->cx_, ny = n[1] * V->cx_ - nz * V->sx, nz2 = n[1] * V->sx + nz * V->cx_;
        float w = 600 / (600 - z2);                /* a far camera: a little perspective */
        o[i][0] = V->cx + x * w * V->k; o[i][1] = V->cy - (y + 32 - 32) * w * V->k; o[i][2] = z2; o[i][3] = nx; o[i][4] = ny; o[i][5] = nz2;
    }
    for (int i = 0; i < s->ni; i += 3) {
        const float *a = o[s->ix[i]], *b = o[s->ix[i + 1]], *c = o[s->ix[i + 2]];
        float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        if (fabsf(area) < 1e-6f) continue;
        float mnx = fminf(a[0], fminf(b[0], c[0])), mxx = fmaxf(a[0], fmaxf(b[0], c[0])), mny = fminf(a[1], fminf(b[1], c[1])), mxy = fmaxf(a[1], fmaxf(b[1], c[1]));
        int x0 = mnx < 0 ? 0 : (int)mnx, x1 = mxx >= (float)V->w ? V->w - 1 : (int)mxx, y0 = mny < 0 ? 0 : (int)mny, y1 = mxy >= (float)V->h ? V->h - 1 : (int)mxy;
        const Vtx *va = &s->v[s->ix[i]], *vb = &s->v[s->ix[i + 1]], *vc = &s->v[s->ix[i + 2]];
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
            float X = (float)x + .5f, Y = (float)y + .5f;
            float wb = ((X - a[0]) * (c[1] - a[1]) - (Y - a[1]) * (c[0] - a[0])) / area, wc = ((b[0] - a[0]) * (Y - a[1]) - (b[1] - a[1]) * (X - a[0])) / area, wa = 1 - wb - wc;
            if (wa < 0 || wb < 0 || wc < 0) continue;
            float z = wa * a[2] + wb * b[2] + wc * c[2];
            size_t at = (size_t)y * V->w + x;
            if (z < V->z[at]) continue;
            float u = wa * va->t[0] + wb * vb->t[0] + wc * vc->t[0], v = wa * va->t[1] + wb * vb->t[1] + wc * vc->t[1], q[4] = {P->col[0], P->col[1], P->col[2], 1};
            if (P->mask) {
                int N = P->N;
                float mx = u * (float)N - .5f, my = v * (float)N - .5f;
                int ix = (int)floorf(mx), iy = (int)floorf(my);
                float fx = mx - (float)ix, fy = my - (float)iy;
                memset(q, 0, sizeof q);
                for (int k = 0; k < 4; k++) {
                    int xx = ix + (k & 1), yy = iy + (k >> 1);
                    if (xx < 0 || yy < 0 || xx >= N || yy >= N) continue;
                    float w = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy);
                    for (int e = 0; e < 4; e++) q[e] += w * P->mask[((size_t)yy * N + xx) * 4 + e];
                }
                if (q[3] < .004f) continue;
                for (int e = 0; e < 3; e++) q[e] /= q[3];
            } else for (int k = 0; k < 3; k++) if (P->t[k]) {
                float c4[4], r[4], tcol[3][3];
                memcpy(tcol[0], P->tc[k], 12);
                sample(P->t[k], u, v, 1, c4);
                shade(P->mode == M_GLASS ? M_GLASS : k == 1 ? M_PLAIN : M_ALPHA, c4, tcol, r);
                if (P->mode) { memcpy(q, r, 16); break; }
                for (int e = 0; e < 3; e++) q[e] = q[e] * (1 - r[3]) + r[e] * r[3];
            }
            if (q[3] < .004f) continue;
            if (!P->unlit) {
                float n[3];
                for (int e = 0; e < 3; e++) n[e] = wa * a[3 + e] + wb * b[3 + e] + wc * c[3 + e];
                float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-6f, d = (-.35f * n[0] + .55f * n[1] + .76f * n[2]) / l;
                float li = .66f + .36f * (d > 0 ? d : d * .5f), f = n[2] / l;
                li += f > 0 && f < .35f ? (.35f - f) * .12f : 0;
                for (int e = 0; e < 3; e++) { q[e] *= li; if (q[e] > 1) q[e] = 1; }
            }
            over(V->px + at * 4, q);
            if (q[3] > .5f) V->z[at] = z;
        }
    }
    free(o);
}

int miirender_draw(const uint8_t *m, const MiiView *view, uint32_t *out, int w, int h, int pitch) {
    if (!g_sh || !g_tx) return 0;
    const int S = 2, N = w >= 300 ? 384 : 160, W = w * S, H = h * S;
    float *px = calloc((size_t)W * H, 16), *z = malloc((size_t)W * H * 4), *mask = malloc((size_t)N * N * 16);
    if (!px || !z || !mask) { free(px); free(z); free(mask); return 0; }
    for (size_t i = 0; i < (size_t)W * H; i++) z[i] = -1e9f;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { float *p = px + ((size_t)y * W + x) * 4; for (int c = 0; c < 3; c++) p[c] = (float)(view->back >> (16 - 8 * c) & 255) / 255; p[3] = 1; }
    face2d(m, mask, N);
    View V = {px, z, W, H, W * .5f - view->x * (float)H / view->span, H * .5f + (view->y - 32) * (float)H / view->span, (float)H / view->span,
              sinf(view->yaw), cosf(view->yaw), sinf(view->pitch), cosf(view->pitch)};
    const uint8_t *pl = g_sh + 0x14c24 + (size_t)m[MII_FACE] * 36;
    float hp[3], np[3], bp[3], skin[3], hair[3];
    for (int i = 0; i < 3; i++) { hp[i] = f32(pl + i * 4); np[i] = f32(pl + 12 + i * 4); bp[i] = f32(pl + 24 + i * 4); }
    g_col.get(MIIC_SKIN, m[MII_SKIN], skin); g_col.get(MIIC_COMMON, m[MII_HAIR_COLOR], hair);
    Part P = {shape(SH_FACE + m[MII_FACE]), {0, 0, 0}, 1};
    memcpy(P.col, skin, 12);
    P.t[1] = m[MII_MAKEUP] ? tex(TX_MAKEUP + m[MII_MAKEUP]) : NULL;
    P.t[0] = m[MII_WRINKLE] ? tex(TX_WRINKLE + m[MII_WRINKLE]) : NULL; g_col.get(MIIC_WRINKLE, 0, P.tc[0]);
    P.t[2] = m[MII_BEARD] >= 4 && m[MII_BEARD] <= 5 ? tex(TX_BEARD + m[MII_BEARD] - 3) : NULL; g_col.get(MIIC_COMMON, m[MII_BEARD_COLOR], P.tc[2]);
    part(&V, &P);
    if (m[MII_BEARD] >= 1 && m[MII_BEARD] <= 3) {
        Part b = {shape(SH_BEARD + m[MII_BEARD]), {bp[0], bp[1], bp[2]}, 1};
        memcpy(b.col, P.tc[2], 12); part(&V, &b);
    }
    Part f = {shape(SH_FOREHEAD + m[MII_HAIR]), {hp[0], hp[1], hp[2]}, 1, m[MII_HAIR_FLIP]};
    memcpy(f.col, skin, 12); part(&V, &f);
    f.s = shape(SH_HAIR + m[MII_HAIR]); memcpy(f.col, hair, 12); part(&V, &f);
    f.s = shape(SH_ACCESSORY + m[MII_HAIR]); g_col.get(MIIC_FAVORITE, m[MII_FAVORITE], f.col); part(&V, &f);
    Part k = {shape(SH_MASK + m[MII_FACE]), {0, 0, 0}, 1};
    k.mask = mask; k.N = N; k.unlit = 1; part(&V, &k);
    float ns = (float)m[MII_NOSE_SCALE] * .175f + .4f, gs = (float)m[MII_GLASS_SCALE] * .15f + .4f, ny = np[1] + (float)(m[MII_NOSE_Y] - 8) * -1.5f;
    Part n = {shape(SH_NOSELINE + m[MII_NOSE]), {np[0], ny, np[2]}, ns};
    n.t[0] = tex(TX_NOSELINE + m[MII_NOSE]); n.mode = M_LAYER; n.unlit = 1; g_col.get(MIIC_NOSELINE, 0, n.tc[0]); 
    Part b = {shape(SH_NOSE + m[MII_NOSE]), {np[0], ny, np[2]}, ns};
    memcpy(b.col, skin, 12); part(&V, &b);
    part(&V, &n);
    if (m[MII_GLASS]) {
        Part g = {shape(SH_GLASS), {np[0], np[1] + (float)(m[MII_GLASS_Y] - 11) * -1.5f + 5, np[2] + 2}, gs};
        g.t[0] = tex(TX_GLASS + m[MII_GLASS]); g.mode = M_GLASS; g.unlit = 1; g_col.get(MIIC_COMMON, m[MII_GLASS_COLOR], g.tc[0]);
        part(&V, &g);
    }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float c[3] = {0};
        for (int q = 0; q < S * S; q++) for (int e = 0; e < 3; e++) c[e] += px[((size_t)(y * S + q / S) * W + x * S + q % S) * 4 + e];
        uint32_t v = 0xff000000u;
        for (int e = 0; e < 3; e++) v |= (uint32_t)(c[e] / (S * S) * 255 + .5f) << (16 - 8 * e);
        out[(size_t)y * pitch + x] = v;
    }
    free(px); free(z); free(mask);
    return 1;
}
