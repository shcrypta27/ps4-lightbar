/* Lightbar Studio (shcrypta) - GoldHEN Plugin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <GoldHEN.h>
#include <Detour.h>

#include "lb_effects.h"

#define CONFIG_PATH "/data/GoldHEN/lightbar_config.ini"
#define LOCK_PATH   "/data/GoldHEN/lightbar_app.lock"
#define EXPORT      __attribute__((visibility("default")))

typedef struct {
    int mode, r, g, b, speed, brightness;
} Config;

EXPORT const char *g_pluginName = "lightbar_custom";
EXPORT const char *g_pluginDesc = "Lightbar Studio (shcrypta)";
EXPORT const char *g_pluginAuth = "shcrypta";
EXPORT uint32_t g_pluginVersion = 0x00000404;

static Config g_cfg = { MODE_STATIC, 0, 230, 118, 5, 100 };
static OrbisPthreadMutex g_mutex;
static OrbisPthread g_watchThread;
static OrbisPthread g_ledThread;
static int g_watchStarted;
static int g_ledStarted;
static int g_running;
static int g_appLocked;

static Detour g_hkSetLightBar;
static Detour g_hkResetLightBar;
static Detour g_hkSetLightBarBreathe;

static int32_t (*orig_scePadSetLightBar)(int32_t handle, const OrbisPadColor *inputColor);
static int32_t (*orig_scePadResetLightBar)(int32_t handle);
static int32_t (*orig_scePadSetLightBarBreathe)(int32_t handle, const void *param);

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void config_load(void) {
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) return;
    Config c = { MODE_STATIC, 0, 230, 118, 5, 100 };
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (!strcmp(line, "mode")) c.mode = clampi(v, 0, MODE_MAX - 1);
        else if (!strcmp(line, "r") || !strcmp(line, "red")) c.r = clampi(v, 0, 255);
        else if (!strcmp(line, "g") || !strcmp(line, "green")) c.g = clampi(v, 0, 255);
        else if (!strcmp(line, "b") || !strcmp(line, "blue")) c.b = clampi(v, 0, 255);
        else if (!strcmp(line, "speed")) c.speed = clampi(v, 1, 10);
        else if (!strcmp(line, "brightness")) c.brightness = clampi(v, 5, 100);
    }
    fclose(f);
    scePthreadMutexLock(&g_mutex);
    g_cfg = c;
    scePthreadMutexUnlock(&g_mutex);
}

static long lock_beat(void) {
    FILE *f = fopen(LOCK_PATH, "r");
    if (!f) return -1;
    long beat = 0;
    if (fscanf(f, "%ld", &beat) != 1) beat = 0;
    fclose(f);
    return beat;
}

static OrbisPadColor current_pad_color(const Config *c) {
    uint64_t ms = sceKernelGetProcessTime() / 1000u;
    uint32_t rgb = lb_color(c->mode, c->r, c->g, c->b, c->speed, c->brightness, ms);
    OrbisPadColor out = {
        (uint8_t)((rgb >> 16) & 0xFFu),
        (uint8_t)((rgb >> 8) & 0xFFu),
        (uint8_t)(rgb & 0xFFu),
        255
    };
    return out;
}

static int32_t hk_scePadSetLightBar(int32_t handle, const OrbisPadColor *inputColor) {
    if (!__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (c.mode != MODE_OFF) {
            OrbisPadColor custom = current_pad_color(&c);
            return orig_scePadSetLightBar(handle, &custom);
        }
    }
    return orig_scePadSetLightBar(handle, inputColor);
}

static int32_t hk_scePadResetLightBar(int32_t handle) {
    if (!__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (c.mode != MODE_OFF && orig_scePadSetLightBar) {
            OrbisPadColor custom = current_pad_color(&c);
            return orig_scePadSetLightBar(handle, &custom);
        }
    }
    return orig_scePadResetLightBar(handle);
}

static int32_t hk_scePadSetLightBarBreathe(int32_t handle, const void *param) {
    if (!__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (c.mode != MODE_OFF && orig_scePadSetLightBar) {
            OrbisPadColor custom = current_pad_color(&c);
            return orig_scePadSetLightBar(handle, &custom);
        }
    }
    return orig_scePadSetLightBarBreathe(handle, param);
}
static void install_pad_hooks(void) {
    int32_t padMod = sceKernelLoadStartModule("libScePad.sprx", 0, NULL, 0, NULL, NULL);
    if (padMod < 0) return;

    void *addrSet = NULL;
    void *addrReset = NULL;
    void *addrBreathe = NULL;

    sceKernelDlsym(padMod, "scePadSetLightBar", &addrSet);
    sceKernelDlsym(padMod, "scePadResetLightBar", &addrReset);
    sceKernelDlsym(padMod, "scePadSetLightBarBreathe", &addrBreathe);

    if (addrSet) {
        Detour_Construct(&g_hkSetLightBar, 0);
        orig_scePadSetLightBar = Detour_DetourFunction(&g_hkSetLightBar, (uint64_t)(uintptr_t)addrSet, hk_scePadSetLightBar);
    }
    if (addrReset) {
        Detour_Construct(&g_hkResetLightBar, 0);
        orig_scePadResetLightBar = Detour_DetourFunction(&g_hkResetLightBar, (uint64_t)(uintptr_t)addrReset, hk_scePadResetLightBar);
    }
    if (addrBreathe) {
        Detour_Construct(&g_hkSetLightBarBreathe, 0);
        orig_scePadSetLightBarBreathe = Detour_DetourFunction(&g_hkSetLightBarBreathe, (uint64_t)(uintptr_t)addrBreathe, hk_scePadSetLightBarBreathe);
    }
}

static void remove_pad_hooks(void) {
    if (orig_scePadSetLightBar) {
        Detour_Destroy(&g_hkSetLightBar);
        orig_scePadSetLightBar = NULL;
    }
    if (orig_scePadResetLightBar) {
        Detour_Destroy(&g_hkResetLightBar);
        orig_scePadResetLightBar = NULL;
    }
    if (orig_scePadSetLightBarBreathe) {
        Detour_Destroy(&g_hkSetLightBarBreathe);
        orig_scePadSetLightBarBreathe = NULL;
    }
}

static void notify_msg(const char *msg) {
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.targetId = -1;
    req.useIconImageUri = 1;
    snprintf(req.message, sizeof(req.message), "%s", msg);
    snprintf(req.iconUri, sizeof(req.iconUri), "%s", "file:///user/appmeta/BREW00001/icon0.png");
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static void *watch_thread(void *arg) {
    (void)arg;
    for (int w = 0; w < 25 && __atomic_load_n(&g_running, __ATOMIC_ACQUIRE); w++) {
        sceKernelUsleep(100000);
    }
    if (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        notify_msg("Lightbar Studio Ready (R1/R2 Tabs in App)");
    }

    long last = lock_beat();
    int stale = 0, ticks = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        long beat = lock_beat();
        if (beat < 0 || beat != last) stale = 0;
        else if (stale < 30) stale++;
        last = beat;
        __atomic_store_n(&g_appLocked, beat >= 0 && stale < 30, __ATOMIC_RELEASE);

        if (++ticks >= 10) {
            ticks = 0;
            config_load();
        }
        sceKernelUsleep(100000);
    }
    return NULL;
}

static void *led_thread(void *arg) {
    (void)arg;
    int32_t handle = -1;
    int retry = 0, was_off = 0, keepalive = 0;
    uint32_t last_packed = 0xFFFFFFFFu;

    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (retry-- <= 0) {
            int32_t user = -1;
            if (sceUserServiceGetInitialUser(&user) == 0) {
                handle = scePadGetHandle(user, 0, 0);
            }
            retry = 50;
        }

        if (handle >= 0 && !__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
            if (c.mode == MODE_OFF) {
                if (!was_off) {
                    if (orig_scePadResetLightBar) orig_scePadResetLightBar(handle);
                    else scePadResetLightBar(handle);
                    was_off = 1;
                    last_packed = 0xFFFFFFFFu;
                }
            } else {
                was_off = 0;
                OrbisPadColor color = current_pad_color(&c);
                uint32_t packed = ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b;

                if (packed != last_packed || !orig_scePadSetLightBar || ++keepalive >= 25) {
                    keepalive = 0;
                    if (orig_scePadSetLightBar) orig_scePadSetLightBar(handle, &color);
                    else scePadSetLightBar(handle, &color);
                    last_packed = packed;
                }
            }
        }
        sceKernelUsleep(20000);
    }
    return NULL;
}

EXPORT int32_t plugin_load(int32_t argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    scePthreadMutexInit(&g_mutex, NULL, "lb_cfg");
    config_load();
    __atomic_store_n(&g_appLocked, lock_beat() >= 0, __ATOMIC_RELEASE);

    install_pad_hooks();

    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
    g_watchStarted = scePthreadCreate(&g_watchThread, NULL, watch_thread, NULL, "lb_watch") == 0;
    g_ledStarted = scePthreadCreate(&g_ledThread, NULL, led_thread, NULL, "lb_led") == 0;

    notify_msg("Lightbar Studio (shcrypta) Loaded!");
    return 0;
}

EXPORT int32_t plugin_unload(int32_t argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
    if (g_ledStarted) scePthreadJoin(g_ledThread, NULL);
    if (g_watchStarted) scePthreadJoin(g_watchThread, NULL);
    remove_pad_hooks();
    g_ledStarted = 0;
    g_watchStarted = 0;
    return 0;
}

EXPORT int32_t module_start(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
EXPORT int32_t module_stop(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
