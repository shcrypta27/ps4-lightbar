/* Lightbar Studio (shcrypta) - GoldHEN plugin */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>

#include "Common.h"

#define CONFIG_PATH "/data/GoldHEN/lightbar_config.ini"
#define LOCK_PATH   "/data/GoldHEN/lightbar_app.lock"
#define EXPORT      __attribute__((visibility("default")))

enum { MODE_OFF = 0, MODE_SOLID, MODE_RAINBOW, MODE_BREATHING, MODE_PULSE };

typedef struct {
    int mode, r, g, b, speed, brightness;
} Config;

EXPORT const char *g_pluginName = "lightbar_custom";
EXPORT const char *g_pluginDesc = "Lightbar Studio (shcrypta)";
EXPORT const char *g_pluginAuth = "shcrypta";
EXPORT uint32_t g_pluginVersion = 0x00000300;

static Config g_cfg = { MODE_SOLID, 0, 240, 255, 5, 100 };
static OrbisPthreadMutex g_mutex;
static OrbisPthread g_watchThread;
static OrbisPthread g_ledThread;
static int g_watchStarted;
static int g_ledStarted;
static int g_running;
static int g_appLocked;
static int g_mode = MODE_SOLID;
static uint32_t g_color = 0x00FFF000u; /* r | g<<8 | b<<16 */
static int g_setHooked;
static int g_resetHooked;

HOOK_INIT(scePadSetLightBar);
HOOK_INIT(scePadResetLightBar);

typedef int32_t (*SetLightBarFn)(int32_t, OrbisPadColor *);
typedef int32_t (*ResetLightBarFn)(int32_t);

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int is_active(void) {
    return __atomic_load_n(&g_mode, __ATOMIC_ACQUIRE) != MODE_OFF &&
           !__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE);
}

static OrbisPadColor current_color(void) {
    uint32_t v = __atomic_load_n(&g_color, __ATOMIC_ACQUIRE);
    OrbisPadColor c;
    c.r = (uint8_t)(v & 0xFF);
    c.g = (uint8_t)((v >> 8) & 0xFF);
    c.b = (uint8_t)((v >> 16) & 0xFF);
    c.a = 255;
    return c;
}

int32_t scePadSetLightBar_hook(int32_t handle, OrbisPadColor *color) {
    if (is_active()) {
        OrbisPadColor own = current_color();
        return HOOK_CONTINUE(scePadSetLightBar, SetLightBarFn, handle, &own);
    }
    return HOOK_CONTINUE(scePadSetLightBar, SetLightBarFn, handle, color);
}

int32_t scePadResetLightBar_hook(int32_t handle) {
    if (is_active()) {
        return 0;
    }
    return HOOK_CONTINUE(scePadResetLightBar, ResetLightBarFn, handle);
}

static void config_load(void) {
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) {
        return;
    }
    Config c = { MODE_SOLID, 0, 240, 255, 5, 100 };
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int v;
        if (sscanf(line, "mode=%d", &v) == 1) c.mode = clampi(v, MODE_OFF, MODE_PULSE);
        else if (sscanf(line, "r=%d", &v) == 1) c.r = clampi(v, 0, 255);
        else if (sscanf(line, "g=%d", &v) == 1) c.g = clampi(v, 0, 255);
        else if (sscanf(line, "b=%d", &v) == 1) c.b = clampi(v, 0, 255);
        else if (sscanf(line, "speed=%d", &v) == 1) c.speed = clampi(v, 1, 10);
        else if (sscanf(line, "brightness=%d", &v) == 1) c.brightness = clampi(v, 5, 100);
    }
    fclose(f);
    scePthreadMutexLock(&g_mutex);
    g_cfg = c;
    scePthreadMutexUnlock(&g_mutex);
    __atomic_store_n(&g_mode, c.mode, __ATOMIC_RELEASE);
}

/* Geeft de teller uit het lockbestand terug, of -1 als er geen lock is. */
static long lock_beat(void) {
    FILE *f = fopen(LOCK_PATH, "r");
    if (!f) {
        return -1;
    }
    long beat = 0;
    if (fscanf(f, "%ld", &beat) != 1) {
        beat = 0;
    }
    fclose(f);
    return beat;
}

static void hue_to_rgb(int hue, int *r, int *g, int *b) {
    int region = (hue / 256) % 6;
    int x = hue % 256;
    switch (region) {
        case 0:  *r = 255;     *g = x;       *b = 0;       break;
        case 1:  *r = 255 - x; *g = 255;     *b = 0;       break;
        case 2:  *r = 0;       *g = 255;     *b = x;       break;
        case 3:  *r = 0;       *g = 255 - x; *b = 255;     break;
        case 4:  *r = x;       *g = 0;       *b = 255;     break;
        default: *r = 255;     *g = 0;       *b = 255 - x; break;
    }
}

/* Driehoeksgolf 0..1000 met vloeiende in- en uitloop. */
static int smooth_wave(uint64_t t, uint64_t period) {
    int x = (int)((t % period) * 2000 / period);
    if (x > 1000) x = 2000 - x;
    return (int)((int64_t)x * x * (3000 - 2 * x) / 1000000);
}

static uint32_t effect_color(const Config *c, uint64_t us) {
    int r = c->r, g = c->g, b = c->b;
    int level = 1000;
    uint64_t t = us / 1000 * (uint64_t)c->speed;

    if (c->mode == MODE_RAINBOW) {
        hue_to_rgb((int)((t / 12) % 1536), &r, &g, &b);
    } else if (c->mode == MODE_BREATHING) {
        level = 80 + smooth_wave(t, 16000) * 920 / 1000;
    } else if (c->mode == MODE_PULSE) {
        int p = (int)(t % 6000);
        level = 100;
        if (p < 900) level += smooth_wave((uint64_t)p, 900) * 900 / 1000;
        else if (p >= 1200 && p < 2100) level += smooth_wave((uint64_t)(p - 1200), 900) * 900 / 1000;
    }

    int scale = c->brightness * level / 100; /* 0..1000 */
    r = r * scale / 1000;
    g = g * scale / 1000;
    b = b * scale / 1000;

    /* De pad-driver weigert (vrijwel) zwarte kleuren. */
    int peak = r > g ? (r > b ? r : b) : (g > b ? g : b);
    if (peak < 13) {
        if (peak == 0) {
            b = 13;
        } else {
            r = r * 13 / peak;
            g = g * 13 / peak;
            b = b * 13 / peak;
        }
    }
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
}

static void *watch_thread(void *arg) {
    (void)arg;
    long last = lock_beat();
    int stale = 0;
    int ticks = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        long beat = lock_beat();
        if (beat < 0) {
            stale = 0;
        } else if (beat != last) {
            stale = 0;
        } else if (stale < 30) {
            stale++;
        }
        last = beat;
        /* 30 x 100 ms zonder hartslag = achtergebleven lock na een crash. */
        __atomic_store_n(&g_appLocked, beat >= 0 && stale < 30, __ATOMIC_RELEASE);

        if (++ticks >= 20) {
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
    int retry = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);
        __atomic_store_n(&g_color, effect_color(&c, sceKernelGetProcessTime()), __ATOMIC_RELEASE);

        /* Alleen de handle van het spel hergebruiken; nooit zelf een pad openen. */
        if (retry-- <= 0) {
            int32_t user = -1;
            if (sceUserServiceGetInitialUser(&user) == 0) {
                handle = scePadGetHandle(user, 0, 0);
            }
            retry = 300;
        }

        if (handle >= 0 && is_active()) {
            OrbisPadColor color = current_color();
            if (g_setHooked) {
                HOOK_CONTINUE(scePadSetLightBar, SetLightBarFn, handle, &color);
            } else {
                scePadSetLightBar(handle, &color);
            }
        }
        sceKernelUsleep(3000);
    }
    return NULL;
}

static void notify_loaded(void) {
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.targetId = -1;
    req.useIconImageUri = 1;
    snprintf(req.message, sizeof(req.message), "%s", "Lightbar Studio (shcrypta) Loaded!");
    snprintf(req.iconUri, sizeof(req.iconUri), "%s", "file:///user/appmeta/BREW00001/icon0.png");
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

/* De SDK herstelt een 32-bit detour met te veel bytes; daarom hier exact. */
static void remove_hook(Detour *d) {
    if (d->Mode == DetourMode_x32) {
        size_t n = d->StubSize - sizeof(d->JumpInstructions64);
        sceKernelMprotect(d->FunctionPtr, n, 7);
        memcpy(d->FunctionPtr, d->StubPtr, n);
    } else {
        Detour_Destroy(d);
    }
}

EXPORT int32_t plugin_load(int32_t argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    sceUserServiceInitialize(NULL);
    scePadInit();
    scePthreadMutexInit(&g_mutex, NULL, "lb_cfg");
    config_load();
    __atomic_store_n(&g_appLocked, lock_beat() >= 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_color, effect_color(&g_cfg, sceKernelGetProcessTime()), __ATOMIC_RELEASE);

    HOOK32(scePadSetLightBar);
    HOOK32(scePadResetLightBar);
    g_setHooked = Detour_scePadSetLightBar.StubPtr != NULL;
    g_resetHooked = Detour_scePadResetLightBar.StubPtr != NULL;

    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
    g_watchStarted = scePthreadCreate(&g_watchThread, NULL, watch_thread, NULL, "lb_watch") == 0;
    g_ledStarted = scePthreadCreate(&g_ledThread, NULL, led_thread, NULL, "lb_led") == 0;

    notify_loaded();
    return 0;
}

EXPORT int32_t plugin_unload(int32_t argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
    if (g_ledStarted) scePthreadJoin(g_ledThread, NULL);
    if (g_watchStarted) scePthreadJoin(g_watchThread, NULL);
    g_ledStarted = 0;
    g_watchStarted = 0;
    if (g_setHooked) remove_hook(&Detour_scePadSetLightBar);
    if (g_resetHooked) remove_hook(&Detour_scePadResetLightBar);
    g_setHooked = 0;
    g_resetHooked = 0;
    return 0;
}

EXPORT int32_t module_start(size_t argc, const void *args) {
    (void)argc;
    (void)args;
    return 0;
}

EXPORT int32_t module_stop(size_t argc, const void *args) {
    (void)argc;
    (void)args;
    return 0;
}
