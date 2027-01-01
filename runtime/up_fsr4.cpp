/* AMD FSR 4 (graphics.ini upscaler = fsr4; Windows). AMD gives it only as a finished file, for Windows: the player puts
 *   amd_fidelityfx_upscaler_vk.dll       (FidelityFX SDK 2.x, github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)
 * beside the game; it is opened here at run time. The file also has FSR 3: which one it picked for this card is asked for and written to the
 * log, and FSR 4 missing counts as a failure (the built-in FSR 3 is there for that). Headers: third_party/fidelityfx/api24, MIT licence. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "upscalers.h"
#ifndef _WIN32
static int no_open(const UpVulkan *, int, int, int, int, char *why, int n) { snprintf(why, (size_t)n, "AMD has it only for Windows"); return 0; }
static int no_run(const UpFrame *) { return 0; }
static void no_close(void) { }
extern "C" const Upscaler *up_fsr4(void) { static const Upscaler u = {"AMD FSR 4", no_open, no_run, no_close}; return &u; }
#else
#include <windows.h>
#include "api24/api/include/vk/ffx_api_vk.h"
#include "api24/upscalers/include/ffx_upscale.h"
static struct { HMODULE lib; PfnFfxCreateContext create; PfnFfxDestroyContext destroy; PfnFfxQuery query; PfnFfxDispatch dispatch; ffxContext ctx; VkDeviceContext dc; int w, h, ow, oh; } A;

static void a_say(uint32_t, const wchar_t *m) { char t[400]; size_t i = 0; for (; m && m[i] && i < sizeof t - 1; i++) t[i] = m[i] < 127 ? (char)m[i] : '?'; t[i] = 0; printf("nvn_vk_temporal: FSR 4: %s\n", t); }
static void a_close(void) { if (A.ctx) A.destroy(&A.ctx, NULL); A.ctx = NULL; }
static int a_open(const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int n) {
    if (!A.lib) {
        wchar_t p[MAX_PATH]; DWORD k = GetModuleFileNameW(NULL, p, MAX_PATH); wchar_t *s = k && k < MAX_PATH ? wcsrchr(p, L'\\') : NULL;
        if (!s || s - p + 34 > MAX_PATH) { snprintf(why, (size_t)n, "the game's folder has too long a name"); return 0; }
        wcscpy(s + 1, L"amd_fidelityfx_upscaler_vk.dll");
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) { snprintf(why, (size_t)n, "amd_fidelityfx_upscaler_vk.dll is not beside the game"); return 0; }
        if (!(A.lib = LoadLibraryW(p))) { snprintf(why, (size_t)n, "amd_fidelityfx_upscaler_vk.dll does not load (error %lu)", GetLastError()); return 0; }
        A.create = (PfnFfxCreateContext)(void *)GetProcAddress(A.lib, "ffxCreateContext"); A.destroy = (PfnFfxDestroyContext)(void *)GetProcAddress(A.lib, "ffxDestroyContext");
        A.query = (PfnFfxQuery)(void *)GetProcAddress(A.lib, "ffxQuery"); A.dispatch = (PfnFfxDispatch)(void *)GetProcAddress(A.lib, "ffxDispatch");
    }
    if (!A.create || !A.destroy || !A.query || !A.dispatch) { snprintf(why, (size_t)n, "amd_fidelityfx_upscaler_vk.dll is another version"); return 0; }
    A.w = w; A.h = h; A.ow = ow; A.oh = oh;
    A.dc.vkDevice = vk->device; A.dc.vkPhysicalDevice = vk->gpu; A.dc.vkDeviceProcAddr = vk->gdpa;
    /* what it has for this card */
    uint64_t id[16] = {0}, count = 16, use = 0; const char *name[16] = {0};
    ffxQueryDescGetVersions q; memset(&q, 0, sizeof q);
    q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; q.device = &A.dc; q.outputCount = &count; q.versionIds = id; q.versionNames = name;
    ffxReturnCode_t r = A.query(NULL, &q.header);
    if (r == FFX_API_RETURN_OK) for (uint64_t i = 0; i < count && i < 16; i++) { printf("nvn_vk_temporal: FSR 4: the file has version %s\n", name[i] ? name[i] : "?"); if (!use && name[i] && name[i][0] == '4') use = id[i]; }
    if (!use) { snprintf(why, (size_t)n, "needs a Radeon RX 7000 or 9000 card and a new driver"); return 0; }
    ffxCreateContextDescUpscale d; ffxCreateBackendVKDesc b; ffxCreateContextDescUpscaleVersion v; ffxOverrideVersion o;
    memset(&d, 0, sizeof d); memset(&b, 0, sizeof b); memset(&v, 0, sizeof v); memset(&o, 0, sizeof o);
    d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; d.header.pNext = &b.header;
    b.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK; b.header.pNext = &v.header; b.deviceContext = A.dc;
    v.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION; v.header.pNext = &o.header; v.version = FFX_UPSCALER_VERSION;
    o.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; o.versionId = use;
    d.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE; d.fpMessage = a_say;
    d.maxRenderSize.width = (uint32_t)w; d.maxRenderSize.height = (uint32_t)h; d.maxUpscaleSize.width = (uint32_t)ow; d.maxUpscaleSize.height = (uint32_t)oh;
    r = A.create(&A.ctx, &d.header, NULL);
    if (r != FFX_API_RETURN_OK) { A.ctx = NULL; snprintf(why, (size_t)n, "AMD's file refused to start (error %u)", r); return 0; }
    ffxQueryGetProviderVersion pv; memset(&pv, 0, sizeof pv); pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (A.query(&A.ctx, &pv.header) == FFX_API_RETURN_OK) printf("nvn_vk_temporal: FSR 4: in use: version %s\n", pv.versionName ? pv.versionName : "?");
    return 1;
}
static FfxApiResource a_res(const UpImage &m) {
    VkImageCreateInfo ci; memset(&ci, 0, sizeof ci);
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = m.format; ci.extent.width = (uint32_t)m.w; ci.extent.height = (uint32_t)m.h; ci.extent.depth = 1; ci.mipLevels = ci.arrayLayers = 1;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    return ffxApiGetResourceVK((void *)m.image, ffxApiGetImageResourceDescriptionVK(m.image, ci, 0), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
}
static int a_run(const UpFrame *f) {
    ffxDispatchDescUpscale d; memset(&d, 0, sizeof d);
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE; d.commandList = (void *)f->cmd;
    d.color = a_res(f->color); d.depth = a_res(f->depth); d.motionVectors = a_res(f->motion); d.reactive = a_res(f->moved); d.output = a_res(f->out);
    d.jitterOffset.x = f->shift_x; d.jitterOffset.y = f->shift_y; d.motionVectorScale.x = d.motionVectorScale.y = 1.0f;
    d.renderSize.width = (uint32_t)A.w; d.renderSize.height = (uint32_t)A.h; d.upscaleSize.width = (uint32_t)A.ow; d.upscaleSize.height = (uint32_t)A.oh;
    d.frameTimeDelta = f->ms; d.preExposure = 1.0f; d.reset = f->reset != 0; d.cameraNear = f->znear; d.cameraFar = f->zfar; d.cameraFovAngleVertical = f->fovy; d.viewSpaceToMetersFactor = 1.0f;
    return A.dispatch(&A.ctx, &d.header) == FFX_API_RETURN_OK;
}
extern "C" const Upscaler *up_fsr4(void) { static const Upscaler u = {"AMD FSR 4", a_open, a_run, a_close}; return &u; }
#endif
