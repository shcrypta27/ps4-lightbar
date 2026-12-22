/* Lightbar Customizer - direct libScePad edition. */
#include "app.h"

attr_public const char *g_pluginName = "lightbar_custom";
attr_public const char *g_pluginDesc = "DualShock 4 lightbar customizer";
attr_public const char *g_pluginAuth = "Lightbar Customizer";
attr_public u32 g_pluginVersion = 0x00000102;

volatile bool g_menu, g_inPalette;
volatile int g_row, g_preset, g_palX, g_palY;
volatile OrbisPadColor g_live;

static volatile bool s_run;
static volatile int s_pad = -1;
static OrbisPthread s_light;

bool overlay_available(void) { return false; }
void overlay_draw(void) {}
void overlay_register(int h, int s, void *const *a, int n, const OrbisVideoOutBufferAttribute *at) {
    (void)h; (void)s; (void)a; (void)n; (void)at;
}

static void notify(const char *msg) {
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.targetId = -1;
    snprintf(req.message, sizeof(req.message), "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void apply_palette(void) {
    int r, g, b;
    palette_color(g_palX, g_palY, &r, &g, &b);
    g_cfg.r = r; g_cfg.g = g; g_cfg.b = b;
}

static void use_color(void) {
    if (g_cfg.mode != MODE_STATIC && g_cfg.mode != MODE_BREATHING)
        g_cfg.mode = MODE_STATIC;
}

static void handle_keys(uint32_t pressed) {
    int dx = !!(pressed & ORBIS_PAD_BUTTON_RIGHT) - !!(pressed & ORBIS_PAD_BUTTON_LEFT);
    int dy = !!(pressed & ORBIS_PAD_BUTTON_DOWN) - !!(pressed & ORBIS_PAD_BUTTON_UP);

    if (g_inPalette) {
        if (pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE))
            g_inPalette = false;
        if (dx || dy) {
            g_palX = (g_palX + dx + PAL_COLS) % PAL_COLS;
            g_palY = (g_palY + dy + PAL_ROWS) % PAL_ROWS;
            apply_palette();
            use_color();
        }
        return;
    }

    if (dy)
        g_row = (g_row + dy + ROW_COUNT) % ROW_COUNT;

    if (g_row == ROW_PALETTE && (pressed & ORBIS_PAD_BUTTON_CROSS)) {
        g_inPalette = true;
        apply_palette();
        use_color();
        return;
    }

    if (g_row == ROW_PRESET && (pressed & ORBIS_PAD_BUTTON_CROSS))
        dx = dx ? dx : 1;

    if (!dx)
        return;

    switch (g_row) {
    case ROW_MODE:
        g_cfg.mode = (g_cfg.mode + dx + MODE_COUNT) % MODE_COUNT;
        break;
    case ROW_SPEED:
        g_cfg.speed = clampi(g_cfg.speed + dx, 1, 10);
        break;
    case ROW_BRIGHT:
        g_cfg.brightness = clampi(g_cfg.brightness + dx * 5, 0, 100);
        break;
    case ROW_R:
        g_cfg.r = clampi(g_cfg.r + dx * 5, 0, 255); use_color();
        break;
    case ROW_G:
        g_cfg.g = clampi(g_cfg.g + dx * 5, 0, 255); use_color();
        break;
    case ROW_B:
        g_cfg.b = clampi(g_cfg.b + dx * 5, 0, 255); use_color();
        break;
    case ROW_PRESET:
        g_preset = (g_preset + dx + PRESET_COUNT) % PRESET_COUNT;
        g_cfg.r = PRESETS[g_preset].r;
        g_cfg.g = PRESETS[g_preset].g;
        g_cfg.b = PRESETS[g_preset].b;
        use_color();
        break;
    }
}

static void notify_selection(void) {
    static const char *names[ROW_COUNT] = {
        "Mode", "Speed", "Brightness", "Palette", "Red", "Green", "Blue", "Preset"
    };
    char msg[160];
    int vals[ROW_COUNT] = { 0, g_cfg.speed, g_cfg.brightness, 0,
                            g_cfg.r, g_cfg.g, g_cfg.b, 0 };

    if (g_row == ROW_MODE)
        snprintf(msg, sizeof(msg), "Mode: < %s >", MODE_NAMES[g_cfg.mode]);
    else if (g_row == ROW_PRESET)
        snprintf(msg, sizeof(msg), "Preset: < %s >", PRESETS[g_preset].name);
    else if (g_row == ROW_PALETTE)
        snprintf(msg, sizeof(msg), "Palette (%d,%d): RGB %d %d %d",
                 g_palX, g_palY, g_cfg.r, g_cfg.g, g_cfg.b);
    else
        snprintf(msg, sizeof(msg), "%s: %d", names[g_row], vals[g_row]);
    notify(msg);
}

static void *light_thread(void *arg) {
    (void)arg;
    uint32_t phase = 0, previous = 0;
    int user = -1;
    bool pad_initialized = false;
    const uint32_t combo = ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_DOWN;

    while (s_run) {
        if (!pad_initialized) {
            int init_result = scePadInit();
            if (init_result == 0 || init_result == 1)
                pad_initialized = true;
        }

        if (s_pad < 0 && pad_initialized) {
            if (sceUserServiceGetInitialUser(&user) == 0) {
                int handle = scePadGetHandle(user, 0, 0);
                if (handle >= 0) {
                    s_pad = handle;
                    notify("Controller connected - Lightbar Customizer ready");
                }
            }
        }

        if (s_pad >= 0) {
            OrbisPadData data;
            memset(&data, 0, sizeof(data));
            if (scePadReadState(s_pad, &data) == 0) {
                uint32_t now = data.buttons;
                uint32_t pressed = now & ~previous;

                if ((now & combo) == combo && (previous & combo) != combo) {
                    g_menu = !g_menu;
                    g_inPalette = false;
                    if (g_menu) {
                        notify("Lightbar Edit Mode ON - D-Pad to navigate");
                        notify_selection();
                    } else {
                        config_save();
                        notify("Lightbar Settings Saved!");
                    }
                } else if (g_menu && pressed) {
                    handle_keys(pressed);
                    notify_selection();
                }
                previous = now;
            } else {
                previous = 0;
            }

            phase += (uint32_t)g_cfg.speed;
            if (g_cfg.mode == MODE_OFF) {
                /* Restore the controller's default lightbar while disabled. */
                scePadResetLightBar(s_pad);
            } else {
                OrbisPadColor color = effect_color(phase);
                g_live = color;
                scePadSetLightBar(s_pad, &color);
            }
        }

        sceKernelUsleep(50000);
    }
    return NULL;
}

static void shutdown_plugin(void) {
    if (!s_run)
        return;
    s_run = false;
    g_menu = false;
    scePthreadJoin(s_light, NULL);
    config_save();
    if (s_pad >= 0)
        scePadResetLightBar(s_pad);
}

s32 attr_public plugin_load(s32 argc, const char *argv[]) {
    (void)argc; (void)argv;
    notify("Lightbar Customizer Loaded - Press L1+R1+DOWN");
    config_load();
    s_run = true;
    if (scePthreadCreate(&s_light, NULL, light_thread, NULL, "lightbar_light") != 0) {
        s_run = false;
        notify("Lightbar Customizer: failed to start controller thread");
        return -1;
    }
    return 0;
}

s32 attr_public plugin_unload(s32 argc, const char *argv[]) {
    (void)argc; (void)argv;
    shutdown_plugin();
    return 0;
}

s32 attr_public module_start(s64 argc, const void *args) { (void)argc; (void)args; return 0; }

s32 attr_public module_stop(s64 argc, const void *args) {
    (void)argc; (void)args;
    shutdown_plugin();
    return 0;
}
