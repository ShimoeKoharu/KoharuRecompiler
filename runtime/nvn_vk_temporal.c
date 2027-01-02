/* The temporal upscaler (graphics.ini upscaler = temporal; included twice by nvn_vk_draw.c: TU_PART 1 before pass_begin, 2 after nvn_vk_post.c).
 *
 * The game draws its world into one HDR image, puts glow over it with one full-screen draw (the composite), and draws the menus on top, into
 * the same image. Here the world is drawn at resolution_scale, every frame shifted by a part of a pixel (the viewport). At the composite the
 * picture is made in the window's size from this frame and the ones before, which are moved to where things are now: the camera of both
 * frames is in the constant buffer of every draw (2496 bytes: view at 0, view-projection at 48, projection at 112), the distance in the depth
 * image. From there on the game's image IS the full-size one (the texture's image is exchanged until the frame ends), so menus are drawn sharp.
 * Things that move by themselves (residents) have no vectors: where the distance is not what the camera's motion says it was, something moved,
 * and the frames before are not used there (k_prep 3, 4); what does not fit the new frame's neighbourhood is dropped from the history.
 * upscaler = fsr2, fsr3, fsr4, dlss: the same, but the picture is made by AMD's or NVIDIA's code (upscalers.h), which gets this frame's colours,
 * distances and the motion the camera causes. One that cannot start is replaced by the program's own.
 * A frame without a composite (screens that are all menu): the next frame is drawn in the full size from its start.
 * Other games (Super Mario 3D World, Miitopia): the camera is found in their own buffers (k_cam), and the world ends where its picture is first
 * read by a pass without a distance image, or copied (the glow, the tone map; TOMO_DRAWLOG shows a game's passes, docs/NEW_GAME.md). */
#if TU_PART == 1
#define TU_HIST 2
#define TU_CUT 0.35f                                    /* of half a picture, in one frame */
static struct {
    float os; int done, native, composites, jit;                    /* os: the full size / the game's; done: the full-size images are in use this frame */
    struct { Tex *t; VTex *lo, *hi; } sw[16]; int nsw;
    struct { VTex *vt; int fmt, used; long long frame; } pool[24]; int npool;
    int have_cam, have_prev; float vp[16], prev[16]; unsigned n; float jx, jy;
    Tex *depth, *world; int layout; LONG64 frames, skipped, cuts; float znear, zfar, fovy;
} TU;
static int tu_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("SSBU_VK_TEMPORAL"); on = e ? (atoi(e) == 1 ? UP_TEMPORAL : atoi(e)) : gfx_upscaler(); if (on < UP_TEMPORAL || on >= UP_N) on = 0; } return on; }      /* 0 or UP_* */
int nvn_vk_temporal_on(void) { return tu_on(); }       /* menu.cpp: in use since the start */
static float tu_out(void) {                            /* fixed at the first use: a window resized later gets this picture enlarged or reduced */
    if (TU.os > 0) return TU.os;
    int d4[4] = {0, 0, 0, 0}; void display_fit(int sw, int sh, int dw, int dh, int out[4]);
    if (V.extent.height) display_fit(16, 9, (int)V.extent.width, (int)V.extent.height, d4);
    float s = d4[3] > 0 ? (float)d4[3] / 1080.0f : 0;
    TU.os = s < rs_scale() ? rs_scale() : s > RS_MAX ? RS_MAX : s;
    printf("nvn_vk_temporal: the world at %dx%d, the picture at %dx%d (window %ux%u)\n", (int)(1920 * rs_scale() + 0.5f), (int)(1080 * rs_scale() + 0.5f), (int)(1920 * TU.os + 0.5f), (int)(1080 * TU.os + 0.5f), V.extent.width, V.extent.height);
    return TU.os;
}
static VTex *tu_take(VTex *lo) {                       /* a full-size image of lo's format */
    for (int i = 0; i < TU.npool; i++) if (!TU.pool[i].used && TU.pool[i].fmt == (int)lo->fmt && TU.pool[i].vt->ci_usage == lo->ci_usage) { TU.pool[i].used = 1; return TU.pool[i].vt; }
    if (TU.npool == 24) return NULL;
    VTex *vt = calloc(1, sizeof *vt); VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; VkMemoryRequirements rq;
    *vt = *lo; vt->views = NULL; vt->shadow = NULL; vt->shadow_ok = 0; vt->bk = 0; vt->bk_ok = 0; vt->prev = NULL; vt->drawn = 0; vt->levels = 1;
    vt->w = (int)(1920 * TU.os + 0.5f); vt->h = (int)(1080 * TU.os + 0.5f); vt->sx = (float)vt->w / 1920.0f; vt->sy = (float)vt->h / 1080.0f; vt->rs = 1;
    ci.flags = vt->ci_flags; ci.imageType = VK_IMAGE_TYPE_2D; ci.format = vt->fmt; ci.extent.width = (uint32_t)vt->w; ci.extent.height = (uint32_t)vt->h; ci.extent.depth = 1;
    ci.mipLevels = 1; ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = vt->ci_usage; ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKC(vkCreateImage(V.device, &ci, NULL, &vt->img));
    vkGetImageMemoryRequirements(V.device, vt->img, &rq);
    vt->mem = vmem_alloc(rq, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VKC(vkBindImageMemory(V.device, vt->img, vt->mem.mem, vt->mem.off));
    vt->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    vt->next = g_vtex_all; if (g_vtex_all) g_vtex_all->prev = vt; g_vtex_all = vt; R.images_live++;
    TU.pool[TU.npool].vt = vt; TU.pool[TU.npool].fmt = (int)vt->fmt; TU.pool[TU.npool++].used = 1;
    return vt;
}
static void tu_blit(VTex *s, VTex *d) {                /* the whole picture, in the other size */
    VkImageBlit b; memset(&b, 0, sizeof b);
    b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = s->aspect; b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
    b.srcOffsets[1].x = s->w; b.srcOffsets[1].y = s->h; b.dstOffsets[1].x = d->w; b.dstOffsets[1].y = d->h; b.srcOffsets[1].z = b.dstOffsets[1].z = 1;
    vt_layout(s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); vt_layout(d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    cmd_begin();
    vkCmdBlitImage(R.cmd, s->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, rs_filter(s));
}
static int tu_class(Tex *t) { return t && !t->dead && t->b.width == 1920 && t->b.height == 1080 && nvn_front_tex_layers(t) == 1 && t->b.samples <= 1; }
static VTex *tu_swap(Tex *t, int copy) {               /* t's image is the full-size one from here to the end of the frame */
    VTex *lo = vt_get(t), *hi;
    if (!lo->rs || lo->sx > TU.os - 0.001f || TU.nsw == 16 || !(hi = tu_take(lo))) return lo;
    hi->t = t; hi->feedback = 0; hi->shadow_ok = 0;
    if (copy && lo->layout != VK_IMAGE_LAYOUT_UNDEFINED) tu_blit(lo, hi);
    pass_end();
    TU.sw[TU.nsw].t = t; TU.sw[TU.nsw].lo = lo; TU.sw[TU.nsw++].hi = hi;
    t->vk = hi; R.dyn_dirty = 1;
    return hi;
}
static void tu_back(int i) {
    Tex *t = TU.sw[i].t; VTex *hi = TU.sw[i].hi;
    t->vk = TU.sw[i].lo; hi->t = NULL;
    for (int k = 0; k < TU.npool; k++) if (TU.pool[k].vt == hi) TU.pool[k].used = 0;
    TU.sw[i] = TU.sw[--TU.nsw];
}
static void tu_drop(Tex *t) { for (int i = 0; i < TU.nsw; i++) if (TU.sw[i].t == t) { pass_end(); tu_back(i); return; } }      /* (vk_drop: the texture goes) */
/* pass_begin: once one target is the full-size image, all of the pass are */
static void tu_targets(void) {
    int any = TU.done;
    if (!TU.os) return;
    for (int i = 0; i <= R.ncol && !any; i++) { Tex *t = i < R.ncol ? R.col[i].tex : R.depth.tex; if (tu_class(t)) { VTex *v = vt_get(t); any = v->rs && v->sx > rs_scale() + 0.001f; } }
    if (any) for (int i = 0; i <= R.ncol; i++) { Tex *t = i < R.ncol ? R.col[i].tex : R.depth.tex; if (tu_class(t)) tu_swap(t, 1); }
}
static float tu_halton(unsigned i, unsigned b) { float f = 1, r = 0; while (i) { f /= (float)b; r += f * (float)(i % b); i /= b; } return r; }
static void tu_frame_end(void) {                       /* at the present */
    if (!tu_on()) return;
    while (TU.nsw) tu_back(TU.nsw - 1);
    if (TU.composites) TU.frames++; else { TU.skipped++; TU.have_prev = 0; }
    TU.native = !TU.composites; TU.done = TU.native && TU.os > 0;
    TU.composites = 0; TU.have_cam = 0; TU.depth = TU.world = NULL;
    const float r = TU.os > 0 ? TU.os / rs_scale() : 1; unsigned len = (unsigned)(8 * r * r + 0.5f); if (len < 8) len = 8;
    TU.n = (TU.n + 1) % len;
    TU.jx = tu_halton(TU.n + 1, 2) - 0.5f; TU.jy = tu_halton(TU.n + 1, 3) - 0.5f;
}
static void tu_resolve(VTex *lo, VTex *dlo, VTex *hi);
/* Where a game's shaders have the camera: the size of a vertex stage's parameter buffer, the view (3 rows of 4) and the view-projection (4 rows). */
static const struct { int size, view, vp; } k_cam[] = {{2496, 0, 48}, {576, 0, 96}, {1024, 144, 0}};      /* Tomodachi Life; Super Mario 3D World; Miitopia */
/* Unity (Super Mario RPG): a buffer that is the view-projection alone, by columns, its z from w (near) to 0 (far). Kept as the others are: z from
 * -w to w, near to far; the shaders turn the distances round (pc.j.w). */
#define TU_UNITY 9
static int tu_camera_unity(const Range *r) {
    float c[16], m[16];
    if (!r->addr || r->size != 64) return 0;
    memcpy(c, P(r->addr), sizeof c);
    for (int i = 0; i < 16; i++) m[i] = c[(i & 3) * 4 + (i >> 2)];
#define DOT3(a, b) (m[a] * m[b] + m[a + 1] * m[b + 1] + m[a + 2] * m[b + 2])
    const float sx = sqrtf(DOT3(0, 0)), sy = sqrtf(DOT3(4, 4)), a = DOT3(8, 12), b = m[11] - a * m[15];      /* z = a * w + b */
    if (!(fabsf(DOT3(12, 12) - 1) < 1e-2f) || !(sx > .05f) || !(sy > .05f) || !(fabsf(DOT3(0, 12)) < 1e-2f * sx) || !(fabsf(DOT3(4, 12)) < 1e-2f * sy) || !(fabsf(DOT3(0, 4)) < 1e-2f * sx * sy)) return 0;
#undef DOT3
    for (int i = 0; i < 3; i++) if (!(fabsf(m[8 + i] - a * m[12 + i]) < 1e-4f)) return 0;
    if (!(a < 0) || !(a > -.5f) || !(b > 0)) return 0;
    for (int i = 0; i < 4; i++) m[8 + i] = m[12 + i] - 2 * m[8 + i];
    memcpy(TU.vp, m, sizeof TU.vp);
    TU.znear = b / (1 - a); TU.zfar = -b / a; TU.fovy = 2 * atanf(1 / sy);
    return TU_UNITY;
}
static int tu_camera(const Range *r) {
    for (int k = 0; k < (int)(sizeof k_cam / sizeof k_cam[0]); k++) {
        float v[12], m[16];
        if (!r->addr || (int64_t)r->size != k_cam[k].size) continue;
        memcpy(v, (const uint8_t *)P(r->addr) + k_cam[k].view, sizeof v); memcpy(m, (const uint8_t *)P(r->addr) + k_cam[k].vp, sizeof m);
        /* a perspective camera: w is the distance along the view's third row, x and y are its first two rows, stretched */
        float e = 0, sx = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), sy = sqrtf(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]), len = v[8] * v[8] + v[9] * v[9] + v[10] * v[10];
        for (int i = 0; i < 3; i++) e += fabsf(m[12 + i] + v[8 + i]);
        if (!(e < 1e-3f) || !(fabsf(len - 1) < 1e-2f) || !(fabsf(m[15] + v[11]) <= 1e-3f * (1 + fabsf(m[15]))) || !(sx > .05f) || !(sy > .05f)) continue;
        /* z = a * (view z) + b */
        float a = -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14]), b = m[11] - a * v[11];
        if (!(a < 0) || !(b < 0) || fabsf(a + 1) < 1e-7f) continue;
        memcpy(TU.vp, m, sizeof TU.vp);
        TU.znear = b / (a - 1); TU.zfar = b / (a + 1); TU.fovy = 2 * atanf(1 / sy);
        return k + 1;
    }
    return 0;
}
/* The world is complete: the picture in the window's size, and c's image from here on. */
static void tu_finish(Tex *c) {
    TU.composites = 1;
    if (TU.native || !TU.depth) return;
    VTex *lo = vt_get(c), *dlo = vt_get(TU.depth), *hi = tu_swap(c, 0);
    tu_resolve(lo, dlo, hi);
    TU.done = 1;
    memcpy(TU.prev, TU.vp, sizeof TU.prev); TU.have_prev = 1;
}
static void tu_copy(Tex *s, Tex *d) { if (TU.layout > 1 && TU.have_cam && !TU.composites && s == TU.world && tu_class(d)) { tu_finish(s); if (!TU.native) tu_swap(d, 0); if (TU.jit) { TU.jit = 0; R.dyn_dirty = 1; } } }
static int tu_reads(const VStage *fs, const Tex *w) {      /* the draw's pixel program reads w */
    for (int i = 0; fs && i < fs->nsmp; i++) { Tex *t = NULL; View v; SamplerParams sp; int u = fs->smp[i].unit; if (u < 32 && R.nvn_tex[1][u] && (nvn_front_handle(R.tpool, R.spool, R.nvn_tex[1][u], &t, &v, &sp) & 1) && t == w) return 1; }
    return 0;
}
/* before each draw: is it the composite (then the picture is made), or is it part of the world (then it is shifted)? */
static void tu_draw(int count, const VStage *fs) {
    Tex *c = R.ncol ? R.col[0].tex : NULL, *d = R.depth.tex; int jit = 0, k;
    if (!TU.os) tu_out();
    if (!TU.composites && tu_class(d) && !(d->b.format == 0)) {
        if (R.ds & 3) {
            if (!TU.have_cam) for (int u = 0; u < 8 && !TU.have_cam; u++) if ((k = u < 3 ? tu_camera(&R.ubo[0][u]) : 0) || (k = tu_camera_unity(&R.ubo[0][u]))) { TU.layout = k; TU.have_cam = 1; TU.depth = d; }
            jit = !TU.native && TU.have_cam && d == TU.depth && count > 4;
            if (TU.layout > 1 && TU.have_cam && d == TU.depth && c && c->b.format == 0x3f && tu_class(c)) TU.world = c;
        } else if (TU.layout == 1 && TU.have_cam && c && count <= 4 && R.ncol == 1 && c->b.format == 0x3f && tu_class(c)) {
            Tex *t0 = NULL, *t1 = NULL; View v; SamplerParams sp;
            if (R.nvn_tex[1][0] && R.nvn_tex[1][1] && (nvn_front_handle(R.tpool, R.spool, R.nvn_tex[1][0], &t0, &v, &sp) & 1) && t0 == c &&
                (nvn_front_handle(R.tpool, R.spool, R.nvn_tex[1][1], &t1, &v, &sp) & 1) && t1 && t1->b.width == 480 && t1->b.height == 272 && t1->b.format == 0x3f) {
                tu_finish(c);
            }
        }
    }
    if (!TU.composites && TU.layout > 1 && TU.have_cam && TU.world && !d && c && c != TU.world && tu_reads(fs, TU.world)) tu_finish(TU.world);
    if (jit != TU.jit) { TU.jit = jit; R.dyn_dirty = 1; }
}
#else
static struct { int state; VkDescriptorSetLayout dl; VkPipelineLayout pl; VkPipeline pipe; VkDescriptorPool pool; VkDescriptorSet set[64]; unsigned iset; VkSampler nearest; PImg hist[2]; int cur; } TR;
static const char k_temporal[] =
"#version 450\n"
"layout(local_size_x = 8, local_size_y = 8) in;\n"
"layout(push_constant) uniform P { mat4 m; vec4 lo, hi, j, k; } pc;\n"      /* m: where a point of this picture was in the last; lo, hi: sizes and 1 / sizes; j: the shift, history there, distances from 1 (near) to 0; k: the last frame's shift */
"layout(binding = 0) uniform sampler2D col;\n"
"layout(binding = 1) uniform sampler2D dep;\n"
"layout(binding = 2) uniform sampler2D his;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"vec3 tm(vec3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }\n"
"vec3 it(vec3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-3); }\n"
"vec3 yc(vec3 c) { return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25))); }\n"
"vec3 rg(vec3 c) { float t = c.x - c.z; return vec3(t + c.y, c.x + c.z, t - c.y); }\n"
"vec4 hist(vec2 uv) {\n"                                /* Catmull-Rom, 5 samples */
"  vec2 p = uv * pc.hi.xy, c = floor(p - 0.5) + 0.5, f = p - c, f2 = f * f, f3 = f2 * f;\n"
"  vec2 w0 = -0.5 * f3 + f2 - 0.5 * f, w1 = 1.5 * f3 - 2.5 * f2 + 1.0, w3 = 0.5 * f3 - 0.5 * f2, w2 = 1.0 - w0 - w1 - w3, w12 = w1 + w2;\n"
"  vec2 a = (c - 1.0) * pc.hi.zw, b = (c + w2 / w12) * pc.hi.zw, d = (c + 2.0) * pc.hi.zw;\n"
"  vec4 s = textureLod(his, vec2(b.x, a.y), 0.0) * (w12.x * w0.y) + textureLod(his, vec2(a.x, b.y), 0.0) * (w0.x * w12.y) + textureLod(his, b, 0.0) * (w12.x * w12.y)\n"
"         + textureLod(his, vec2(d.x, b.y), 0.0) * (w3.x * w12.y) + textureLod(his, vec2(b.x, d.y), 0.0) * (w12.x * w3.y);\n"
"  float w = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y; return max(s / w, vec4(0.0)); }\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  vec2 uv = (vec2(g) + 0.5) * pc.hi.zw, s = uv * pc.lo.xy + pc.j.xy; ivec2 c = clamp(ivec2(floor(s)), ivec2(1), ivec2(pc.lo.xy) - 2);\n"
"  float r = pc.hi.x * pc.lo.z, ws = 0.0, near = 1.0, conf = 0.0, moved = 0.0; vec3 sum = vec3(0.0), m1 = vec3(0.0), m2 = vec3(0.0), lo = vec3(9.0), hi = vec3(-9.0);\n"
"  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { ivec2 q = c + ivec2(x, y); vec3 k = yc(tm(max(texelFetch(col, q, 0).rgb, vec3(0.0))));\n"
"    vec2 d = vec2(q) + 0.5 - s; float d2 = dot(d, d), w = exp(-2.3 * d2); sum += k * w; ws += w; m1 += k; m2 += k * k; lo = min(lo, k); hi = max(hi, k);\n"
"    conf = max(conf, exp(-1.2 * d2 * r * r)); float z = texelFetch(dep, q, 0).r; if (z < 0.0) { moved = 1.0; z = -1.0 - z; } near = min(near, z); }\n"
"  vec3 cur = clamp(sum / max(ws, 1e-5), lo, hi);\n"
"  vec4 p = pc.m * vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, near * 2.0 - 1.0, 1.0); vec2 pu = vec2(p.x, -p.y) / p.w * 0.5 + 0.5;\n"
"  float n = 0.0; vec3 o = cur;\n"
"  if (pc.j.z > 0.5 && moved < 0.5 && p.w > 0.0 && all(greaterThan(pu, vec2(0.0))) && all(lessThan(pu, vec2(1.0)))) {\n"
"    vec4 h = hist(pu); vec3 hy = yc(h.rgb); m1 /= 9.0; vec3 sd = sqrt(max(m2 / 9.0 - m1 * m1, vec3(0.0)));\n"
"    vec3 a = max(lo, m1 - 1.5 * sd), b = min(hi, m1 + 1.5 * sd), hc = clamp(hy, min(a, cur), max(b, cur));\n"
"    float off = length(hy - hc), mv = length((uv - pu) * pc.hi.xy); n = h.a * 64.0 * exp(-off * 12.0); n = min(n, mix(32.0, 10.0, clamp(mv / 12.0, 0.0, 1.0)));\n"
"    o = mix(hc, cur, clamp(conf / (n * 0.5 + conf + 1e-3), 0.02, 1.0)); }\n"
"  imageStore(dst, g, vec4(max(rg(o), vec3(0.0)), min(n + conf, 63.0) / 64.0)); }\n";
/* the picture goes into the game's image by a full-screen copy: back from the eye's scale to the game's */
static const char k_temporal_out[] =
"#version 450\n"
"layout(local_size_x = 8, local_size_y = 8) in;\n"
"layout(push_constant) uniform P { mat4 m; vec4 lo, hi, j, k; } pc;\n"
"layout(binding = 0) uniform sampler2D col;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return; vec3 c = texelFetch(col, g, 0).rgb;\n"
"  imageStore(dst, g, vec4(c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-3), 1.0)); }\n";
static VkPipeline g_tr_out; static PImg g_tr_tmp;
/* what the other upscalers are given, at the drawn size: 0 the colours, 1 the distances, 2 the motion (to where the point was, in pixels), 3 where
 * something moved by itself; 4: the distances, -1 - d where something moved, for our own. 3 and 4 read 1's pictures of this frame and the last. */
#define LOOK "vec3 look(ivec2 q) { vec3 c = max(texelFetch(col, clamp(q, ivec2(0), ivec2(pc.lo.xy) - 1), 0).rgb, vec3(0.0)); return sqrt(c / (1.0 + max(c.r, max(c.g, c.b)))); }\n"
#define MOVED "  float d = texelFetch(dep, g, 0).r, mv = 0.0; vec2 uv = (vec2(g) + 0.5 - pc.j.xy) * pc.lo.zw; vec4 p = pc.m * vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d * 2.0 - 1.0, 1.0);\n" \
"  vec2 pu = vec2(p.x, -p.y) / p.w * 0.5 + 0.5; if (pc.j.z > 0.5 && p.w > 0.0 && all(greaterThan(pu, vec2(0.0))) && all(lessThan(pu, vec2(1.0)))) {\n" \
"    ivec2 c = ivec2(floor(pu * pc.lo.xy + pc.k.xy)); float a = 0.5 - p.z / p.w * 0.5, lo = 9.0, hi = 0.0; vec3 cl = vec3(9.0), ch = vec3(0.0), k = look(g);\n"      /* 1 - distance: about near / metres, so a ratio */ \
"    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { vec4 l = texelFetch(his, clamp(c + ivec2(x, y), ivec2(0), ivec2(pc.lo.xy) - 1), 0); float z = 1.0 - l.a; lo = min(lo, z); hi = max(hi, z); cl = min(cl, l.rgb); ch = max(ch, l.rgb); }\n" \
"    if (a < lo * 0.997 - 3e-7 || a > hi * 1.003 + 3e-7) mv = 1.0;\n" \
"    vec3 off = max(max(cl - k, k - ch), vec3(0.0)); mv = max(mv, smoothstep(0.03, 0.10, max(off.r, max(off.g, off.b)))); }\n"      /* a face that slides sideways keeps its distance: its eyes and mouth are somewhere else all the same */
#define PREP(out, main) "#version 450\nlayout(local_size_x = 8, local_size_y = 8) in;\nlayout(push_constant) uniform P { mat4 m; vec4 lo, hi, j, k; } pc;\n" \
"layout(binding = 0) uniform sampler2D col;\nlayout(binding = 1) uniform sampler2D dep;\nlayout(binding = 2) uniform sampler2D his;\nlayout(binding = 3, " out ") uniform writeonly image2D dst;\n" \
LOOK "void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n" main " }\n"
static const char *const k_prep[6] = {
    PREP("rgba16f", "  vec3 c = texelFetch(col, g, 0).rgb; imageStore(dst, g, vec4(clamp(c, vec3(0.0), vec3(60000.0)), 1.0));"),
    PREP("r32f", "  imageStore(dst, g, vec4(abs(pc.j.w - texelFetch(dep, g, 0).r)));"),
    PREP("rg16f", "  vec2 uv = (vec2(g) + 0.5 - pc.j.xy) * pc.lo.zw; vec4 p = pc.m * vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, abs(pc.j.w - texelFetch(dep, g, 0).r) * 2.0 - 1.0, 1.0);\n"
         "  vec2 v = pc.j.z > 0.5 && p.w > 0.0 ? (vec2(p.x, -p.y) / p.w * 0.5 + 0.5 - uv) * pc.lo.xy : vec2(0.0); imageStore(dst, g, vec4(clamp(v, vec2(-16000.0), vec2(16000.0)), 0.0, 0.0));"),
    PREP("r32f", MOVED "  imageStore(dst, g, vec4(mv * 0.9));"), PREP("r32f", MOVED "  imageStore(dst, g, vec4(mv > 0.5 ? -1.0 - d : d));"),
    PREP("rgba32f", "  imageStore(dst, g, vec4(look(g), texelFetch(dep, g, 0).r));")};      /* kept for the next frame: how this one looks and how far away it is */
static struct { const Upscaler *u; int state, w, h, ow, oh; VkPipeline pipe[3]; PImg in[3]; LONG64 last, frames; char why[160]; } UX;      /* state: 0 not tried, 1 in use, -1 not to be had */
static struct { VkPipeline pipe[4]; PImg dep, look[2], mask; int cur; float jx, jy; } UM;      /* k_prep 1, 3, 4, 5; the distances, the looks of this frame and the last, where something moved, the last shift */
int nvn_vk_upscaler_offered(int kind) {                /* menu.cpp: shown on this system? */
#ifdef _WIN32
    return 1;
#elif defined(__linux__) && !defined(__ANDROID__)
    return kind != UP_FSR4;
#else
    return kind <= UP_TEMPORAL;
#endif
}
const char *nvn_vk_upscaler_why(void) { return UX.state < 0 ? UX.why : ""; }
static VkPipeline tr_pipe(const char *text) {
    char log[1024] = ""; uint32_t *w = NULL; size_t n = 0; VkPipeline p = VK_NULL_HANDLE;
    if (!g_glsl_to_spirv || !g_glsl_to_spirv(MX_COMPUTE, text, &w, &n, log, sizeof log)) { printf("nvn_vk_temporal: shader not accepted: %s\n", log); return p; }
    VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = n * 4; mi.pCode = w;
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.pName = "main"; ci.layout = TR.pl;
    VKC(vkCreateShaderModule(V.device, &mi, NULL, &ci.stage.module)); g_spirv_free(w);
    if (vkCreateComputePipelines(V.device, VK_NULL_HANDLE, 1, &ci, NULL, &p) != VK_SUCCESS) p = VK_NULL_HANDLE;
    vkDestroyShaderModule(V.device, ci.stage.module, NULL);
    return p;
}
static int tr_init(void) {
    if (TR.state) return TR.state > 0;
    TR.state = -1;
    if (!pp_init()) return 0;
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
    VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pi.setLayoutCount = 1; pi.pSetLayouts = &PP.dl; pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &pr;
    VKC(vkCreatePipelineLayout(V.device, &pi, NULL, &TR.pl));
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 192}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 64}};
    VkDescriptorPoolCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; di.maxSets = 64; di.poolSizeCount = 2; di.pPoolSizes = ps;
    VKC(vkCreateDescriptorPool(V.device, &di, NULL, &TR.pool));
    for (int i = 0; i < 64; i++) { VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool = TR.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &PP.dl; VKC(vkAllocateDescriptorSets(V.device, &ai, &TR.set[i])); }
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VKC(vkCreateSampler(V.device, &si, NULL, &TR.nearest));
    TR.pipe = tr_pipe(k_temporal); g_tr_out = tr_pipe(k_temporal_out);
    UM.pipe[0] = tr_pipe(k_prep[1]); UM.pipe[1] = tr_pipe(k_prep[3]); UM.pipe[2] = tr_pipe(k_prep[4]); UM.pipe[3] = tr_pipe(k_prep[5]);
    TR.state = TR.pipe && g_tr_out && UM.pipe[0] && UM.pipe[1] && UM.pipe[2] && UM.pipe[3] ? 1 : -1;
    return TR.state > 0;
}
static int inv4(const double a[16], double o[16]) {     /* Gauss-Jordan, rows */
    double m[4][8];
    for (int i = 0; i < 4; i++) for (int k = 0; k < 8; k++) m[i][k] = k < 4 ? a[i * 4 + k] : k - 4 == i;
    for (int i = 0; i < 4; i++) {
        int p = i; for (int k = i + 1; k < 4; k++) if (fabs(m[k][i]) > fabs(m[p][i])) p = k;
        if (fabs(m[p][i]) < 1e-12) return 0;
        if (p != i) for (int k = 0; k < 8; k++) { double t = m[i][k]; m[i][k] = m[p][k]; m[p][k] = t; }
        double d = m[i][i]; for (int k = 0; k < 8; k++) m[i][k] /= d;
        for (int q = 0; q < 4; q++) if (q != i) { double f = m[q][i]; for (int k = 0; k < 8; k++) m[q][k] -= f * m[i][k]; }
    }
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) o[i * 4 + k] = m[i][k + 4];
    return 1;
}
static VkImageView tr_view(VTex *vt) { EView e; eview_of(vt->t, vt, NULL, &e); for (int i = 0; i < 4; i++) e.swz[i] = (uint8_t)(i + 2); e.nlvl = 1; e.dsmode = 0; return vt_view(vt, &e, DIM_2D, 0); }
static void tr_run(VkPipeline p, VkImageView a, VkImageLayout la, VkImageView b, VkImageLayout lb, const PImg *h, const PImg *dst, const float pc[32]) {
    VkDescriptorSet set = TR.set[TR.iset++ % 64]; VkDescriptorImageInfo ii[4]; VkWriteDescriptorSet w[4]; memset(w, 0, sizeof w); memset(ii, 0, sizeof ii);
    ii[0].sampler = TR.nearest; ii[0].imageView = a; ii[0].imageLayout = la; ii[1].sampler = TR.nearest; ii[1].imageView = b; ii[1].imageLayout = lb;
    ii[2].sampler = PP.lin; ii[2].imageView = h->view; ii[2].imageLayout = VK_IMAGE_LAYOUT_GENERAL; ii[3].imageView = dst->view; ii[3].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    for (int i = 0; i < 4; i++) { w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[i].dstSet = set; w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1; w[i].pImageInfo = &ii[i]; w[i].descriptorType = i == 3 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; }
    vkUpdateDescriptorSets(V.device, 4, w, 0, NULL);
    vkCmdBindPipeline(R.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
    vkCmdBindDescriptorSets(R.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, TR.pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(R.cmd, TR.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 128, pc);
    vkCmdDispatch(R.cmd, (uint32_t)(dst->w + 7) / 8, (uint32_t)(dst->h + 7) / 8, 1);
    pp_barrier(R.cmd);
}
static void ux_off(const char *fmt) {
    if (fmt) snprintf(UX.why, sizeof UX.why, "%s", fmt);
    UX.state = -1;
    printf("nvn_vk_temporal: %s is not available: %s. The program's own upscaler is used\n", UX.u->name, UX.why);
}
static float g_ux_sign = 1;      /* SSBU_VK_SHIFT=-1, TEST ONLY: the shift told the wrong way round */
static UpImage ux_img(const PImg *p) { UpImage m = {p->img, p->view, p->fmt, p->w, p->h}; return m; }
/* the picture of hi's size in g_tr_tmp, by the chosen one; 0: make it ourselves */
static int ux_run(VkImageView a, VkImageLayout la, VkImageView b, VkImageLayout lb, int w, int h, int ow, int oh, const float pc[32]) {
    static const VkFormat fmt[3] = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_SFLOAT, VK_FORMAT_R16G16_SFLOAT};
    const int kind = tu_on();
    if (kind <= UP_TEMPORAL || UX.state < 0) return 0;
    if (UX.state && (w != UX.w || h != UX.h || ow != UX.ow || oh != UX.oh)) { vkDeviceWaitIdle(V.device); UX.u->close(); UX.state = 0; }
    if (!UX.state) {
        UpVulkan vk = {V.instance, V.gpu, V.device, (PFN_vkGetInstanceProcAddr)vkGetInstanceProcAddr, (PFN_vkGetDeviceProcAddr)vkGetDeviceProcAddr};
        if (getenv("SSBU_VK_SHIFT")) g_ux_sign = (float)atof(getenv("SSBU_VK_SHIFT"));
        UX.u = kind == UP_FSR4 ? up_fsr4() : kind == UP_DLSS ? up_dlss() : up_ffx(kind);
        for (int i = 0; i < 3; i += 2) if (!UX.pipe[i] && !(UX.pipe[i] = tr_pipe(k_prep[i]))) { ux_off("a shader was not accepted"); return 0; }
        if (!UX.u->open(&vk, w, h, ow, oh, UX.why, sizeof UX.why)) { ux_off(NULL); return 0; }
        UX.w = w; UX.h = h; UX.ow = ow; UX.oh = oh; UX.state = 1;
        printf("nvn_vk_temporal: %s in use: %dx%d to %dx%d\n", UX.u->name, w, h, ow, oh);
    }
    for (int i = 0; i < 3; i += 2) pimg(R.cmd, &UX.in[i], fmt[i], w, h);
    pp_barrier(R.cmd);
    for (int i = 0; i < 3; i += 2) tr_run(UX.pipe[i], a, la, b, lb, &UX.in[i], &UX.in[i], pc);
    tr_run(UM.pipe[1], a, la, UM.dep.view, VK_IMAGE_LAYOUT_GENERAL, &UM.look[UM.cur ^ 1], &UM.mask, pc);
    LARGE_INTEGER fq; LONG64 now = tk(); QueryPerformanceFrequency(&fq);
    float ms = UX.last ? (float)((double)(now - UX.last) * 1000.0 / (double)fq.QuadPart) : 16.7f; UX.last = now;
    UpFrame f; memset(&f, 0, sizeof f);
    f.cmd = R.cmd; f.color = ux_img(&UX.in[0]); f.depth = ux_img(&UM.dep); f.motion = ux_img(&UX.in[2]); f.moved = ux_img(&UM.mask); f.out = ux_img(&g_tr_tmp);
    f.shift_x = TU.jx * g_ux_sign; f.shift_y = TU.jy * g_ux_sign; f.znear = TU.znear; f.zfar = TU.zfar; f.fovy = TU.fovy; f.ms = ms < 1 ? 1 : ms > 100 ? 100 : ms; f.reset = pc[26] < 0.5f;
    const int ok = UX.u->run(&f);
    R.pipe_bound = NULL; R.dyn_dirty = 1;
    pp_barrier(R.cmd);
    if (!ok) { ux_off("a frame failed"); return 0; }
    UX.frames++;
    return 1;
}
/* The camera jumped: five points far away were somewhere quite different in the last frame (m: where a point of this picture
 * was). Nothing of the old pictures belongs in the new one. */
static int tu_cut(const float m[16]) {
    static const float at[5][2] = {{0, 0}, {0.6f, 0.6f}, {-0.6f, 0.6f}, {0.6f, -0.6f}, {-0.6f, -0.6f}};
    float sum = 0;
    for (int i = 0; i < 5; i++) {
        float x = at[i][0], y = at[i][1], z = 1.0f, w = m[3] * x + m[7] * y + m[11] * z + m[15], d;
        if (w < 1e-6f) return 1;                        /* behind the old camera */
        d = hypotf((m[0] * x + m[4] * y + m[8] * z + m[12]) / w - x, (m[1] * x + m[5] * y + m[9] * z + m[13]) / w - y);
        sum += d < 4 ? d : 4;
    }
    static float last; float was = last; last = sum / 5;
    return last > TU_CUT || (last > 0.05f && last > 6 * (was + 0.005f));      /* or out of stillness */
}
static void tu_resolve(VTex *lo, VTex *dlo, VTex *hi) {
    pass_end();
    if (!tr_init()) { if (hi != lo) tu_blit(lo, hi); return; }
    float pc[32]; double vp[16], iv[16];
    memset(pc, 0, sizeof pc);
    for (int i = 0; i < 16; i++) vp[i] = TU.vp[i];
    int ok = TU.have_prev && inv4(vp, iv);
    if (ok) for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { double s = 0; for (int k = 0; k < 4; k++) s += (double)TU.prev[r * 4 + k] * iv[k * 4 + c]; pc[c * 4 + r] = (float)s; }
    if (ok && tu_cut(pc)) { ok = 0; TU.cuts++; }
    pc[16] = (float)lo->w; pc[17] = (float)lo->h; pc[18] = 1.0f / pc[16]; pc[19] = 1.0f / pc[17]; pc[20] = (float)hi->w; pc[21] = (float)hi->h; pc[22] = 1.0f / pc[20]; pc[23] = 1.0f / pc[21];
    pc[24] = TU.jx; pc[25] = TU.jy; pc[26] = (float)ok; pc[27] = TU.layout == TU_UNITY;
    vt_layout(lo, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); vt_layout(dlo, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    VkImageView a = tr_view(lo), b = tr_view(dlo);
    cmd_begin();
    PImg *h = &TR.hist[TR.cur], *o = &TR.hist[TR.cur ^ 1];
    pimg(R.cmd, h, VK_FORMAT_R16G16B16A16_SFLOAT, hi->w, hi->h); pimg(R.cmd, o, VK_FORMAT_R16G16B16A16_SFLOAT, hi->w, hi->h); pimg(R.cmd, &g_tr_tmp, VK_FORMAT_R16G16B16A16_SFLOAT, hi->w, hi->h);
    for (int i = 0; i < 2; i++) pimg(R.cmd, &UM.look[i], VK_FORMAT_R32G32B32A32_SFLOAT, lo->w, lo->h);
    pimg(R.cmd, &UM.dep, VK_FORMAT_R32_SFLOAT, lo->w, lo->h);
    pimg(R.cmd, &UM.mask, VK_FORMAT_R32_SFLOAT, lo->w, lo->h);
    pp_barrier(R.cmd);
    pc[28] = UM.jx; pc[29] = UM.jy; UM.jx = TU.jx; UM.jy = TU.jy; UM.cur ^= 1;
    tr_run(UM.pipe[0], a, lo->layout, b, dlo->layout, h, &UM.dep, pc);
    tr_run(UM.pipe[3], a, lo->layout, UM.dep.view, VK_IMAGE_LAYOUT_GENERAL, h, &UM.look[UM.cur], pc);
    if (!ux_run(a, lo->layout, b, dlo->layout, lo->w, lo->h, hi->w, hi->h, pc)) {
        tr_run(UM.pipe[2], a, lo->layout, UM.dep.view, VK_IMAGE_LAYOUT_GENERAL, &UM.look[UM.cur ^ 1], &UM.mask, pc);
        tr_run(TR.pipe, a, lo->layout, UM.mask.view, VK_IMAGE_LAYOUT_GENERAL, h, o, pc);
        tr_run(g_tr_out, o->view, VK_IMAGE_LAYOUT_GENERAL, b, dlo->layout, h, &g_tr_tmp, pc);
        TR.cur ^= 1;
    }
    vt_layout(hi, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    cmd_begin();
    VkImageBlit bl; memset(&bl, 0, sizeof bl); bl.srcSubresource.aspectMask = bl.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bl.srcSubresource.layerCount = bl.dstSubresource.layerCount = 1;
    bl.srcOffsets[1].x = bl.dstOffsets[1].x = hi->w; bl.srcOffsets[1].y = bl.dstOffsets[1].y = hi->h; bl.srcOffsets[1].z = bl.dstOffsets[1].z = 1;
    vkCmdBlitImage(R.cmd, g_tr_tmp.img, VK_IMAGE_LAYOUT_GENERAL, hi->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
    R.pipe_bound = NULL;
}
static void tr_shutdown(void) {
    if (!TU.frames && !TR.state) return;
    printf("nvn_vk_temporal: %lld pictures made from several frames, %lld frames drawn in the full size (menus), %lld camera cuts\n", (long long)TU.frames, (long long)TU.skipped, (long long)TU.cuts);
    if (UX.state > 0) { UX.u->close(); printf("nvn_vk_temporal: %s: %lld pictures\n", UX.u->name, (long long)UX.frames); }
    for (int i = 0; i < 3; i++) { if (UX.pipe[i]) vkDestroyPipeline(V.device, UX.pipe[i], NULL); if (UM.pipe[i]) vkDestroyPipeline(V.device, UM.pipe[i], NULL); }
    if (UM.pipe[3]) vkDestroyPipeline(V.device, UM.pipe[3], NULL);
    for (int i = 0; i < 10; i++) { PImg *p = i < 2 ? &TR.hist[i] : i == 2 ? &g_tr_tmp : i < 6 ? &UX.in[i - 3] : i < 8 ? &UM.look[i - 6] : i == 8 ? &UM.dep : &UM.mask; if (p->img) { vkDestroyImageView(V.device, p->view, NULL); vkDestroyImage(V.device, p->img, NULL); vmem_free(p->mem); } }
    if (TR.pipe) vkDestroyPipeline(V.device, TR.pipe, NULL); if (g_tr_out) vkDestroyPipeline(V.device, g_tr_out, NULL);
    if (TR.nearest) vkDestroySampler(V.device, TR.nearest, NULL); if (TR.pool) vkDestroyDescriptorPool(V.device, TR.pool, NULL); if (TR.pl) vkDestroyPipelineLayout(V.device, TR.pl, NULL);
}
#endif
