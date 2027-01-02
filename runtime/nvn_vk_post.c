/* The finished picture on its way to the window (included by nvn_vk_draw.c, render thread only):
 *   upscaler = fsr:            AMD FidelityFX Super Resolution 1 (EASU) enlarges a picture that is smaller than the window,
 *   sharpness > 0:             its sharpening pass (RCAS), at any scale,
 *   frame_generation = on:     pictures made between the game's 60 a second, one for every refresh of a faster monitor.
 * With none of them wanted the present stays the plain blit of vk_present2; so it does when anything here is not possible.
 *
 * EASU and RCAS are written after AMD's ffx_fsr1.h (Copyright (C) 2021-2024 Advanced Micro Devices, Inc., MIT licence:
 * docs/third_party/FSR1-LICENSE.txt). Motion search and in-between pictures (k_flow, k_median) are written after
 * Hookshot's fg_*.comp (github.com/ItsNotRexed/Hookshot, GPL-3.0, as this program).
 *
 * All the images are RGBA8 UNORM and stay in the GENERAL layout: the picture is worked on as it is stored (gamma coded, what
 * FSR 1 wants), and copied, not blitted, to the window's image, so an sRGB swapchain converts nothing. */
typedef struct { VkImage img; VMem mem; VkImageView view; VkFormat fmt; int w, h; } PImg;
enum { PP_SCALE, PP_EASU, PP_RCAS, PP_QUARTER, PP_HALF, PP_FLOW, PP_STEP, PP_MEDIAN, PP_REFINE, PP_JUDGE, PP_SYNTH, PP_N };
#define PP_SETS 512                                     /* given out in turn: about 25 a frame, so one is used again after 20 frames (NSLOT submissions are waited for long before) */
#define FG_RING 4
#define FG_CMDS 4
static struct {
    int state;                                          /* 0 not made, 1 ready, -1 not possible here */
    VkDescriptorSetLayout dl; VkPipelineLayout pl; VkPipeline pipe[PP_N]; VkSampler lin; VkDescriptorPool pool;
    VkDescriptorSet set[PP_SETS]; unsigned iset;
    PImg in, mid, out;
} PP;
static struct {
    struct { PImg pic, small[3], flow; double t; int gap; } ring[FG_RING];      /* t: when the picture is due, seconds; gap: the game stood still before it */
    PImg raw[3], med[3], fine;                          /* ring.small: the picture at 1/4, 1/8 and 1/16; the vectors found in each, before the median and after it; fine: one per 8x8 from the whole pictures, ring.flow: judged */
    int64_t n;                                          /* pictures taken so far; the newest is ring[(n - 1) % FG_RING] */
    int have, srgb;                                     /* how many of them follow one another */
    double period, arrived, shown_c;
    VkCommandPool pool; VkCommandBuffer cmd[FG_CMDS]; VkFence fence[FG_CMDS]; VkSemaphore acq[FG_CMDS]; int pending[FG_CMDS], icmd;
    LONG64 made, real, skipped, game;
} FG;

static const char k_pp_head[] =
"#version 450\n"
"layout(local_size_x = 8, local_size_y = 8) in;\n"
"layout(push_constant) uniform P { vec4 a; vec4 b; } pc;\n";
/* b.x: 1 = the window's images are BGRA: the bytes are put in that order */
static const char k_scale[] =
"layout(binding = 0) uniform sampler2D src;\n"
"layout(binding = 3, rgba8) uniform writeonly image2D dst;\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy), d = imageSize(dst); if (any(greaterThanEqual(g, d))) return;\n"
"  vec3 c = textureLod(src, (vec2(g) + 0.5) / vec2(d), 0.0).rgb; imageStore(dst, g, vec4(pc.b.x > 0.5 ? c.bgr : c, 1.0)); }\n";
static const char k_easu[] =
"layout(binding = 0) uniform sampler2D src;\n"
"layout(binding = 3, rgba8) uniform writeonly image2D dst;\n"
"void tap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c) {\n"
"  vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len;\n"
"  float d2 = min(dot(v, v), clp), wB = 0.4 * d2 - 1.0, wA = lob * d2 - 1.0;\n"
"  wB *= wB; wA *= wA; wB = 1.5625 * wB - 0.5625; float w = wB * wA; aC += c * w; aW += w; }\n"
"void edge(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {\n"
"  float dc = lD - lC, cb = lC - lB, lx = max(abs(dc), abs(cb)), dx = lD - lB; dir.x += dx * w;\n"
"  lx = lx > 0.0 ? clamp(abs(dx) / lx, 0.0, 1.0) : 0.0; len += lx * lx * w;\n"
"  float ec = lE - lC, ca = lC - lA, ly = max(abs(ec), abs(ca)), dy = lE - lA; dir.y += dy * w;\n"
"  ly = ly > 0.0 ? clamp(abs(dy) / ly, 0.0, 1.0) : 0.0; len += ly * ly * w; }\n"
"void main() { ivec2 ip = ivec2(gl_GlobalInvocationID.xy), od = imageSize(dst); if (any(greaterThanEqual(ip, od))) return;\n"
"  vec2 is = vec2(textureSize(src, 0)), r = is / vec2(od), px = 1.0 / is;\n"
"  vec2 pp = vec2(ip) * r + 0.5 * r - 0.5, fp = floor(pp); pp -= fp;\n"
"  vec2 p0 = fp * px + vec2(px.x, -px.y), p1 = p0 + vec2(-px.x, 2.0 * px.y), p2 = p0 + vec2(px.x, 2.0 * px.y), p3 = p0 + vec2(0.0, 4.0 * px.y);\n"
"  vec4 r0 = textureGather(src, p0, 0), g0 = textureGather(src, p0, 1), b0 = textureGather(src, p0, 2);\n"
"  vec4 r1 = textureGather(src, p1, 0), g1 = textureGather(src, p1, 1), b1 = textureGather(src, p1, 2);\n"
"  vec4 r2 = textureGather(src, p2, 0), g2 = textureGather(src, p2, 1), b2 = textureGather(src, p2, 2);\n"
"  vec4 r3 = textureGather(src, p3, 0), g3 = textureGather(src, p3, 1), b3 = textureGather(src, p3, 2);\n"
"  vec4 l0 = 0.5 * (r0 + b0) + g0, l1 = 0.5 * (r1 + b1) + g1, l2 = 0.5 * (r2 + b2) + g2, l3 = 0.5 * (r3 + b3) + g3;\n"
"  float b = l0.x, c = l0.y, i = l1.x, j = l1.y, f = l1.z, e = l1.w, k = l2.x, l = l2.y, h = l2.z, g = l2.w, o = l3.z, n = l3.w;\n"
"  vec2 dir = vec2(0.0); float len = 0.0;\n"
"  edge(dir, len, (1.0 - pp.x) * (1.0 - pp.y), b, e, f, g, j); edge(dir, len, pp.x * (1.0 - pp.y), c, f, g, h, k);\n"
"  edge(dir, len, (1.0 - pp.x) * pp.y, f, i, j, k, n); edge(dir, len, pp.x * pp.y, g, j, k, l, o);\n"
"  float d2 = dot(dir, dir); bool z = d2 < 1.0 / 32768.0; dir = z ? vec2(1.0, 0.0) : dir * inversesqrt(d2);\n"
"  len *= 0.5; len *= len; float st = 1.0 / max(abs(dir.x), abs(dir.y));\n"
"  vec2 l22 = vec2(1.0 + (st - 1.0) * len, 1.0 - 0.5 * len); float lob = 0.5 - 0.29 * len, clp = 1.0 / lob;\n"
"  vec3 cf = vec3(r1.z, g1.z, b1.z), cj = vec3(r1.y, g1.y, b1.y), cg = vec3(r2.w, g2.w, b2.w), ck = vec3(r2.x, g2.x, b2.x);\n"
"  vec3 mn = min(min(cf, cg), min(cj, ck)), mx = max(max(cf, cg), max(cj, ck)), aC = vec3(0.0); float aW = 0.0;\n"
"#define T(x, y, col) tap(aC, aW, vec2(x, y) - pp, dir, l22, lob, clp, col);\n"
"  T(0.0, -1.0, vec3(r0.x, g0.x, b0.x)) T(1.0, -1.0, vec3(r0.y, g0.y, b0.y)) T(-1.0, 1.0, vec3(r1.x, g1.x, b1.x)) T(0.0, 1.0, cj) T(0.0, 0.0, cf)\n"
"  T(-1.0, 0.0, vec3(r1.w, g1.w, b1.w)) T(1.0, 1.0, ck) T(2.0, 1.0, vec3(r2.y, g2.y, b2.y)) T(2.0, 0.0, vec3(r2.z, g2.z, b2.z)) T(1.0, 0.0, cg)\n"
"  T(1.0, 2.0, vec3(r3.z, g3.z, b3.z)) T(0.0, 2.0, vec3(r3.w, g3.w, b3.w))\n"
"  vec3 q = clamp(aC / aW, mn, mx); imageStore(dst, ip, vec4(pc.b.x > 0.5 ? q.bgr : q, 1.0)); }\n";
/* a.x: the lobe's strength, 0..1 */
static const char k_rcas[] =
"layout(binding = 0) uniform sampler2D src;\n"
"layout(binding = 3, rgba8) uniform writeonly image2D dst;\n"
"vec3 at(ivec2 p) { return texelFetch(src, clamp(p, ivec2(0), textureSize(src, 0) - 1), 0).rgb; }\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  vec3 b = at(g + ivec2(0, -1)), d = at(g + ivec2(-1, 0)), e = at(g), f = at(g + ivec2(1, 0)), h = at(g + ivec2(0, 1));\n"
"  vec3 mn = min(min(b, d), min(f, h)), mx = max(max(b, d), max(f, h));\n"
"  vec3 lo = min(mn, e) / max(4.0 * mx, vec3(1e-4)), hi = (1.0 - max(mx, e)) / min(4.0 * mn - 4.0, vec3(-1e-4));\n"
"  vec3 lb = max(-lo, hi); float lobe = clamp(max(lb.r, max(lb.g, lb.b)), -0.1875, 0.0) * pc.a.x;\n"
"  vec3 c = clamp((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), 0.0, 1.0);\n"
"  imageStore(dst, g, vec4(pc.b.x > 0.5 ? c.bgr : c, 1.0)); }\n";
/* ---- how things moved from one picture to the next: from a small copy of both to a large one, so that a fast walk past a
 * house (100 pixels and more in a picture) is found as surely as a slow one. All positions are those half-way between the two. */
static const char k_quarter[] =                         /* quarter size: the mean colour of 4x4 pixels */
"layout(binding = 0) uniform sampler2D src;\n"
"layout(binding = 3, rgba8) uniform writeonly image2D dst;\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  vec2 px = 1.0 / vec2(textureSize(src, 0)); vec3 s = vec3(0.0);\n"
"  for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) s += textureLod(src, (vec2(g * 4 + ivec2(x, y) * 2) + 1.0) * px, 0.0).rgb;\n"
"  imageStore(dst, g, vec4(s * 0.25, 1.0)); }\n";
static const char k_half[] =
"layout(binding = 0) uniform sampler2D src;\n"
"layout(binding = 3, rgba8) uniform writeonly image2D dst;\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  imageStore(dst, g, textureLod(src, (vec2(g * 2) + 1.0) / vec2(textureSize(src, 0)), 0.0)); }\n";
static const char k_flow[] =                            /* 1/16 size: one vector per 32x32 pixels, every one of up to 192 x 128 pixels tried */
"layout(binding = 0) uniform sampler2D la;\n"
"layout(binding = 1) uniform sampler2D lb;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"const vec3 W = vec3(0.35, 0.45, 0.2);\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  vec2 D = vec2(textureSize(la, 0)), c = vec2(g * 2) + 1.0, bv = vec2(0.0); float best = 1e9;\n"
"  for (int dy = -8; dy <= 8; dy++) for (int dx = -12; dx <= 12; dx++) { vec2 v = vec2(dx, dy);\n"
"    float sad = 0.05 * length(v) + (dx != 0 || dy != 0 ? 0.1 : 0.0);\n"      /* a vector must earn its length: a flat sky matches anywhere */
"    for (int i = 0; i < 36; i++) { vec2 q = c + vec2(i % 6, i / 6) - 2.5; sad += dot(abs(textureLod(la, (q - 0.5 * v) / D, 0.0).rgb - textureLod(lb, (q + 0.5 * v) / D, 0.0).rgb), W); }\n"
"    if (sad < best) { best = sad; bv = v; } }\n"
"  imageStore(dst, g, vec4(bv * 16.0, best / 36.0, 1.0)); }\n";
/* a.x: how many pixels one of this size's stands for. One vector per 2x2 of them: the best of those found around it at half the size, and none, then steps of 1 and 1/2. */
static const char k_step[] =
"layout(binding = 0) uniform sampler2D la;\n"
"layout(binding = 1) uniform sampler2D lb;\n"
"layout(binding = 2) uniform sampler2D flow;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"vec2 c, D; const vec3 W = vec3(0.35, 0.45, 0.2);\n"
"float sad(vec2 v) { float s = 0.03 * length(v);\n"
"  for (int i = 0; i < 36; i++) { vec2 q = c + vec2(i % 6, i / 6) - 2.5; s += dot(abs(textureLod(la, (q - 0.5 * v) / D, 0.0).rgb - textureLod(lb, (q + 0.5 * v) / D, 0.0).rgb), W); }\n"
"  return s; }\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  D = vec2(textureSize(la, 0)); c = vec2(g * 2) + 1.0; ivec2 fl = textureSize(flow, 0) - 1, h = g / 2; vec2 bv = vec2(0.0); float best = sad(bv) - 0.1;\n"
"  for (int i = 0; i < 9; i++) { vec2 v = texelFetch(flow, clamp(h + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), fl), 0).xy / pc.a.x; if (v != bv) { float s = sad(v); if (s < best) { best = s; bv = v; } } }\n"
"  if (best > 0.15) for (float st = 1.0; st > 0.4; st *= 0.5) { vec2 m = bv;\n"
"    for (int i = 0; i < 9; i++) if (i != 4) { vec2 v = m + st * vec2(i % 3 - 1, i / 3 - 1); float s = sad(v); if (s < best) { best = s; bv = v; } } }\n"
"  imageStore(dst, g, vec4(bv * pc.a.x, best / 36.0, 1.0)); }\n";
static const char k_median[] =
"layout(binding = 0) uniform sampler2D src;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy), d = imageSize(dst); if (any(greaterThanEqual(g, d))) return; vec4 f[9]; float best = 1e9; int k = 4;\n"      /* the one of the nine nearest to all the others: never a vector nobody has */
"  for (int i = 0; i < 9; i++) f[i] = texelFetch(src, clamp(g + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), d - 1), 0);\n"
"  for (int i = 0; i < 9; i++) { float s = i == 4 ? -4.0 : 0.0; for (int j = 0; j < 9; j++) s += min(distance(f[i].xy, f[j].xy), 64.0); if (s < best) { best = s; k = i; } }\n"
"  imageStore(dst, g, f[k]); }\n";
/* One vector per 8x8 pixels, to a quarter of a pixel, from the whole pictures. z: how badly it fits (0..1, the mean difference). */
static const char k_refine[] =
"layout(binding = 0) uniform sampler2D fa;\n"
"layout(binding = 1) uniform sampler2D fb;\n"
"layout(binding = 2) uniform sampler2D flow;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"vec2 pos, D; const vec3 W = vec3(0.35, 0.45, 0.2);\n"
"float sad(vec2 v) { float s = 0.0;\n"
"  for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++) { vec2 q = pos + vec2(x, y) * 2.0;\n"
"    s += dot(abs(textureLod(fa, (q - 0.5 * v) / D, 0.0).rgb - textureLod(fb, (q + 0.5 * v) / D, 0.0).rgb), W); }\n"
"  return s + 0.004 * length(v); }\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy); if (any(greaterThanEqual(g, imageSize(dst)))) return;\n"
"  D = vec2(textureSize(fa, 0)); pos = vec2(g) * 8.0 + 4.0; ivec2 fl = textureSize(flow, 0) - 1;\n"
"  vec2 bv = vec2(0.0); float best = sad(bv) - 0.05;\n"
"  const ivec2 n[5] = ivec2[5](ivec2(0), ivec2(1, 0), ivec2(0, 1), ivec2(-1, 0), ivec2(0, -1));\n"
"  for (int i = 0; i < 5; i++) { vec2 v = texelFetch(flow, clamp(g + n[i], ivec2(0), fl), 0).xy; if (v != bv) { float s = sad(v); if (s < best) { best = s; bv = v; } } }\n"
"  if (best > 0.1) for (float st = 1.0; st > 0.2; st *= 0.5) { vec2 c = bv;\n"
"    for (int i = 0; i < 9; i++) if (i != 4) { vec2 v = c + st * vec2(i % 3 - 1, i / 3 - 1); float s = sad(v); if (s < best) { best = s; bv = v; } } }\n"
"  imageStore(dst, g, vec4(bv, best / 49.0, 1.0)); }\n";
/* What the vectors are worth. z: how badly they fit around here; w: 1 = most of the picture was found again in the other,
 * 0 = hardly anything was: the camera jumped, and there is nothing in between to make. */
static const char k_judge[] =
"layout(binding = 0) uniform sampler2D flow;\n"
"layout(binding = 3, rgba16f) uniform writeonly image2D dst;\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy), d = imageSize(dst); if (any(greaterThanEqual(g, d))) return; float bad = 0.0, near = 0.0;\n"
"  for (int y = 0; y < 12; y++) for (int x = 0; x < 20; x++) bad += smoothstep(0.03, 0.08, texelFetch(flow, ivec2((vec2(x, y) + 0.5) * vec2(d) / vec2(20.0, 12.0)), 0).z);\n"
"  for (int i = 0; i < 9; i++) near += texelFetch(flow, clamp(g + (ivec2(i % 3, i / 3) - 1) * 2, ivec2(0), d - 1), 0).z;\n"
"  imageStore(dst, g, vec4(texelFetch(flow, g, 0).xy, near / 9.0, bad < 92.0 ? 1.0 : 0.0)); }\n";
/* a.x: the moment, 0 = the older picture, 1 = the newer. Each pixel is carried along the vector of its block or along a
 * neighbour's, if that one fits it clearly better; what stands still in front of something moving (a button, a line of text)
 * stands still, and what it hides in one picture is taken from the other. Where nothing fits the nearer picture shows as it is. */
static const char k_synth[] =
"layout(binding = 0) uniform sampler2D fa;\n"
"layout(binding = 1) uniform sampler2D fb;\n"
"layout(binding = 2) uniform sampler2D flow;\n"
"layout(binding = 3, rgba8) uniform writeonly image2D dst;\n"
"vec2 pos, D; float t; ivec2 fl;\n"
"float gap(vec3 x, vec3 y) { vec3 d = abs(x - y); return max(d.r, max(d.g, d.b)); }\n"
"vec3 A(vec2 v, vec2 o) { return textureLod(fa, (pos + o - t * v) / D, 0.0).rgb; }\n"
"vec3 B(vec2 v, vec2 o) { return textureLod(fb, (pos + o + (1.0 - t) * v) / D, 0.0).rgb; }\n"
"float cost(vec2 v) { float s = 0.0; const vec2 o[13] = vec2[13](vec2(0), vec2(1.5, 0.5), vec2(-1.5, -0.5), vec2(-0.5, 1.5), vec2(0.5, -1.5), vec2(4.0, 0.5), vec2(-4.0, -0.5), vec2(0.5, 4.0), vec2(-0.5, -4.0), vec2(0.7*4.0, 0.7*4.0), vec2(-0.7*4.0, 0.7*4.0), vec2(0.7*4.0, -0.7*4.0), vec2(-0.7*4.0, -0.7*4.0));\n"
"  for (int i = 0; i < 13; i++) s += (i < 5 ? 0.11 : 0.05625) * gap(A(v, o[i]), B(v, o[i])); return s; }\n"
"vec4 at(vec2 p) { return texelFetch(flow, clamp(ivec2(p / 8.0), ivec2(0), fl), 0); }\n"
"bool still(vec2 p) { ivec2 g = ivec2(floor(p)), d = ivec2(D) - 1; if (gap(texelFetch(fa, clamp(g, ivec2(0), d), 0).rgb, texelFetch(fb, clamp(g, ivec2(0), d), 0).rgb) > 0.012) return false; int n = 0;\n"
"  for (int i = 0; i < 9; i++) { ivec2 o = clamp(g + ivec2(i % 3, i / 3) - 1, ivec2(0), d); if (gap(texelFetch(fa, o, 0).rgb, texelFetch(fb, o, 0).rgb) < 0.016) n++; } return n >= 4; }\n"
"void main() { ivec2 g = ivec2(gl_GlobalInvocationID.xy), d = imageSize(dst); if (any(greaterThanEqual(g, d))) return; t = pc.a.x; vec3 c;\n"
"  pos = vec2(g) + 0.5; D = vec2(d); fl = textureSize(flow, 0) - 1; vec4 f = at(pos); f = at(pos + (0.5 - t) * f.xy); { vec4 q = textureLod(flow, pos / (8.0 * vec2(fl + 1)), 0.0); if (distance(q.xy, f.xy) < 3.0) f.xy = q.xy; }\n"
"  if (t <= 0.0 || (f.w <= 0.0 && t <= 0.5)) c = texelFetch(fa, g, 0).rgb; else if (t >= 1.0 || f.w <= 0.0) c = texelFetch(fb, g, 0).rgb; else {\n"
"    vec3 a0 = texelFetch(fa, g, 0).rgb, b0 = texelFetch(fb, g, 0).rgb; vec2 v = f.xy; float best = cost(v);\n"
"    const vec2 n[16] = vec2[16](vec2(8, 0), vec2(-8, 0), vec2(0, 8), vec2(0, -8), vec2(14, 14), vec2(-14, 14), vec2(14, -14), vec2(-14, -14), vec2(32, 0), vec2(-32, 0), vec2(0, 32), vec2(0, -32), vec2(50, 24), vec2(-50, 24), vec2(50, -24), vec2(-50, -24));\n"
"    for (int i = 0; i < 16; i++) { vec2 w = at(pos + n[i]).xy; float q = distance(w, f.xy);\n"
"      if (q > 0.5 && (i < 8 || best > 0.03)) { float s = cost(w) + (i < 8 ? 0.01 : 0.02); if (s < best) { best = s; v = w; } } }\n"
"    { float s = cost(vec2(0.0)) + 0.01; if (s < best) { best = s; v = vec2(0.0); } }\n"
"    vec3 a = A(v, vec2(0.0)), b = B(v, vec2(0.0)); float wb = mix(t, t <= 0.5 ? 0.0 : 1.0, smoothstep(0.03, 0.10, best));\n"
"    if (best > 0.03 && dot(f.xy, f.xy) > 1.0) { bool ha = still(pos - t * f.xy), hb = still(pos + (1.0 - t) * f.xy);\n"      /* what moves is behind what stands still in one of the two: taken from the other */
"      if (ha != hb && !still(pos)) { v = f.xy; a = A(v, vec2(0.0)); b = B(v, vec2(0.0)); wb = ha ? 1.0 : 0.0; best = 0.0; } }\n"
"    c = mix(mix(a, b, wb), t <= 0.5 ? a0 : b0, smoothstep(0.10, 0.25, best));\n"
"    if (dot(v, v) > 1.0 && still(pos) && max(gap(a0, textureLod(fb, (pos + v) / D, 0.0).rgb), gap(b0, textureLod(fa, (pos - v) / D, 0.0).rgb)) > 0.06) c = a0;\n"
"  }\n"
"  imageStore(dst, g, vec4(pc.b.x > 0.5 ? c.bgr : c, 1.0)); }\n";

void display_fit(int sw, int sh, int dw, int dh, int out[4]);
static VkFormat pp_unorm(VkFormat f) {                  /* the plain view of an 8-bit picture, 0: not one */
    if (f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_R8G8B8A8_SRGB) return VK_FORMAT_R8G8B8A8_UNORM;
    if (f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_B8G8R8A8_SRGB) return VK_FORMAT_B8G8R8A8_UNORM;
    return VK_FORMAT_UNDEFINED;
}
static int pp_init(void) {
    static const char *const body[PP_N] = {k_scale, k_easu, k_rcas, k_quarter, k_half, k_flow, k_step, k_median, k_refine, k_judge, k_synth};
    if (PP.state) return PP.state > 0;
    PP.state = -1;
    if (!fmt_supported(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) ||
        !fmt_supported(VK_FORMAT_R16_SFLOAT, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || !fmt_supported(VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        printf("nvn_vk_post: this GPU cannot write the picture formats: no upscaler, no frame generation\n"); return 0;
    }
    VkDescriptorSetLayoutBinding b[4]; memset(b, 0, sizeof b);
    for (int i = 0; i < 4; i++) { b[i].binding = (uint32_t)i; b[i].descriptorType = i == 3 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT; }
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = 4; li.pBindings = b;
    VKC(vkCreateDescriptorSetLayout(V.device, &li, NULL, &PP.dl));
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 32};
    VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pi.setLayoutCount = 1; pi.pSetLayouts = &PP.dl; pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &pr;
    VKC(vkCreatePipelineLayout(V.device, &pi, NULL, &PP.pl));
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VKC(vkCreateSampler(V.device, &si, NULL, &PP.lin));
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, PP_SETS * 3}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, PP_SETS}};
    VkDescriptorPoolCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; di.maxSets = PP_SETS; di.poolSizeCount = 2; di.pPoolSizes = ps;
    VKC(vkCreateDescriptorPool(V.device, &di, NULL, &PP.pool));
    for (int i = 0; i < PP_SETS; i++) { VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool = PP.pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &PP.dl; VKC(vkAllocateDescriptorSets(V.device, &ai, &PP.set[i])); }
    for (int i = 0; i < PP_N; i++) {
        static char text[8192]; char log[1024] = ""; uint32_t *w = NULL; size_t n = 0;
        snprintf(text, sizeof text, "%s%s", k_pp_head, body[i]);
        if (!g_glsl_to_spirv || !g_glsl_to_spirv(MX_COMPUTE, text, &w, &n, log, sizeof log)) { printf("nvn_vk_post: shader %d was not accepted (no upscaler, no frame generation): %s\n", i, log); return 0; }
        VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = n * 4; mi.pCode = w;
        VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.pName = "main"; ci.layout = PP.pl;
        VKC(vkCreateShaderModule(V.device, &mi, NULL, &ci.stage.module));
        g_spirv_free(w);
        VkResult r = vkCreateComputePipelines(V.device, VK_NULL_HANDLE, 1, &ci, NULL, &PP.pipe[i]);
        vkDestroyShaderModule(V.device, ci.stage.module, NULL);
        if (r != VK_SUCCESS) { printf("nvn_vk_post: pipeline %d: %s (no upscaler, no frame generation)\n", i, vk_result_name(r)); return 0; }
    }
    PP.state = 1;
    return 1;
}
static void pp_barrier(VkCommandBuffer c) {             /* everything before is finished and seen by everything after */
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER}; b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    VkFlags s = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    vkCmdPipelineBarrier(c, s, s, 0, 1, &b, 0, NULL, 0, NULL);
}
/* The image in this size (made again when it changed: rare, the GPU is waited for) and in the GENERAL layout. fmt: the image's, seen as its plain one. */
static void pimg(VkCommandBuffer c, PImg *p, VkFormat fmt, int w, int h) {
    if (p->img && p->w == w && p->h == h && p->fmt == fmt) return;
    if (p->img) { vkDeviceWaitIdle(V.device); vkDestroyImageView(V.device, p->view, NULL); vkDestroyImage(V.device, p->img, NULL); vmem_free(p->mem); }
    memset(p, 0, sizeof *p); p->fmt = fmt; p->w = w; p->h = h;
    VkFormat plain = pp_unorm(fmt) ? pp_unorm(fmt) : fmt; int storage = fmt == VK_FORMAT_R8G8B8A8_UNORM || !pp_unorm(fmt);
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; VkMemoryRequirements rq;
    ci.flags = plain != fmt ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0; ci.imageType = VK_IMAGE_TYPE_2D; ci.format = fmt;
    ci.extent.width = (uint32_t)w; ci.extent.height = (uint32_t)h; ci.extent.depth = 1; ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (storage ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
    VKC(vkCreateImage(V.device, &ci, NULL, &p->img));
    vkGetImageMemoryRequirements(V.device, p->img, &rq);
    p->mem = vmem_alloc(rq, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VKC(vkBindImageMemory(V.device, p->img, p->mem.mem, p->mem.off));
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vi.image = p->img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = plain;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
    VKC(vkCreateImageView(V.device, &vi, NULL, &p->view));
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.newLayout = VK_IMAGE_LAYOUT_GENERAL; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = p->img; b.subresourceRange = vi.subresourceRange; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}
static void pp_run(VkCommandBuffer c, int which, const PImg *s0, const PImg *s1, const PImg *s2, const PImg *dst, float a, int bgr) {
    const PImg *s[3] = {s0, s1 ? s1 : s0, s2 ? s2 : s0};
    VkDescriptorSet set = PP.set[PP.iset++ % PP_SETS]; VkDescriptorImageInfo ii[4]; VkWriteDescriptorSet w[4];
    memset(w, 0, sizeof w);
    for (int i = 0; i < 4; i++) {
        ii[i].sampler = PP.lin; ii[i].imageView = i < 3 ? s[i]->view : dst->view; ii[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[i].dstSet = set; w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1; w[i].pImageInfo = &ii[i];
        w[i].descriptorType = i == 3 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    vkUpdateDescriptorSets(V.device, 4, w, 0, NULL);
    float pc[8] = {a, 0, 0, 0, (float)bgr, 0, 0, 0};
    pp_barrier(c);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, PP.pipe[which]);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, PP.pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(c, PP.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
    vkCmdDispatch(c, (uint32_t)(dst->w + 7) / 8, (uint32_t)(dst->h + 7) / 8, 1);
    pp_barrier(c);
}
static int window_bgr(void) { return V.format.format == VK_FORMAT_B8G8R8A8_UNORM || V.format.format == VK_FORMAT_B8G8R8A8_SRGB; }
/* src's rectangle s4 (layout TRANSFER_SRC), enlarged or reduced and sharpened into dst (made in the size w x h). */
static void pp_picture(VkCommandBuffer c, VTex *src, const int s4[4], PImg *dst, int w, int h, int bgr) {
    float sharp = gfx_sharpness(); int easu = gfx_upscaler() && (w > s4[2] || h > s4[3]);
    pimg(c, &PP.in, src->fmt, s4[2], s4[3]); pimg(c, dst, VK_FORMAT_R8G8B8A8_UNORM, w, h);
    VkImageCopy r; memset(&r, 0, sizeof r);
    r.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.srcSubresource.layerCount = 1; r.dstSubresource = r.srcSubresource;
    r.srcOffset.x = s4[0]; r.srcOffset.y = s4[1]; r.extent.width = (uint32_t)s4[2]; r.extent.height = (uint32_t)s4[3]; r.extent.depth = 1;
    pp_barrier(c);                                      /* the last frame's passes have read it */
    vkCmdCopyImage(c, src->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, PP.in.img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    if (sharp > 0) { pimg(c, &PP.mid, VK_FORMAT_R8G8B8A8_UNORM, w, h); pp_run(c, easu ? PP_EASU : PP_SCALE, &PP.in, NULL, NULL, &PP.mid, 0, 0); pp_run(c, PP_RCAS, &PP.mid, NULL, NULL, dst, exp2f(-2.0f * (1.0f - sharp)), bgr); }
    else pp_run(c, easu ? PP_EASU : PP_SCALE, &PP.in, NULL, NULL, dst, 0, bgr);
}
/* p to the window's image (TRANSFER_DST), black around it */
static void pp_to_window(VkCommandBuffer c, const PImg *p, uint32_t index, const int d4[4]) {
    VkImageSubresourceRange sr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (d4[2] != (int)V.extent.width || d4[3] != (int)V.extent.height) {
        VkClearColorValue z; memset(&z, 0, sizeof z); z.float32[3] = 1.0f;
        vkCmdClearColorImage(c, V.images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &sr); pp_barrier(c);
    }
    VkImageCopy r; memset(&r, 0, sizeof r);
    r.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.srcSubresource.layerCount = 1; r.dstSubresource = r.srcSubresource;
    r.dstOffset.x = d4[0]; r.dstOffset.y = d4[1]; r.extent.width = (uint32_t)d4[2]; r.extent.height = (uint32_t)d4[3]; r.extent.depth = 1;
    vkCmdCopyImage(c, p->img, VK_IMAGE_LAYOUT_GENERAL, V.images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
}
static int pp_usable(const VTex *vt) { return vt && vt->samples == 1 && pp_unorm(vt->fmt) && pp_unorm(V.format.format) && pp_init(); }
/* vk_present2, in place of its blit. 0: nothing for us to do, the blit as always. */
static int pp_present(VTex *src, const int s4[4], uint32_t index, const int d4[4]) {
    int want = gfx_sharpness() > 0 || (gfx_upscaler() && (d4[2] > s4[2] || d4[3] > s4[3]));
    if (!want || s4[2] <= 0 || s4[3] <= 0 || d4[2] <= 0 || d4[3] <= 0 || !pp_usable(src)) return 0;
    {   static int lw, lh; static float ls = -1; if (lw != s4[2] || lh != d4[3] || ls != gfx_sharpness()) { lw = s4[2]; lh = d4[3]; ls = gfx_sharpness(); printf("nvn_vk_post: %dx%d to %dx%d: %s, sharpness %.2f\n", s4[2], s4[3], d4[2], d4[3], gfx_upscaler() && d4[2] > s4[2] ? "FSR 1" : "linear", ls); } }
    pp_picture(R.cmd, src, s4, &PP.out, d4[2], d4[3], window_bgr());
    pp_to_window(R.cmd, &PP.out, index, d4);
    return 1;
}

/* ---------------------------------------------------------------- frame generation
 * The game's pictures go into a ring with the time each is due; display.c's thread asks for a picture at every refresh of the
 * monitor (nvn_vk_fg_job), which shows the moment one game frame (and FG_MARGIN) before it: made from the two pictures around
 * that moment, or one of them as it is when it falls on it. So 60 pictures a second become 100, 120, 144 .. evenly spaced ones. */
#define FG_MARGIN 0.003
double display_fg_now(void); double display_refresh_hz(void); int display_ff(void);      /* display.c */
static volatile LONG g_fg_on, g_fg_queued;
int nvn_vk_fg_wanted(void) { return g_fg_on && !g_fg_queued; }
static int fg_allowed(void) { return gfx_frame_generation() && display_refresh_hz() > 66.0 && !osk_active() && display_ff() == 1; }
/* vk_present2: a picture of the game. 1: it is kept here and shown by the jobs below. */
static int fg_take(VTex *vt, VTex *src, int s4[4]) {
    if (!fg_allowed() || s4[2] <= 0 || s4[3] <= 0 || !pp_usable(vt)) { if (g_fg_on) { InterlockedExchange(&g_fg_on, 0); FG.have = 0; } return 0; }
    int d4[4]; display_fit(16, 9, (int)V.extent.width, (int)V.extent.height, d4);
    if (d4[2] < 64 || d4[3] < 64) { InterlockedExchange(&g_fg_on, 0); FG.have = 0; return 0; }
    if (vt->rs && vt->sx > 1.0f) rs_reduce(&src, s4, d4[2], d4[3]);
    double now = display_fg_now(), dt = now - FG.arrived; int cur = (int)(FG.n % FG_RING), old = (int)((FG.n + FG_RING - 1) % FG_RING);
    FG.arrived = now;
    FG.ring[cur].gap = dt > 2.2 * (FG.period > 1.0 / 60 ? FG.period : 1.0 / 60);      /* the game stopped for a moment: too much changed for a picture in between */
    if (!FG.have || dt > 0.1) { FG.have = 0; FG.period = 1.0 / 60; FG.ring[cur].t = now; }
    else {
        if (dt > FG.period * 1.6 || dt < FG.period * 0.6) FG.period += (dt - FG.period) * 0.3; else FG.period += (dt - FG.period) * 0.05;
        double due = FG.ring[old].t + FG.period, err = now - due;      /* evenly spaced, drawn slowly to when they really come */
        FG.ring[cur].t = fabs(err) > FG.period ? now : due + err * 0.1;
        if (FG.ring[cur].t <= FG.ring[old].t) FG.ring[cur].t = FG.ring[old].t + 0.001;
    }
    VkCommandBuffer c = R.cmd;
    if (FG.have && (FG.ring[old].pic.w != d4[2] || FG.ring[old].pic.h != d4[3])) FG.have = 0;      /* the window changed */
    pp_picture(c, src, s4, &FG.ring[cur].pic, d4[2], d4[3], 0);
    int w[3] = {(d4[2] + 3) / 4}, h[3] = {(d4[3] + 3) / 4}; const VkFormat vec = VK_FORMAT_R16G16B16A16_SFLOAT;
    for (int i = 0; i < 3; i++) {
        if (i) { w[i] = (w[i - 1] + 1) / 2; h[i] = (h[i - 1] + 1) / 2; }
        pimg(c, &FG.ring[cur].small[i], VK_FORMAT_R8G8B8A8_UNORM, w[i], h[i]);
        pp_run(c, i ? PP_HALF : PP_QUARTER, i ? &FG.ring[cur].small[i - 1] : &FG.ring[cur].pic, NULL, NULL, &FG.ring[cur].small[i], 0, 0);
    }
    if (FG.have) {
        for (int i = 2; i >= 0; i--) {
            pimg(c, &FG.raw[i], vec, (w[i] + 1) / 2, (h[i] + 1) / 2); pimg(c, &FG.med[i], vec, (w[i] + 1) / 2, (h[i] + 1) / 2);
            pp_run(c, i == 2 ? PP_FLOW : PP_STEP, &FG.ring[old].small[i], &FG.ring[cur].small[i], i == 2 ? NULL : &FG.med[i + 1], &FG.raw[i], (float)(4 << i), 0);
            pp_run(c, PP_MEDIAN, &FG.raw[i], NULL, NULL, &FG.med[i], 0, 0);
        }
        pimg(c, &FG.fine, vec, (d4[2] + 7) / 8, (d4[3] + 7) / 8); pimg(c, &FG.ring[cur].flow, vec, (d4[2] + 7) / 8, (d4[3] + 7) / 8);
        pp_run(c, PP_REFINE, &FG.ring[old].pic, &FG.ring[cur].pic, &FG.med[0], &FG.fine, 0, 0);
        pp_run(c, PP_JUDGE, &FG.fine, NULL, NULL, &FG.ring[cur].flow, 0, 0);
    }
    FG.n++; FG.game++; if (FG.have < FG_RING - 1) FG.have++;
    if (!InterlockedExchange(&g_fg_on, 1)) printf("nvn_vk_post: frame generation: %dx%d for a %.2f Hz monitor\n", d4[2], d4[3], display_refresh_hz());
    return 1;
}
static void fg_shot(const char *path, const PImg *p) {  /* TEST (TOMO_FG_SHOT): a made picture as a file, RGB order */
    VMem m; VkBuffer buf = vbuf_new((uint64_t)p->w * p->h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &m); VkBufferImageCopy c; memset(&c, 0, sizeof c);
    c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; c.imageSubresource.layerCount = 1; c.imageExtent.width = (uint32_t)p->w; c.imageExtent.height = (uint32_t)p->h; c.imageExtent.depth = 1;
    pass_end(); cmd_begin(); pp_barrier(R.cmd); vkCmdCopyImageToBuffer(R.cmd, p->img, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &c); cmd_wait_all();
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "P6\n%d %d\n255\n", p->w, p->h); int bgr = window_bgr(); const uint8_t *s = m.map; for (int64_t i = 0; i < (int64_t)p->w * p->h; i++) { uint8_t q[3] = {s[i * 4 + (bgr ? 2 : 0)], s[i * 4 + 1], s[i * 4 + (bgr ? 0 : 2)]}; fwrite(q, 1, 3, f); } fclose(f); }
    vkDestroyBuffer(V.device, buf, NULL); vmem_free(m);
}
static void fg_show(double tick) {
    if (!g_fg_on || FG.have < 2 || osk_active()) return;
    int k, hi = 0, lo = 0; double c = tick - FG.period - FG_MARGIN, t = 1.0;
    for (k = 1; k < FG.have; k++) { hi = (int)((FG.n - k) % FG_RING); lo = (int)((FG.n - k - 1) % FG_RING); if (c >= FG.ring[lo].t) break; }
    t = (c - FG.ring[lo].t) / (FG.ring[hi].t - FG.ring[lo].t);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (FG.ring[hi].gap) t = t < 0.5 ? 0 : 1;
    if (t >= 1 && FG.shown_c >= FG.ring[hi].t && !menu_is_open()) { FG.skipped++; return; }      /* the game stands still: its last picture is on the screen */
    if (t < 0.04) t = 0; else if (t > 0.96) t = 1;      /* a whole picture of the game: sharper than one made for 0.5 ms beside it */
    if (!V.swapchain || swapchain_window_changed()) return;      /* vk_present2 makes it again */
    if (!FG.pool) {
        VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = V.family;
        VKC(vkCreateCommandPool(V.device, &pi, NULL, &FG.pool));
        VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool = FG.pool; ai.commandBufferCount = FG_CMDS;
        VKC(vkAllocateCommandBuffers(V.device, &ai, FG.cmd));
        for (int i = 0; i < FG_CMDS; i++) { VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VKC(vkCreateFence(V.device, &fi, NULL, &FG.fence[i])); VKC(vkCreateSemaphore(V.device, &si, NULL, &FG.acq[i])); }
    }
    int s = FG.icmd = (FG.icmd + 1) % FG_CMDS; uint32_t index = 0;
    if (FG.pending[s]) { VKC(vkWaitForFences(V.device, 1, &FG.fence[s], VK_TRUE, UINT64_MAX)); VKC(vkResetFences(V.device, 1, &FG.fence[s])); FG.pending[s] = 0; }
    VkResult r = vkAcquireNextImageKHR(V.device, V.swapchain, 4000000ull, FG.acq[s], NULL, &index);      /* no image for 4 ms: this refresh keeps the last picture */
    if (r == VK_TIMEOUT || r == VK_NOT_READY) { FG.skipped++; return; }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { g_pend.recreate = 1; return; }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { vk_ok("vkAcquireNextImageKHR (frame generation)", r); return; }
    int subopt = r == VK_SUBOPTIMAL_KHR;
    if (index < 16 && !g_sem_img[index]) { VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VKC(vkCreateSemaphore(V.device, &si, NULL, &g_sem_img[index])); }
    VkSemaphore rend = g_sem_img[index < 16 ? index : 15];
    VkCommandBuffer cb = FG.cmd[s], game = R.cmd; int in_pass = R.in_pass, d4[4];
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VKC(vkResetCommandBuffer(cb, 0)); VKC(vkBeginCommandBuffer(cb, &bi));
    display_fit(16, 9, (int)V.extent.width, (int)V.extent.height, d4);
    PImg *a = &FG.ring[lo].pic, *b = &FG.ring[hi].pic;
    pimg(cb, &PP.out, VK_FORMAT_R8G8B8A8_UNORM, a->w, a->h);
    pp_run(cb, PP_SYNTH, a, b, &FG.ring[hi].flow, &PP.out, (float)t, window_bgr());
    R.cmd = cb; R.in_pass = 0;                          /* the window's image and what is drawn over the picture: in our own commands, the game's stay as they are */
    image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    d4[2] = a->w; d4[3] = a->h;
    if (d4[0] + d4[2] > (int)V.extent.width) d4[2] = (int)V.extent.width - d4[0];
    if (d4[1] + d4[3] > (int)V.extent.height) d4[3] = (int)V.extent.height - d4[1];
    pp_to_window(cb, &PP.out, index, d4);
    menu_vk_draw(index);
    image_barrier(V.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    R.cmd = game; R.in_pass = in_pass;
    VKC(vkEndCommandBuffer(cb));
    VkFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; VkSubmitInfo sb = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    sb.waitSemaphoreCount = 1; sb.pWaitSemaphores = &FG.acq[s]; sb.pWaitDstStageMask = &stage; sb.commandBufferCount = 1; sb.pCommandBuffers = &cb; sb.signalSemaphoreCount = 1; sb.pSignalSemaphores = &rend;
    VKC(vkQueueSubmit(V.queue, 1, &sb, FG.fence[s])); FG.pending[s] = 1;
    VkPresentInfoKHR pr = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR}; pr.waitSemaphoreCount = 1; pr.pWaitSemaphores = &rend; pr.swapchainCount = 1; pr.pSwapchains = &V.swapchain; pr.pImageIndices = &index;
    r = vkQueuePresentKHR(V.queue, &pr);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR || subopt) g_pend.recreate = 1; else vk_ok("vkQueuePresentKHR (frame generation)", r);
    FG.shown_c = c; if (t > 0 && t < 1) FG.made++; else FG.real++;
    g_wd_beat = tk();
    {   static int from = -2, left; static LONG64 n;    /* TEST: TOMO_FG_SHOT=<shown picture>: 12 half-way ones from there (spaced: each stops the game), with their moment, to SSBU_SHOT_DIR */
        if (from == -2) { const char *e = getenv("TOMO_FG_SHOT"); from = e ? atoi(e) : -1; left = 12; }
        if (from >= 0 && ++n >= from && left > 0 && t > 0.3 && t < 0.7 && n % 97 < 5) { char path[300]; const char *dir = getenv("SSBU_SHOT_DIR"); snprintf(path, sizeof path, "%s/fg_%02d_%03d.ppm", dir ? dir : ".", 12 - left, (int)(t * 100)); left--; fg_shot(path, &PP.out); }
    }
    {   static double last; double now = display_fg_now();
        static LONG64 m0, r0, g0, s0;
        if (!last) last = now;
        if (now - last >= 10) { printf("nvn_vk_post: frame generation: %.1f pictures a second shown (%.1f made, %.1f the game's own) from the game's %.1f; %lld refreshes kept the last one\n", (double)(FG.made + FG.real - m0 - r0) / (now - last), (double)(FG.made - m0) / (now - last), (double)(FG.real - r0) / (now - last), (double)(FG.game - g0) / (now - last), (long long)(FG.skipped - s0)); last = now; m0 = FG.made; r0 = FG.real; g0 = FG.game; s0 = FG.skipped; }
    }
}
void nvn_vk_fg_job(void *arg) { double tick = display_fg_now(); (void)arg; InterlockedExchange(&g_fg_queued, 0); if (V.alive) fg_show(tick); }
void nvn_vk_fg_queued(void) { InterlockedExchange(&g_fg_queued, 1); }
static void pimg_free(PImg *q) { if (q->img) { vkDestroyImageView(V.device, q->view, NULL); vkDestroyImage(V.device, q->img, NULL); } memset(q, 0, sizeof *q); }
static void pp_shutdown(void) {
    InterlockedExchange(&g_fg_on, 0);
    pimg_free(&PP.in); pimg_free(&PP.mid); pimg_free(&PP.out); pimg_free(&FG.fine);
    for (int i = 0; i < 3; i++) { pimg_free(&FG.raw[i]); pimg_free(&FG.med[i]); for (int k = 0; k < FG_RING; k++) pimg_free(&FG.ring[k].small[i]); }
    for (int i = 0; i < FG_RING; i++) { pimg_free(&FG.ring[i].pic); pimg_free(&FG.ring[i].flow); }
    for (int i = 0; i < PP_N; i++) if (PP.pipe[i]) vkDestroyPipeline(V.device, PP.pipe[i], NULL);
    if (PP.pool) vkDestroyDescriptorPool(V.device, PP.pool, NULL);
    if (PP.lin) vkDestroySampler(V.device, PP.lin, NULL);
    if (PP.pl) vkDestroyPipelineLayout(V.device, PP.pl, NULL);
    if (PP.dl) vkDestroyDescriptorSetLayout(V.device, PP.dl, NULL);
    for (int i = 0; i < FG_CMDS; i++) { if (FG.fence[i]) vkDestroyFence(V.device, FG.fence[i], NULL); if (FG.acq[i]) vkDestroySemaphore(V.device, FG.acq[i], NULL); }
    if (FG.pool) vkDestroyCommandPool(V.device, FG.pool, NULL);
    memset(&PP, 0, sizeof PP); PP.state = -1; memset(&FG, 0, sizeof FG);
}
