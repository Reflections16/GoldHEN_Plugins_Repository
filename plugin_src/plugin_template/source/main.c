/*
 * Trophy Syscall Logger — GoldHEN Plugin
 * Logs all trophy-related syscalls + RTC/time sources
 * Compatible with GoldHEN plugin template structure
 */

#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "plugin_common.h"

// ==================== PLUGIN METADATA ====================

attr_public const char *g_pluginName = "trophy_logger";
attr_public const char *g_pluginDesc = "Logs all trophy syscalls and RTC/time sources for debugging";
attr_public const char *g_pluginAuth = "dsvas";
attr_public uint32_t g_pluginVersion = 0x00000100; // 1.00

// ==================== CONSTANTS ====================

#define PLUGIN_NAME "trophy_logger"
#define LOG_PATH "/data/trophy_syscalls.log"
#define MAX_LOG_LINE 1024
#define UDP_LOG_PORT 9023

// ==================== HOOK STRUCTURES ====================

typedef struct {
    const char *name;
    void *original;
    void *hook;
    int syscall_num;
} hook_t;

// Logging state
static int log_fd = -1;
static struct sockaddr_in udp_addr;
static int udp_sock = -1;
static int udp_enabled = 0;

// Forward declarations
static void log_write(const char *fmt, ...);
static void log_syscall(const char *name, int syscall_num, uint64_t *args, int nargs, int64_t ret);
static int init_logging(void);
static void cleanup_logging(void);
static int init_udp_logging(void);
static void cleanup_udp_logging(void);
static int install_hooks(void);
static void remove_hooks(void);

// ==================== SYSCALL HOOK MACROS ====================

#define HOOK_SYSCALL(num, name, nargs) \
    static int64_t hook_##name(uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4, \
                               uint64_t arg5, uint64_t arg6, uint64_t arg7, uint64_t arg8) { \
        int64_t ret; \
        uint64_t args[] = {arg1, arg2, arg3, arg4, arg5, arg6, arg7, arg8}; \
        typeof(hook_##name) *orig = (typeof(hook_##name) *)hooks[hook_idx_##name].original; \
        ret = orig(arg1, arg2, arg3, arg4, arg5, arg6, arg7, arg8); \
        log_syscall(name, num, args, nargs, ret); \
        return ret; \
    }

// ==================== TROPHY API HOOKS ====================

HOOK_SYSCALL(540, sceNpTrophyRegisterContext, 4)
HOOK_SYSCALL(541, sceNpTrophyUnregisterContext, 1)
HOOK_SYSCALL(542, sceNpTrophyGetTrophyData, 5)
HOOK_SYSCALL(543, sceNpTrophyGetTrophyList, 6)
HOOK_SYSCALL(544, sceNpTrophyUnlockTrophy, 4)
HOOK_SYSCALL(545, sceNpTrophyCreateHandle, 3)
HOOK_SYSCALL(546, sceNpTrophyDestroyHandle, 1)
HOOK_SYSCALL(547, sceNpTrophyGetRequiredDiskSpace, 3)
HOOK_SYSCALL(548, sceNpTrophyInit, 2)
HOOK_SYSCALL(549, sceNpTrophyTerm, 0)

// ==================== FILE HOOKS ====================

HOOK_SYSCALL(5, open, 3)
HOOK_SYSCALL(3, close, 1)
HOOK_SYSCALL(4, read, 3)
HOOK_SYSCALL(4, write, 3)
HOOK_SYSCALL(477, mkdir, 2)
HOOK_SYSCALL(188, stat, 2)
HOOK_SYSCALL(189, lstat, 2)

// ==================== DYNLIB HOOKS ====================

HOOK_SYSCALL(598, sys_dynlib_prepare_dlclose, 1)
HOOK_SYSCALL(599, sys_dynlib_dlsym, 3)
HOOK_SYSCALL(600, sys_dynlib_dlopen, 3)

// ==================== THREAD HOOKS ====================

HOOK_SYSCALL(461, sys_thr_create, 6)
HOOK_SYSCALL(462, sys_thr_exit, 1)
HOOK_SYSCALL(463, sys_thr_suspend, 2)
HOOK_SYSCALL(464, sys_thr_resume, 1)

// ==================== IPC HOOKS ====================

HOOK_SYSCALL(525, sys_kmq_open, 3)
HOOK_SYSCALL(526, sys_kmq_close, 1)
HOOK_SYSCALL(527, sys_kmq_send, 4)
HOOK_SYSCALL(528, sys_kmq_recv, 5)
HOOK_SYSCALL(529, sys_kmq_notify, 3)

// ==================== TIME/RTC HOOKS (Trophy Timestamp Sources) ====================

HOOK_SYSCALL(340, sceRtcGetCurrentTick, 1)
HOOK_SYSCALL(341, sceRtcGetCurrentClock, 2)
HOOK_SYSCALL(342, sceRtcGetTime_t, 1)
HOOK_SYSCALL(343, sceRtcSetTime_t, 1)
HOOK_SYSCALL(344, sceRtcGetTickResolution, 1)
HOOK_SYSCALL(345, sceRtcConvertUtcToLocalTime, 3)
HOOK_SYSCALL(346, sceRtcConvertLocalTimeToUtc, 3)
HOOK_SYSCALL(607, sceNetCtlGetInfo, 4)
HOOK_SYSCALL(14, gettimeofday, 2)
HOOK_SYSCALL(169, clock_gettime, 2)
HOOK_SYSCALL(170, clock_settime, 2)

// ==================== HOOK ARRAY ====================

static hook_t hooks[] = {
    // Trophy API
    {"sceNpTrophyRegisterContext", NULL, (void *)hook_sceNpTrophyRegisterContext, 540},
    {"sceNpTrophyUnregisterContext", NULL, (void *)hook_sceNpTrophyUnregisterContext, 541},
    {"sceNpTrophyGetTrophyData", NULL, (void *)hook_sceNpTrophyGetTrophyData, 542},
    {"sceNpTrophyGetTrophyList", NULL, (void *)hook_sceNpTrophyGetTrophyList, 543},
    {"sceNpTrophyUnlockTrophy", NULL, (void *)hook_sceNpTrophyUnlockTrophy, 544},
    {"sceNpTrophyCreateHandle", NULL, (void *)hook_sceNpTrophyCreateHandle, 545},
    {"sceNpTrophyDestroyHandle", NULL, (void *)hook_sceNpTrophyDestroyHandle, 546},
    {"sceNpTrophyGetRequiredDiskSpace", NULL, (void *)hook_sceNpTrophyGetRequiredDiskSpace, 547},
    {"sceNpTrophyInit", NULL, (void *)hook_sceNpTrophyInit, 548},
    {"sceNpTrophyTerm", NULL, (void *)hook_sceNpTrophyTerm, 549},
    // Files
    {"open", NULL, (void *)hook_open, 5},
    {"close", NULL, (void *)hook_close, 3},
    {"read", NULL, (void *)hook_read, 4},
    {"write", NULL, (void *)hook_write, 4},
    {"mkdir", NULL, (void *)hook_mkdir, 477},
    {"stat", NULL, (void *)hook_stat, 188},
    {"lstat", NULL, (void *)hook_lstat, 189},
    // Dynlib
    {"sys_dynlib_prepare_dlclose", NULL, (void *)hook_sys_dynlib_prepare_dlclose, 598},
    {"sys_dynlib_dlsym", NULL, (void *)hook_sys_dynlib_dlsym, 599},
    {"sys_dynlib_dlopen", NULL, (void *)hook_sys_dynlib_dlopen, 600},
    // Threads
    {"sys_thr_create", NULL, (void *)hook_sys_thr_create, 461},
    {"sys_thr_exit", NULL, (void *)hook_sys_thr_exit, 462},
    {"sys_thr_suspend", NULL, (void *)hook_sys_thr_suspend, 463},
    {"sys_thr_resume", NULL, (void *)hook_sys_thr_resume, 464},
    // IPC
    {"sys_kmq_open", NULL, (void *)hook_sys_kmq_open, 525},
    {"sys_kmq_close", NULL, (void *)hook_sys_kmq_close, 526},
    {"sys_kmq_send", NULL, (void *)hook_sys_kmq_send, 527},
    {"sys_kmq_recv", NULL, (void *)hook_sys_kmq_recv, 528},
    {"sys_kmq_notify", NULL, (void *)hook_sys_kmq_notify, 529},
    // Time/RTC
    {"sceRtcGetCurrentTick", NULL, (void *)hook_sceRtcGetCurrentTick, 340},
    {"sceRtcGetCurrentClock", NULL, (void *)hook_sceRtcGetCurrentClock, 341},
    {"sceRtcGetTime_t", NULL, (void *)hook_sceRtcGetTime_t, 342},
    {"sceRtcSetTime_t", NULL, (void *)hook_sceRtcSetTime_t, 343},
    {"sceRtcGetTickResolution", NULL, (void *)hook_sceRtcGetTickResolution, 344},
    {"sceRtcConvertUtcToLocalTime", NULL, (void *)hook_sceRtcConvertUtcToLocalTime, 345},
    {"sceRtcConvertLocalTimeToUtc", NULL, (void *)hook_sceRtcConvertLocalTimeToUtc, 346},
    {"sceNetCtlGetInfo", NULL, (void *)hook_sceNetCtlGetInfo, 607},
    {"gettimeofday", NULL, (void *)hook_gettimeofday, 14},
    {"clock_gettime", NULL, (void *)hook_clock_gettime, 169},
    {"clock_settime", NULL, (void *)hook_clock_settime, 170},
};

#define HOOK_COUNT (sizeof(hooks) / sizeof(hooks[0]))

// Hook indices
#define hook_idx_sceNpTrophyRegisterContext 0
#define hook_idx_sceNpTrophyUnregisterContext 1
#define hook_idx_sceNpTrophyGetTrophyData 2
#define hook_idx_sceNpTrophyGetTrophyList 3
#define hook_idx_sceNpTrophyUnlockTrophy 4
#define hook_idx_sceNpTrophyCreateHandle 5
#define hook_idx_sceNpTrophyDestroyHandle 6
#define hook_idx_sceNpTrophyGetRequiredDiskSpace 7
#define hook_idx_sceNpTrophyInit 8
#define hook_idx_sceNpTrophyTerm 9
#define hook_idx_open 10
#define hook_idx_close 11
#define hook_idx_read 12
#define hook_idx_write 13
#define hook_idx_mkdir 14
#define hook_idx_stat 15
#define hook_idx_lstat 16
#define hook_idx_sys_dynlib_prepare_dlclose 17
#define hook_idx_sys_dynlib_dlsym 18
#define hook_idx_sys_dynlib_dlopen 19
#define hook_idx_sys_thr_create 20
#define hook_idx_sys_thr_exit 21
#define hook_idx_sys_thr_suspend 22
#define hook_idx_sys_thr_resume 23
#define hook_idx_sys_kmq_open 24
#define hook_idx_sys_kmq_close 25
#define hook_idx_sys_kmq_send 26
#define hook_idx_sys_kmq_recv 27
#define hook_idx_sys_kmq_notify 28
#define hook_idx_sceRtcGetCurrentTick 29
#define hook_idx_sceRtcGetCurrentClock 30
#define hook_idx_sceRtcGetTime_t 31
#define hook_idx_sceRtcSetTime_t 32
#define hook_idx_sceRtcGetTickResolution 33
#define hook_idx_sceRtcConvertUtcToLocalTime 34
#define hook_idx_sceRtcConvertLocalTimeToUtc 35
#define hook_idx_sceNetCtlGetInfo 36
#define hook_idx_gettimeofday 37
#define hook_idx_clock_gettime 38
#define hook_idx_clock_settime 39

// ==================== LOGGING ====================

static void log_write(const char *fmt, ...) {
    char buf[MAX_LOG_LINE];
    va_list ap;
    int len;

    va_start(ap, fmt);
    len = vsnprintf(buf, MAX_LOG_LINE, fmt, ap);
    va_end(ap);

    if (len <= 0) return;

    // File logging
    if (log_fd >= 0) {
        write(log_fd, buf, len);
        fsync(log_fd);
    }

    // UDP logging (real-time)
    if (udp_enabled && udp_sock >= 0) {
        sendto(udp_sock, buf, len, 0, (struct sockaddr *)&udp_addr, sizeof(udp_addr));
    }

    // Kernel log
    final_printf("%s", buf);
}

static void log_syscall(const char *name, int syscall_num, uint64_t *args, int nargs, int64_t ret) {
    char arg_str[512] = {0};
    char *p = arg_str;
    int remaining = sizeof(arg_str) - 1;

    for (int i = 0; i < nargs && remaining > 0; i++) {
        int written = snprintf(p, remaining, "arg%d=0x%llx%s", i, args[i], (i == nargs - 1) ? "" : ", ");
        if (written > 0 && written < remaining) {
            p += written;
            remaining -= written;
        } else break;
    }

    log_write("[%s] syscall=%d (%s) %s -> ret=0x%llx (%ld)\n",
              PLUGIN_NAME, syscall_num, name, arg_str, ret, ret);
}

static int init_logging(void) {
    log_fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (log_fd < 0) {
        final_printf("[%s] Failed to open log file\n", PLUGIN_NAME);
        return -1;
    }

    init_udp_logging();

    log_write("\n=== Trophy Logger Started ===\n");
    log_write("Plugin: %s v%s\n", PLUGIN_NAME, "1.00");
    log_write("Hooks installed: %d\n", HOOK_COUNT);
    log_write("UDP logging: %s\n", udp_enabled ? "enabled (port 9023)" : "disabled");
    log_write("================================\n\n");

    return 0;
}

static void cleanup_logging(void) {
    log_write("\n=== Trophy Logger Stopped ===\n");

    if (log_fd >= 0) {
        close(log_fd);
        log_fd = -1;
    }
    cleanup_udp_logging();
}

static int init_udp_logging(void) {
    int fd = open("/data/trophy_logger_udp_enable", O_RDONLY);
    if (fd >= 0) {
        char buf[8] = {0};
        read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (buf[0] == '1') udp_enabled = 1;
    }
    if (!udp_enabled) return 0;

    udp_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp_sock < 0) {
        udp_enabled = 0;
        return -1;
    }

    memset(&udp_addr, 0, sizeof(udp_addr));
    udp_addr.sin_family = AF_INET;
    udp_addr.sin_port = htons(UDP_LOG_PORT);
    udp_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    int broadcast = 1;
    setsockopt(udp_sock, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast));

    final_printf("[%s] UDP logging enabled on port %d\n", PLUGIN_NAME, UDP_LOG_PORT);
    return 0;
}

static void cleanup_udp_logging(void) {
    if (udp_sock >= 0) {
        close(udp_sock);
        udp_sock = -1;
    }
    udp_enabled = 0;
}

// ==================== HOOK INSTALLATION ====================

// GoldHEN hook helper (from plugin_common or GoldHEN_Hook lib)
extern int goldhen_hook_syscall(int syscall_num, void *hook_func, void **original_func);

static int install_hooks(void) {
    int installed = 0;

    for (int i = 0; i < HOOK_COUNT; i++) {
        hook_t *h = &hooks[i];

        int ret = goldhen_hook_syscall(h->syscall_num, h->hook, &h->original);
        if (ret != 0) {
            final_printf("[%s] WARNING: Failed to hook %s (syscall %d): %d\n",
                         PLUGIN_NAME, h->name, h->syscall_num, ret);
            continue;
        }

        installed++;
        final_printf("[%s] Hooked: %s (syscall %d)\n", PLUGIN_NAME, h->name, h->syscall_num);
    }

    final_printf("[%s] Installed %d/%d hooks\n", PLUGIN_NAME, installed, HOOK_COUNT);
    return installed > 0 ? 0 : -1;
}

static void remove_hooks(void) {
    for (int i = 0; i < HOOK_COUNT; i++) {
        hook_t *h = &hooks[i];
        if (h->original) {
            goldhen_hook_syscall(h->syscall_num, h->original, NULL);
            final_printf("[%s] Restored: %s (syscall %d)\n", PLUGIN_NAME, h->name, h->syscall_num);
        }
    }
}

// ==================== PLUGIN ENTRY POINTS ====================

int32_t attr_public plugin_load(int32_t argc, const char* argv[]) {
    final_printf("[GoldHEN] %s Plugin Started.\n", g_pluginName);
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);
    final_printf("[GoldHEN] Plugin Author(s): %s\n", g_pluginAuth);

    char msg[128] = {0};
    snprintf(msg, sizeof(msg), "Trophy Logger: %d hooks active", HOOK_COUNT);
    NotifyStatic(TEX_ICON_SYSTEM, msg);

    if (init_logging() < 0) {
        final_printf("[%s] Failed to init logging\n", PLUGIN_NAME);
        return -1;
    }

    if (install_hooks() < 0) {
        final_printf("[%s] Failed to install hooks\n", PLUGIN_NAME);
        cleanup_logging();
        return -1;
    }

    final_printf("[%s] Plugin loaded successfully\n", PLUGIN_NAME);
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char* argv[]) {
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);
    final_printf("[GoldHEN] %s Plugin Ended.\n", g_pluginName);

    remove_hooks();
    cleanup_logging();

    return 0;
}

s32 attr_module_hidden module_start(s64 argc, const void *args) {
    return 0;
}

s32 attr_module_hidden module_stop(s64 argc, const void *args) {
    return 0;
}
