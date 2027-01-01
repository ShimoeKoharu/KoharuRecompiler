/* NVIDIA DLSS Super Resolution (graphics.ini upscaler = dlss). NOT TESTED by its author, who has no NVIDIA card: reports are welcome.
 *
 * Nothing of NVIDIA's is in this project: its licence does not go with the GPL. The player puts one file beside the game,
 *   Windows: nvngx_dlss.dll              Linux: libnvidia-ngx-dlss.so.<version>          (github.com/NVIDIA/DLSS, lib/<system>/rel)
 * and the rest is in the driver, which is opened here at run time: _nvngx.dll / libnvidia-ngx.so.1. What is called in it is declared below,
 * from the public description of the interface: a few functions, and a table of named values (Params). That table is a C++ object of the driver;
 * its functions are called by their place in it, which is not the same for Microsoft's compiler (functions of one name: last first) and others. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "upscalers.h"
#ifdef _WIN32
#include <windows.h>
#define SLOT(win, other) win
#else
#include <dlfcn.h>
#include <unistd.h>
#include <dirent.h>
#define SLOT(win, other) other
#endif
typedef unsigned NgxResult;
#define NGX_BAD(r) (((r) & 0xFFF00000u) == 0xBAD00000u)
enum { NGX_API_VERSION = 0x15, NGX_SUPER_SAMPLING = 1, NGX_HDR = 1, NGX_MOTION_LOW_RES = 2, NGX_AUTO_EXPOSURE = 64 };
typedef struct Params { void *const *fn; } Params;
typedef struct NgxHandle NgxHandle;
typedef struct { struct { VkImageView view; VkImage image; VkImageSubresourceRange range; VkFormat format; unsigned w, h; } image; int type; unsigned char writes; } NgxPicture;      /* type 0: an image view */

static void set_u(Params *p, const char *n, unsigned v) { ((void (*)(Params *, const char *, unsigned))p->fn[SLOT(4, 3)])(p, n, v); }
static void set_i(Params *p, const char *n, int v) { ((void (*)(Params *, const char *, int))p->fn[SLOT(3, 4)])(p, n, v); }
static void set_f(Params *p, const char *n, float v) { ((void (*)(Params *, const char *, float))p->fn[SLOT(6, 1)])(p, n, v); }
static void set_p(Params *p, const char *n, void *v) { ((void (*)(Params *, const char *, void *))p->fn[SLOT(0, 7)])(p, n, v); }
static int get_i(Params *p, const char *n, int none) { int v = none; NgxResult r = ((NgxResult (*)(Params *, const char *, int *))p->fn[SLOT(11, 12)])(p, n, &v); return NGX_BAD(r) ? none : v; }

static struct {
    void *lib; int inited, failed; Params *pr; NgxHandle *feat; VkDevice dev; int w, h, ow, oh;
    NgxResult (*init)(unsigned long long, const wchar_t *, VkInstance, VkPhysicalDevice, VkDevice, PFN_vkGetInstanceProcAddr, PFN_vkGetDeviceProcAddr, int, const Params *);
    NgxResult (*shutdown)(VkDevice), (*caps)(Params **), (*destroy)(Params *);
    NgxResult (*create)(VkDevice, VkCommandBuffer, int, Params *, NgxHandle **), (*release)(NgxHandle *);
    NgxResult (*eval)(VkCommandBuffer, const NgxHandle *, const Params *, void *);
} G;
static void *sym(const char *n) {
#ifdef _WIN32
    return (void *)GetProcAddress((HMODULE)G.lib, n);
#else
    return dlsym(G.lib, n);
#endif
}
#ifdef _WIN32
static int model_here(void) {
    wchar_t p[MAX_PATH]; DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH); wchar_t *s = n && n < MAX_PATH ? wcsrchr(p, L'\\') : NULL;
    if (!s || s - p + 20 > MAX_PATH) return 0;
    wcscpy(s + 1, L"nvngx_dlss.dll"); return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}
static void *core_open(void) {                 /* the driver says where its part is, in one of these places */
    static const wchar_t *const key[3][2] = {{L"System\\CurrentControlSet\\Services\\nvlddmkm\\Parameters\\NGXCore", L"NGXPath"}, {L"System\\CurrentControlSet\\Services\\nvlddmkm\\NGXCore", L"NGXPath"},
                                             {L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", L"FullPath"}};
    for (int i = 0; i < 3; i++) for (int k = 0; k < 2; k++) {
        wchar_t p[MAX_PATH + 16]; DWORD n = MAX_PATH * sizeof(wchar_t);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key[i][0], key[i][1], RRF_RT_REG_SZ, NULL, p, &n) != ERROR_SUCCESS) break;
        wcscat(p, k ? L"\\nvngx.dll" : L"\\_nvngx.dll");
        HMODULE m = LoadLibraryW(p); if (m) return (void *)m;
    }
    return NULL;
}
static void data_dir(wchar_t *d, int n) { DWORD k = GetTempPathW((DWORD)n, d); if (!k || k >= (DWORD)n) wcscpy(d, L"."); }
#define MODEL "nvngx_dlss.dll"
#else
static int model_here(void) {
    char p[4096]; ssize_t n = readlink("/proc/self/exe", p, sizeof p - 1); int ok = 0; if (n <= 0) return 0;
    p[n] = 0; char *s = strrchr(p, '/'); if (!s) return 0; *s = 0;
    DIR *d = opendir(p); if (d) { for (struct dirent *e; (e = readdir(d));) ok |= !strncmp(e->d_name, "libnvidia-ngx-dlss.so", 21); closedir(d); }
    return ok;
}
static void *core_open(void) { return dlopen("libnvidia-ngx.so.1", RTLD_NOW); }
static void data_dir(wchar_t *d, int n) { const char *t = getenv("XDG_RUNTIME_DIR"); swprintf(d, (size_t)n, L"%s", t && *t ? t : "/tmp"); }
#define MODEL "libnvidia-ngx-dlss.so.*"
#endif
static void dlss_close(void) {
    if (G.feat) G.release(G.feat);
    if (G.pr) G.destroy(G.pr);
    if (G.inited) G.shutdown(G.dev);
    void *lib = G.lib; memset(&G, 0, sizeof G); G.lib = lib;      /* the driver's part stays loaded */
}
static int dlss_open(const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int n) {
    VkPhysicalDeviceProperties pd; PFN_vkGetPhysicalDeviceProperties gp = (PFN_vkGetPhysicalDeviceProperties)vk->gipa(vk->instance, "vkGetPhysicalDeviceProperties");
    wchar_t dir[300]; NgxResult r;
    if (!gp) { snprintf(why, (size_t)n, "no Vulkan functions"); return 0; }
    gp(vk->gpu, &pd);
    if (pd.vendorID != 0x10de) { snprintf(why, (size_t)n, "needs an NVIDIA RTX card"); return 0; }
    if (!model_here()) { snprintf(why, (size_t)n, MODEL " is not beside the game"); return 0; }
    if (!G.lib && !(G.lib = core_open())) { snprintf(why, (size_t)n, "the NVIDIA driver has no DLSS part"); return 0; }
    *(void **)&G.init = sym("NVSDK_NGX_VULKAN_Init_Ext2"); *(void **)&G.shutdown = sym("NVSDK_NGX_VULKAN_Shutdown1"); *(void **)&G.caps = sym("NVSDK_NGX_VULKAN_GetCapabilityParameters");
    *(void **)&G.destroy = sym("NVSDK_NGX_VULKAN_DestroyParameters"); *(void **)&G.create = sym("NVSDK_NGX_VULKAN_CreateFeature1"); *(void **)&G.release = sym("NVSDK_NGX_VULKAN_ReleaseFeature");
    *(void **)&G.eval = sym("NVSDK_NGX_VULKAN_EvaluateFeature");
    if (!G.init || !G.shutdown || !G.caps || !G.destroy || !G.create || !G.release || !G.eval) { snprintf(why, (size_t)n, "the NVIDIA driver is too old"); return 0; }
    data_dir(dir, 300); G.dev = vk->device;
    r = G.init(0, dir, vk->instance, vk->gpu, vk->device, vk->gipa, vk->gdpa, NGX_API_VERSION, NULL);
    if (NGX_BAD(r)) { snprintf(why, (size_t)n, "DLSS did not start (%08x)", r); dlss_close(); return 0; }
    G.inited = 1;
    r = G.caps(&G.pr);
    if (NGX_BAD(r) || !G.pr) { snprintf(why, (size_t)n, "DLSS did not answer (%08x)", r); G.pr = NULL; dlss_close(); return 0; }
    if (!get_i(G.pr, "SuperSampling.Available", 0)) {
        snprintf(why, (size_t)n, get_i(G.pr, "SuperSampling.NeedsUpdatedDriver", 0) ? "the NVIDIA driver is too old" : "this card cannot do it (%08x)", (unsigned)get_i(G.pr, "SuperSampling.FeatureInitResult", 0));
        dlss_close(); return 0;
    }
    G.w = w; G.h = h; G.ow = ow; G.oh = oh;
    return 1;
}
static NgxPicture pic(const UpImage *m, int writes) {
    NgxPicture p; memset(&p, 0, sizeof p);
    p.image.view = m->view; p.image.image = m->image; p.image.range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; p.image.range.levelCount = p.image.range.layerCount = 1;
    p.image.format = m->format; p.image.w = (unsigned)m->w; p.image.h = (unsigned)m->h; p.writes = (unsigned char)writes;
    return p;
}
static int dlss_run(const UpFrame *f) {
    NgxResult r; Params *p = G.pr; NgxPicture c = pic(&f->color, 0), d = pic(&f->depth, 0), m = pic(&f->motion, 0), o = pic(&f->out, 1), b = pic(&f->moved, 0);
    if (G.failed) return 0;
    if (!G.feat) {                             /* made by the first frame: it needs a command buffer */
        const float s = (float)G.oh / (float)G.h;
        set_u(p, "CreationNodeMask", 1); set_u(p, "VisibilityNodeMask", 1);
        set_u(p, "Width", (unsigned)G.w); set_u(p, "Height", (unsigned)G.h); set_u(p, "OutWidth", (unsigned)G.ow); set_u(p, "OutHeight", (unsigned)G.oh);
        set_i(p, "PerfQualityValue", s < 1.1f ? 5 : s < 1.6f ? 2 : s < 1.85f ? 1 : s < 2.5f ? 0 : 3);      /* DLAA, quality, balanced, performance, ultra performance */
        set_i(p, "DLSS.Feature.Create.Flags", NGX_HDR | NGX_MOTION_LOW_RES | NGX_AUTO_EXPOSURE); set_i(p, "DLSS.Enable.Output.Subrects", 0);
        r = G.create(G.dev, f->cmd, NGX_SUPER_SAMPLING, p, &G.feat);
        if (NGX_BAD(r) || !G.feat) { printf("nvn_vk_temporal: DLSS: the feature was not made (%08x)\n", r); G.feat = NULL; G.failed = 1; return 0; }
    }
    set_p(p, "Color", &c); set_p(p, "Depth", &d); set_p(p, "MotionVectors", &m); set_p(p, "Output", &o); set_p(p, "DLSS.Input.Bias.Current.Color.Mask", &b);
    set_f(p, "Jitter.Offset.X", f->shift_x); set_f(p, "Jitter.Offset.Y", f->shift_y); set_f(p, "MV.Scale.X", 1.0f); set_f(p, "MV.Scale.Y", 1.0f);
    set_f(p, "Sharpness", 0.0f); set_i(p, "Reset", f->reset != 0); set_f(p, "FrameTimeDeltaInMsec", f->ms);
    set_u(p, "DLSS.Render.Subrect.Dimensions.Width", (unsigned)G.w); set_u(p, "DLSS.Render.Subrect.Dimensions.Height", (unsigned)G.h);
    set_f(p, "DLSS.Pre.Exposure", 1.0f); set_f(p, "DLSS.Exposure.Scale", 1.0f);
    r = G.eval(f->cmd, G.feat, p, NULL);
    if (NGX_BAD(r)) { printf("nvn_vk_temporal: DLSS: a frame failed (%08x)\n", r); G.failed = 1; return 0; }
    return 1;
}
const Upscaler *up_dlss(void) { static const Upscaler u = {"NVIDIA DLSS", dlss_open, dlss_run, dlss_close}; return &u; }
