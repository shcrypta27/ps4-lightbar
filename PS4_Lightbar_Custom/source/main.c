/* Lightbar Studio (shcrypta) - GoldHEN Plugin */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>

#define CONFIG_PATH "/data/GoldHEN/lightbar_config.ini"
#define LOCK_PATH   "/data/GoldHEN/lightbar_app.lock"
#define EXPORT      __attribute__((visibility("default")))

enum {
    MODE_OFF = 0,
    MODE_SOLID,
    MODE_RAINBOW,
    MODE_WAVE_RAINBOW,
    MODE_PRISM_SHIFT,
    MODE_BREATHING,
    MODE_PULSE,
    MODE_POLICE,
    MODE_MAX
};

typedef struct {
    int mode, r, g, b, speed, brightness;
} Config;

EXPORT const char *g_pluginName = "lightbar_custom";
EXPORT const char *g_pluginDesc = "Lightbar Studio (shcrypta)";
EXPORT const char *g_pluginAuth = "shcrypta";
EXPORT uint32_t g_pluginVersion = 0x00000303;

static Config g_cfg = { MODE_SOLID, 0, 240, 255, 5, 100 };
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
    Config c = { MODE_SOLID, 0, 240, 255, 5, 100 };
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int v;
        if (sscanf(line, "mode=%d", &v) == 1) c.mode = clampi(v, MODE_OFF, MODE_MAX - 1);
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
}

static long lock_beat(void) {
    FILE *f = fopen(LOCK_PATH, "r");
    if (!f) return -1;
    long beat = 0;
    if (fscanf(f, "%ld", &beat) != 1) beat = 0;
    fclose(f);
    return beat;
}

static void hue_to_rgb(int hue, int *r, int *g, int *b) {
    hue = ((hue % 1536) + 1536) % 1536;
    int region = hue / 256;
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

static OrbisPadColor effect_color(const Config *c, uint64_t us) {
    int r = c->r, g = c->g, b = c->b;
    double sec = (double)us / 1000000.0;
    double spd = 0.45 + (double)c->speed * 0.35;
    double mult = 1.0;

    if (c->mode == MODE_RAINBOW) {
        int hue = (int)fmod(sec * spd * 320.0, 1536.0);
        hue_to_rgb(hue, &r, &g, &b);
    } else if (c->mode == MODE_WAVE_RAINBOW) {
        double phase = sec * spd * 1.4;
        int hue = (int)fmod(phase * 512.0 + sin(phase * 3.14159) * 180.0, 1536.0);
        hue_to_rgb(hue, &r, &g, &b);
        mult = 0.25 + 0.75 * ((sin(phase * 6.28318) + 1.0) * 0.5);
    } else if (c->mode == MODE_PRISM_SHIFT) {
        int step = (int)(sec * spd * 3.2) % 6;
        hue_to_rgb(step * 256, &r, &g, &b);
    } else if (c->mode == MODE_BREATHING) {
        double wave = (sin(sec * spd * 2.4) + 1.0) * 0.5;
        mult = 0.08 + 0.92 * (wave * wave);
    } else if (c->mode == MODE_PULSE) {
        double cyc = fmod(sec * spd * 0.9, 1.0);
        if (cyc < 0.16) {
            mult = 0.10 + 0.90 * sin((cyc / 0.16) * 3.14159);
        } else if (cyc >= 0.24 && cyc < 0.40) {
            mult = 0.10 + 0.90 * sin(((cyc - 0.24) / 0.16) * 3.14159);
        } else {
            mult = 0.08;
        }
    } else if (c->mode == MODE_POLICE) {
        int flash = (int)(sec * spd * 7.0) % 4;
        if (flash == 0) { r = 255; g = 0; b = 0; }
        else if (flash == 2) { r = 0; g = 40; b = 255; }
        else { r = 10; g = 0; b = 20; }
    }

    double bright = ((double)c->brightness / 100.0) * mult;
    r = clampi((int)(r * bright), 0, 255);
    g = clampi((int)(g * bright), 0, 255);
    b = clampi((int)(b * bright), 0, 255);

    if (r + g + b < 15) {
        if (c->r >= c->g && c->r >= c->b) r = 12;
        else if (c->g >= c->r && c->g >= c->b) g = 12;
        else b = 12;
    }
    OrbisPadColor out = { (uint8_t)r, (uint8_t)g, (uint8_t)b, 255 };
    return out;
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
    int stale = 0, ticks = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        long beat = lock_beat();
        if (beat < 0 || beat != last) stale = 0;
        else if (stale < 30) stale++;
        last = beat;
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
    int retry = 0, was_off = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (retry-- <= 0) {
            int32_t user = -1;
            if (sceUserServiceGetInitialUser(&user) == 0) {
                handle = scePadGetHandle(user, 0, 0);
            }
            retry = 250;
        }

        if (handle >= 0 && !__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
            if (c.mode == MODE_OFF) {
                if (!was_off) {
                    scePadResetLightBar(handle);
                    was_off = 1;
                }
            } else {
                was_off = 0;
                OrbisPadColor color = effect_color(&c, sceKernelGetProcessTime());
                scePadSetLightBar(handle, &color);
            }
        }
        sceKernelUsleep(4000);
    }
    return NULL;
}

EXPORT int32_t plugin_load(int32_t argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    scePthreadMutexInit(&g_mutex, NULL, "lb_cfg");
    config_load();
    __atomic_store_n(&g_appLocked, lock_beat() >= 0, __ATOMIC_RELEASE);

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
    g_ledStarted = 0;
    g_watchStarted = 0;
    return 0;
}

EXPORT int32_t module_start(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
EXPORT int32_t module_stop(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
