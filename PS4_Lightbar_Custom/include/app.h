#pragma once
#include <Common.h>
#include <stdbool.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>

#define attr_public __attribute__((visibility("default")))
typedef int32_t s32;
typedef int64_t s64;
typedef uint32_t u32;

enum { MODE_STATIC, MODE_RAINBOW, MODE_STROBE, MODE_BREATHING, MODE_POLICE, MODE_FADE, MODE_OFF, MODE_COUNT };
enum { ROW_MODE, ROW_SPEED, ROW_BRIGHT, ROW_PALETTE, ROW_R, ROW_G, ROW_B, ROW_PRESET, ROW_COUNT };

#define PRESET_COUNT 9
#define PAL_COLS 16
#define PAL_ROWS 8

typedef struct { int mode, speed, brightness, r, g, b; } Config;
typedef struct { const char *name; uint8_t r, g, b; } Preset;

extern Config g_cfg;
extern const Preset PRESETS[PRESET_COUNT];
extern const char *MODE_NAMES[MODE_COUNT];
extern volatile bool g_menu;
extern volatile int g_row, g_preset, g_palX, g_palY;
extern volatile bool g_inPalette;
extern volatile OrbisPadColor g_live;   /* colour currently on the lightbar */

void config_load(void);
void config_save(void);
void palette_color(int x, int y, int *r, int *g, int *b);
OrbisPadColor effect_color(uint32_t phase);

void overlay_register(int handle, int start, void *const *addr, int num, const OrbisVideoOutBufferAttribute *attr);
void overlay_draw(void);      /* draws the menu on the buffer being displayed */
bool overlay_available(void);
