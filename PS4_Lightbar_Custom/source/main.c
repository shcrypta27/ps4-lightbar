/* Lightbar Customizer - Crash-Free Edition (No VideoOut hooks) */
#include "app.h"

attr_public const char *g_pluginName = "lightbar_custom";
attr_public const char *g_pluginDesc = "DualShock 4 lightbar customizer";
attr_public const char *g_pluginAuth = "Lightbar Customizer";
attr_public u32 g_pluginVersion = 0x00000101;

volatile bool g_menu, g_inPalette;
volatile int g_row, g_preset, g_palX, g_palY;
volatile OrbisPadColor g_live;

static volatile bool s_run;
static volatile int s_pad = -1;
static OrbisPthread s_light;

HOOK_INIT(scePadRead);
HOOK_INIT(scePadReadState);
HOOK_INIT(scePadSetLightBar);
HOOK_INIT(scePadResetLightBar);

typedef int32_t (*read_fn)(int32_t, OrbisPadData *, int32_t);
typedef int32_t (*state_fn)(int32_t, OrbisPadData *);
typedef int32_t (*light_fn)(int32_t, OrbisPadColor *);
typedef int32_t (*reset_fn)(int32_t);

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

static void neutralize(OrbisPadData *d) {
    d->buttons = 0;
    d->leftStick.x = d->leftStick.y = d->rightStick.x = d->rightStick.y = 128;
    d->analogButtons.l2 = d->analogButtons.r2 = 0;
}

int32_t scePadReadState_hook(int32_t handle, OrbisPadData *data) {
    int32_t ret = HOOK_CONTINUE(scePadReadState, state_fn, handle, data);
    if (ret == 0 && data) { s_pad = handle; if (g_menu) neutralize(data); }
    return ret;
}

int32_t scePadRead_hook(int32_t handle, OrbisPadData *data, int32_t count) {
    int32_t ret = HOOK_CONTINUE(scePadRead, read_fn, handle, data, count);
    if (ret > 0 && data) { s_pad = handle; if (g_menu) for (int i = 0; i < ret; i++) neutralize(&data[i]); }
    return ret;
}

int32_t scePadSetLightBar_hook(int32_t handle, OrbisPadColor *color) {
    if (g_cfg.mode != MODE_OFF) return 0;
    return HOOK_CONTINUE(scePadSetLightBar, light_fn, handle, color);
}

int32_t scePadResetLightBar_hook(int32_t handle) {
    if (g_cfg.mode != MODE_OFF) return 0;
    return HOOK_CONTINUE(scePadResetLightBar, reset_fn, handle);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void apply_palette(void) {
    int r, g, b;
    palette_color(g_palX, g_palY, &r, &g, &b);
    g_cfg.r = r; g_cfg.g = g; g_cfg.b = b;
}

static void use_color(void) {
    if (g_cfg.mode != MODE_STATIC && g_cfg.mode != MODE_BREATHING) g_cfg.mode = MODE_STATIC;
}

static void handle_keys(uint32_t pressed) {
    int dx = !!(pressed & ORBIS_PAD_BUTTON_RIGHT) - !!(pressed & ORBIS_PAD_BUTTON_LEFT);
    int dy = !!(pressed & ORBIS_PAD_BUTTON_DOWN) - !!(pressed & ORBIS_PAD_BUTTON_UP);

    if (g_inPalette) {
        if (pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE)) g_inPalette = false;
        if (dx || dy) {
            g_palX = (g_palX + dx + PAL_COLS) % PAL_COLS;
            g_palY = (g_palY + dy + PAL_ROWS) % PAL_ROWS;
            apply_palette();
            use_color();
        }
        return;
    }
    if (dy) g_row = (g_row + dy + ROW_COUNT) % ROW_COUNT;
    if (g_row == ROW_PALETTE && (pressed & ORBIS_PAD_BUTTON_CROSS)) {
        g_inPalette = true;
        apply_palette();
        use_color();
    }
    if (g_row == ROW_PRESET && (pressed & ORBIS_PAD_BUTTON_CROSS)) dx = 2;
    if (!dx) return;
    switch (g_row) {
    case ROW_MODE:   g_cfg.mode = (g_cfg.mode + dx + MODE_COUNT) % MODE_COUNT;
                     if (g_cfg.mode == MODE_OFF && s_pad >= 0)
                         HOOK_CONTINUE(scePadResetLightBar, reset_fn, s_pad);
                     break;
    case ROW_SPEED:  g_cfg.speed = clampi(g_cfg.speed + dx, 1, 10); break;
    case ROW_BRIGHT: g_cfg.brightness = clampi(g_cfg.brightness + dx * 5, 0, 100); break;
    case ROW_R:      g_cfg.r = clampi(g_cfg.r + dx * 5, 0, 255); use_color(); break;
    case ROW_G:      g_cfg.g = clampi(g_cfg.g + dx * 5, 0, 255); use_color(); break;
    case ROW_B:      g_cfg.b = clampi(g_cfg.b + dx * 5, 0, 255); use_color(); break;
    case ROW_PRESET:
        if (dx != 2) g_preset = (g_preset + dx + PRESET_COUNT) % PRESET_COUNT;
        g_cfg.r = PRESETS[g_preset].r; g_cfg.g = PRESETS[g_preset].g; g_cfg.b = PRESETS[g_preset].b;
        use_color();
        break;
    }
}

static void notify_selection(void) {
    static const char *names[ROW_COUNT] = { "Mode", "Speed", "Brightness", "Palette", "Red", "Green", "Blue", "Preset" };
    char msg[160];
    int vals[ROW_COUNT] = { 0, g_cfg.speed, g_cfg.brightness, 0, g_cfg.r, g_cfg.g, g_cfg.b, 0 };
    if (g_row == ROW_MODE) snprintf(msg, sizeof(msg), "Mode: < %s >", MODE_NAMES[g_cfg.mode]);
    else if (g_row == ROW_PRESET) snprintf(msg, sizeof(msg), "Preset: < %s >", PRESETS[g_preset].name);
    else if (g_row == ROW_PALETTE) snprintf(msg, sizeof(msg), "Palette (%d,%d): RGB %d %d %d", g_palX, g_palY, g_cfg.r, g_cfg.g, g_cfg.b);
    else snprintf(msg, sizeof(msg), "%s: %d", names[g_row], vals[g_row]);
    notify(msg);
}

static void *light_thread(void *arg) {
    (void)arg;
    uint32_t phase = 0, prev = 0, hold = 0;
    int ticks = 0, user = -1;
    const uint32_t combo = ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_DOWN;
    const uint32_t arrows = ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;

    while (s_run) {
        sceKernelUsleep(50000);
        if (++ticks == 80) notify("Lightbar Customizer Loaded - Press L1+R1+DOWN");

        if (s_pad < 0) {
            if (ticks < 40) continue;
            scePadInit();
            if (sceUserServiceGetInitialUser(&user) != 0) continue;
            int h = scePadGetHandle(user, 0, 0);
            if (h < 0) continue;
            s_pad = h;
        }

        OrbisPadData data;
        memset(&data, 0, sizeof(data));
        if (HOOK_CONTINUE(scePadReadState, state_fn, s_pad, &data) == 0) {
            uint32_t now = data.buttons, pressed = now & ~prev;
            hold = (now & arrows) && (now & arrows) == (prev & arrows) ? hold + 1 : 0;
            if (hold > 6) pressed |= now & arrows;

            if ((now & combo) == combo && (prev & combo) != combo) {
                g_menu = !g_menu;
                g_inPalette = false;
                if (!g_menu) {
                    config_save();
                    notify("Lightbar Settings Saved!");
                } else {
                    notify("Lightbar Edit Mode ON (Up/Down: Row, Left/Right: Change)");
                    notify_selection();
                }
            } else if (g_menu && pressed) {
                handle_keys(pressed);
                notify_selection();
            }
            prev = now;
        }

        phase += g_cfg.speed;
        OrbisPadColor c = effect_color(phase);
        g_live = c;
        if (g_cfg.mode != MODE_OFF && s_pad >= 0) HOOK_CONTINUE(scePadSetLightBar, light_fn, s_pad, &c);
    }
    return NULL;
}

static void shutdown_plugin(void) {
    if (!s_run) return;
    s_run = false;
    g_menu = false;
    scePthreadJoin(s_light, NULL);
    config_save();
    if (s_pad >= 0) HOOK_CONTINUE(scePadResetLightBar, reset_fn, s_pad);
    UNHOOK(scePadRead);
    UNHOOK(scePadReadState);
    UNHOOK(scePadSetLightBar);
    UNHOOK(scePadResetLightBar);
}

s32 attr_public plugin_load(s32 argc, const char *argv[]) {
    config_load();
    HOOK32(scePadRead);
    HOOK32(scePadReadState);
    HOOK32(scePadSetLightBar);
    HOOK32(scePadResetLightBar);
    s_run = true;
    scePthreadCreate(&s_light, NULL, light_thread, NULL, "lightbar_light");
    return 0;
}

s32 attr_public plugin_unload(s32 argc, const char *argv[]) {
    shutdown_plugin();
    return 0;
}

s32 attr_public module_start(s64 argc, const void *args) { return 0; }

s32 attr_public module_stop(s64 argc, const void *args) {
    shutdown_plugin();
    return 0;
}
