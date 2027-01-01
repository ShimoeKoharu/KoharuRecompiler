/* System functions only the other games (Miitopia, Super Mario 3D World, Super Mario RPG) import: service calls the lifted
 * SDK code cannot answer. What is pure SDK code is lifted instead (sdklift_roots.txt, "asked for by the other games").
 * Registered after tomo.c and fills only: a name that already has a handler keeps it, so Tomodachi Life is unchanged.
 * To see what a game still lacks: SSBU_AUDIT_DUMP=<file> (docs/NEW_GAME.md). */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define A5 (c->x[5])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define RESULT_UNAVAILABLE 0x3e87aull                    /* as nnmisc.c / nnsdk.c / tomo.c */
#define RESULT_MII_CANCELLED 0xe7eull                    /* the Mii editor was closed (nnmii.c AppendMii) */

static void keep(Ctx *c) { (void)c; }
static void not_null(Ctx *c) { RET(A0 != 0); }
static void ret0(Ctx *c) { RET(0); }
static void ret1(Ctx *c) { RET(1); }
static void unavailable(Ctx *c) { RET(RESULT_UNAVAILABLE); }
static const char *text(uint64_t p) { return p > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)p, 1) ? (const char *)(uintptr_t)p : "?"; }

/* ---- nn::oe / nn::diag / nn::err */
static void oe_performance_configuration(Ctx *c) {       /* (PerformanceMode: 0 handheld, 1 docked): the console's default clocks */
    RET((uint32_t)A0 == 1 ? 0x00010001 : 0x00010000);
}
static void diag_abort_result(Ctx *c) {                  /* (condition, function, file, line, const Result *, format, ...) */
    printf("\nnn::diag abort: %s  in %s  (%s:%d)  result 0x%x  \"%s\"\n", text(A0), text(A1), text(A2), (int)A3,
           A4 > 0x10000 ? rd32(A4) : 0, text(A5));
    guest_trap("guest called nn::diag::detail::AbortImpl", c->x[30] - 4);
}
static void result_unhandled(Ctx *c) {
    printf("\nnn::result: unhandled result 0x%x\n", (uint32_t)A0);
    guest_trap("guest called nn::result::detail::OnUnhandledResult", c->x[30] - 4);
}
static void err_show_variant(Ctx *c) { printf("nn::err::ShowError (variant), caller 0x%llx\n", (unsigned long long)c->x[30] - 4); }

/* ---- nn::hid */
static void hid_touch_one(Ctx *c) { memset((void *)(uintptr_t)A0, 0, 0x38); }        /* TouchScreenState<1>: no touch (docked) */

/* ---- nn::audio */
static void audio_device_list(Ctx *c) {                  /* (AudioDeviceName *out, int count) -> count written; a name is 256 bytes */
    if ((int)A1 < 1) { RET(0); return; }
    memset((void *)(uintptr_t)A0, 0, 256);
    strcpy((char *)(uintptr_t)A0, "AudioTvOutput");
    RET(1);
}

/* ---- nn::mii: the console's Mii maker is an applet; ours is miimaker.c. Both need the console's Mii parts
 * (../sysdata/0100000000000802): without them the game could not build the Mii's head either, so it is "closed" then. */
int miimaker_run(Ctx *c, uint8_t *charinfo, int is_new);
static int mii_random(Ctx *c, uint64_t out) {
    uint32_t any[4] = {3, 2, 3, 0};                      /* RandomDesc: age, gender, race; "all" of each */
    ImportFn build = import_lookup("_ZN2nn3mii8Database11BuildRandomEPNS0_8CharInfoERKNS0_10RandomDescE");
    if (!build) build = extra_import_lookup("_ZN2nn3mii8Database11BuildRandomEPNS0_8CharInfoERKNS0_10RandomDescE");   /* (a game that does not import it) */
    if (!build) return 0;
    A1 = out; A2 = (uint64_t)(uintptr_t)any; build(c);
    return 1;
}
int mii_make_random(Ctx *c, uint8_t *charinfo) { return mii_random(c, (uint64_t)(uintptr_t)charinfo); }      /* miimaker.c */
static void mii_edit_from(Ctx *c, const void *from) {    /* (CharInfo *out, ...) -> Result */
    uint64_t out = A0;
    uint8_t m[0x58];
    int ok = 1;
    if (from) memcpy(m, from, sizeof m); else ok = mii_random(c, (uint64_t)(uintptr_t)m);
    if (ok) ok = miimaker_run(c, m, !from);
    if (ok) memcpy((void *)(uintptr_t)out, m, sizeof m);
    RET(ok ? 0 : RESULT_MII_CANCELLED);
}
static void mii_create(Ctx *c) { mii_edit_from(c, NULL); }                                  /* CreateMii(CharInfo *out) */
static void mii_edit(Ctx *c) { mii_edit_from(c, (const void *)(uintptr_t)A1); }             /* EditMii / DuplicateMii(CharInfo *out, const CharInfo &) */
static void mii_not_found(Ctx *c) { RET(RESULT_UNAVAILABLE); }

/* ---- nn::socket byte order */
static void swap32(Ctx *c) { uint32_t v = (uint32_t)A0; RET(v << 24 | (v & 0xff00) << 8 | (v >> 8 & 0xff00) | v >> 24); }

static const ImportDef more_imports[] = {
    {"_ZN2nn2oe27GetPerformanceConfigurationENS0_15PerformanceModeE", oe_performance_configuration},
    {"_ZN2nn3mem19NumberLineAllocator17SetAllocationModeENS1_14AllocationModeE", keep},
    {"_ZN2nn5swkbd9SetOkTextEPNS0_14KeyboardConfigEPKDs", keep}, {"_ZN2nn5swkbd14InlineKeyboardD1Ev", keep},
    {"_ZN2nn3mii12DuplicateMiiEPNS0_8CharInfoERKS1_", mii_edit},
    {"_ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE", keep},
    {"_ZN2nn4diag6detail9AbortImplEPKcS3_S3_iPKNS_6ResultES3_z", diag_abort_result},
    {"_ZN2nn4diag6detail11NotNullImplEm", not_null},
    {"_ZN2nn6result6detail17OnUnhandledResultENS_6ResultE", result_unhandled},
    {"_ZN2nn3err9ShowErrorERKNS0_18ErrorResultVariantE", err_show_variant},
    {"_ZN2nn2os14FlushDataCacheEPKvm", keep},
    {"_ZNSt3__121__libcpp_thread_yieldEv", keep},
    {"_ZN2nn2fs25EnableGlobalFileDataCacheEPvm", keep},
    {"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE", hid_touch_one},
    {"_ZN2nn3hid17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE", keep},
    {"_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE", keep},
    {"_ZN2nn3hid25GetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleE", ret1},        /* 1 = standard */
    {"_ZN2nn5audio19ListAudioDeviceNameEPNS0_15AudioDeviceNameEi", audio_device_list},
    {"_ZN2nn5audio29ExecuteAudioRendererRenderingENS0_19AudioRendererHandleE", keep},
    {"_ZN2nn3ngc15ProfanityFilter10InitializeEPvmb", ret0},
    {"_ZN2nn4bcat17DeliveryCacheFile4OpenEPKc", unavailable},
    {"_ZN2nn4bcat17DeliveryCacheFile7GetSizeEv", ret0},
    {"_ZN2nn4nifm19SetLocalNetworkModeEb", keep},
    {"_ZN2nn4nifm22GetCurrentIpConfigInfoEPNS_6socket6InAddrES3_S3_S3_S3_", unavailable},
    {"_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE", unavailable},
    {"_ZN2nn5prepo12AddSessionIdEPNS0_10PlayReportEPKc", ret0},
    {"_ZN2nn5album14SaveScreenshotEPKvmNS0_9ImageSizeENS0_16ImageOrientationENS0_17AlbumReportOptionE", unavailable},
    {"_ZN2nn5album14ShowAlbumFilesEv", keep},
    {"_ZN2nn3mii7EditMiiEPNS0_8CharInfoERKS1_", mii_edit},
    {"_ZN2nn3mii9CreateMiiEPNS0_8CharInfoE", mii_create},
    {"_ZN2nn3mii9AppendMiiERKNS0_8DatabaseERKNS0_8CharInfoE", mii_not_found},
    {"_ZNK2nn3mii8Database14IsFullDatabaseEv", ret0},
    {"nnsocketInetHtonl", swap32}, {"nnsocketInetNtohl", swap32},
    {"nnsslConnectionPeek", unavailable}, {"nnsslConnectionGetNextAlpnProto", unavailable}, {"nnsslConnectionSetNextAlpnProto", unavailable},
};

void register_more_imports(void) {
    for (size_t i = 0; i < sizeof more_imports / sizeof more_imports[0]; i++)
        if (!import_lookup(more_imports[i].name)) register_imports(&more_imports[i], 1);
}
