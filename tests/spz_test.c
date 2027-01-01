/* runtime/spz.h: what goes in comes out, and broken files are refused. cc -O1 -g -fsanitize=address,undefined tests/spz_test.c -o t && ./t [module.spv ...] */
#include "../runtime/spz.h"
#include <stdio.h>
static unsigned rnd(void) { static unsigned s = 1; s = s * 1103515245u + 12345u; return s >> 8; }
static int one(uint32_t *w, size_t n, size_t *in, size_t *out) {
    size_t size, c, m = spz_strip(w, n); uint8_t *f = spz_make(w, m, &size); uint32_t *r = f ? spz_read(f, size, &c) : NULL;
    int ok = r && c == m && !memcmp(r, w, m * 4);
    *in += n * 4; *out += size; free(r);
    for (int k = 0; f && k < 40; k++) {                  /* cut short, or a byte changed: refused or a module, never a crash */
        uint8_t *g = malloc(size); size_t s2 = k & 1 ? size : rnd() % size; memcpy(g, f, size); if (k & 1) g[4 + rnd() % (size - 4)] ^= (uint8_t)(1 + rnd() % 255);
        uint8_t *h = malloc(s2 ? s2 : 1); memcpy(h, g, s2); free(spz_read(h, s2, &c)); free(h); free(g);
    }
    free(f); return ok;
}
int main(int argc, char **argv) {
    size_t in = 0, out = 0; int bad = 0, n = 0;
    for (size_t words = 5; words < 3000; words = words * 5 / 4 + 1) for (int kind = 0; kind < 3; kind++) {
        uint32_t *w = calloc(words, 4); w[0] = 0x07230203;
        for (size_t i = 5; i < words; i++) w[i] = 1u << 16 | (kind == 0 ? 100 : kind == 1 ? 100 + rnd() % 3 : 9 + rnd() % 60000);      /* one-word instructions */
        bad += !one(w, words, &in, &out); n++; free(w);
    }
    for (int a = 1; a < argc; a++) {
        FILE *fp = fopen(argv[a], "rb"); if (!fp) continue; fseek(fp, 0, SEEK_END); long l = ftell(fp); rewind(fp); uint32_t *w = malloc((size_t)l);
        if (fread(w, 1, (size_t)l, fp) == (size_t)l) { bad += !one(w, (size_t)l / 4, &in, &out); n++; } fclose(fp); free(w);
    }
    printf("spz: %d modules, %d wrong, %zu bytes to %zu\n", n, bad, in, out);
    return bad != 0;
}
