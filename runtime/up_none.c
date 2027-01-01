/* In place of up_*.cpp / up_dlss.c where AMD's sources are not built (Android, macOS): the temporal upscaler is ours there. */
#include <stdio.h>
#include "upscalers.h"
static int no_open(const UpVulkan *vk, int w, int h, int ow, int oh, char *why, int n) { snprintf(why, (size_t)n, "not in this build"); return 0; }
static int no_run(const UpFrame *f) { return 0; }
static void no_close(void) { }
static const Upscaler k_none = {"none", no_open, no_run, no_close};
const Upscaler *up_ffx(int kind) { return &k_none; }
const Upscaler *up_fsr4(void) { return &k_none; }
const Upscaler *up_dlss(void) { return &k_none; }
