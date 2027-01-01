/* Included before every FidelityFX SDK source (build.py: -include), so that AMD's files stay as AMD wrote them:
 * - Vulkan: the game loads vulkan-1 / libvulkan at run time and links to nothing; the few functions ffx_vk.cpp calls by name are
 *   pointers here, filled by runtime/up_ffx.cpp;
 * - Microsoft's _s string functions, for the other systems. */
#pragma once
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#define FFX_PORT_VK(X) X(vkEnumerateDeviceExtensionProperties) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceFeatures) X(vkGetPhysicalDeviceFeatures2) \
    X(vkGetDeviceProcAddr) X(vkCreateBuffer)
#define X(n) extern PFN_##n ffxport_##n;
FFX_PORT_VK(X)
#undef X
#define vkEnumerateDeviceExtensionProperties ffxport_vkEnumerateDeviceExtensionProperties
#define vkGetPhysicalDeviceMemoryProperties ffxport_vkGetPhysicalDeviceMemoryProperties
#define vkGetPhysicalDeviceProperties ffxport_vkGetPhysicalDeviceProperties
#define vkGetPhysicalDeviceProperties2 ffxport_vkGetPhysicalDeviceProperties2
#define vkGetPhysicalDeviceFeatures ffxport_vkGetPhysicalDeviceFeatures
#define vkGetPhysicalDeviceFeatures2 ffxport_vkGetPhysicalDeviceFeatures2
#define vkGetDeviceProcAddr ffxport_vkGetDeviceProcAddr
#define vkCreateBuffer ffxport_vkCreateBuffer      /* (also the name of a member of its table: renamed with it) */
#include <math.h>
#ifndef FFX_UNUSED
#define FFX_UNUSED(x) ((void)(x))
#endif
#include <mutex>
#include <new>
#include <stdio.h>
#ifndef _WIN32
#define FFX_SDK_DEFAULT_CONTEXT_SIZE (1024 * 256)      /* the contexts hold names in wchar_t: 4 bytes here */
#include <locale>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <wchar.h>
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#ifndef __declspec
#define __declspec(x)
#endif
static inline int wcscpy_s(wchar_t *d, size_t n, const wchar_t *s) { size_t i = 0; if (!n) return 22; for (; s && s[i] && i + 1 < n; i++) d[i] = s[i]; d[i] = 0; return 0; }
template <size_t N> static inline int wcscpy_s(wchar_t (&d)[N], const wchar_t *s) { return wcscpy_s(d, N, s); }
static inline int strcpy_s(char *d, size_t n, const char *s) { if (!n) return 22; snprintf(d, n, "%s", s ? s : ""); return 0; }
template <size_t N> static inline int strcpy_s(char (&d)[N], const char *s) { return strcpy_s(d, N, s); }
static inline int sprintf_s(char *d, size_t n, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(d, n, f, a); va_end(a); return r; }
#endif
