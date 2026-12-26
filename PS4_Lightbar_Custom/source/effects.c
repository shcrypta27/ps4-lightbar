/* Settings storage and colour effects. */
#include "app.h"

#define CONFIG_PATH "/data/GoldHEN/lightbar_config.ini"

Config g_cfg = { MODE_STATIC, 5, 100, 0, 80, 255 };

const char *MODE_NAMES[MODE_COUNT] = { "Static Color", "Smooth Rainbow Cycle", "Fast Rainbow Strobe",
    "Breathing Pulse", "Police Flash", "Color Fade", "System Default (Off)" };

const Preset PRESETS[PRESET_COUNT] = {
    {"Crimson Red",220,20,60}, {"Neon Blue",31,81,255}, {"Emerald Green",0,201,87},
    {"Cyber Purple",157,0,255}, {"Sunset Orange",255,94,19}, {"Hot Pink",255,20,147},
    {"Electric Cyan",0,255,255}, {"Gold",255,190,0}, {"Pure White",255,255,255} };

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void config_load(void) {
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (!strcmp(line, "mode")) g_cfg.mode = clampi(v, 0, MODE_COUNT - 1);
        else if (!strcmp(line, "speed")) g_cfg.speed = clampi(v, 1, 10);
        else if (!strcmp(line, "brightness")) g_cfg.brightness = clampi(v, 0, 100);
        else if (!strcmp(line, "red")) g_cfg.r = clampi(v, 0, 255);
        else if (!strcmp(line, "green")) g_cfg.g = clampi(v, 0, 255);
        else if (!strcmp(line, "blue")) g_cfg.b = clampi(v, 0, 255);
    }
    fclose(f);
}

void config_save(void) {
    FILE *f = fopen(CONFIG_PATH, "w");
    if (!f) return;
    fprintf(f, "[lightbar]\nmode=%d\nspeed=%d\nbrightness=%d\nred=%d\ngreen=%d\nblue=%d\n",
            g_cfg.mode, g_cfg.speed, g_cfg.brightness, g_cfg.r, g_cfg.g, g_cfg.b);
    fclose(f);
}

/* h: 0..1535, s and v: 0..255 */
static void hsv(int h, int s, int v, int *r, int *g, int *b) {
    int i = (h / 256) % 6, f = h % 256;
    int p = v * (255 - s) / 255, q = v * (255 - s * f / 255) / 255, t = v * (255 - s * (255 - f) / 255) / 255;
    int tab[6][3] = { {v,t,p}, {q,v,p}, {p,v,t}, {p,q,v}, {t,p,v}, {v,p,q} };
    *r = tab[i][0]; *g = tab[i][1]; *b = tab[i][2];
}

/* 16 hues; top half goes pale -> pure, bottom half pure -> dark. */
void palette_color(int x, int y, int *r, int *g, int *b) {
    int s = y < 4 ? 64 * (y + 1) - 1 : 255;
    int v = y < 4 ? 255 : 255 - (y - 3) * 48;
    hsv(x * 1536 / PAL_COLS, s, v, r, g, b);
}

/* phase advances by the speed setting every 50 ms */
OrbisPadColor effect_color(uint32_t phase) {
    int r = g_cfg.r, g = g_cfg.g, b = g_cfg.b, level = g_cfg.brightness;
    switch (g_cfg.mode) {
    case MODE_RAINBOW: hsv((phase * 4) % 1536, 255, 255, &r, &g, &b); break;
    case MODE_STROBE:  hsv((phase * 40) % 1536, 255, 255, &r, &g, &b); break;
    case MODE_BREATHING: {
        int t = (phase * 2) % 200;
        t = t < 100 ? t : 200 - t;
        level = level * t * t / 10000;
        break; }
    case MODE_POLICE:
        r = (phase / 20) & 1 ? 0 : 255; g = 0; b = 255 - r; break;
    case MODE_FADE: {
        int i = (phase / 100) % PRESET_COUNT, j = (i + 1) % PRESET_COUNT, t = phase % 100;
        r = PRESETS[i].r + (PRESETS[j].r - PRESETS[i].r) * t / 100;
        g = PRESETS[i].g + (PRESETS[j].g - PRESETS[i].g) * t / 100;
        b = PRESETS[i].b + (PRESETS[j].b - PRESETS[i].b) * t / 100;
        break; }
    }
    OrbisPadColor c = { (uint8_t)(r * level / 100), (uint8_t)(g * level / 100), (uint8_t)(b * level / 100), 255 };
    return c;
}
