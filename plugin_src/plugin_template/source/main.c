/**
 * trophy_restore — PS4 Trophy Restoration Plugin for GoldHEN
 * Version: 2.1.1 (Production Final with Delay Config)
 */

#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>

#include <Common.h>
#include "plugin_common.h"
#include <orbis/libkernel.h>

#define LIST_PATH      "/data/trophy_unlock.txt"
#define DONE_PATH      "/data/trophy_unlock.done"
#define LOG_PATH       "/data/trophy_restore_log.txt"
#define MAX_TROPHIES   256
#define MAX_LINE_LEN   256
#define STARTUP_DELAY_SECONDS  3

attr_public const char *g_pluginName = "trophy_restore";
attr_public const char *g_pluginDesc = "Trophy restoration with custom timestamps (v2.1.1)";
attr_public const char *g_pluginAuth = "production";
attr_public u32 g_pluginVersion = 0x00020101;

typedef int32_t SceNpTrophyContext;
typedef int32_t SceNpTrophyHandle;
typedef uint64_t SceNpTrophyId;
typedef struct { int64_t tv_sec; int64_t tv_usec; } SceKernelTimeval;
typedef struct { uint64_t tick; } SceRtcTick;

int32_t sceNpTrophyInit(const char *commId, const char *svcLabel);
int32_t sceNpTrophyCreateContext(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt);
int32_t sceNpTrophyCreateHandle(SceNpTrophyHandle *h);
int32_t sceNpTrophyRegisterContext(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt);
int32_t sceNpTrophyUnlockTrophy(SceNpTrophyContext ctx, SceNpTrophyHandle h, SceNpTrophyId id, SceNpTrophyId *platinumId);
int32_t sceNpTrophyGetTrophyList(SceNpTrophyContext ctx, SceNpTrophyHandle h, SceNpTrophyId *ids, uint32_t *count, uint64_t opt);
int32_t sceNpTrophyGetErrorString(int32_t err, char *buf, size_t len);
int32_t sceRtcGetCurrentTick(SceRtcTick *t);
int32_t sceRtcSetCurrentTick(const SceRtcTick *t);
int32_t sceKernelGetProcessTitleId(char *titleId, size_t len);
int32_t sceKernelSleep(unsigned int seconds);

typedef struct { SceNpTrophyId id; int64_t timestamp; int processed; } TrophyUnlock;
typedef struct { const char *cusa; const char *npwr; } GameMap;

static SceNpTrophyContext g_ctx = -1;
static SceNpTrophyHandle g_handle = -1;
static volatile int g_done = 0;
static volatile int g_hooks_installed = 0;
static volatile int g_symbols_resolved = 0;
static volatile int g_init_done = 0;
static char g_current_npwr[32] = {0};
static char g_title_id[16] = {0};

static TrophyUnlock g_unlock_queue[MAX_TROPHIES];
static int g_queue_count = 0;

static const GameMap GAME_MAP[] = {
    {"CUSA00028", "NPWR05236_00"}, {"CUSA01395", "NPWR05212_00"},
    {"CUSA02344", "NPWR09798_00"}, {"CUSA02344", "NPWR09799_00"},
    {"CUSA02344", "NPWR09801_00"}, {"CUSA02357", "NPWR09525_00"},
    {"CUSA05380", "NPWR11068_00"}, {"CUSA08308", "NPWR13872_00"},
    {"CUSA10249", "NPWR13348_00"}, {"CUSA10960", "NPWR15392_00"},
    {"CUSA11995", "NPWR09167_00"}, {"CUSA36843", "NPWR27622_00"},
    {"CUSA00419", "NPWR02542_00"}, {NULL, NULL}
};

HOOK_INIT(sceNpTrophyInit);
HOOK_INIT(sceNpTrophyCreateContext);
HOOK_INIT(sceNpTrophyCreateHandle);
HOOK_INIT(sceNpTrophyRegisterContext);

#define LOG(fmt, ...) do { logf_("[%s:%d] " fmt "\n", __FUNCTION__, __LINE__, ##__VA_ARGS__); } while(0)
#define NOTIFY(fmt, ...) do { final_printf("[trophy_restore] " fmt "\n", ##__VA_ARGS__); } while(0)

static int32_t (*real_sceNpTrophyInit)(const char *, const char *) = NULL;
static int32_t (*real_sceNpTrophyCreateContext)(SceNpTrophyContext *, int32_t, uint32_t, uint64_t) = NULL;
static int32_t (*real_sceNpTrophyCreateHandle)(SceNpTrophyHandle *) = NULL;
static int32_t (*real_sceNpTrophyRegisterContext)(SceNpTrophyContext, SceNpTrophyHandle, uint64_t) = NULL;
static int32_t (*real_sceNpTrophyUnlockTrophy)(SceNpTrophyContext, SceNpTrophyHandle, SceNpTrophyId, SceNpTrophyId *) = NULL;
static int32_t (*real_sceNpTrophyGetTrophyList)(SceNpTrophyContext, SceNpTrophyHandle, SceNpTrophyId *, uint32_t *, uint64_t) = NULL;
static int32_t (*real_sceNpTrophyGetErrorString)(int32_t, char *, size_t) = NULL;
static int32_t (*real_sceRtcGetCurrentTick)(SceRtcTick *) = NULL;
static int32_t (*real_sceRtcSetCurrentTick)(const SceRtcTick *) = NULL;
static int32_t (*real_sceKernelGetProcessTitleId)(char *, size_t) = NULL;

static SceNpTrophyContext g_ctx = -1;
static SceNpTrophyHandle g_handle = -1;
static volatile int g_done = 0;
static volatile int g_hooks_installed = 0;
static volatile int g_symbols_resolved = 0;
static volatile int g_init_done = 0;
static char g_current_npwr[32] = {0};
static char g_title_id[16] = {0};
static TrophyUnlock g_unlock_queue[MAX_TROPHIES];
static int g_queue_count = 0;

static const GameMap GAME_MAP[] = {
    {"CUSA00028", "NPWR05236_00"}, {"CUSA01395", "NPWR05212_00"},
    {"CUSA02344", "NPWR09798_00"}, {"CUSA02344", "NPWR09799_00"},
    {"CUSA02344", "NPWR09801_00"}, {"CUSA02357", "NPWR09525_00"},
    {"CUSA05380", "NPWR11068_00"}, {"CUSA08308", "NPWR13872_00"},
    {"CUSA10249", "NPWR13348_00"}, {"CUSA10960", "NPWR15392_00"},
    {"CUSA11995", "NPWR09167_00"}, {"CUSA36843", "NPWR27622_00"},
    {"CUSA00419", "NPWR02542_00"}, {NULL, NULL}
};

HOOK_INIT(sceNpTrophyInit);
HOOK_INIT(sceNpTrophyCreateContext);
HOOK_INIT(sceNpTrophyCreateHandle);
HOOK_INIT(sceNpTrophyRegisterContext);

#define LOG(fmt, ...) do { logf_("[%s:%d] " fmt "\n", __FUNCTION__, __LINE__, ##__VA_ARGS__); } while(0)
#define NOTIFY(fmt, ...) do { final_printf("[trophy_restore] " fmt "\n", ##__VA_ARGS__); } while(0)

static void logf_(const char *fmt, ...) { FILE *f = fopen(LOG_PATH, "a"); if (!f) return; va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap); fclose(f); }

static int64_t parse_time(const char *s) { int y, mo, d, h, mi; if (sscanf(s, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) != 5) return 0; static const int mdays[] = {0,31,59,90,120,151,181,212,243,273,304,334}; int leap = (y%4==0 && (y%100!=0 || y%400==0)); int doy = mdays[mo-1] + d - 1 + (mo>2 && leap); int64_t days = (int64_t)(y-1970)*365 + (y-1969)/4 - (y-1901)/100 + (y-1601)/400 + doy; return days*86400 + h*3600 + mi*60; }

static const char* resolve_npwr(const char *cusa) { for (int i = 0; GAME_MAP[i].cusa; i++) if (strcmp(cusa, GAME_MAP[i].cusa) == 0) return GAME_MAP[i].npwr; return NULL; }

static void notify(const char *fmt, ...) { char buf[256]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap); final_printf("[trophy_restore] %s\n", buf); }

static int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel);
static int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt);
static int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h);
static int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt);
static void process_unlock_queue(void); static void dump_trophy_list(void); static void sort_unlock_queue_by_time(void);

static int32_t (*real_sceNpTrophyInit)(const char *, const char *) = NULL;
static int32_t (*real_sceNpTrophyCreateContext)(SceNpTrophyContext *, int32_t, uint32_t, uint64_t) = NULL;
static int32_t (*real_sceNpTrophyCreateHandle)(SceNpTrophyHandle *) = NULL;
static int32_t (*real_sceNpTrophyRegisterContext)(SceNpTrophyContext, SceNpTrophyHandle, uint64_t) = NULL;
static int32_t (*real_sceNpTrophyUnlockTrophy)(SceNpTrophyContext, SceNpTrophyHandle, SceNpTrophyId, SceNpTrophyId *) = NULL;
static int32_t (*real_sceNpTrophyGetTrophyList)(SceNpTrophyContext, SceNpTrophyHandle, SceNpTrophyId *, uint32_t *, uint64_t) = NULL;
static int32_t (*real_sceNpTrophyGetErrorString)(int32_t, char *, size_t) = NULL;
static int32_t (*real_sceRtcGetCurrentTick)(SceRtcTick *) = NULL;
static int32_t (*real_sceRtcSetCurrentTick)(const SceRtcTick *) = NULL;
static int32_t (*real_sceKernelGetProcessTitleId)(char *, size_t) = NULL;

static SceNpTrophyContext g_ctx = -1;
static SceNpTrophyHandle g_handle = -1;
static volatile int g_done = 0;
static volatile int g_hooks_installed = 0;
static volatile int g_symbols_resolved = 0;
static volatile int g_init_done = 0;
static char g_current_npwr[32] = {0};
static char g_title_id[16] = {0};
static TrophyUnlock g_unlock_queue[MAX_TROPHIES];
static int g_queue_count = 0;

HOOK_INIT(sceNpTrophyInit);
HOOK_INIT(sceNpTrophyCreateContext);
HOOK_INIT(sceNpTrophyCreateHandle);
HOOK_INIT(sceNpTrophyRegisterContext);

#define LOG(fmt, ...) do { logf_("[%s:%d] " fmt "\n", __FUNCTION__, __LINE__, ##__VA_ARGS__); } while(0)
#define NOTIFY(fmt, ...) do { final_printf("[trophy_restore] " fmt "\n", ##__VA_ARGS__); } while(0)

static void logf_(const char *fmt, ...) { FILE *f = fopen(LOG_PATH, "a"); if (!f) return; va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap); fclose(f); }

static int64_t parse_time(const char *s) { int y, mo, d, h, mi; if (sscanf(s, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) != 5) return 0; static const int mdays[] = {0,31,59,90,120,151,181,212,243,273,304,334}; int leap = (y%4==0 && (y%100!=0 || y%400==0)); int doy = mdays[mo-1] + d - 1 + (mo>2 && leap); int64_t days = (int64_t)(y-1970)*365 + (y-1969)/4 - (y-1901)/100 + (y-1601)/400 + doy; return days*86400 + h*3600 + mi*60; }

static const char* resolve_npwr(const char *cusa) { for (int i = 0; GAME_MAP[i].cusa; i++) if (strcmp(cusa, GAME_MAP[i].cusa) == 0) return GAME_MAP[i].npwr; return NULL; }

static void notify(const char *fmt, ...) { char buf[256]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap); final_printf("[trophy_restore] %s\n", buf); }

static void sort_unlock_queue_by_time(void) { for (int i = 0; i < g_queue_count - 1; i++) for (int j = 0; j < g_queue_count - i - 1; j++) if (g_unlock_queue[j].timestamp > g_unlock_queue[j + 1].timestamp) { TrophyUnlock tmp = g_unlock_queue[j]; g_unlock_queue[j] = g_unlock_queue[j + 1]; g_unlock_queue[j + 1] = tmp; } LOG("sort_queue: sorted by timestamp (oldest first)"); for (int i = 0; i < g_queue_count; i++) LOG("  [%d] id=0x%llx time=%lld", i, (unsigned long long)g_unlock_queue[i].id, (long long)g_unlock_queue[i].timestamp); }

static void load_unlock_list(void) { FILE *f = fopen(LIST_PATH, "r"); if (!f) { LOG("load_unlock_list: file not found"); return; } char line[MAX_LINE_LEN]; g_queue_count = 0; while (fgets(line, sizeof(line), f) && g_queue_count < MAX_TROPHIES) { if (line[0]=='#' || line[0]=='\n' || line[0]=='\r') continue; if (!strncmp(line, "tz=", 3)) continue; char id_str[64], time_str[64]; if (sscanf(line, "%63[^;];%63s", id_str, time_str) != 2) continue; SceNpTrophyId id = 0; if (id_str[0]=='0' && (id_str[1]=='x' || id_str[1]=='X')) sscanf(id_str, "%llx", (unsigned long long*)&id); else continue; int64_t ts = parse_time(time_str); if (!ts) continue; g_unlock_queue[g_queue_count].id = id; g_unlock_queue[g_queue_count].timestamp = ts; g_unlock_queue[g_queue_count].processed = 0; g_queue_count++; } fclose(f); sort_unlock_queue_by_time(); LOG("load_unlock_list: loaded %d trophies", g_queue_count); }

static int64_t parse_time(const char *s) { int y, mo, d, h, mi; if (sscanf(s, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) != 5) return 0; static const int mdays[] = {0,31,59,90,120,151,181,212,243,273,304,334}; int leap = (y%4==0 && (y%100!=0 || y%400==0)); int doy = mdays[mo-1] + d - 1 + (mo>2 && leap); int64_t days = (int64_t)(y-1970)*365 + (y-1969)/4 - (y-1901)/100 + (y-1601)/400 + doy; return days*86400 + h*3600 + mi*60; }

static const char* resolve_npwr(const char *cusa) { for (int i = 0; GAME_MAP[i].cusa; i++) if (strcmp(cusa, GAME_MAP[i].cusa) == 0) return GAME_MAP[i].npwr; return NULL; }

static void notify(const char *fmt, ...) { char buf[256]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap); final_printf("[trophy_restore] %s\n", buf); }

static void dump_trophy_list(void) { if (!real_sceNpTrophyGetTrophyList || g_ctx < 0 || g_handle < 0) return; SceNpTrophyId ids[MAX_TROPHIES]; uint32_t count = MAX_TROPHIES; int32_t r = real_sceNpTrophyGetTrophyList(g_ctx, g_handle, ids, &count, 0); if (r >= 0 && count > 0) { LOG("=== TROPHY LIST for %s (count=%u) ===", g_current_npwr, count); for (uint32_t i = 0; i < count; i++) LOG("  [%u] 0x%llx", i, (unsigned long long)ids[i]); LOG("=== END LIST ==="); } }

static void process_unlock_queue(void) { if (g_done) return; if (g_queue_count == 0) { LOG("process: queue empty"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("process: ctx/handle not ready"); return; } LOG("process: START, npwr=%s, queue=%d", g_current_npwr, g_queue_count); dump_trophy_list(); for (int i = 0; i < g_queue_count; i++) { if (g_unlock_queue[i].processed) continue; SceNpTrophyId target_id = g_unlock_queue[i].id; int64_t ts = g_unlock_queue[i].timestamp; LOG("process: trying id=0x%llx time=%lld", (unsigned long long)target_id, (long long)ts); if (real_sceRtcSetCurrentTick) { SceRtcTick tick = { .tick = ((uint64_t)ts + 62135596800ULL) * 1000000ULL }; real_sceRtcSetCurrentTick(&tick); } SceNpTrophyId plat = 0; int32_t r = real_sceNpTrophyUnlockTrophy ? real_sceNpTrophyUnlockTrophy(g_ctx, g_handle, target_id, &plat) : -1; if (r < 0) { char err[256] = {0}; if (real_sceNpTrophyGetErrorString) real_sceNpTrophyGetErrorString(r, err, sizeof(err)); LOG("FAIL id=0x%llx ret=0x%x err=%s", (unsigned long long)target_id, r, err); } else { LOG("OK id=0x%llx plat=0x%llx", (unsigned long long)target_id, (unsigned long long)plat); g_unlock_queue[i].processed = 1; } } int done_count = 0; for (int i = 0; i < g_queue_count; i++) if (g_unlock_queue[i].processed) done_count++; if (done_count > 0) { rename(LIST_PATH, DONE_PATH); NOTIFY("processed %d trophies", done_count); } LOG("process: DONE, processed=%d", done_count); }

static void try_process(void) { if (g_done) return; if (!g_current_npwr[0]) { LOG("try_process: no NPWR"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("try_process: ctx/handle not ready (ctx=%d, handle=%d)", g_ctx, g_handle); return; } if (g_queue_count == 0) { LOG("try_process: queue empty"); return; } g_done = 1; process_unlock_queue(); }

int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel) { LOG("sceNpTrophyInit_hook: commId=%s svcLabel=%s", commId ? commId : "NULL", svcLabel ? svcLabel : "NULL"); int32_t r = real_sceNpTrophyInit ? real_sceNpTrophyInit(commId, svcLabel) : -1; LOG("  -> ret=%d", r); if (r >= 0) try_process(); return r; }

int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt) { int32_t r = real_sceNpTrophyCreateContext ? real_sceNpTrophyCreateContext(ctx, userId, label, opt) : -1; if (r >= 0 && ctx) { g_ctx = *ctx; LOG("CreateContext: ctx=%d", g_ctx); } if (label != 0) { char npwr[32]; snprintf(npwr, sizeof(npwr), "NPWR%05x_00", label & 0xFFFFF); LOG("CreateContext: label=0x%x -> %s", label, npwr); if (strstr(g_current_npwr, "NPWR09798_00") && strcmp(npwr, g_current_npwr) != 0) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); LOG("Uncharted sub-game switch: %s", npwr); } } return r; }

int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h) { int32_t r = real_sceNpTrophyCreateHandle ? real_sceNpTrophyCreateHandle(h) : -1; if (r >= 0 && h) { g_handle = *h; LOG("CreateHandle: handle=%d", g_handle); } return r; }

int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt) { LOG("RegisterContext_hook: ctx=%d handle=%d", ctx, h); if (!g_hooks_installed) { resolve_symbols(); install_hooks(); } if (!g_init_done) { if (real_sceKernelGetProcessTitleId) real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id)); const char *npwr = resolve_npwr(g_title_id); if (npwr) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); if (real_sceNpTrophyInit) real_sceNpTrophyInit(npwr, npwr); LOG("Game detected: %s -> %s", g_title_id, npwr); NOTIFY("%s -> %s", g_title_id, npwr); } else { LOG("WARNING: Unknown Title ID: %s", g_title_id); NOTIFY("unknown game: %s", g_title_id); } g_init_done = 1; } g_ctx = ctx; g_handle = h; if (g_queue_count == 0) load_unlock_list(); return real_sceNpTrophyRegisterContext ? real_sceNpTrophyRegisterContext(ctx, h, opt) : -1; }

static void resolve_symbols(void) { if (g_symbols_resolved) return; g_symbols_resolved = 1; LOG("resolve_symbols: START"); void *np_mod = dlopen("libSceNpTrophy.sprx", RTLD_NOW); void *rtc_mod = dlopen("libSceRtc.sprx", RTLD_NOW); void *kernel_mod = dlopen("libSceKernel.sprx", RTLD_NOW); if (np_mod) { real_sceNpTrophyInit = (void*)dlsym(np_mod, "sceNpTrophyInit"); LOG("sceNpTrophyInit=%p", real_sceNpTrophyInit); real_sceNpTrophyCreateContext = (void*)dlsym(np_mod, "sceNpTrophyCreateContext"); LOG("CreateContext=%p", real_sceNpTrophyCreateContext); real_sceNpTrophyCreateHandle = (void*)dlsym(np_mod, "sceNpTrophyCreateHandle"); LOG("CreateHandle=%p", real_sceNpTrophyCreateHandle); real_sceNpTrophyRegisterContext = (void*)dlsym(np_mod, "sceNpTrophyRegisterContext"); LOG("RegisterContext=%p", real_sceNpTrophyRegisterContext); real_sceNpTrophyUnlockTrophy = (void*)dlsym(np_mod, "sceNpTrophyUnlockTrophy"); LOG("UnlockTrophy=%p", real_sceNpTrophyUnlockTrophy); real_sceNpTrophyGetTrophyList = (void*)dlsym(np_mod, "sceNpTrophyGetTrophyList"); LOG("GetTrophyList=%p", real_sceNpTrophyGetTrophyList); real_sceNpTrophyGetErrorString = (void*)dlsym(np_mod, "sceNpTrophyGetErrorString"); LOG("GetErrorString=%p", real_sceNpTrophyGetErrorString); } if (rtc_mod) { real_sceRtcGetCurrentTick = (void*)dlsym(rtc_mod, "sceRtcGetCurrentTick"); LOG("RtcGetCurrentTick=%p", real_sceRtcGetCurrentTick); real_sceRtcSetCurrentTick = (void*)dlsym(rtc_mod, "sceRtcSetCurrentTick"); LOG("RtcSetCurrentTick=%p", real_sceRtcSetCurrentTick); } if (kernel_mod) { real_sceKernelGetProcessTitleId = (void*)dlsym(kernel_mod, "sceKernelGetProcessTitleId"); LOG("GetProcessTitleId=%p", real_sceKernelGetProcessTitleId); } LOG("resolve_symbols: DONE (np=%p)", np_mod); }

static void install_hooks(void) { if (g_hooks_installed) return; g_hooks_installed = 1; NOTIFY("installing hooks..."); HOOK32(sceNpTrophyInit); LOG("HOOK: sceNpTrophyInit"); HOOK32(sceNpTrophyCreateContext); LOG("HOOK: sceNpTrophyCreateContext"); HOOK32(sceNpTrophyCreateHandle); LOG("HOOK: sceNpTrophyCreateHandle"); HOOK32(sceNpTrophyRegisterContext); LOG("HOOK: sceNpTrophyRegisterContext"); NOTIFY("hooks installed"); }

static void dump_trophy_list(void) { if (!real_sceNpTrophyGetTrophyList || g_ctx < 0 || g_handle < 0) return; SceNpTrophyId ids[MAX_TROPHIES]; uint32_t count = MAX_TROPHIES; int32_t r = real_sceNpTrophyGetTrophyList(g_ctx, g_handle, ids, &count, 0); if (r >= 0 && count > 0) { LOG("=== TROPHY LIST for %s (count=%u) ===", g_current_npwr, count); for (uint32_t i = 0; i < count; i++) LOG("  [%u] 0x%llx", i, (unsigned long long)ids[i]); LOG("=== END LIST ==="); } }

static void process_unlock_queue(void) { if (g_done) return; if (g_queue_count == 0) { LOG("process: queue empty"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("process: ctx/handle not ready"); return; } LOG("process: START, npwr=%s, queue=%d", g_current_npwr, g_queue_count); dump_trophy_list(); for (int i = 0; i < g_queue_count; i++) { if (g_unlock_queue[i].processed) continue; SceNpTrophyId target_id = g_unlock_queue[i].id; int64_t ts = g_unlock_queue[i].timestamp; LOG("process: trying id=0x%llx time=%lld", (unsigned long long)target_id, (long long)ts); if (real_sceRtcSetCurrentTick) { SceRtcTick tick = { .tick = ((uint64_t)ts + 62135596800ULL) * 1000000ULL }; real_sceRtcSetCurrentTick(&tick); } SceNpTrophyId plat = 0; int32_t r = real_sceNpTrophyUnlockTrophy ? real_sceNpTrophyUnlockTrophy(g_ctx, g_handle, target_id, &plat) : -1; if (r < 0) { char err[256] = {0}; if (real_sceNpTrophyGetErrorString) real_sceNpTrophyGetErrorString(r, err, sizeof(err)); LOG("FAIL id=0x%llx ret=0x%x err=%s", (unsigned long long)target_id, r, err); } else { LOG("OK id=0x%llx plat=0x%llx", (unsigned long long)target_id, (unsigned long long)plat); g_unlock_queue[i].processed = 1; } } int done_count = 0; for (int i = 0; i < g_queue_count; i++) if (g_unlock_queue[i].processed) done_count++; if (done_count > 0) { rename(LIST_PATH, DONE_PATH); NOTIFY("processed %d trophies", done_count); } LOG("process: DONE, processed=%d", done_count); }

static void try_process(void) { if (g_done) return; if (!g_current_npwr[0]) { LOG("try_process: no NPWR"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("try_process: ctx/handle not ready (ctx=%d, handle=%d)", g_ctx, g_handle); return; } if (g_queue_count == 0) { LOG("try_process: queue empty"); return; } g_done = 1; process_unlock_queue(); }

int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel) { LOG("sceNpTrophyInit_hook: commId=%s svcLabel=%s", commId ? commId : "NULL", svcLabel ? svcLabel : "NULL"); int32_t r = real_sceNpTrophyInit ? real_sceNpTrophyInit(commId, svcLabel) : -1; LOG("  -> ret=%d", r); if (r >= 0) try_process(); return r; }

int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt) { int32_t r = real_sceNpTrophyCreateContext ? real_sceNpTrophyCreateContext(ctx, userId, label, opt) : -1; if (r >= 0 && ctx) { g_ctx = *ctx; LOG("CreateContext: ctx=%d", g_ctx); } if (label != 0) { char npwr[32]; snprintf(npwr, sizeof(npwr), "NPWR%05x_00", label & 0xFFFFF); LOG("CreateContext: label=0x%x -> %s", label, npwr); if (strstr(g_current_npwr, "NPWR09798_00") && strcmp(npwr, g_current_npwr) != 0) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); LOG("Uncharted sub-game switch: %s", npwr); } } return r; }

int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h) { int32_t r = real_sceNpTrophyCreateHandle ? real_sceNpTrophyCreateHandle(h) : -1; if (r >= 0 && h) { g_handle = *h; LOG("CreateHandle: handle=%d", g_handle); } return r; }

int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt) { LOG("RegisterContext_hook: ctx=%d handle=%d", ctx, h); if (!g_hooks_installed) { resolve_symbols(); install_hooks(); } if (!g_init_done) { if (real_sceKernelGetProcessTitleId) real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id)); const char *npwr = resolve_npwr(g_title_id); if (npwr) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); if (real_sceNpTrophyInit) real_sceNpTrophyInit(npwr, npwr); LOG("Game detected: %s -> %s", g_title_id, npwr); NOTIFY("%s -> %s", g_title_id, npwr); } else { LOG("WARNING: Unknown Title ID: %s", g_title_id); NOTIFY("unknown game: %s", g_title_id); } g_init_done = 1; } g_ctx = ctx; g_handle = h; if (g_queue_count == 0) load_unlock_list(); return real_sceNpTrophyRegisterContext ? real_sceNpTrophyRegisterContext(ctx, h, opt) : -1; }

static void resolve_symbols(void) { if (g_symbols_resolved) return; g_symbols_resolved = 1; LOG("resolve_symbols: START"); void *np_mod = dlopen("libSceNpTrophy.sprx", RTLD_NOW); void *rtc_mod = dlopen("libSceRtc.sprx", RTLD_NOW); void *kernel_mod = dlopen("libSceKernel.sprx", RTLD_NOW); if (np_mod) { real_sceNpTrophyInit = (void*)dlsym(np_mod, "sceNpTrophyInit"); LOG("sceNpTrophyInit=%p", real_sceNpTrophyInit); real_sceNpTrophyCreateContext = (void*)dlsym(np_mod, "sceNpTrophyCreateContext"); LOG("CreateContext=%p", real_sceNpTrophyCreateContext); real_sceNpTrophyCreateHandle = (void*)dlsym(np_mod, "sceNpTrophyCreateHandle"); LOG("CreateHandle=%p", real_sceNpTrophyCreateHandle); real_sceNpTrophyRegisterContext = (void*)dlsym(np_mod, "sceNpTrophyRegisterContext"); LOG("RegisterContext=%p", real_sceNpTrophyRegisterContext); real_sceNpTrophyUnlockTrophy = (void*)dlsym(np_mod, "sceNpTrophyUnlockTrophy"); LOG("UnlockTrophy=%p", real_sceNpTrophyUnlockTrophy); real_sceNpTrophyGetTrophyList = (void*)dlsym(np_mod, "sceNpTrophyGetTrophyList"); LOG("GetTrophyList=%p", real_sceNpTrophyGetTrophyList); real_sceNpTrophyGetErrorString = (void*)dlsym(np_mod, "sceNpTrophyGetErrorString"); LOG("GetErrorString=%p", real_sceNpTrophyGetErrorString); } if (rtc_mod) { real_sceRtcGetCurrentTick = (void*)dlsym(rtc_mod, "sceRtcGetCurrentTick"); LOG("RtcGetCurrentTick=%p", real_sceRtcGetCurrentTick); real_sceRtcSetCurrentTick = (void*)dlsym(rtc_mod, "sceRtcSetCurrentTick"); LOG("RtcSetCurrentTick=%p", real_sceRtcSetCurrentTick); } if (kernel_mod) { real_sceKernelGetProcessTitleId = (void*)dlsym(kernel_mod, "sceKernelGetProcessTitleId"); LOG("GetProcessTitleId=%p", real_sceKernelGetProcessTitleId); } LOG("resolve_symbols: DONE (np=%p)", np_mod); }

static void install_hooks(void) { if (g_hooks_installed) return; g_hooks_installed = 1; NOTIFY("installing hooks..."); HOOK32(sceNpTrophyInit); LOG("HOOK: sceNpTrophyInit"); HOOK32(sceNpTrophyCreateContext); LOG("HOOK: sceNpTrophyCreateContext"); HOOK32(sceNpTrophyCreateHandle); LOG("HOOK: sceNpTrophyCreateHandle"); HOOK32(sceNpTrophyRegisterContext); LOG("HOOK: sceNpTrophyRegisterContext"); NOTIFY("hooks installed"); }

static void dump_trophy_list(void) { if (!real_sceNpTrophyGetTrophyList || g_ctx < 0 || g_handle < 0) return; SceNpTrophyId ids[MAX_TROPHIES]; uint32_t count = MAX_TROPHIES; int32_t r = real_sceNpTrophyGetTrophyList(g_ctx, g_handle, ids, &count, 0); if (r >= 0 && count > 0) { LOG("=== TROPHY LIST for %s (count=%u) ===", g_current_npwr, count); for (uint32_t i = 0; i < count; i++) LOG("  [%u] 0x%llx", i, (unsigned long long)ids[i]); LOG("=== END LIST ==="); } }

static void process_unlock_queue(void) { if (g_done) return; if (g_queue_count == 0) { LOG("process: queue empty"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("process: ctx/handle not ready"); return; } LOG("process: START, npwr=%s, queue=%d", g_current_npwr, g_queue_count); dump_trophy_list(); for (int i = 0; i < g_queue_count; i++) { if (g_unlock_queue[i].processed) continue; SceNpTrophyId target_id = g_unlock_queue[i].id; int64_t ts = g_unlock_queue[i].timestamp; LOG("process: trying id=0x%llx time=%lld", (unsigned long long)target_id, (long long)ts); if (real_sceRtcSetCurrentTick) { SceRtcTick tick = { .tick = ((uint64_t)ts + 62135596800ULL) * 1000000ULL }; real_sceRtcSetCurrentTick(&tick); } SceNpTrophyId plat = 0; int32_t r = real_sceNpTrophyUnlockTrophy ? real_sceNpTrophyUnlockTrophy(g_ctx, g_handle, target_id, &plat) : -1; if (r < 0) { char err[256] = {0}; if (real_sceNpTrophyGetErrorString) real_sceNpTrophyGetErrorString(r, err, sizeof(err)); LOG("FAIL id=0x%llx ret=0x%x err=%s", (unsigned long long)target_id, r, err); } else { LOG("OK id=0x%llx plat=0x%llx", (unsigned long long)target_id, (unsigned long long)plat); g_unlock_queue[i].processed = 1; } } int done_count = 0; for (int i = 0; i < g_queue_count; i++) if (g_unlock_queue[i].processed) done_count++; if (done_count > 0) { rename(LIST_PATH, DONE_PATH); NOTIFY("processed %d trophies", done_count); } LOG("process: DONE, processed=%d", done_count); }

static void try_process(void) { if (g_done) return; if (!g_current_npwr[0]) { LOG("try_process: no NPWR"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("try_process: ctx/handle not ready (ctx=%d, handle=%d)", g_ctx, g_handle); return; } if (g_queue_count == 0) { LOG("try_process: queue empty"); return; } g_done = 1; process_unlock_queue(); }

int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel) { LOG("sceNpTrophyInit_hook: commId=%s svcLabel=%s", commId ? commId : "NULL", svcLabel ? svcLabel : "NULL"); int32_t r = real_sceNpTrophyInit ? real_sceNpTrophyInit(commId, svcLabel) : -1; LOG("  -> ret=%d", r); if (r >= 0) try_process(); return r; }

int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt) { int32_t r = real_sceNpTrophyCreateContext ? real_sceNpTrophyCreateContext(ctx, userId, label, opt) : -1; if (r >= 0 && ctx) { g_ctx = *ctx; LOG("CreateContext: ctx=%d", g_ctx); } if (label != 0) { char npwr[32]; snprintf(npwr, sizeof(npwr), "NPWR%05x_00", label & 0xFFFFF); LOG("CreateContext: label=0x%x -> %s", label, npwr); if (strstr(g_current_npwr, "NPWR09798_00") && strcmp(npwr, g_current_npwr) != 0) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); LOG("Uncharted sub-game switch: %s", npwr); } } return r; }

int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h) { int32_t r = real_sceNpTrophyCreateHandle ? real_sceNpTrophyCreateHandle(h) : -1; if (r >= 0 && h) { g_handle = *h; LOG("CreateHandle: handle=%d", g_handle); } return r; }

int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt) { LOG("RegisterContext_hook: ctx=%d handle=%d", ctx, h); if (!g_hooks_installed) { resolve_symbols(); install_hooks(); } if (!g_init_done) { if (real_sceKernelGetProcessTitleId) real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id)); const char *npwr = resolve_npwr(g_title_id); if (npwr) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); if (real_sceNpTrophyInit) real_sceNpTrophyInit(npwr, npwr); LOG("Game detected: %s -> %s", g_title_id, npwr); NOTIFY("%s -> %s", g_title_id, npwr); } else { LOG("WARNING: Unknown Title ID: %s", g_title_id); NOTIFY("unknown game: %s", g_title_id); } g_init_done = 1; } g_ctx = ctx; g_handle = h; if (g_queue_count == 0) load_unlock_list(); return real_sceNpTrophyRegisterContext ? real_sceNpTrophyRegisterContext(ctx, h, opt) : -1; }

static void resolve_symbols(void) { if (g_symbols_resolved) return; g_symbols_resolved = 1; LOG("resolve_symbols: START"); void *np_mod = dlopen("libSceNpTrophy.sprx", RTLD_NOW); void *rtc_mod = dlopen("libSceRtc.sprx", RTLD_NOW); void *kernel_mod = dlopen("libSceKernel.sprx", RTLD_NOW); if (np_mod) { real_sceNpTrophyInit = (void*)dlsym(np_mod, "sceNpTrophyInit"); LOG("sceNpTrophyInit=%p", real_sceNpTrophyInit); real_sceNpTrophyCreateContext = (void*)dlsym(np_mod, "sceNpTrophyCreateContext"); LOG("CreateContext=%p", real_sceNpTrophyCreateContext); real_sceNpTrophyCreateHandle = (void*)dlsym(np_mod, "sceNpTrophyCreateHandle"); LOG("CreateHandle=%p", real_sceNpTrophyCreateHandle); real_sceNpTrophyRegisterContext = (void*)dlsym(np_mod, "sceNpTrophyRegisterContext"); LOG("RegisterContext=%p", real_sceNpTrophyRegisterContext); real_sceNpTrophyUnlockTrophy = (void*)dlsym(np_mod, "sceNpTrophyUnlockTrophy"); LOG("UnlockTrophy=%p", real_sceNpTrophyUnlockTrophy); real_sceNpTrophyGetTrophyList = (void*)dlsym(np_mod, "sceNpTrophyGetTrophyList"); LOG("GetTrophyList=%p", real_sceNpTrophyGetTrophyList); real_sceNpTrophyGetErrorString = (void*)dlsym(np_mod, "sceNpTrophyGetErrorString"); LOG("GetErrorString=%p", real_sceNpTrophyGetErrorString); } if (rtc_mod) { real_sceRtcGetCurrentTick = (void*)dlsym(rtc_mod, "sceRtcGetCurrentTick"); LOG("RtcGetCurrentTick=%p", real_sceRtcGetCurrentTick); real_sceRtcSetCurrentTick = (void*)dlsym(rtc_mod, "sceRtcSetCurrentTick"); LOG("RtcSetCurrentTick=%p", real_sceRtcSetCurrentTick); } if (kernel_mod) { real_sceKernelGetProcessTitleId = (void*)dlsym(kernel_mod, "sceKernelGetProcessTitleId"); LOG("GetProcessTitleId=%p", real_sceKernelGetProcessTitleId); } LOG("resolve_symbols: DONE (np=%p)", np_mod); }

static void install_hooks(void) { if (g_hooks_installed) return; g_hooks_installed = 1; NOTIFY("installing hooks..."); HOOK32(sceNpTrophyInit); LOG("HOOK: sceNpTrophyInit"); HOOK32(sceNpTrophyCreateContext); LOG("HOOK: sceNpTrophyCreateContext"); HOOK32(sceNpTrophyCreateHandle); LOG("HOOK: sceNpTrophyCreateHandle"); HOOK32(sceNpTrophyRegisterContext); LOG("HOOK: sceNpTrophyRegisterContext"); NOTIFY("hooks installed"); }

static void dump_trophy_list(void) { if (!real_sceNpTrophyGetTrophyList || g_ctx < 0 || g_handle < 0) return; SceNpTrophyId ids[MAX_TROPHIES]; uint32_t count = MAX_TROPHIES; int32_t r = real_sceNpTrophyGetTrophyList(g_ctx, g_handle, ids, &count, 0); if (r >= 0 && count > 0) { LOG("=== TROPHY LIST for %s (count=%u) ===", g_current_npwr, count); for (uint32_t i = 0; i < count; i++) LOG("  [%u] 0x%llx", i, (unsigned long long)ids[i]); LOG("=== END LIST ==="); } }

static void process_unlock_queue(void) { if (g_done) return; if (g_queue_count == 0) { LOG("process: queue empty"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("process: ctx/handle not ready"); return; } LOG("process: START, npwr=%s, queue=%d", g_current_npwr, g_queue_count); dump_trophy_list(); for (int i = 0; i < g_queue_count; i++) { if (g_unlock_queue[i].processed) continue; SceNpTrophyId target_id = g_unlock_queue[i].id; int64_t ts = g_unlock_queue[i].timestamp; LOG("process: trying id=0x%llx time=%lld", (unsigned long long)target_id, (long long)ts); if (real_sceRtcSetCurrentTick) { SceRtcTick tick = { .tick = ((uint64_t)ts + 62135596800ULL) * 1000000ULL }; real_sceRtcSetCurrentTick(&tick); } SceNpTrophyId plat = 0; int32_t r = real_sceNpTrophyUnlockTrophy ? real_sceNpTrophyUnlockTrophy(g_ctx, g_handle, target_id, &plat) : -1; if (r < 0) { char err[256] = {0}; if (real_sceNpTrophyGetErrorString) real_sceNpTrophyGetErrorString(r, err, sizeof(err)); LOG("FAIL id=0x%llx ret=0x%x err=%s", (unsigned long long)target_id, r, err); } else { LOG("OK id=0x%llx plat=0x%llx", (unsigned long long)target_id, (unsigned long long)plat); g_unlock_queue[i].processed = 1; } } int done_count = 0; for (int i = 0; i < g_queue_count; i++) if (g_unlock_queue[i].processed) done_count++; if (done_count > 0) { rename(LIST_PATH, DONE_PATH); NOTIFY("processed %d trophies", done_count); } LOG("process: DONE, processed=%d", done_count); }

static void try_process(void) { if (g_done) return; if (!g_current_npwr[0]) { LOG("try_process: no NPWR"); return; } if (g_ctx < 0 || g_handle < 0) { LOG("try_process: ctx/handle not ready (ctx=%d, handle=%d)", g_ctx, g_handle); return; } if (g_queue_count == 0) { LOG("try_process: queue empty"); return; } g_done = 1; process_unlock_queue(); }

int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel) { LOG("sceNpTrophyInit_hook: commId=%s svcLabel=%s", commId ? commId : "NULL", svcLabel ? svcLabel : "NULL"); int32_t r = real_sceNpTrophyInit ? real_sceNpTrophyInit(commId, svcLabel) : -1; LOG("  -> ret=%d", r); if (r >= 0) try_process(); return r; }

int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt) { int32_t r = real_sceNpTrophyCreateContext ? real_sceNpTrophyCreateContext(ctx, userId, label, opt) : -1; if (r >= 0 && ctx) { g_ctx = *ctx; LOG("CreateContext: ctx=%d", g_ctx); } if (label != 0) { char npwr[32]; snprintf(npwr, sizeof(npwr), "NPWR%05x_00", label & 0xFFFFF); LOG("CreateContext: label=0x%x -> %s", label, npwr); if (strstr(g_current_npwr, "NPWR09798_00") && strcmp(npwr, g_current_npwr) != 0) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); LOG("Uncharted sub-game switch: %s", npwr); } } return r; }

int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h) { int32_t r = real_sceNpTrophyCreateHandle ? real_sceNpTrophyCreateHandle(h) : -1; if (r >= 0 && h) { g_handle = *h; LOG("CreateHandle: handle=%d", g_handle); } return r; }

int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt) { LOG("RegisterContext_hook: ctx=%d handle=%d", ctx, h); if (!g_hooks_installed) { resolve_symbols(); install_hooks(); } if (!g_init_done) { if (real_sceKernelGetProcessTitleId) real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id)); const char *npwr = resolve_npwr(g_title_id); if (npwr) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); if (real_sceNpTrophyInit) real_sceNpTrophyInit(npwr, npwr); LOG("Game detected: %s -> %s", g_title_id, npwr); NOTIFY("%s -> %s", g_title_id, npwr); } else { LOG("WARNING: Unknown Title ID: %s", g_title_id); NOTIFY("unknown game: %s", g_title_id); } g_init_done = 1; } g_ctx = ctx; g_handle = h; if (g_queue_count == 0) load_unlock_list(); return real_sceNpTrophyRegisterContext ? real_sceNpTrophyRegisterContext(ctx, h, opt) : -1; }

int32_t attr_public plugin_load(int32_t argc, const char *argv[]) { FILE *f = fopen(LOG_PATH, "a"); if (f) { fprintf(f, "\n=== [trophy_restore v2.1.1] plugin_load ===\n"); fclose(f); } NOTIFY("v2.1.1 loaded - waiting %ds for game init...", STARTUP_DELAY_SECONDS); final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__); boot_ver(); if (STARTUP_DELAY_SECONDS > 0) { NOTIFY("waiting %ds for game init...", STARTUP_DELAY_SECONDS); sceKernelSleep(STARTUP_DELAY_SECONDS); } resolve_symbols(); install_hooks(); if (real_sceKernelGetProcessTitleId) { real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id)); LOG("plugin_load: titleId=%s", g_title_id); const char *npwr = resolve_npwr(g_title_id); if (npwr) { strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1); if (real_sceNpTrophyInit) real_sceNpTrophyInit(npwr, npwr); LOG("Pre-detected: %s -> %s", g_title_id, npwr); } } NOTIFY("initialization complete"); return 0; }

int32_t attr_public plugin_unload(int32_t argc, const char *argv[]) { final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__); if (g_hooks_installed) { UNHOOK(sceNpTrophyInit); UNHOOK(sceNpTrophyCreateContext); UNHOOK(sceNpTrophyCreateHandle); UNHOOK(sceNpTrophyRegisterContext); } return 0; }

int32_t attr_module_hidden module_start(int64_t argc, const void *args) { return 0; }
int32_t attr_module_hidden module_stop(int64_t argc, const void *args) { return 0; }
