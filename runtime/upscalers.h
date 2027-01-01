/* The upscalers that are not ours (FSR 2, FSR 3, FSR 4, DLSS), behind one interface; nvn_vk_temporal.c gives them the pictures.
 * All the images are in VK_IMAGE_LAYOUT_GENERAL, before and after. Distances: 0 at the eye's near plane, 1 at the far one. Motion: to where
 * the point was in the frame before, in pixels of the drawn picture. Shift: how far the picture is moved on its pixels (right, down). */
#ifndef UPSCALERS_H
#define UPSCALERS_H
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { UP_OFF, UP_FSR1, UP_TEMPORAL, UP_FSR2, UP_FSR3, UP_FSR4, UP_DLSS, UP_N };      /* gfx_upscaler() */
typedef struct { VkImage image; VkImageView view; VkFormat format; int w, h; } UpImage;
typedef struct { VkInstance instance; VkPhysicalDevice gpu; VkDevice device; PFN_vkGetInstanceProcAddr gipa; PFN_vkGetDeviceProcAddr gdpa; } UpVulkan;
typedef struct {
    VkCommandBuffer cmd;
    UpImage color, depth, motion, moved, out;       /* linear RGBA16F, R32F, RG16F, R32F (0.9 where something moved by itself) at the drawn size; RGBA16F at the window's */
    float shift_x, shift_y, znear, zfar, fovy, ms;  /* fovy: radians; ms: since the frame before */
    int reset;                                      /* nothing before this frame is of use */
} UpFrame;
typedef struct {
    const char *name;
    int (*open)(const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int why_size);      /* 1, or 0 and why not */
    int (*run)(const UpFrame *f);                                                                /* 1, or 0: nothing was written */
    void (*close)(void);                                                                         /* the GPU is idle */
} Upscaler;
const Upscaler *up_ffx(int kind);       /* up_ffx.cpp: UP_FSR2, UP_FSR3 */
const Upscaler *up_fsr4(void);          /* up_fsr4.cpp */
const Upscaler *up_dlss(void);          /* up_dlss.c */
#ifdef __cplusplus
}
#endif
#endif
