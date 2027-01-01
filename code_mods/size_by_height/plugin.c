/* Size by height: a Mii's height slider (0 to 127) sets its size, from a tenth to five times the usual; 64 is the usual size.
 *
 * Does what the emulator mod "SizeMod" does by replacing the game's program (exefs/main of 1.0.0, which a recompiled game
 * cannot use); written anew from what that mod changes, for 1.0.0 and 1.0.4. In one home with a Mii of 1.75 times the usual size or
 * more, all are made smaller together, so that they fit. The camera moves back with the size. */
#include "tomo_mod.h"
#ifdef _WIN32
int _fltused = 0;                                           /* built without the C library */
#endif

static const TomoModApi *g_api;
static TomoGuestFn g_param;                                 /* the getter of a camera value: returns a pointer to a float */
static uint64_t g_getter, g_getter_end, g_actors, g_look;   /* addresses of the running version */
static float g_offset, g_ring[64];                          /* (the camera is worked out on one thread) */
static unsigned g_i;
static float g_size[128];
static float g_grow;                                        /* the size of the Mii in view, minus 1 */

static uint64_t rd64(uint64_t a) { return *(const uint64_t *)(uintptr_t)a; }
static uint32_t rd32(uint64_t a) { return *(const uint32_t *)(uintptr_t)a; }
static float *flt(uint64_t a) { return (float *)(uintptr_t)a; }
/* the game's relative pointers: a signed 32-bit distance from the field itself, 0 = none */
static uint64_t rel(uint64_t a) { int32_t d = *(const int32_t *)(uintptr_t)a; return d ? a + (uint64_t)(int64_t)d : 0; }

static float size_of(unsigned height) {
    return g_size[height > 127 ? 127 : height];
}
/* the Mii part of an actor, or 0 (its look is of the plain kind: the same check as the game's own height getter) */
static uint64_t mii_of(uint64_t actor) {
    uint64_t m = rel(actor + 0xac), look = m ? rd64(m + 0x4a0) : 0;
    return look && rd64(look + 0x20) == g_look ? m : 0;
}
static float mii_size(uint64_t m) { return size_of(*(const uint8_t *)(uintptr_t)(m + 0x4d0)); }
static int32_t home_of(uint64_t actor) { uint64_t p = rel(actor + 0xbc); return p ? (int32_t)rd32(p + 0x5c) : -1; }

#define ROOM 1.2f                                           /* in a home the camera moves back this much at most: behind it is the wall */

static uint64_t actor_list(void) {
    uint64_t list = rd64(g_actors);
    return list && g_api->game_text_size == 0x256d250 ? rd64(list) : list;  /* (1.0.4 reaches it through one more pointer) */
}
/* the size a Mii really gets: in a home with a big one, made smaller with the others */
static float size_here(uint64_t actor, uint64_t m) {
    float size = mii_size(m), most = 0;
    int32_t home = home_of(actor);
    uint64_t list = home >= 0 ? actor_list() : 0;
    if (list) {
        uint32_t n = rd32(list);
        uint64_t e = rd64(list + 8);
        for (uint32_t i = 0; e && i < n && i < 0x4000; i++, e += 16) {
            uint64_t a = rd64(e + 8), b, place;
            if (!a || rd32(a + 0x404) != i || rd32(a + 0x400) != rd32(e + 4) || !(b = mii_of(a))) continue;
            place = rel(a + 0x84);
            if (!place || (int32_t)rd32(place + 0x148) != home || home_of(a) != home) continue;
            float s = mii_size(b);
            if (s > most) most = s;
        }
    }
    if (most >= 1.75f) { size /= most; if (size < 0.1f) size = 0.1f; }
    return size;
}
/* the camera's Mii: who = the game's reference to an actor (its number, then its place in the list), height = what the game just read
 * from it. The camera must go by the size the Mii has there: by its height alone it stood outside the room of a big one. */
static float size_in_view(uint64_t who, unsigned height, int *home) {
    uint64_t list = actor_list();
    *home = 0;
    if (list && rd32(who + 4) < rd32(list)) {
        uint64_t e = rd64(list + 8) + (uint64_t)rd32(who + 4) * 16, a = rd32(e + 4) == rd32(who) ? rd64(e + 8) : 0, m = a ? mii_of(a) : 0;
        if (m && *(const uint8_t *)(uintptr_t)(m + 0x4d0) == height) { *home = home_of(a) >= 0; return size_here(a, m); }
    }
    return size_of(height);
}

static void on_size(TomoCtx *c, void *user) {               /* before the actor's size (s8 in 1.0.0, s0 in 1.0.4) is stored */
    int reg = (int)(intptr_t)user;
    uint64_t actor = rel(c->x[19] + 0x20), m = actor ? mii_of(actor) : 0;
    if (m) c->v[reg].f[0] *= size_here(actor, m);
}
static void on_look_at(TomoCtx *c, void *user) { (void)user; g_offset = c->v[0].f[0]; }
static void on_look_at_height(TomoCtx *c, void *user) {     /* s9 = the Mii's feet + the offset; s11 * height is added next; x19 = the Mii */
    (void)user;
    int home;
    float size = size_in_view(c->x[19], (unsigned)c->x[0] & 127, &home);
    c->v[9].f[0] += (size - 1) * g_offset + size * c->v[11].f[0] * (float)((unsigned)c->x[0] & 127);
    c->v[11].f[0] = 0;
    g_grow = (home && size > ROOM ? ROOM : size) - 1;
}
static void on_distance(TomoCtx *c, void *user) {           /* s8 += s3 is next; x19 + 8 = the Mii */
    (void)user;
    int home;
    float size = size_in_view(c->x[19] + 8, (unsigned)c->x[0] & 127, &home);
    if (home && size > ROOM) size = ROOM;
    c->v[8].f[0] = (c->v[8].f[0] + c->v[3].f[0]) * size - c->v[3].f[0];
    *flt(c->x[19] + 0x80) *= size;
}
static void on_param(TomoCtx *c, void *user) {
    (void)user;
    uint64_t from = c->x[30];
    g_param(c);
    if ((from >= g_getter && from < g_getter_end) || c->x[0] < 0x10000) return;       /* (it calls itself) */
    float *f = &g_ring[__atomic_fetch_add(&g_i, 1, __ATOMIC_RELAXED) & 63];
    *f = *flt(c->x[0]) * (1 + g_grow);
    c->x[0] = (uint64_t)(uintptr_t)f;
}

TOMO_MOD_EXPORT int tomo_mod_init(const TomoModApi *api) {
    static const struct { uint32_t text; uint64_t size, look_at, height, distance, getter, actors, look; int reg; } V[] = {
        {0x25ce6a0, 0x71000ae1ec, 0x71019e8b7c, 0x71019e8b94, 0x7101f973e4, 0x7100861490, 0x710396c778, 0x71004116cc, 8},
        {0x256d250, 0x71000e03f0, 0x710198f7ac, 0x710198f7c4, 0x7101f3b794, 0x710082a9c4, 0x710326d9b0, 0x71004263c4, 0}};
    g_api = api;
    g_size[64] = 1;
    for (int i = 65; i < 128; i++) g_size[i] = (float)(g_size[i - 1] * 1.0258757454);     /* 5 to the power 1/63 */
    for (int i = 63; i >= 0; i--) g_size[i] = (float)(g_size[i + 1] / 1.0366329284);      /* 10 to the power 1/64 */
    if (api->version < 2) { api->log("size by height: needs a newer build of the game"); return 0; }
    for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++) {
        if (V[i].text != api->game_text_size) continue;
        g_getter = V[i].getter; g_getter_end = g_getter + 0xa0; g_actors = V[i].actors; g_look = V[i].look;
        return api->hook_at(V[i].size, on_size, (void *)(intptr_t)V[i].reg) && api->hook_at(V[i].look_at, on_look_at, 0) &&
               api->hook_at(V[i].height, on_look_at_height, 0) && api->hook_at(V[i].distance, on_distance, 0) &&
               api->hook(g_getter, on_param, 0, &g_param);
    }
    return 0;
}
