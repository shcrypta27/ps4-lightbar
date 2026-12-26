/* Shared by app and plugin: keep both copies identical. */
#ifndef LB_EFFECTS_H
#define LB_EFFECTS_H
#include <stdint.h>

enum {
    MODE_STATIC = 0,
    MODE_CYBER,
    MODE_SMOOTH,
    MODE_WAVE,
    MODE_PRISM,
    MODE_STROBE,
    MODE_BREATHING,
    MODE_HEARTBEAT,
    MODE_POLICE,
    MODE_CYBERPUNK,
    MODE_MATRIX,
    MODE_FIRE,
    MODE_OCEAN,
    MODE_AURORA,
    MODE_PLASMA,
    MODE_TOXIC,
    MODE_FADE,
    MODE_OFF,
    MODE_MAX
};

/* Smooth 0..255 wave with a period of 1000 units */
static inline int lb_wave(uint32_t t) {
    int x = (int)(t % 1000u);
    x = x < 500 ? x : 1000 - x;
    return (int)((int64_t)x * x * (1500 - 2 * x) / (500 * 500 * 500 / 255));
}

static inline uint32_t lb_rgb(int r, int g, int b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint32_t lb_mix(uint32_t a, uint32_t b, int t) {
    int r = (int)((a >> 16) & 255u), g = (int)((a >> 8) & 255u), bl = (int)(a & 255u);
    r += ((int)((b >> 16) & 255u) - r) * t / 255;
    g += ((int)((b >> 8) & 255u) - g) * t / 255;
    bl += ((int)(b & 255u) - bl) * t / 255;
    return lb_rgb(r, g, bl);
}

static inline uint32_t lb_hue(uint32_t h) {
    int i = (int)((h / 256u) % 6u), f = (int)(h % 256u), q = 255 - f;
    const uint32_t t[6] = {
        lb_rgb(255, f, 0), lb_rgb(q, 255, 0), lb_rgb(0, 255, f),
        lb_rgb(0, q, 255), lb_rgb(f, 0, 255), lb_rgb(255, 0, q)
    };
    return t[i];
}

/* Returns 0xRRGGBB for a time in milliseconds; speed 1..10, brightness 5..100 */
static inline uint32_t lb_color(int mode, int r, int g, int b, int speed,
                                int brightness, uint64_t ms) {
    static const uint32_t fade[9] = {
        0x00E676, 0x00F0FF, 0x8A2BE2, 0xFF1493, 0xDC143C,
        0xFF5E13, 0xFFBE00, 0x1F51FF, 0xFFFFFF
    };
    uint32_t t = (uint32_t)(ms * (uint64_t)speed / 5u);
    uint32_t base = lb_rgb(r, g, b), c = base;
    int level = 255;

    switch (mode) {
    case MODE_CYBER: {
        const uint32_t n[4] = { 0x00F0FF, 0xFF00AA, 0x00FF66, 0x7B2CBF };
        uint32_t idx = (t / 600u) % 4u;
        c = lb_mix(n[idx], n[(idx + 1u) % 4u], (int)(t % 600u) * 255 / 600);
        break;
    }
    case MODE_SMOOTH:
        c = lb_hue(t / 4u);
        break;
    case MODE_WAVE:
        c = lb_hue(t / 4u);
        level = 60 + lb_wave(t / 2u) * 195 / 255;
        break;
    case MODE_PRISM:
        c = lb_hue(((t / 550u) % 6u) * 256u);
        break;
    case MODE_STROBE:
        c = lb_hue(((t / 180u) % 6u) * 256u);
        level = (t % 180u) < 95u ? 255 : 15;
        break;
    case MODE_BREATHING:
        level = 15 + lb_wave(t / 3u) * 240 / 255;
        break;
    case MODE_HEARTBEAT: {
        uint32_t p = t % 1400u;
        level = p < 160u ? 20 + lb_wave(p * 1000u / 160u) * 235 / 255
              : (p >= 260u && p < 420u) ? 20 + lb_wave((p - 260u) * 1000u / 160u) * 235 / 255 : 20;
        break;
    }
    case MODE_POLICE: {
        uint32_t p = (t / 95u) % 12u;
        c = p < 6u ? 0xFF0018 : 0x0044FF;
        level = (p % 6u == 0u || p % 6u == 2u) ? 255 : 10;
        break;
    }
    case MODE_CYBERPUNK:
        c = lb_mix(0xFF1493, 0x00F0FF, lb_wave(t / 2u));
        level = 140 + lb_wave(t) * 115 / 255;
        break;
    case MODE_MATRIX: {
        uint32_t n = (t / 110u) * 2654435761u;
        c = (n >> 29) == 0u ? 0x55FF77 : 0x009938;
        level = 90 + (int)(n >> 24) * 165 / 255;
        break;
    }
    case MODE_FIRE:
        c = lb_mix(lb_mix(0xA00000, 0xFF5000, lb_wave(t / 2u)), 0xFFB800, lb_wave(t * 17u / 10u) / 2);
        level = 170 + lb_wave(t * 3u) / 3;
        break;
    case MODE_OCEAN:
        c = lb_mix(lb_mix(0x0D2B9E, 0x00A896, lb_wave(t / 4u)), 0x00F0FF, lb_wave(t / 7u) / 2);
        break;
    case MODE_AURORA:
        c = lb_mix(lb_mix(0x00E676, 0x00B0FF, lb_wave(t / 5u)), 0x9C27B0, lb_wave(t / 9u) / 2);
        level = 140 + lb_wave(t / 4u) * 115 / 255;
        break;
    case MODE_PLASMA:
        c = lb_mix(0x6A00F4, 0xFF007F, lb_wave(t * 3u / 4u));
        level = 150 + lb_wave(t * 3u / 2u) * 105 / 255;
        break;
    case MODE_TOXIC:
        c = lb_mix(0x1B5E20, 0x76FF03, lb_wave(t / 2u));
        level = 110 + lb_wave(t * 4u / 5u) * 145 / 255;
        break;
    case MODE_FADE: {
        uint32_t idx = (t / 1400u) % 9u;
        c = lb_mix(fade[idx], fade[(idx + 1u) % 9u], (int)(t % 1400u) * 255 / 1400);
        break;
    }
    case MODE_OFF:
        return 0;
    default:
        break;
    }

    int s = level * brightness;
    return lb_rgb((int)((c >> 16) & 255u) * s / 25500,
                  (int)((c >> 8) & 255u) * s / 25500,
                  (int)(c & 255u) * s / 25500);
}
#endif
