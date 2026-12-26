/* Lightbar Studio (shcrypta) - GoldHEN Plugin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>

#define CONFIG_PATH "/data/GoldHEN/lightbar_config.ini"
#define LOCK_PATH   "/data/GoldHEN/lightbar_app.lock"
#define EXPORT      __attribute__((visibility("default")))

/* Matches effects.c mode order */
enum {
    MODE_STATIC = 0,
    MODE_RAINBOW,
    MODE_STROBE,
    MODE_BREATHING,
    MODE_POLICE,
    MODE_FADE,
    MODE_OFF,
    MODE_COUNT
};

typedef struct {
    int mode, speed, brightness, r, g, b;
} Config;

typedef struct {
    int r, g, b;
} Preset;

#define PRESET_COUNT 9
static const Preset PRESETS[PRESET_COUNT] = {
    {220, 20, 60},  {31, 81, 255},  {0, 201, 87},
    {157, 0, 255},  {255, 94, 19},  {255, 20, 147},
    {0, 255, 255},  {255, 190, 0},  {255, 255, 255}
};

EXPORT const char *g_pluginName = "lightbar_custom";
EXPORT const char *g_pluginDesc = "Lightbar Studio (shcrypta)";
EXPORT const char *g_pluginAuth = "shcrypta";
EXPORT uint32_t g_pluginVersion = 0x00000305;

static Config g_cfg = { MODE_STATIC, 5, 100, 0, 201, 87 };
static OrbisPthreadMutex g_mutex;
static OrbisPthread g_watchThread;
static OrbisPthread g_ledThread;
static int g_watchStarted;
static int g_ledStarted;
static int g_running;
static int g_appLocked;
static uint32_t g_phase;

/* Lightweight x86-64 inline detour state */
typedef struct {
    void *target;
    uint8_t orig_bytes[16];
    uint8_t *trampoline;
    size_t stolen_len;
    int active;
} InlineHook;

static InlineHook g_hkSet;
static InlineHook g_hkReset;

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void config_load(void) {
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) return;
    Config c = { MODE_STATIC, 5, 100, 0, 201, 87 };
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (!strcmp(line, "mode")) c.mode = clampi(v, 0, MODE_COUNT - 1);
        else if (!strcmp(line, "speed")) c.speed = clampi(v, 1, 10);
        else if (!strcmp(line, "brightness")) c.brightness = clampi(v, 0, 100);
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

/* h: 0..1535, s and v: 0..255 */
static void hsv(int h, int s, int v, int *r, int *g, int *b) {
    h = ((h % 1536) + 1536) % 1536;
    int i = (h / 256) % 6, f = h % 256;
    int p = v * (255 - s) / 255;
    int q = v * (255 - s * f / 255) / 255;
    int t = v * (255 - s * (255 - f) / 255) / 255;
    int tab[6][3] = { {v,t,p}, {q,v,p}, {p,v,t}, {p,q,v}, {t,p,v}, {v,p,q} };
    *r = tab[i][0];
    *g = tab[i][1];
    *b = tab[i][2];
}

static OrbisPadColor compute_effect(const Config *c, uint32_t phase) {
    int r = c->r, g = c->g, b = c->b, level = c->brightness;
    switch (c->mode) {
        case MODE_RAINBOW:
            hsv((int)((phase * 4) % 1536), 255, 255, &r, &g, &b);
            break;
        case MODE_STROBE:
            hsv((int)((phase * 40) % 1536), 255, 255, &r, &g, &b);
            break;
        case MODE_BREATHING: {
            int t = (int)((phase * 2) % 200);
            t = t < 100 ? t : 200 - t;
            level = level * t * t / 10000;
            break;
        }
        case MODE_POLICE:
            r = ((phase / 20) & 1) ? 0 : 255;
            g = 0;
            b = 255 - r;
            break;
        case MODE_FADE: {
            int i = (int)((phase / 100) % PRESET_COUNT);
            int j = (i + 1) % PRESET_COUNT;
            int t = (int)(phase % 100);
            r = PRESETS[i].r + (PRESETS[j].r - PRESETS[i].r) * t / 100;
            g = PRESETS[i].g + (PRESETS[j].g - PRESETS[i].g) * t / 100;
            b = PRESETS[i].b + (PRESETS[j].b - PRESETS[i].b) * t / 100;
            break;
        }
        default:
            break;
    }
    OrbisPadColor out = {
        (uint8_t)clampi(r * level / 100, 0, 255),
        (uint8_t)clampi(g * level / 100, 0, 255),
        (uint8_t)clampi(b * level / 100, 0, 255),
        255
    };
    return out;
}

/* Determine safe instruction boundary >= 14 bytes for common libScePad prologues */
static size_t calc_stolen_len(const uint8_t *p) {
    size_t off = 0;
    while (off < 14) {
        uint8_t b0 = p[off];
        if (b0 == 0x55 || (b0 >= 0x50 && b0 <= 0x57)) {
            off += 1;
        } else if (b0 == 0x41 && p[off + 1] >= 0x54 && p[off + 1] <= 0x57) {
            off += 2;
        } else if (b0 == 0x48 && p[off + 1] == 0x89 && p[off + 2] == 0xE5) {
            off += 3;
        } else if (b0 == 0x48 && p[off + 1] == 0x83 && p[off + 2] == 0xEC) {
            off += 4;
        } else if (b0 == 0x48 && p[off + 1] == 0x81 && p[off + 2] == 0xEC) {
            off += 7;
        } else if (b0 == 0x48 && p[off + 1] == 0x8D && (p[off + 2] & 0xC7) == 0x05) {
            return 0;
        } else if (b0 == 0xE9 || b0 == 0xE8 || b0 == 0xEB || (b0 >= 0x70 && b0 <= 0x7F)) {
            return 0;
        } else if (b0 == 0x48 && p[off + 1] == 0x89 && (p[off + 2] & 0xC0) == 0x40) {
            off += 4;
        } else if (b0 == 0x49 && p[off + 1] == 0x89 && (p[off + 2] & 0xC0) == 0x40) {
            off += 4;
        } else if (b0 == 0x48 && p[off + 1] == 0x8B && (p[off + 2] & 0xC0) == 0x40) {
            off += 4;
        } else if (b0 == 0x89 && (p[off + 1] & 0xC0) == 0x40) {
            off += 3;
        } else if (b0 == 0x31 || b0 == 0x33) {
            off += 2;
        } else {
            return 0;
        }
    }
    return off;
}

static void write_abs_jmp(uint8_t *dst, void *addr) {
    dst[0] = 0x48;
    dst[1] = 0xB8;
    uint64_t a = (uint64_t)(uintptr_t)addr;
    memcpy(dst + 2, &a, sizeof(a));
    dst[10] = 0xFF;
    dst[11] = 0xE0;
}

static int hook_install(InlineHook *hk, void *target, void *detour) {
    if (!target || !detour) return 0;
    size_t len = calc_stolen_len((const uint8_t *)target);
    if (len < 12 || len > sizeof(hk->orig_bytes)) return 0;

    uint8_t *tramp = (uint8_t *)mmap(NULL, 64, PROT_READ | PROT_WRITE | PROT_EXEC,
                                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (tramp == MAP_FAILED) return 0;

    memcpy(hk->orig_bytes, target, len);
    memcpy(tramp, target, len);
    write_abs_jmp(tramp + len, (uint8_t *)target + len);

    uintptr_t page = (uintptr_t)target & ~(uintptr_t)0x3FFF;
    if (sceKernelMprotect((void *)page, 0x8000, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        munmap(tramp, 64);
        return 0;
    }

    uint8_t patch[16];
    memset(patch, 0x90, len);
    write_abs_jmp(patch, detour);
    memcpy(target, patch, len);

    hk->target = target;
    hk->trampoline = tramp;
    hk->stolen_len = len;
    hk->active = 1;
    return 1;
}

static void hook_remove(InlineHook *hk) {
    if (!hk->active) return;
    uintptr_t page = (uintptr_t)hk->target & ~(uintptr_t)0x3FFF;
    if (sceKernelMprotect((void *)page, 0x8000, PROT_READ | PROT_WRITE | PROT_EXEC) == 0) {
        memcpy(hk->target, hk->orig_bytes, hk->stolen_len);
    }
    munmap(hk->trampoline, 64);
    hk->active = 0;
}

static int32_t hk_scePadSetLightBar(int32_t handle, const OrbisPadColor *inputColor) {
    int32_t (*orig)(int32_t, const OrbisPadColor *) = (void *)g_hkSet.trampoline;

    if (!__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (c.mode != MODE_OFF) {
            uint32_t ph = __atomic_load_n(&g_phase, __ATOMIC_RELAXED);
            OrbisPadColor custom = compute_effect(&c, ph);
            return orig(handle, &custom);
        }
    }
    return orig(handle, inputColor);
}

static int32_t hk_scePadResetLightBar(int32_t handle) {
    int32_t (*origReset)(int32_t) = (void *)g_hkReset.trampoline;

    if (!__atomic_load_n(&g_appLocked, __ATOMIC_ACQUIRE)) {
        scePthreadMutexLock(&g_mutex);
        Config c = g_cfg;
        scePthreadMutexUnlock(&g_mutex);

        if (c.mode != MODE_OFF && g_hkSet.active) {
            int32_t (*origSet)(int32_t, const OrbisPadColor *) = (void *)g_hkSet.trampoline;
            uint32_t ph = __atomic_load_n(&g_phase, __ATOMIC_RELAXED);
            OrbisPadColor custom = compute_effect(&c, ph);
            return origSet(handle, &custom);
        }
    }
    return origReset(handle);
}

static void install_pad_hooks(void) {
    int32_t padMod = sceKernelLoadStartModule("libScePad.sprx", 0, NULL, 0, NULL, NULL);
    if (padMod < 0) return;

    void *addrSet = NULL;
    void *addrReset = NULL;
    sceKernelDlsym(padMod, "scePadSetLightBar", &addrSet);
    sceKernelDlsym(padMod, "scePadResetLightBar", &addrReset);

    hook_install(&g_hkSet, addrSet, hk_scePadSetLightBar);
    hook_install(&g_hkReset, addrReset, hk_scePadResetLightBar);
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
int retry = 0, was_off = 0, accum_ms = 0;
uint32_t last_packed = 0xFFFFFFFF;
while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
scePthreadMutexLock(&g_mutex);
Config c = g_cfg;
scePthreadMutexUnlock(&g_mutex);
accum_ms += 20;
if (accum_ms >= 50) {
accum_ms -= 50;
__atomic_add_fetch(&g_phase, (uint32_t)c.speed, __ATOMIC_RELAXED);
}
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
if (g_hkReset.active) {
int32_t (*origReset)(int32_t) = (void *)g_hkReset.trampoline;
origReset(handle);
} else {
scePadResetLightBar(handle);
}
was_off = 1;
last_packed = 0xFFFFFFFF;
}
} else {
was_off = 0;
uint32_t ph = __atomic_load_n(&g_phase, __ATOMIC_RELAXED);
OrbisPadColor color = compute_effect(&c, ph);
uint32_t packed = ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b;
if (packed != last_packed || !g_hkSet.active) {
if (g_hkSet.active) {
int32_t (*origSet)(int32_t, const OrbisPadColor *) = (void *)g_hkSet.trampoline;
origSet(handle, &color);
} else {
scePadSetLightBar(handle, &color);
}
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
hook_remove(&g_hkSet);
hook_remove(&g_hkReset);
g_ledStarted = 0;
g_watchStarted = 0;
return 0;
}
EXPORT int32_t module_start(size_t argc, const void *args) { (void)argc; (void)args; return 0; }
EXPORT int32_t module_stop(size_t argc, const void *args) { (void)argc; (void)args; return 0; }

<FollowUp>
Let me know if you also want me to check your **PS4 app's `main.c`** or **your plugin's `Makefile`** before you test the updated `.prx` in GTA V.
</FollowUp>
