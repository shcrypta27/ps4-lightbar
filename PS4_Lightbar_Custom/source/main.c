#include "app.h"
#include <unistd.h>

attr_public const char *g_pluginName = "lightbar_custom";
attr_public const char *g_pluginDesc = "Lightbar Studio (shcrypta)";
attr_public const char *g_pluginAuth = "shcrypta";
attr_public u32 g_pluginVersion = 0x00000202;

static volatile bool s_run;
static volatile int s_pad = -1;
static OrbisPthread s_light;

bool overlay_available(void) { return false; }
void overlay_draw(void) {}
void overlay_register(int h, int s, void *const *a, int n, const OrbisVideoOutBufferAttribute *at) {
    (void)h; (void)s; (void)a; (void)n; (void)at;
}

static void notify_with_app_icon(const char *msg) {
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.targetId = -1;
    req.useIconImageUri = 1;
    // Gebruikt exact het icon0.png van jouw geïnstalleerde Lightbar Studio (shcrypta) app
    snprintf(req.iconUri, sizeof(req.iconUri), "file:///user/appmeta/BREW00001/icon0.png");
    snprintf(req.message, sizeof(req.message), "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static void *light_thread(void *arg) {
    (void)arg;
    uint32_t phase = 0;
    int ticks = 0, user = -1;
    bool pad_ok = false;

    while (s_run) {
        if (access("/data/GoldHEN/lightbar_app.lock", F_OK) == 0) {
            sceKernelUsleep(100000);
            continue;
        }

        if (!pad_ok) {
            int r = scePadInit();
            if (r == 0 || r == 1) pad_ok = true;
        }
        if (s_pad < 0 && pad_ok && sceUserServiceGetInitialUser(&user) == 0) {
            int h = scePadGetHandle(user, 0, 0);
            if (h >= 0) s_pad = h;
        }

        if (++ticks % 250 == 0) {
            config_load();
        }

        if (s_pad >= 0) {
            phase += (uint32_t)g_cfg.speed;
            if (g_cfg.mode != MODE_OFF) {
                OrbisPadColor c = effect_color(phase);
                scePadSetLightBar(s_pad, &c);
            }
        }
        // Elke 4ms aansturen zodat het PS4-systeem de lightbar nooit tussendoor donkerblauw maakt
        sceKernelUsleep(4000);
    }
    return NULL;
}

s32 attr_public plugin_load(s32 argc, const char *argv[]) {
    (void)argc; (void)argv;
    config_load();
    notify_with_app_icon("Lightbar Studio (shcrypta) Loaded!");
    s_run = true;
    scePthreadCreate(&s_light, NULL, light_thread, NULL, "lightbar_light");
    return 0;
}

s32 attr_public plugin_unload(s32 argc, const char *argv[]) {
    (void)argc; (void)argv;
    if (s_run) {
        s_run = false;
        scePthreadJoin(s_light, NULL);
        if (s_pad >= 0) scePadResetLightBar(s_pad);
    }
    return 0;
}

s32 attr_public module_start(s64 argc, const void *args) { (void)argc; (void)args; return 0; }
s32 attr_public module_stop(s64 argc, const void *args) { return plugin_unload(0, NULL); }
