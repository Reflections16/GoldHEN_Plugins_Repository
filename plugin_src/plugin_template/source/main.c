/**
 * trophy_restore — PS4 Trophy Restoration Plugin for GoldHEN
 * Version: 2.2.1 (Fixed HOOK_INIT placement for GoldHEN SDK)
 */

#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <dlfcn.h>

#include <Common.h>
#include "plugin_common.h"
#include <orbis/libkernel.h>

/* ────────────────────────────── Constants ────────────────────────────── */

#define LIST_PATH           "/data/trophy_unlock.txt"
#define DONE_PATH           "/data/trophy_unlock.done"
#define LOG_PATH            "/data/trophy_restore_log.txt"
#define CFG_PATH            "/data/trophy_restore.cfg"
#define GAMES_PATH          "/data/trophy_games.txt"

#define MAX_TROPHIES        256
#define MAX_LINE_LEN        256
#define MAX_GAMES           128
#define DEFAULT_STARTUP_DELAY 3

#define RTC_EPOCH_OFFSET    62135596800ULL
#define USEC_PER_SEC        1000000ULL

/* ────────────────────────────── Plugin Metadata ────────────────────────────── */

attr_public const char *g_pluginName = "trophy_restore";
attr_public const char *g_pluginDesc = "Trophy restoration with custom timestamps (v2.2.1)";
attr_public const char *g_pluginAuth = "production";
attr_public u32 g_pluginVersion = 0x00020201;

/* ────────────────────────────── Types ────────────────────────────── */

typedef int32_t SceNpTrophyContext;
typedef int32_t SceNpTrophyHandle;
typedef uint64_t SceNpTrophyId;

typedef struct { int64_t tv_sec; int64_t tv_usec; } SceKernelTimeval;
typedef struct { uint64_t tick; } SceRtcTick;

typedef struct {
    SceNpTrophyId id;
    int64_t       timestamp;
    int           processed;
} TrophyUnlock;

typedef struct {
    char cusa[16];
    char npwr[32];
} GameMapEntry;

/* ────────────────────────────── Forward Declarations (SDK Stubs) ────────────────────────────── */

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

/* ────────────────────────────── HOOK_INIT REMOVED ────────────────────────────── */
/* Manual Detour hooking used instead (no HOOK32 macro - needs link-time symbols) */
/* HOOK_INIT(sceNpTrophyInit); */
/* HOOK_INIT(sceNpTrophyCreateContext); */
/* HOOK_INIT(sceNpTrophyCreateHandle); */
/* HOOK_INIT(sceNpTrophyRegisterContext); */

/* ────────────────────────────── Globals ────────────────────────────── */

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

static void *g_np_mod = NULL;
static void *g_rtc_mod = NULL;
static void *g_kernel_mod = NULL;

static SceNpTrophyContext g_ctx = -1;
static SceNpTrophyHandle  g_handle = -1;

static _Atomic int g_done = 0;
static _Atomic int g_hooks_installed = 0;
static _Atomic int g_symbols_resolved = 0;
static _Atomic int g_init_done = 0;

static char g_current_npwr[32] = {0};
static char g_title_id[16] = {0};

static TrophyUnlock g_unlock_queue[MAX_TROPHIES];
static int g_queue_count = 0;

static GameMapEntry g_game_map[MAX_GAMES];
static int g_game_map_count = 0;

static int g_startup_delay = DEFAULT_STARTUP_DELAY;
static int g_test_mode = 0;

/* ────────────────────────────── Logging / Notify ────────────────────────────── */

static void logf_(const char *fmt, ...) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

#define LOG(fmt, ...)  logf_("[%s:%d] " fmt "\n", __FUNCTION__, __LINE__, ##__VA_ARGS__)

static void notify(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    final_printf("[trophy_restore] %s\n", buf);
}

#define NOTIFY(fmt, ...)  notify(fmt, ##__VA_ARGS__)

/* ────────────────────────────── Config Parsing ────────────────────────────── */

static void trim(char *s) {
    char *e = s + strlen(s) - 1;
    while (e >= s && (*e == '\n' || *e == '\r' || *e == ' ' || *e == '\t')) *e-- = '\0';
    while (*s == ' ' || *s == '\t') memmove(s, s+1, strlen(s));
}

static void load_config(void) {
    FILE *f = fopen(CFG_PATH, "r");
    if (!f) return;
    char line[MAX_LINE_LEN];
    while (fgets(line, sizeof(line), f)) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        trim(key); trim(val);
        if (strcmp(key, "startup_delay") == 0) {
            g_startup_delay = atoi(val);
            if (g_startup_delay < 0) g_startup_delay = 0;
            if (g_startup_delay > 30) g_startup_delay = 30;
        } else if (strcmp(key, "test_mode") == 0) {
            g_test_mode = atoi(val) ? 1 : 0;
        }
    }
    fclose(f);
    LOG("config: startup_delay=%d test_mode=%d", g_startup_delay, g_test_mode);
}

static void load_game_map(void) {
    static const GameMapEntry builtin[] = {
        {"CUSA00028", "NPWR05236_00"}, {"CUSA01395", "NPWR05212_00"},
        {"CUSA02344", "NPWR09798_00"}, {"CUSA02344", "NPWR09799_00"},
        {"CUSA02344", "NPWR09801_00"}, {"CUSA02357", "NPWR09525_00"},
        {"CUSA05380", "NPWR11068_00"}, {"CUSA08308", "NPWR13872_00"},
        {"CUSA10249", "NPWR13348_00"}, {"CUSA10960", "NPWR15392_00"},
        {"CUSA11995", "NPWR09167_00"}, {"CUSA36843", "NPWR27622_00"},
        {"CUSA00419", "NPWR02542_00"},
    };
    for (size_t i = 0; i < sizeof(builtin)/sizeof(builtin[0]); i++) {
        if (g_game_map_count < MAX_GAMES)
            g_game_map[g_game_map_count++] = builtin[i];
    }

    FILE *f = fopen(GAMES_PATH, "r");
    if (!f) return;
    char line[MAX_LINE_LEN];
    while (fgets(line, sizeof(line), f) && g_game_map_count < MAX_GAMES) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *cusa = line;
        char *npwr = eq + 1;
        trim(cusa); trim(npwr);
        if (strlen(cusa) >= sizeof(g_game_map[0].cusa) ||
            strlen(npwr) >= sizeof(g_game_map[0].npwr)) continue;
        strcpy(g_game_map[g_game_map_count].cusa, cusa);
        strcpy(g_game_map[g_game_map_count].npwr, npwr);
        g_game_map_count++;
    }
    fclose(f);
    LOG("game_map: %d entries loaded", g_game_map_count);
}

static const char *resolve_npwr(const char *cusa) {
    for (int i = 0; i < g_game_map_count; i++)
        if (strcmp(cusa, g_game_map[i].cusa) == 0)
            return g_game_map[i].npwr;
    return NULL;
}

/* ────────────────────────────── Time Parsing ────────────────────────────── */

static int64_t parse_time(const char *s) {
    int y, mo, d, h, mi, sec = 0;
    int n = sscanf(s, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &sec);
    if (n < 5) {
        n = sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec);
        if (n < 5) return 0;
    }
    if (n == 5) sec = 0;

    static const int mdays[] = {0,31,59,90,120,151,181,212,243,273,304,334};
    int leap = (y%4==0 && (y%100!=0 || y%400==0));
    int doy = mdays[mo-1] + d - 1 + (mo>2 && leap);
    int64_t days = (int64_t)(y-1970)*365 + (y-1969)/4 - (y-1901)/100 + (y-1601)/400 + doy;
    return days*86400 + h*3600 + mi*60 + sec;
}

/* ────────────────────────────── Queue Loading ────────────────────────────── */

static void sort_unlock_queue_by_time(void) {
    for (int i = 0; i < g_queue_count - 1; i++)
        for (int j = 0; j < g_queue_count - i - 1; j++)
            if (g_unlock_queue[j].timestamp > g_unlock_queue[j+1].timestamp) {
                TrophyUnlock tmp = g_unlock_queue[j];
                g_unlock_queue[j] = g_unlock_queue[j+1];
                g_unlock_queue[j+1] = tmp;
            }
    LOG("sort_queue: sorted by timestamp (oldest first)");
    for (int i = 0; i < g_queue_count; i++)
        LOG("  [%d] id=0x%llx time=%lld", i,
            (unsigned long long)g_unlock_queue[i].id,
            (long long)g_unlock_queue[i].timestamp);
}

static void load_unlock_list(void) {
    FILE *f = fopen(LIST_PATH, "r");
    if (!f) {
        LOG("load_unlock_list: file not found");
        return;
    }
    char line[MAX_LINE_LEN];
    g_queue_count = 0;
    int skipped = 0;
    while (fgets(line, sizeof(line), f) && g_queue_count < MAX_TROPHIES) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        if (!strncmp(line, "tz=", 3)) continue;

        char id_str[64], time_str[64];
        if (sscanf(line, "%63[^;];%63s", id_str, time_str) != 2) {
            skipped++; continue;
        }
        SceNpTrophyId id = 0;
        if (id_str[0]=='0' && (id_str[1]=='x' || id_str[1]=='X'))
            sscanf(id_str, "%llx", (unsigned long long*)&id);
        else {
            skipped++; continue;
        }
        int64_t ts = parse_time(time_str);
        if (!ts) { skipped++; continue; }

        g_unlock_queue[g_queue_count].id = id;
        g_unlock_queue[g_queue_count].timestamp = ts;
        g_unlock_queue[g_queue_count].processed = 0;
        g_queue_count++;
    }
    fclose(f);
    if (skipped) LOG("load_unlock_list: skipped %d malformed lines", skipped);
    if (g_queue_count == MAX_TROPHIES)
        LOG("load_unlock_list: WARNING: queue full (MAX_TROPHIES=%d), remaining entries ignored", MAX_TROPHIES);
    sort_unlock_queue_by_time();
    LOG("load_unlock_list: loaded %d trophies", g_queue_count);
}

/* ────────────────────────────── Hook Forward Declarations ────────────────────────────── */
/* MUST be before install_hooks() because HOOK32 macro takes &(name##_hook) */
/* DO NOT use static - hook functions need external linkage for detour mechanism */

int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel);
int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt);
int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h);
int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt);

/* ────────────────────────────── Symbol Resolution & Hooking ────────────────────────────── */
/* Detour objects for manual hooking (no HOOK32 macro - it needs link-time symbols) */
static void *g_detour_sceNpTrophyInit = NULL;
static void *g_detour_sceNpTrophyCreateContext = NULL;
static void *g_detour_sceNpTrophyCreateHandle = NULL;
static void *g_detour_sceNpTrophyRegisterContext = NULL;

/* External Detour API from libGoldHEN_Hook */
extern void Detour_Construct(void *detour, int mode);
extern void *Detour_DetourFunction(void *detour, uint64_t func_ptr, void *hook_ptr);
extern void Detour_Destroy(void *detour);

static void resolve_symbols(void) {
    if (atomic_exchange(&g_symbols_resolved, 1)) return;
    LOG("resolve_symbols: START");

    g_np_mod    = dlopen("libSceNpTrophy.sprx", RTLD_NOW);
    g_rtc_mod   = dlopen("libSceRtc.sprx", RTLD_NOW);
    g_kernel_mod = dlopen("libSceKernel.sprx", RTLD_NOW);

    if (g_np_mod) {
        real_sceNpTrophyInit               = dlsym(g_np_mod, "sceNpTrophyInit");
        real_sceNpTrophyCreateContext      = dlsym(g_np_mod, "sceNpTrophyCreateContext");
        real_sceNpTrophyCreateHandle       = dlsym(g_np_mod, "sceNpTrophyCreateHandle");
        real_sceNpTrophyRegisterContext    = dlsym(g_np_mod, "sceNpTrophyRegisterContext");
        real_sceNpTrophyUnlockTrophy       = dlsym(g_np_mod, "sceNpTrophyUnlockTrophy");
        real_sceNpTrophyGetTrophyList      = dlsym(g_np_mod, "sceNpTrophyGetTrophyList");
        real_sceNpTrophyGetErrorString     = dlsym(g_np_mod, "sceNpTrophyGetErrorString");
        LOG("  NP symbols: Init=%p CC=%p CH=%p RC=%p UL=%p GL=%p GE=%p",
            real_sceNpTrophyInit, real_sceNpTrophyCreateContext,
            real_sceNpTrophyCreateHandle, real_sceNpTrophyRegisterContext,
            real_sceNpTrophyUnlockTrophy, real_sceNpTrophyGetTrophyList,
            real_sceNpTrophyGetErrorString);
    }
    if (g_rtc_mod) {
        real_sceRtcGetCurrentTick = dlsym(g_rtc_mod, "sceRtcGetCurrentTick");
        real_sceRtcSetCurrentTick = dlsym(g_rtc_mod, "sceRtcSetCurrentTick");
        LOG("  RTC symbols: Get=%p Set=%p", real_sceRtcGetCurrentTick, real_sceRtcSetCurrentTick);
    }
    if (g_kernel_mod) {
        real_sceKernelGetProcessTitleId = dlsym(g_kernel_mod, "sceKernelGetProcessTitleId");
        LOG("  Kernel symbols: GetTitleId=%p", real_sceKernelGetProcessTitleId);
    }
    LOG("resolve_symbols: DONE");
}

static void install_hooks(void) {
    if (atomic_exchange(&g_hooks_installed, 1)) return;
    NOTIFY("installing hooks...");

    if (!real_sceNpTrophyInit || !real_sceNpTrophyCreateContext ||
        !real_sceNpTrophyCreateHandle || !real_sceNpTrophyRegisterContext) {
        LOG("install_hooks: missing symbols, aborting");
        return;
    }

    /* Allocate detour objects on heap (persistent) */
    g_detour_sceNpTrophyInit = malloc(sizeof(void*) * 4);  // crude but works for 4 detours
    if (!g_detour_sceNpTrophyInit) {
        LOG("install_hooks: malloc failed");
        return;
    }
    /* Layout: [0]=Init, [1]=CreateContext, [2]=CreateHandle, [3]=RegisterContext */
    void **detours = (void**)g_detour_sceNpTrophyInit;
    g_detour_sceNpTrophyInit = detours[0];
    g_detour_sceNpTrophyCreateContext = detours[1];
    g_detour_sceNpTrophyCreateHandle = detours[2];
    g_detour_sceNpTrophyRegisterContext = detours[3];

    Detour_Construct(g_detour_sceNpTrophyInit, 0);  // DetourMode_x32 = 0
    Detour_Construct(g_detour_sceNpTrophyCreateContext, 0);
    Detour_Construct(g_detour_sceNpTrophyCreateHandle, 0);
    Detour_Construct(g_detour_sceNpTrophyRegisterContext, 0);

    Detour_DetourFunction(g_detour_sceNpTrophyInit, (uint64_t)real_sceNpTrophyInit, (void*)sceNpTrophyInit_hook);
    Detour_DetourFunction(g_detour_sceNpTrophyCreateContext, (uint64_t)real_sceNpTrophyCreateContext, (void*)sceNpTrophyCreateContext_hook);
    Detour_DetourFunction(g_detour_sceNpTrophyCreateHandle, (uint64_t)real_sceNpTrophyCreateHandle, (void*)sceNpTrophyCreateHandle_hook);
    Detour_DetourFunction(g_detour_sceNpTrophyRegisterContext, (uint64_t)real_sceNpTrophyRegisterContext, (void*)sceNpTrophyRegisterContext_hook);

    LOG("hooks installed (manual Detour)");
    NOTIFY("hooks installed");
}

static void uninstall_hooks(void) {
    if (!atomic_load(&g_hooks_installed)) return;

    if (g_detour_sceNpTrophyInit) {
        Detour_Destroy(g_detour_sceNpTrophyInit);
        Detour_Destroy(g_detour_sceNpTrophyCreateContext);
        Detour_Destroy(g_detour_sceNpTrophyCreateHandle);
        Detour_Destroy(g_detour_sceNpTrophyRegisterContext);
        free(g_detour_sceNpTrophyInit);
        g_detour_sceNpTrophyInit = NULL;
    }
    atomic_store(&g_hooks_installed, 0);
    LOG("hooks uninstalled");
}

static void close_modules(void) {
    if (g_np_mod)    { dlclose(g_np_mod);    g_np_mod = NULL; }
    if (g_rtc_mod)   { dlclose(g_rtc_mod);   g_rtc_mod = NULL; }
    if (g_kernel_mod){ dlclose(g_kernel_mod); g_kernel_mod = NULL; }
}

/* ────────────────────────────── Trophy List Dump (Debug) ────────────────────────────── */

static void dump_trophy_list(void) {
    if (!real_sceNpTrophyGetTrophyList || g_ctx < 0 || g_handle < 0) return;
    SceNpTrophyId ids[MAX_TROPHIES];
    uint32_t count = MAX_TROPHIES;
    int32_t r = real_sceNpTrophyGetTrophyList(g_ctx, g_handle, ids, &count, 0);
    if (r >= 0 && count > 0) {
        LOG("=== TROPHY LIST for %s (count=%u) ===", g_current_npwr, count);
        for (uint32_t i = 0; i < count; i++)
            LOG("  [%u] 0x%llx", i, (unsigned long long)ids[i]);
        LOG("=== END LIST ===");
    }
}

/* ────────────────────────────── Core Processing ────────────────────────────── */

static void process_unlock_queue(void) {
    if (atomic_load(&g_done)) return;
    if (g_queue_count == 0) { LOG("process: queue empty"); return; }
    if (g_ctx < 0 || g_handle < 0) { LOG("process: ctx/handle not ready"); return; }

    LOG("process: START, npwr=%s, queue=%d", g_current_npwr, g_queue_count);
    dump_trophy_list();

    for (int i = 0; i < g_queue_count; i++) {
        if (g_unlock_queue[i].processed) continue;

        SceNpTrophyId target_id = g_unlock_queue[i].id;
        int64_t ts = g_unlock_queue[i].timestamp;

        LOG("process: trying id=0x%llx time=%lld",
            (unsigned long long)target_id, (long long)ts);

        if (real_sceRtcSetCurrentTick) {
            SceRtcTick tick = { .tick = ((uint64_t)ts + RTC_EPOCH_OFFSET) * USEC_PER_SEC };
            int32_t rtc_r = real_sceRtcSetCurrentTick(&tick);
            if (rtc_r < 0)
                LOG("  RTC set failed: 0x%x", rtc_r);
        }

        if (!real_sceNpTrophyUnlockTrophy) {
            LOG("  UnlockTrophy symbol missing!");
            continue;
        }

        SceNpTrophyId plat = 0;
        int32_t r = real_sceNpTrophyUnlockTrophy(g_ctx, g_handle, target_id, &plat);
        if (r < 0) {
            char err[256] = {0};
            if (real_sceNpTrophyGetErrorString)
                real_sceNpTrophyGetErrorString(r, err, sizeof(err));
            LOG("  FAIL id=0x%llx ret=0x%x err=%s",
                (unsigned long long)target_id, r, err);
        } else {
            LOG("  OK id=0x%llx plat=0x%llx",
                (unsigned long long)target_id, (unsigned long long)plat);
            g_unlock_queue[i].processed = 1;
        }
    }

    int done_count = 0;
    for (int i = 0; i < g_queue_count; i++)
        if (g_unlock_queue[i].processed) done_count++;

    if (done_count > 0) {
        rename(LIST_PATH, DONE_PATH);
        NOTIFY("processed %d trophies", done_count);
    }
    LOG("process: DONE, processed=%d", done_count);
}

static void try_process(void) {
    if (atomic_load(&g_done)) return;
    if (!g_current_npwr[0]) { LOG("try_process: no NPWR"); return; }
    if (g_ctx < 0 || g_handle < 0) { LOG("try_process: ctx/handle not ready"); return; }
    if (g_queue_count == 0) { LOG("try_process: queue empty"); return; }

    atomic_store(&g_done, 1);
    process_unlock_queue();
}

/* ────────────────────────────── Hook Implementations ────────────────────────────── */

int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel) __attribute__((used));
int32_t sceNpTrophyInit_hook(const char *commId, const char *svcLabel) {
    LOG("sceNpTrophyInit_hook: commId=%s svcLabel=%s",
        commId ? commId : "NULL", svcLabel ? svcLabel : "NULL");
    int32_t r = real_sceNpTrophyInit ? real_sceNpTrophyInit(commId, svcLabel) : -1;
    LOG("  -> ret=%d", r);
    if (r >= 0) try_process();
    return r;
}

int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt) __attribute__((used));
int32_t sceNpTrophyCreateContext_hook(SceNpTrophyContext *ctx, int32_t userId, uint32_t label, uint64_t opt) {
    int32_t r = real_sceNpTrophyCreateContext ? real_sceNpTrophyCreateContext(ctx, userId, label, opt) : -1;
    if (r >= 0 && ctx) {
        g_ctx = *ctx;
        LOG("CreateContext: ctx=%d", g_ctx);
    }
    if (label != 0) {
        char npwr[32];
        snprintf(npwr, sizeof(npwr), "NPWR%05x_00", label & 0xFFFFF);
        LOG("CreateContext: label=0x%x -> %s", label, npwr);
        if (strstr(g_current_npwr, "NPWR09798_00") && strcmp(npwr, g_current_npwr) != 0) {
            strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1);
            LOG("Uncharted sub-game switch: %s", npwr);
        }
    }
    return r;
}

int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h) __attribute__((used));
int32_t sceNpTrophyCreateHandle_hook(SceNpTrophyHandle *h) {
    int32_t r = real_sceNpTrophyCreateHandle ? real_sceNpTrophyCreateHandle(h) : -1;
    if (r >= 0 && h) {
        g_handle = *h;
        LOG("CreateHandle: handle=%d", g_handle);
    }
    return r;
}

int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt) __attribute__((used));
int32_t sceNpTrophyRegisterContext_hook(SceNpTrophyContext ctx, SceNpTrophyHandle h, uint64_t opt) {
    LOG("RegisterContext_hook: ctx=%d handle=%d", ctx, h);

    if (!atomic_load(&g_hooks_installed)) {
        resolve_symbols();
        install_hooks();
    }

    if (!atomic_load(&g_init_done)) {
        if (real_sceKernelGetProcessTitleId)
            real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id));

        const char *npwr = resolve_npwr(g_title_id);
        if (npwr) {
            strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1);
            if (real_sceNpTrophyInit)
                real_sceNpTrophyInit(npwr, npwr);
            LOG("Game detected: %s -> %s", g_title_id, npwr);
            NOTIFY("%s -> %s", g_title_id, npwr);
        } else {
            LOG("WARNING: Unknown Title ID: %s", g_title_id);
            NOTIFY("unknown game: %s", g_title_id);
        }
        atomic_store(&g_init_done, 1);
    }

    g_ctx = ctx;
    g_handle = h;

    if (g_queue_count == 0)
        load_unlock_list();

    return real_sceNpTrophyRegisterContext ? real_sceNpTrophyRegisterContext(ctx, h, opt) : -1;
}

/* ────────────────────────────── Plugin Entry Points ────────────────────────────── */

int32_t attr_public plugin_load(int32_t argc, const char *argv[]) {
    for (int i = 0; i < argc; i++)
        if (strcmp(argv[i], "test") == 0)
            g_test_mode = 1;

    FILE *f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "\n=== [trophy_restore v2.2.1] plugin_load ===\n");
        fclose(f);
    }

    NOTIFY("v2.2.1 loaded");
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);

    load_config();
    load_game_map();

    if (g_test_mode) {
        NOTIFY("TEST MODE: parsing list only, no hooks installed");
        load_unlock_list();
        for (int i = 0; i < g_queue_count; i++)
            LOG("TEST queue[%d]: id=0x%llx ts=%lld",
                i, (unsigned long long)g_unlock_queue[i].id, (long long)g_unlock_queue[i].timestamp);
        return 0;
    }

    if (g_startup_delay > 0) {
        NOTIFY("waiting %ds for game init...", g_startup_delay);
        sceKernelSleep(g_startup_delay);
    }

    resolve_symbols();
    install_hooks();

    if (real_sceKernelGetProcessTitleId) {
        real_sceKernelGetProcessTitleId(g_title_id, sizeof(g_title_id));
        LOG("plugin_load: titleId=%s", g_title_id);
        const char *npwr = resolve_npwr(g_title_id);
        if (npwr) {
            strncpy(g_current_npwr, npwr, sizeof(g_current_npwr)-1);
            if (real_sceNpTrophyInit)
                real_sceNpTrophyInit(npwr, npwr);
            LOG("Pre-detected: %s -> %s", g_title_id, npwr);
        }
    }

    NOTIFY("initialization complete");
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char *argv[]) {
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);

    uninstall_hooks();
    close_modules();

    LOG("plugin_unload: cleaned up");
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void *args) { return 0; }
int32_t attr_module_hidden module_stop(int64_t argc, const void *args) { return 0; }
