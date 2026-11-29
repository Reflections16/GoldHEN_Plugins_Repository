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

// Forward declarations for hook functions
static int64_t hook_sceNpTrophyRegisterContext(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyUnregisterContext(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyGetTrophyData(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyGetTrophyList(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyUnlockTrophy(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyCreateHandle(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyDestroyHandle(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyGetRequiredDiskSpace(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyInit(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNpTrophyTerm(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static int64_t hook_open(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_close(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_read(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_write(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_mkdir(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_stat(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_lstat(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static int64_t hook_sys_dynlib_prepare_dlclose(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_dynlib_dlsym(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_dynlib_dlopen(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static int64_t hook_sys_thr_create(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_thr_exit(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_thr_suspend(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_thr_resume(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static int64_t hook_sys_kmq_open(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_kmq_close(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_kmq_send(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_kmq_recv(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sys_kmq_notify(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static int64_t hook_sceRtcGetCurrentTick(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceRtcGetCurrentClock(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceRtcGetTime_t(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceRtcSetTime_t(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceRtcGetTickResolution(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceRtcConvertUtcToLocalTime(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceRtcConvertLocalTimeToUtc(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_sceNetCtlGetInfo(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_gettimeofday(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_clock_gettime(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static int64_t hook_clock_settime(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

// ==================== HOOK ARRAY (MUST BE BEFORE HOOK_SYSCALL INVOCATIONS) ====================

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

// Hook indices (MUST BE BEFORE HOOK_SYSCALL INVOCATIONS)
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

// ==================== SYSCALL HOOK MACRO ====================

#define HOOK_SYSCALL(num, name, nargs, hook_func, hook_idx) \
    static int64_t hook_func(uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4, \
                             uint64_t arg5, uint64_t arg6, uint64_t arg7, uint64_t arg8) { \
        int64_t ret; \
        uint64_t args[] = {arg1, arg2, arg3, arg4, arg5, arg6, arg7, arg8}; \
        typeof(hook_func) *orig = (typeof(hook_func) *)hooks[hook_idx].original; \
        ret = orig(arg1, arg2, arg3, arg4, arg5, arg6, arg7, arg8); \
        log_syscall(name, num, args, nargs, ret); \
        return ret; \
    }

// ==================== HOOK INVOCATIONS (NOW hooks[] and hook_idx_* EXIST) ====================

// Trophy API
HOOK_SYSCALL(540, "sceNpTrophyRegisterContext", 4, hook_sceNpTrophyRegisterContext, hook_idx_sceNpTrophyRegisterContext)
HOOK_SYSCALL(541, "sceNpTrophyUnregisterContext", 1, hook_sceNpTrophyUnregisterContext, hook_idx_sceNpTrophyUnregisterContext)
HOOK_SYSCALL(542, "sceNpTrophyGetTrophyData", 5, hook_sceNpTrophyGetTrophyData, hook_idx_sceNpTrophyGetTrophyData)
HOOK_SYSCALL(543, "sceNpTrophyGetTrophyList", 6, hook_sceNpTrophyGetTrophyList, hook_idx_sceNpTrophyGetTrophyList)
HOOK_SYSCALL(544, "sceNpTrophyUnlockTrophy", 4, hook_sceNpTrophyUnlockTrophy, hook_idx_sceNpTrophyUnlockTrophy)
HOOK_SYSCALL(545, "sceNpTrophyCreateHandle", 3, hook_sceNpTrophyCreateHandle, hook_idx_sceNpTrophyCreateHandle)
HOOK_SYSCALL(546, "sceNpTrophyDestroyHandle", 1, hook_sceNpTrophyDestroyHandle, hook_idx_sceNpTrophyDestroyHandle)
HOOK_SYSCALL(547, "sceNpTrophyGetRequiredDiskSpace", 3, hook_sceNpTrophyGetRequiredDiskSpace, hook_idx_sceNpTrophyGetRequiredDiskSpace)
HOOK_SYSCALL(548, "sceNpTrophyInit", 2, hook_sceNpTrophyInit, hook_idx_sceNpTrophyInit)
HOOK_SYSCALL(549, "sceNpTrophyTerm", 0, hook_sceNpTrophyTerm, hook_idx_sceNpTrophyTerm)

// Files
HOOK_SYSCALL(5, "open", 3, hook_open, hook_idx_open)
HOOK_SYSCALL(3, "close", 1, hook_close, hook_idx_close)
HOOK_SYSCALL(4, "read", 3, hook_read, hook_idx_read)
HOOK_SYSCALL(4, "write", 3, hook_write, hook_idx_write)
HOOK_SYSCALL(477, "mkdir", 2, hook_mkdir, hook_idx_mkdir)
HOOK_SYSCALL(188, "stat", 2, hook_stat, hook_idx_stat)
HOOK_SYSCALL(189, "lstat", 2, hook_lstat, hook_idx_lstat)

// Dynlib
HOOK_SYSCALL(598, "sys_dynlib_prepare_dlclose", 1, hook_sys_dynlib_prepare_dlclose, hook_idx_sys_dynlib_prepare_dlclose)
HOOK_SYSCALL(599, "sys_dynlib_dlsym", 3, hook_sys_dynlib_dlsym, hook_idx_sys_dynlib_dlsym)
HOOK_SYSCALL(600, "sys_dynlib_dlopen", 3, hook_sys_dynlib_dlopen, hook_idx_sys_dynlib_dlopen)

// Threads
HOOK_SYSCALL(461, "sys_thr_create", 6, hook_sys_thr_create, hook_idx_sys_thr_create)
HOOK_SYSCALL(462, "sys_thr_exit", 1, hook_sys_thr_exit, hook_idx_sys_thr_exit)
HOOK_SYSCALL(463, "sys_thr_suspend", 2, hook_sys_thr_suspend, hook_idx_sys_thr_suspend)
HOOK_SYSCALL(464, "sys_thr_resume", 1, hook_sys_thr_resume, hook_idx_sys_thr_resume)

// IPC
HOOK_SYSCALL(525, "sys_kmq_open", 3, hook_sys_kmq_open, hook_idx_sys_kmq_open)
HOOK_SYSCALL(526, "sys_kmq_close", 1, hook_sys_kmq_close, hook_idx_sys_kmq_close)
HOOK_SYSCALL(527, "sys_kmq_send", 4, hook_sys_kmq_send, hook_idx_sys_kmq_send)
HOOK_SYSCALL(528, "sys_kmq_recv", 5, hook_sys_kmq_recv, hook_idx_sys_kmq_recv)
HOOK_SYSCALL(529, "sys_kmq_notify", 3, hook_sys_kmq_notify, hook_idx_sys_kmq_notify)

// Time/RTC
HOOK_SYSCALL(340, "sceRtcGetCurrentTick", 1, hook_sceRtcGetCurrentTick, hook_idx_sceRtcGetCurrentTick)
HOOK_SYSCALL(341, "sceRtcGetCurrentClock", 2, hook_sceRtcGetCurrentClock, hook_idx_sceRtcGetCurrentClock)
HOOK_SYSCALL(342, "sceRtcGetTime_t", 1, hook_sceRtcGetTime_t, hook_idx_sceRtcGetTime_t)
HOOK_SYSCALL(343, "sceRtcSetTime_t", 1, hook_sceRtcSetTime_t, hook_idx_sceRtcSetTime_t)
HOOK_SYSCALL(344, "sceRtcGetTickResolution", 1, hook_sceRtcGetTickResolution, hook_idx_sceRtcGetTickResolution)
HOOK_SYSCALL(345, "sceRtcConvertUtcToLocalTime", 3, hook_sceRtcConvertUtcToLocalTime, hook_idx_sceRtcConvertUtcToLocalTime)
HOOK_SYSCALL(346, "sceRtcConvertLocalTimeToUtc", 3, hook_sceRtcConvertLocalTimeToUtc, hook_idx_sceRtcConvertLocalTimeToUtc)
HOOK_SYSCALL(607, "sceNetCtlGetInfo", 4, hook_sceNetCtlGetInfo, hook_idx_sceNetCtlGetInfo)
HOOK_SYSCALL(14, "gettimeofday", 2, hook_gettimeofday, hook_idx_gettimeofday)
HOOK_SYSCALL(169, "clock_gettime", 2, hook_clock_gettime, hook_idx_clock_gettime)
HOOK_SYSCALL(170, "clock_settime", 2, hook_clock_settime, hook_idx_clock_settime)

// ==================== LOGGING ====================

static int log_fd = -1;
static struct sockaddr_in udp_addr;
static int udp_sock = -1;
static int udp_enabled = 0;

static void log_write(const char *fmt, ...) {
    char buf[MAX_LOG_LINE];
    va_list ap;
    int len;

    va_start(ap, fmt);
    len = vsnprintf(buf, MAX_LOG_LINE, fmt, ap);
    va_end(ap);

    if (len <= 0) return;

    if (log_fd >= 0) {
        write(log_fd, buf, len);
        fsync(log_fd);
    }

    if (udp_enabled && udp_sock >= 0) {
        sendto(udp_sock, buf, len, 0, (struct sockaddr *)&udp_addr, sizeof(udp_addr));
    }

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
