/*
 * Software overlay drawn straight into the game's video-out buffers.
 * Supports 32-bit linear buffers and, on base-mode consoles, 32-bit
 * "display 2D thin" tiled buffers.
 *
 * The tiled address math is derived from the shadPS4 project
 * (src/video_core/host_shaders/tiling.comp, GPL-2.0-or-later).
 */
#include "app.h"
#include "font.h"

#define MAX_BUFFERS 16
#define PANEL_X 640
#define PANEL_Y 190
#define PANEL_W 640
#define PANEL_H 700

static void *s_buf[MAX_BUFFERS];
static OrbisVideoOutBufferAttribute s_attr;
static int s_handle = -1;
static uint32_t *s_fb;

void overlay_register(int handle, int start, void *const *addr, int num, const OrbisVideoOutBufferAttribute *attr) {
    s_attr = *attr;
    for (int i = 0; i < num && start + i < MAX_BUFFERS; i++)
        if (start + i >= 0) s_buf[start + i] = addr[i];
    s_handle = handle;
}

static bool format_ok(uint32_t f) {
    return f == 0x80000000u || f == 0x80002200u || f == 0x88000000u || f == 0x88060000u;
}

bool overlay_available(void) {
    if (s_handle < 0 || !format_ok((uint32_t)s_attr.format)) return false;
    return s_attr.tmode == 1 /* linear */ || (s_attr.tmode == 0 && !sceKernelIsNeoMode());
}

/* Convert 0xRRGGBB to the buffer's pixel format. */
static uint32_t pack(uint32_t c) {
    uint32_t r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    switch ((uint32_t)s_attr.format) {
    case 0x80002200u: return 0xFF000000u | (b << 16) | (g << 8) | r;
    case 0x88000000u: return 0xC0000000u | (r << 22) | (g << 12) | (b << 2);
    case 0x88060000u: return 0xC0000000u | (b << 22) | (g << 12) | (r << 2);
    default:          return 0xFF000000u | c;
    }
}

static inline void put(uint32_t x, uint32_t y, uint32_t px) {
    if (x >= s_attr.width || y >= s_attr.height) return;
    if (s_attr.tmode == 1) { s_fb[(size_t)y * s_attr.pixelPitch + x] = px; return; }
    /* 8x8 micro tile, 8 pipes, 16 banks, macro tile 128x64 pixels */
    uint32_t elem = ((x & 1) | (x & 2) | ((y & 1) << 2) | ((x & 4) << 1) | ((y & 2) << 3) | ((y & 4) << 3)) * 4;
    uint32_t tx = x >> 3, ty = y >> 3;
    uint32_t pipe = ((tx ^ ty ^ (tx >> 1)) & 1) | ((((tx >> 1) ^ (ty >> 1)) & 1) << 1) | ((((tx >> 2) ^ (ty >> 2)) & 1) << 2);
    uint32_t bx = x >> 6, by = y >> 3;
    uint32_t bank = ((bx ^ (by >> 3)) & 1) | ((((bx >> 1) ^ (by >> 2) ^ (by >> 3)) & 1) << 1) |
                    ((((bx >> 2) ^ (by >> 1)) & 1) << 2) | ((((bx >> 3) ^ by) & 1) << 3);
    size_t macro = (size_t)(y / 64) * ((s_attr.pixelPitch + 127) / 128) + x / 128;
    size_t off = elem | (pipe << 8) | (bank << 11) | (macro << 15);
    *(uint32_t *)((uint8_t *)s_fb + off) = px;
}

/* All drawing coordinates are in a virtual 1920x1080 space. */
static void rect(int x, int y, int w, int h, uint32_t rgb) {
    uint32_t px = pack(rgb);
    int x1 = (x + w) * (int)s_attr.width / 1920, y1 = (y + h) * (int)s_attr.height / 1080;
    for (int j = y * (int)s_attr.height / 1080; j < y1; j++)
        for (int i = x * (int)s_attr.width / 1920; i < x1; i++) put(i, j, px);
}

/* ~88% opaque #121212: skip one pixel in eight so the game shows through.
 * Avoids slow CPU reads from video memory. */
static void backdrop(void) {
    uint32_t px = pack(0x121212);
    int x1 = (PANEL_X + PANEL_W) * (int)s_attr.width / 1920, y1 = (PANEL_Y + PANEL_H) * (int)s_attr.height / 1080;
    for (int j = PANEL_Y * (int)s_attr.height / 1080; j < y1; j++)
        for (int i = PANEL_X * (int)s_attr.width / 1920; i < x1; i++)
            if (((i + j * 2) & 7) != 0) put(i, j, px);
}

static void text(int x, int y, const char *s, uint32_t rgb) {
    for (; *s; s++, x += 12) {
        if (*s < 32 || *s > 126) continue;
        const unsigned short *gl = FONT[*s - 32];
        for (int r = 0; r < 20; r++)
            for (int c = 0; c < 10; c++)
                if (gl[r] & (1 << c)) rect(x + c * 6 / 5, y + r * 6 / 5, 2, 2, rgb);
    }
}

static uint32_t rgb(int r, int g, int b) { return (uint32_t)((r << 16) | (g << 8) | b); }

static void frame(int x, int y, int w, int h, int t, uint32_t c) {
    rect(x, y, w, t, c); rect(x, y + h - t, w, t, c);
    rect(x, y, t, h, c); rect(x + w - t, y, t, h, c);
}

static void slider(int y, int row, const char *label, int v, int max, uint32_t color) {
    char num[8];
    snprintf(num, sizeof(num), "%d", v);
    text(670, y, label, g_row == row ? 0xFFFFFF : 0x909090);
    rect(890, y + 7, 300, 10, 0x404040);
    rect(890, y + 7, 300 * v / max, 10, color);
    rect(886 + 300 * v / max, y + 1, 8, 22, 0xFFFFFF);
    text(1210, y, num, 0xFFFFFF);
}

static void draw_menu(void) {
    char line[48];
    uint32_t neon = rgb(g_live.r, g_live.g, g_live.b);
    backdrop();
    frame(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 4, neon);
    text(670, 215, "LIGHTBAR CUSTOMIZER", 0xFFFFFF);
    rect(1150, 208, 100, 40, neon);          /* live preview */
    frame(1150, 208, 100, 40, 2, 0xFFFFFF);

    snprintf(line, sizeof(line), "Mode: < %s >", MODE_NAMES[g_cfg.mode]);
    text(670, 270, line, g_row == ROW_MODE ? 0xFFFFFF : 0x909090);
    slider(310, ROW_SPEED, "Effect Speed", g_cfg.speed, 10, 0xC0C0C0);
    slider(350, ROW_BRIGHT, "Brightness %", g_cfg.brightness, 100, 0xC0C0C0);

    text(670, 395, g_inPalette ? "Color Palette  (X/O: done)" : "Color Palette  (X: pick)",
         g_row == ROW_PALETTE ? 0xFFFFFF : 0x909090);
    for (int y = 0; y < PAL_ROWS; y++)
        for (int x = 0; x < PAL_COLS; x++) {
            int r, g, b;
            palette_color(x, y, &r, &g, &b);
            rect(672 + x * 36, 428 + y * 26, 34, 24, rgb(r, g, b));
        }
    if (g_row == ROW_PALETTE) frame(669 + g_palX * 36, 425 + g_palY * 26, 40, 30, 3, 0xFFFFFF);

    slider(650, ROW_R, "Red", g_cfg.r, 255, 0xFF3030);
    slider(690, ROW_G, "Green", g_cfg.g, 255, 0x30FF30);
    slider(730, ROW_B, "Blue", g_cfg.b, 255, 0x3060FF);

    snprintf(line, sizeof(line), "Preset: < %s >", PRESETS[g_preset].name);
    text(670, 775, line, g_row == ROW_PRESET ? 0xFFFFFF : 0x909090);
    for (int i = 0; i < PRESET_COUNT; i++) {
        rect(672 + i * 64, 808, 52, 28, rgb(PRESETS[i].r, PRESETS[i].g, PRESETS[i].b));
        if (i == g_preset) frame(669 + i * 64, 805, 58, 34, 3, 0xFFFFFF);
    }
    text(670, 850, "D-Pad: move/adjust   L1+R1+Down: close", 0x909090);
}

void overlay_draw(void) {
    static int last = -1;
    OrbisVideoOutFlipStatus st;
    if (!overlay_available() || sceVideoOutGetFlipStatus(s_handle, &st) != 0) return;
    int cur = st.currentBuffer;
    if (cur < 0 || cur >= MAX_BUFFERS || cur == last || !s_buf[cur]) return;
    last = cur;

    /* Never write to a buffer the CPU has no write access to. */
    void *start, *end;
    int32_t prot = 0;
    if (sceKernelQueryMemoryProtection(s_buf[cur], &start, &end, &prot) != 0) return;
    if (!(prot & 0x02) &&
        sceKernelMprotect(start, (size_t)((uint8_t *)end - (uint8_t *)start), prot | 0x03) != 0) return;

    s_fb = (uint32_t *)s_buf[cur];
    draw_menu();
}
