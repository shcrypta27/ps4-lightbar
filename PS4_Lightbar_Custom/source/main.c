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
EXPORT uint32_t g_pluginVersion = 0x00000500;

static Config g_cfg = { MODE_STATIC, 0, 230, 118, 5, 100 };
static OrbisPthreadMutex g_mutex;
static OrbisPthread g_watchThread;
static OrbisPthread g_ledThread;
static int g_watchStarted;
static int g_ledStarted;
static int g_running;
static int g_appLocked;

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
        else if (!strcmp(line, "speed")) c.speed = clampi(v, 1, 10);
        else if (!strcmp(line, "brightness")) c.brightness = clampi(v, 5, 100);
        else if (!strcmp(line, "red") || !strcmp(line, "r")) c.r = clampi(v, 0, 255);
        else if (!strcmp(line, "green") || !strcmp(line, "g")) c.g = clampi(v, 0, 255);
        else if (!strcmp(line, "blue") || !strcmp(line, "b")) c.b = clampi(v, 0, 255);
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

typedef int32_t (*SetFn)(int32_t, const OrbisPadColor *);
typedef int32_t (*ResetFn)(int32_t);

static Detour g_set, g_reset, g_breathe;
static OrbisPthreadMutex g_sendMutex;
static struct { int32_t handle; uint32_t packed; uint64_t sent; } g_pads[4];

static Config config_get(void) {
    scePthreadMutexLock(&g_mutex);
    Config c = g_cfg;
    scePthreadMutexUnlock(&g_mutex);
    return c;
}

static int overriding(const Config *c) {
    return !__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE) && c->mode != MODE_OFF;
}

/* Sends only when the color changed or 500 ms passed: protects the Bluetooth queue */
static int32_t send_custom(int32_t handle, const Config *c) {
    uint64_t now = sceKernelGetProcessTime();
    uint32_t packed = lb_color(c->mode, c->r, c->g, c->b, c->speed, c->brightness, now / 1000u);
    int32_t result = 0;
    int slot = 0;
    scePthreadMutexLock(&g_sendMutex);
    for (int i = 0; i < 4; i++) {
        if (g_pads[i].handle == handle) { slot = i; break; }
        if (g_pads[i].sent < g_pads[slot].sent) slot = i;
    }
    if (g_pads[slot].handle != handle || g_pads[slot].packed != packed ||
        now - g_pads[slot].sent >= 500000u) {
        OrbisPadColor color = { (uint8_t)(packed >> 16), (uint8_t)(packed >> 8), (uint8_t)packed, 255 };
        result = Detour_Stub(&g_set, SetFn, handle, &color);
        g_pads[slot].handle = handle;
        g_pads[slot].packed = packed;
        g_pads[slot].sent = now;
    }
    scePthreadMutexUnlock(&g_sendMutex);
    return result;
}

static int32_t hk_scePadSetLightBar(int32_t handle, const OrbisPadColor *inputColor) {
    Config c = config_get();
    if (overriding(&c)) return send_custom(handle, &c);
    return Detour_Stub(&g_set, SetFn, handle, inputColor);
}

static int32_t hk_scePadResetLightBar(int32_t handle) {
    Config c = config_get();
    if (overriding(&c) && g_set.StubPtr) return send_custom(handle, &c);
    return Detour_Stub(&g_reset, ResetFn, handle);
}

static int32_t hk_scePadSetLightBarBreathe(int32_t handle, const void *param) {
    typedef int32_t (*BreatheFn)(int32_t, const void *);
    Config c = config_get();
    if (overriding(&c) && g_set.StubPtr) return send_custom(handle, &c);
    return Detour_Stub(&g_breathe, BreatheFn, handle, param);
}

static void hook_one(int32_t module, const char *name, Detour *detour, void *hook) {
    void *address = NULL;
    Detour_Construct(detour, DetourMode_x64);
    sceKernelDlsym(module, name, &address);
    if (address) Detour_DetourFunction(detour, (uint64_t)(uintptr_t)address, hook);
}

static void install_pad_hooks(void) {
    int32_t module = sceKernelLoadStartModule("libScePad.sprx", 0, NULL, 0, NULL, NULL);
    if (module < 0) return;
    hook_one(module, "scePadSetLightBar", &g_set, (void *)hk_scePadSetLightBar);
    hook_one(module, "scePadResetLightBar", &g_reset, (void *)hk_scePadResetLightBar);
    hook_one(module, "scePadSetLightBarBreathe", &g_breathe, (void *)hk_scePadSetLightBarBreathe);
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
notify_msg("Open Lightbar Studio app to customize colors & effects!");
}
long last = lock_beat();
int stale = 30, ticks = 0;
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
    int retry = 0, was_off = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        Config c = config_get();
        if (retry-- <= 0) {
            int32_t user = -1;
            if (sceUserServiceGetInitialUser(&user) == 0) handle = scePadGetHandle(user, 0, 0);
            retry = 50;
        }
        if (handle >= 0 && g_set.StubPtr && !__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
            if (c.mode != MODE_OFF) {
                send_custom(handle, &c);
                was_off = 0;
            } else if (!was_off) {
                if (g_reset.StubPtr) Detour_Stub(&g_reset, ResetFn, handle);
                was_off = 1;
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
scePthreadMutexInit(&g_sendMutex, NULL, "lb_send");
config_load();
install_pad_hooks();
__atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
g_watchStarted = scePthreadCreate(&g_watchThread, NULL, watch_thread, NULL, "lb_watch") == 0;
g_ledStarted = scePthreadCreate(&g_ledThread, NULL, led_thread, NULL, "lb_led") == 0;
notify_msg(g_set.StubPtr ? "Lightbar Studio 5.0: hook active"
                             : "Lightbar Studio 5.0: HOOK FAILED");
return 0;
}
EXPORT int32_t plugin_unload(int32_t argc, const char *argv[]) {
(void)argc;
(void)argv;
__atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
if (g_ledStarted) scePthreadJoin(g_ledThread, NULL);
if (g_watchStarted) scePthreadJoin(g_watchThread, NULL);
Detour_Destroy(&g_set);
Detour_Destroy(&g_reset);
Detour_Destroy(&g_breathe);
g_ledStarted = 0;
g_watchStarted = 0;
return 0;
}
EXPORT int32_t module_start(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
EXPORT int32_t module_stop(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
