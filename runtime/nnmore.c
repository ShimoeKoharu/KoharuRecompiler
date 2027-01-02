/* System functions only the other games (Miitopia, Super Mario 3D World, Super Mario RPG) import: service calls the lifted
 * SDK code cannot answer. What is pure SDK code is lifted instead (sdklift_roots.txt, "asked for by the other games").
 * Registered after tomo.c and fills only: a name that already has a handler keeps it, so Tomodachi Life is unchanged.
 * To see what a game still lacks: SSBU_AUDIT_DUMP=<file> (docs/NEW_GAME.md). */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"
#include "sdklift.h"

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
void mousetouch_screen(uint64_t out, int n);             /* mousetouch.c: the mouse is the finger */
static void hid_touch_one(Ctx *c) { mousetouch_screen(A0, 1); }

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

/* ---- Unity games (Super Mario RPG). What is pure library code is lifted from their own sdk file (sdklift_roots.txt); threads, files and
 * stdio are in os_threads.c, nnfs.c, nnlibc2.c and clib.c. */
void os_init_event(uint64_t key, int autoclear);         /* os_threads.c */
static void touch_all(Ctx *c, int n, int list) {         /* TouchScreenState<n>: time, count, n touches of 40 bytes */
    if (list && (int)A1 < 1) { RET(0); return; }
    mousetouch_screen(A0, n);
    if (list) RET(1);
}
#define TOUCH(X) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15)
#define TOUCH_FN(n) static void touch_##n(Ctx *c) { touch_all(c, n, 0); } static void touches_##n(Ctx *c) { touch_all(c, n, 1); }
#define TOUCH_DEF(n) {"_ZN2nn3hid19GetTouchScreenStateILm" #n "EEEvPNS0_16TouchScreenStateIXT_EEE", touch_##n}, {"_ZN2nn3hid20GetTouchScreenStatesILm" #n "EEEiPNS0_16TouchScreenStateIXT_EEEi", touches_##n},
TOUCH(TOUCH_FN)
TOUCH_FN(1)
static void hid_bind_style_event(Ctx *c) { os_init_event(A1, (int)A2 == 1); }                  /* (npad id, SystemEventType *, clear mode): never signalled */
static void aoc_changed_event(Ctx *c) { os_init_event(A0, 1); RET(0); }
static void account_users(Ctx *c) {                      /* (int *count, Uid *out, int max): open or qualified users = the one local user */
    ImportFn f = import_lookup("_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi");
    if (!f) f = extra_import_lookup("_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi");
    if (f) f(c); else { wr32(A0, 0); RET(0); }
}
static void account_user_count(Ctx *c) { wr32(A0, 1); RET(0); }
static void account_last_user(Ctx *c) { int n; A1 = A0; A0 = (uint64_t)(uintptr_t)&n; A2 = 1; account_users(c); }      /* (Uid *out) */
static void account_no_image(Ctx *c) { if (A0) wr64(A0, 0); RET(RESULT_UNAVAILABLE); }
static void oe_device_id(Ctx *c) { memcpy((void *)(uintptr_t)A0, "Koharu PC native", 16); }   /* (Uuid *): any fixed value */
static void ngc_clean(Ctx *c) { wr8(A0, 0); RET(0); }
static void copy_bytes(Ctx *c) { memcpy((void *)(uintptr_t)A1, (void *)(uintptr_t)A2, (size_t)A3); }      /* CopyMemoryPoolData(pool, dst, src, size) */
static void c_exit(Ctx *c) { ImportFn f = import_lookup("_ZN2nn2oe15ExitApplicationEv"); if (!f) f = extra_import_lookup("_ZN2nn2oe15ExitApplicationEv"); if (f) f(c); }
static void c_clock_gettime(Ctx *c) {                    /* (clock, struct timespec *): 0 the time of day, else since the start */
    if (A0 == 0) { FILETIME ft; GetSystemTimeAsFileTime(&ft); uint64_t t = ((uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 116444736000000000ull; wr64(A1, t / 10000000); wr64(A1 + 8, t % 10000000 * 100); }
    else { LARGE_INTEGER n, f; QueryPerformanceCounter(&n); QueryPerformanceFrequency(&f); wr64(A1, (uint64_t)(n.QuadPart / f.QuadPart)); wr64(A1 + 8, (uint64_t)((double)(n.QuadPart % f.QuadPart) * 1e9 / (double)f.QuadPart)); }
    RET(0);
}
static void c_localtime(Ctx *c) {                        /* (const time_t *) */
    time_t t = (time_t)rd64(A0), g;
    struct tm u = *gmtime(&t); u.tm_isdst = -1; g = mktime(&u);
    int64_t here = (int64_t)t + (int64_t)difftime(t, g);
    ImportFn f = import_lookup("gmtime"); if (!f) f = extra_import_lookup("gmtime");
    A0 = (uint64_t)(uintptr_t)&here;
    if (f) f(c); else RET(0);
}
static void no_posix(Ctx *c) {                           /* files go through nn::fs, and there is no network: -1, errno ENOSYS */
    ImportFn f = import_lookup("__errno_location"); if (!f) f = extra_import_lookup("__errno_location");
    if (f) { f(c); wr32(A0, 38); }
    RET(-1);
}
static void no_address(Ctx *c) { RET(-3); }              /* EAI_AGAIN */
/* _setjmp: Unity's garbage collector calls it only to get x19..x30, sp and d8..d15 onto the stack, where it then looks for pointers.
 * Nobody jumps back to it: c_longjmp (nnmisc.c) stops with a message on a buffer without its own mark. */
static void c_save_registers(Ctx *c) {
    uint64_t b = A0;
    for (int i = 0; i < 13; i++) wr64(b + 8 * (uint64_t)i, c->x[19 + i]);
    for (int i = 0; i < 8; i++) wr64(b + 104 + 8 * (uint64_t)i, c->v[8 + i].d[0]);
    RET(0);
}
static const int64_t k_sample_interval = 5000000;        /* nn::hid::VibrationNode::DefaultVibrationSampleInterval: a TimeSpan of 5 ms */

static void os_tick_ordered(Ctx *c) { ImportFn f = import_lookup("_ZN2nn2os13GetSystemTickEv"); if (!f) f = extra_import_lookup("_ZN2nn2os13GetSystemTickEv"); f(c); }
static void os_cs_init(Ctx *c) { wr32(A0, 0); }          /* InternalCriticalSectionImplByHorizon: one word, 0 = free */
static void friends_done(Ctx *c) { wr8(A0, 1); RET(0); }
static void friends_done_this(Ctx *c) { wr8(A1, 1); RET(0); }                                  /* AsyncContext::HasDone(bool *) */
static void friends_none(Ctx *c) { wr32(A0, 0); RET(0); }                                      /* (int *count, ...): nobody */
static void ir_status(Ctx *c) { RET(1); }                /* IrCameraStatus_Unsupported */
static void same_fd(Ctx *c) { (void)c; }
static void streambuf_setbuf(Ctx *c) { (void)c; }        /* returns this */
static const int64_t k_chunk_duration = 40000000;        /* nn::hid::VibrationConverter::ChunkDuration: a TimeSpan */

static const ImportDef unity_imports[] = {
    TOUCH(TOUCH_DEF) {"_ZN2nn3hid20GetTouchScreenStatesILm1EEEiPNS0_16TouchScreenStateIXT_EEEi", touches_1},
    {"_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS2_14EventClearModeE", hid_bind_style_event},
    {"_ZN2nn3hid20IsVibrationPermittedEv", ret1}, {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE", ret0},
    {"_ZN2nn3aoc31GetAddOnContentListChangedEventEPNS_2os11SystemEventE", aoc_changed_event},
    {"_ZN2nn7account12GetUserCountEPi", account_user_count}, {"_ZN2nn7account13ListOpenUsersEPiPNS0_3UidEi", account_users},
    {"_ZN2nn7account18ListQualifiedUsersEPiPNS0_3UidEi", account_users}, {"_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE", account_last_user},
    {"_ZN2nn7account16LoadProfileImageEPmPvmRKNS0_3UidE", account_no_image},
    {"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", oe_device_id},
    {"_ZN2nn3ngc47CheckProfanityWordsInTextForPlatformRegionChinaEPbPKc", ngc_clean},
    {"_ZN2nn5audio18CopyMemoryPoolDataEPKNS0_14MemoryPoolTypeEPvPKvm", copy_bytes},
    {"_ZN2nn5audio13ListAudioOutsEPNS0_12AudioOutInfoEi", audio_device_list},
    {"_ZN2nn4nifm26GetCurrentPrimaryIpAddressEPNS_6socket6InAddrE", unavailable},
    {"_ZN2nn7account12ShowUserCreatorEv", unavailable}, {"_ZN2nn4time23StandardUserSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", unavailable},
    {"_ZN2nn2os20GetSystemTickOrderedEv", os_tick_ordered}, {"_ZN2nn2os29IsVirtualAddressMemoryEnabledEv", ret1},
    {"_ZN2nn2os6detail36InternalCriticalSectionImplByHorizonC1Ev", os_cs_init}, {"_ZN2nn2os6detail36InternalCriticalSectionImplByHorizon10InitializeEv", os_cs_init},
    {"_ZN2nn7friends12AsyncContext7HasDoneEPb", friends_done_this}, {"_ZN2nn7friends27CheckFriendListAvailabilityEPb", friends_done},
    {"_ZN2nn7friends27CheckFriendListAvailabilityEPbRKNS_7account3UidE", friends_done}, {"_ZN2nn7friends32CheckBlockedUserListAvailabilityEPb", friends_done},
    {"_ZN2nn7friends32CheckBlockedUserListAvailabilityEPbRKNS_7account3UidE", friends_done},
    {"_ZN2nn7friends18GetBlockedUserListEPiPNS_7account23NetworkServiceAccountIdEii", friends_none},
    {"_ZN2nn7friends13GetFriendListEPiPNS_7account23NetworkServiceAccountIdEiiRKNS0_12FriendFilterE", friends_none},
    {"_ZN2nn7friends13GetFriendListEPiPNS_7account23NetworkServiceAccountIdERKNS2_3UidEiiRKNS0_12FriendFilterE", friends_none},
    {"_ZN2nn7friends13GetFriendListEPiPNS0_6FriendEiiRKNS0_12FriendFilterE", friends_none},
    {"_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE", friends_none},
    {"_ZN2nn7friends18GetBlockedUserListEPiPNS_7account23NetworkServiceAccountIdERKNS2_3UidEii", friends_none},
    {"_ZN2nn8irsensor17GetIrCameraStatusERKNS0_14IrCameraHandleE", ir_status},
    {"_nnmusl_socket_TranslateFileDescriptorFromNnmuslToNative", same_fd}, {"_nnmusl_socket_TranslateNnmuslFileDescriptorOrPassThrough", same_fd},
    {"_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6setbufEPcl", streambuf_setbuf},
    {"_setjmp", c_save_registers}, {"exit", c_exit}, {"clock_gettime", c_clock_gettime}, {"localtime", c_localtime},
    {"open", no_posix}, {"close", no_posix}, {"stat", no_posix}, {"unlink", no_posix}, {"fcntl", no_posix}, {"opendir", ret0}, {"readdir", ret0}, {"closedir", no_posix},
    {"socket", no_posix}, {"bind", no_posix}, {"connect", no_posix}, {"getsockname", no_posix}, {"recv", no_posix}, {"recvfrom", no_posix}, {"send", no_posix},
    {"sendto", no_posix}, {"setsockopt", no_posix}, {"select", no_posix}, {"getaddrinfo", no_address}, {"getnameinfo", no_address},
};
extern const ImportDef unity_os_imports[], unity_fs_imports[];
extern const int unity_os_count, unity_fs_count;
static void fill(const ImportDef *d, int n) { for (int i = 0; i < n; i++) if (!import_lookup(d[i].name)) register_imports(&d[i], 1); }

void register_more_imports(void) {
    { void keyunity_install(void); keyunity_install(); void mousetouch_install(void); mousetouch_install(); }
    for (size_t i = 0; i < sizeof more_imports / sizeof more_imports[0]; i++)
        if (!import_lookup(more_imports[i].name)) register_imports(&more_imports[i], 1);
    /* C and C++ library functions nobody implements here: the game's own sdk has them (sdklift_rt.c connects only nn:: names by itself) */
    if (g_game_build == GAME_OTHER)
        for (int i = 0; i < dyn_sym_count; i++) if (!dyn_syms[i].defined && dyn_syms[i].name[0] && !import_lookup(dyn_syms[i].name)) sdk_install(dyn_syms[i].name);
    fill(unity_os_imports, unity_os_count); fill(unity_fs_imports, unity_fs_count);
    fill(unity_imports, (int)(sizeof unity_imports / sizeof unity_imports[0]));
    import_set_address("_ZN2nn3hid18VibrationConverter13ChunkDurationE", (void *)(uintptr_t)&k_chunk_duration);
    import_set_address("_ZN2nn3hid13VibrationNode30DefaultVibrationSampleIntervalE", (void *)(uintptr_t)&k_sample_interval);
}
