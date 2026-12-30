#include "src/device/colortemp.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/core/prefs.h"

#define COLORTEMP_GAIN_SCALE 1000
#define COLORTEMP_R_SLOPE 3
#define COLORTEMP_B_SLOPE 4
#define COLORTEMP_CH_SLOPE 4

static int g_level = COLORTEMP_NEUTRAL;
static bool g_rgb_enabled;
static int g_channels[3] = {COLORTEMP_CHANNEL_NEUTRAL, COLORTEMP_CHANNEL_NEUTRAL, COLORTEMP_CHANNEL_NEUTRAL};

uint16_t colortemp_lut_r[32];
uint16_t colortemp_lut_g[64];
uint16_t colortemp_lut_b[32];

static int clamp_int(int value, int min, int max) {
	if (value < min) return min;
	if (value > max) return max;
	return value;
}
static int clamp_level(int level) { return clamp_int(level, COLORTEMP_MIN, COLORTEMP_MAX); }
static int clamp_channel(int value) { return clamp_int(value, COLORTEMP_CHANNEL_MIN, COLORTEMP_CHANNEL_MAX); }

static int scale_channel(int value, int max, int gain) {
	int out = (value * gain + COLORTEMP_GAIN_SCALE / 2) / COLORTEMP_GAIN_SCALE;
	if (out < 0) out = 0;
	if (out > max) out = max;
	return out;
}

static int channel_gain(int channel) {
	return COLORTEMP_GAIN_SCALE + (channel - COLORTEMP_CHANNEL_NEUTRAL) * COLORTEMP_CH_SLOPE;
}
static int combine_gains(int base, int channel) {
	return (base * channel + COLORTEMP_GAIN_SCALE / 2) / COLORTEMP_GAIN_SCALE;
}
static bool rgb_is_neutral(void) {
	return !g_rgb_enabled || (g_channels[0] == COLORTEMP_CHANNEL_NEUTRAL &&
				  g_channels[1] == COLORTEMP_CHANNEL_NEUTRAL &&
				  g_channels[2] == COLORTEMP_CHANNEL_NEUTRAL);
}

static void rebuild_luts(void) {
	int delta = g_level - COLORTEMP_NEUTRAL;
	int gain_r = COLORTEMP_GAIN_SCALE - (delta * COLORTEMP_R_SLOPE) / 10;
	int gain_b = COLORTEMP_GAIN_SCALE + (delta * COLORTEMP_B_SLOPE) / 10;
	int gain_g = COLORTEMP_GAIN_SCALE;
	if (g_rgb_enabled) {
		gain_r = combine_gains(gain_r, channel_gain(g_channels[COLORTEMP_CHANNEL_R]));
		gain_g = combine_gains(gain_g, channel_gain(g_channels[COLORTEMP_CHANNEL_G]));
		gain_b = combine_gains(gain_b, channel_gain(g_channels[COLORTEMP_CHANNEL_B]));
	}
	for (int r = 0; r < 32; r++) colortemp_lut_r[r] = (uint16_t)(scale_channel(r, 31, gain_r) << 11);
	for (int g = 0; g < 64; g++) colortemp_lut_g[g] = (uint16_t)(scale_channel(g, 63, gain_g) << 5);
	for (int b = 0; b < 32; b++) colortemp_lut_b[b] = (uint16_t)scale_channel(b, 31, gain_b);
}

int colortemp_get_level(void) { return g_level; }
bool colortemp_is_neutral(void) { return g_level == COLORTEMP_NEUTRAL && rgb_is_neutral(); }

void colortemp_set_level(int level) {
	g_level = clamp_level(level);
	rebuild_luts();
	char v[16];
	snprintf(v, sizeof v, "%d", g_level);
	prefs_set("display.color_temp", v);
}

bool colortemp_get_rgb_enabled(void) { return g_rgb_enabled; }
void colortemp_set_rgb_enabled(bool enabled) {
	g_rgb_enabled = enabled;
	rebuild_luts();
	prefs_set("display.color_temp_rgb", enabled ? "1" : "0");
}

int colortemp_get_channel(int channel) {
	if (channel < 0 || channel > 2) return COLORTEMP_CHANNEL_NEUTRAL;
	return g_channels[channel];
}

void colortemp_set_channel(int channel, int value) {
	if (channel < 0 || channel > 2) return;
	g_channels[channel] = clamp_channel(value);
	rebuild_luts();
	static const char *const keys[3] = {"display.color_temp_r", "display.color_temp_g", "display.color_temp_b"};
	char v[16];
	snprintf(v, sizeof v, "%d", g_channels[channel]);
	prefs_set(keys[channel], v);
}

void colortemp_init(void) {
	const char *lv = prefs_get("display.color_temp", NULL);
	int level = lv ? atoi(lv) : COLORTEMP_NEUTRAL;
	if (level >= 0 && level <= 100)
		level = COLORTEMP_MIN + (level * (COLORTEMP_MAX - COLORTEMP_MIN) + 50) / 100;
	g_level = clamp_level(level);
	g_rgb_enabled = strcmp(prefs_get("display.color_temp_rgb", "0"), "0") != 0;
	g_channels[COLORTEMP_CHANNEL_R] = clamp_channel(atoi(prefs_get("display.color_temp_r", "50")));
	g_channels[COLORTEMP_CHANNEL_G] = clamp_channel(atoi(prefs_get("display.color_temp_g", "50")));
	g_channels[COLORTEMP_CHANNEL_B] = clamp_channel(atoi(prefs_get("display.color_temp_b", "50")));
	rebuild_luts();
}

void colortemp_map_rect(uint16_t *base, int stride, int x1, int y1, int x2, int y2) {
	if (!base || colortemp_is_neutral()) return;
	if (x1 < 0) x1 = 0;
	if (y1 < 0) y1 = 0;
	if (x2 < x1 || y2 < y1) return;
	for (int y = y1; y <= y2; y++) {
		uint16_t *row = base + (size_t)y * (size_t)stride;
		for (int x = x1; x <= x2; x++) row[x] = colortemp_map_pixel(row[x]);
	}
}

void colortemp_map_span(uint16_t *pixels, int count) {
	if (!pixels || count <= 0 || colortemp_is_neutral()) return;
	for (int i = 0; i < count; i++) pixels[i] = colortemp_map_pixel(pixels[i]);
}
