/* FSR 2 and FSR 3.1 (upscaling), from AMD's FidelityFX SDK 1.1.4, the last one with the Vulkan sources (third_party/fidelityfx, MIT licence).
 * The shaders are compiled ahead (ffx_spv.h, scripts/gen_ffx_shaders.py): one variant of each, so what the SDK asks about the GPU is
 * answered with the plain path every GPU has (no 16-bit maths, no fixed wave size). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "upscalers.h"
#include <FidelityFX/host/ffx_fsr2.h>
#include <FidelityFX/host/ffx_fsr3upscaler.h>
#include <FidelityFX/host/backends/vk/ffx_vk.h>
#include <ffx_shader_blobs.h>

struct FfxBind { int kind; const char *name; uint32_t binding; };      /* kind: 0 constants, 1 picture read, 2 picture written, 3 buffer read, 4 buffer written */
struct FfxPassSpv { int effect, pass; const uint32_t *code; size_t size; const FfxBind *binds; int n; };
#include "ffx_spv.h"

/* No extension is named to the SDK: it then uses only what is in every Vulkan 1.3 device (this is also how ffx_vk.cpp decides what the
 * device can do, by what the GPU lists and not by what the game switched on). */
static VkResult VKAPI_CALL no_extensions(VkPhysicalDevice, const char *, uint32_t *n, VkExtensionProperties *) { *n = 0; return VK_SUCCESS; }
PFN_vkEnumerateDeviceExtensionProperties ffxport_vkEnumerateDeviceExtensionProperties = no_extensions;
PFN_vkGetPhysicalDeviceMemoryProperties ffxport_vkGetPhysicalDeviceMemoryProperties;
PFN_vkGetPhysicalDeviceProperties ffxport_vkGetPhysicalDeviceProperties;
PFN_vkGetPhysicalDeviceProperties2 ffxport_vkGetPhysicalDeviceProperties2;
PFN_vkGetPhysicalDeviceFeatures ffxport_vkGetPhysicalDeviceFeatures;
PFN_vkGetPhysicalDeviceFeatures2 ffxport_vkGetPhysicalDeviceFeatures2;
PFN_vkGetDeviceProcAddr ffxport_vkGetDeviceProcAddr;
PFN_vkCreateBuffer ffxport_vkCreateBuffer;

/* ---- what ffx_vk.cpp asks of the rest of the SDK */
#define PASSES (sizeof k_ffx_spv / sizeof k_ffx_spv[0])
static struct { const char *name[16]; uint32_t bind[16], count[16], space[16]; uint32_t n; } g_binds[PASSES][5];
extern "C" FfxErrorCode ffxGetPermutationBlobByIndex(FfxEffect effect, FfxPass pass, FfxBindStage, uint32_t, FfxShaderBlob *out) {
    const int e = effect == FFX_EFFECT_FSR2 ? 2 : effect == FFX_EFFECT_FSR3UPSCALER ? 3 : 0;
    for (size_t i = 0; i < PASSES; i++) {
        const FfxPassSpv &p = k_ffx_spv[i];
        if (p.effect != e || p.pass != (int)pass) continue;
        auto *b = g_binds[i];
        for (int k = 0; k < 5; k++) b[k].n = 0;
        for (int k = 0; k < p.n; k++) {
            auto &d = b[p.binds[k].kind];
            d.name[d.n] = p.binds[k].name; d.bind[d.n] = p.binds[k].binding; d.count[d.n] = 1; d.space[d.n++] = 0;
        }
        FfxShaderBlob s = {(const uint8_t *)p.code, (uint32_t)p.size, b[0].n, b[1].n, b[2].n, b[3].n, b[4].n, 0, 0,
                           b[0].name, b[0].bind, b[0].count, b[0].space, b[1].name, b[1].bind, b[1].count, b[1].space,
                           b[2].name, b[2].bind, b[2].count, b[2].space, b[3].name, b[3].bind, b[3].count, b[3].space,
                           b[4].name, b[4].bind, b[4].count, b[4].space, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
        memcpy((void *)out, &s, sizeof s);
        return FFX_OK;
    }
    return FFX_ERROR_INVALID_ENUM;
}
extern "C" FfxErrorCode ffxIsWave64(FfxEffect, uint32_t, bool &w) { w = false; return FFX_OK; }
FFX_API FfxErrorCode ffxSetFrameGenerationConfigToSwapchainVK(FfxFrameGenerationConfig const *) { return FFX_ERROR_INVALID_ARGUMENT; }      /* the frame generation is ours */

/* ---- the two upscalers */
static struct {
    int kind; VkDeviceContext dc; FfxInterface fi; void *scratch;
    FfxFsr2Context c2; FfxFsr3UpscalerContext c3; FfxResourceInternal shared[3]; int nshared;
    int w, h, ow, oh;
} F;

static void ffx_say(FfxMsgType, const wchar_t *m) { char t[400]; size_t i = 0; for (; m && m[i] && i < sizeof t - 1; i++) t[i] = m[i] < 127 ? (char)m[i] : '?'; t[i] = 0; printf("nvn_vk_temporal: FSR: %s\n", t); }
static void ffx_close(void) {
    for (int i = 0; i < F.nshared; i++) F.fi.fpDestroyResource(&F.fi, F.shared[i], 0);
    if (F.kind == UP_FSR2) ffxFsr2ContextDestroy(&F.c2);
    if (F.kind == UP_FSR3) ffxFsr3UpscalerContextDestroy(&F.c3);
    free(F.scratch); memset((void *)&F, 0, sizeof F);
}
static int ffx_open(int kind, const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int nwhy) {
    memset((void *)&F, 0, sizeof F);
#define G(n) if (!(ffxport_##n = (PFN_##n)vk->gipa(vk->instance, #n))) { snprintf(why, nwhy, "the driver has no " #n); return 0; }
    G(vkGetPhysicalDeviceMemoryProperties) G(vkGetPhysicalDeviceProperties) G(vkGetPhysicalDeviceProperties2) G(vkGetPhysicalDeviceFeatures) G(vkGetPhysicalDeviceFeatures2)
#undef G
    ffxport_vkGetDeviceProcAddr = vk->gdpa; ffxport_vkCreateBuffer = (PFN_vkCreateBuffer)vk->gdpa(vk->device, "vkCreateBuffer");
    F.dc.vkDevice = vk->device; F.dc.vkPhysicalDevice = vk->gpu; F.dc.vkDeviceProcAddr = vk->gdpa;
    F.w = w; F.h = h; F.ow = ow; F.oh = oh;
    const size_t n = ffxGetScratchMemorySizeVK(vk->gpu, 1);
    F.scratch = calloc(1, n);
    FfxErrorCode e = F.scratch ? ffxGetInterfaceVK(&F.fi, ffxGetDeviceVK(&F.dc), F.scratch, n, 1) : FFX_ERROR_OUT_OF_MEMORY;
    if (e == FFX_OK && kind == UP_FSR2) {
        FfxFsr2ContextDescription d; memset((void *)&d, 0, sizeof d);
        d.flags = FFX_FSR2_ENABLE_HIGH_DYNAMIC_RANGE | FFX_FSR2_ENABLE_AUTO_EXPOSURE;
        d.maxRenderSize.width = w; d.maxRenderSize.height = h; d.displaySize.width = ow; d.displaySize.height = oh; d.backendInterface = F.fi; d.fpMessage = ffx_say;
        e = ffxFsr2ContextCreate(&F.c2, &d);
        if (e == FFX_OK) F.kind = kind;
    } else if (e == FFX_OK) {
        FfxFsr3UpscalerContextDescription d; memset((void *)&d, 0, sizeof d);
        d.flags = FFX_FSR3UPSCALER_ENABLE_HIGH_DYNAMIC_RANGE | FFX_FSR3UPSCALER_ENABLE_AUTO_EXPOSURE;
        d.maxRenderSize.width = w; d.maxRenderSize.height = h; d.maxUpscaleSize.width = ow; d.maxUpscaleSize.height = oh; d.backendInterface = F.fi; d.fpMessage = ffx_say;
        e = ffxFsr3UpscalerContextCreate(&F.c3, &d);
        if (e == FFX_OK) {
            FfxFsr3UpscalerSharedResourceDescriptions s; memset((void *)&s, 0, sizeof s);
            F.kind = kind;
            e = ffxFsr3UpscalerGetSharedResourceDescriptions(&F.c3, &s);
            const FfxCreateResourceDescription *r[3] = {&s.dilatedDepth, &s.dilatedMotionVectors, &s.reconstructedPrevNearestDepth};
            for (int i = 0; i < 3 && e == FFX_OK; i++) { e = F.fi.fpCreateResource(&F.fi, r[i], 0, &F.shared[i]); if (e == FFX_OK) F.nshared++; }
        }
    }
    if (e != FFX_OK) { snprintf(why, nwhy, "AMD's code refused to start (error %08x)", (unsigned)e); ffx_close(); return 0; }
    return 1;
}
static FfxResource res(const UpImage &m, const wchar_t *name) {
    VkImageCreateInfo ci; memset(&ci, 0, sizeof ci);
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = m.format; ci.extent.width = (uint32_t)m.w; ci.extent.height = (uint32_t)m.h; ci.extent.depth = 1; ci.mipLevels = ci.arrayLayers = 1;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    return ffxGetResourceVK((void *)m.image, ffxGetImageResourceDescriptionVK(m.image, ci, FFX_RESOURCE_USAGE_READ_ONLY), name, FFX_RESOURCE_STATE_UNORDERED_ACCESS);
}
template <class D> static void fill(D &d, const UpFrame *f) {
    d.commandList = ffxGetCommandListVK(f->cmd);
    d.color = res(f->color, L"color"); d.depth = res(f->depth, L"depth"); d.motionVectors = res(f->motion, L"motion"); d.reactive = res(f->moved, L"moved"); d.output = res(f->out, L"output");
    d.jitterOffset.x = f->shift_x; d.jitterOffset.y = f->shift_y; d.motionVectorScale.x = d.motionVectorScale.y = 1.0f;
    d.renderSize.width = F.w; d.renderSize.height = F.h; d.frameTimeDelta = f->ms; d.preExposure = 1.0f; d.reset = f->reset != 0;
    d.cameraNear = f->znear; d.cameraFar = f->zfar; d.cameraFovAngleVertical = f->fovy; d.viewSpaceToMetersFactor = 1.0f;
}
static int ffx_run(const UpFrame *f) {
    FfxErrorCode e;
    if (F.kind == UP_FSR2) {
        FfxFsr2DispatchDescription d; memset((void *)&d, 0, sizeof d);
        fill(d, f);
        e = ffxFsr2ContextDispatch(&F.c2, &d);
    } else {
        FfxFsr3UpscalerDispatchDescription d; memset((void *)&d, 0, sizeof d);
        fill(d, f);
        d.upscaleSize.width = F.ow; d.upscaleSize.height = F.oh;
        d.dilatedDepth = F.fi.fpGetResource(&F.fi, F.shared[0]); d.dilatedMotionVectors = F.fi.fpGetResource(&F.fi, F.shared[1]); d.reconstructedPrevNearestDepth = F.fi.fpGetResource(&F.fi, F.shared[2]);
        e = ffxFsr3UpscalerContextDispatch(&F.c3, &d);
    }
    return e == FFX_OK;
}
static int open2(const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int n) { return ffx_open(UP_FSR2, vk, w, h, ow, oh, why, n); }
static int open3(const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int n) { return ffx_open(UP_FSR3, vk, w, h, ow, oh, why, n); }
extern "C" const Upscaler *up_ffx(int kind) {
    static const Upscaler u2 = {"AMD FSR 2", open2, ffx_run, ffx_close}, u3 = {"AMD FSR 3", open3, ffx_run, ffx_close};
    return kind == UP_FSR2 ? &u2 : &u3;
}
