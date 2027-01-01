/* Shader modules on disk (<cache>/spv/<hash>.spz; nvn_vk_m4.c). A game has tens of thousands of them, 26 KB each: names taken out, the bytes of the
 * words sorted into four planes and then packed the LZ4 way (block format), they take 30 % of that and are back in some 30 microseconds.
 * File: "SPZ1", the number of bytes the module has, the packed bytes. tests/spz_test.c. */
#ifndef SPZ_H
#define SPZ_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/* Names and source lines: nothing the driver looks at. In place; the new number of words. */
static size_t spz_strip(uint32_t *w, size_t n) {
    size_t i = 5, o = 5;
    if (n < 5 || w[0] != 0x07230203) return n;
    while (i < n) {
        size_t len = w[i] >> 16;
        if (!len || i + len > n) return n;              /* not a whole module: left as it is */
        i += len;
    }
    for (i = 5; i < n;) {
        size_t len = w[i] >> 16; const unsigned op = w[i] & 0xffff;
        if (op < 3 || op > 8) { memmove(w + o, w + i, len * 4); o += len; }      /* 3 OpSource, 4 OpSourceExtension, 5 OpName, 6 OpMemberName, 7 OpString, 8 OpLine */
        i += len;
    }
    return o;
}
static uint32_t spz_rd(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint8_t *spz_len(uint8_t *o, size_t v) { while (v >= 255) { *o++ = 255; v -= 255; } *o++ = (uint8_t)v; return o; }
/* LZ4 block; out has room for n + n / 255 + 16 */
static size_t spz_pack(const uint8_t *in, size_t n, uint8_t *out) {
    static const int BITS = 13;
    uint32_t *tab = calloc((size_t)1 << BITS, 4);       /* position + 1 */
    size_t i = 0, lit = 0; uint8_t *o = out;
    if (!tab) return 0;
    while (n > 12 && i + 12 <= n) {
        const uint32_t v = spz_rd(in + i), h = (v * 2654435761u) >> (32 - BITS); const size_t p = tab[h];
        tab[h] = (uint32_t)i + 1;
        if (!p || i - (p - 1) > 65535 || spz_rd(in + p - 1) != v) { i++; continue; }
        size_t m = 4; const size_t at = p - 1;
        while (i + m < n - 5 && in[at + m] == in[i + m]) m++;
        const size_t l = i - lit, e = m - 4;
        *o++ = (uint8_t)((l < 15 ? l : 15) << 4 | (e < 15 ? e : 15));
        if (l >= 15) o = spz_len(o, l - 15);
        memcpy(o, in + lit, l); o += l;
        *o++ = (uint8_t)(i - at); *o++ = (uint8_t)((i - at) >> 8);
        if (e >= 15) o = spz_len(o, e - 15);
        i += m; lit = i;
    }
    {   const size_t l = n - lit;
        *o++ = (uint8_t)((l < 15 ? l : 15) << 4);
        if (l >= 15) o = spz_len(o, l - 15);
        memcpy(o, in + lit, l); o += l;
    }
    free(tab);
    return (size_t)(o - out);
}
/* 1: exactly n bytes came out. Nothing is read or written outside the two areas, whatever the file says. */
static int spz_unpack(const uint8_t *in, size_t size, uint8_t *out, size_t n) {
    size_t i = 0, o = 0;
    while (i < size) {
        const uint8_t t = in[i++]; size_t l = t >> 4, m = t & 15, d;
        if (l == 15) { uint8_t b; do { if (i >= size) return 0; b = in[i++]; l += b; } while (b == 255); }
        if (l > size - i || l > n - o) return 0;
        memcpy(out + o, in + i, l); i += l; o += l;
        if (i == size) return o == n;
        if (size - i < 2) return 0;
        d = in[i] | (size_t)in[i + 1] << 8; i += 2;
        if (m == 15) { uint8_t b; do { if (i >= size) return 0; b = in[i++]; m += b; } while (b == 255); }
        m += 4;
        if (!d || d > o || m > n - o) return 0;
        for (size_t k = 0; k < m; k++) out[o + k] = out[o + k - d];
        o += m;
    }
    return 0;
}
/* The file's bytes for a module (free them), or NULL. */
static uint8_t *spz_make(const uint32_t *w, size_t count, size_t *size) {
    const size_t n = count * 4; uint8_t *pl = malloc(n), *f = malloc(8 + n + n / 255 + 16); const uint8_t *b = (const uint8_t *)w;
    if (!pl || !f) { free(pl); free(f); return NULL; }
    for (size_t k = 0; k < 4; k++) for (size_t i = 0; i < count; i++) pl[k * count + i] = b[i * 4 + k];
    const uint32_t raw = (uint32_t)n; memcpy(f, "SPZ1", 4); memcpy(f + 4, &raw, 4);
    const size_t p = spz_pack(pl, n, f + 8);
    free(pl);
    if (!p) { free(f); return NULL; }
    *size = 8 + p;
    return f;
}
/* The module of a file's bytes (free it), or NULL when they are not one. */
static uint32_t *spz_read(const uint8_t *f, size_t size, size_t *count) {
    uint32_t n;
    if (size < 12 || memcmp(f, "SPZ1", 4)) return NULL;
    memcpy(&n, f + 4, 4);
    if (n < 20 || n % 4 || n > 64u << 20) return NULL;
    uint8_t *pl = malloc(n), *b = malloc(n);
    if (!pl || !b || !spz_unpack(f + 8, size - 8, pl, n)) { free(pl); free(b); return NULL; }
    const size_t c = n / 4;
    for (size_t k = 0; k < 4; k++) for (size_t i = 0; i < c; i++) b[i * 4 + k] = pl[k * c + i];
    free(pl);
    if (*(uint32_t *)b != 0x07230203) { free(b); return NULL; }
    *count = c;
    return (uint32_t *)b;
}
#endif
