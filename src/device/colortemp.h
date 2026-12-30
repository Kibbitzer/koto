#ifndef R1_DEVICE_COLORTEMP_H
#define R1_DEVICE_COLORTEMP_H

#include <stdbool.h>
#include <stdint.h>

/* Software white balance (Sonix-inspired). RGB565 LUT on display path.
 * Level tenths: 330 warm .. 500 neutral .. 670 cool. 0..100 legacy migrated.
 * Neutral = exact no-op. */
#define COLORTEMP_MIN 330
#define COLORTEMP_MAX 670
#define COLORTEMP_NEUTRAL 500
#define COLORTEMP_CHANNEL_MIN 0
#define COLORTEMP_CHANNEL_MAX 100
#define COLORTEMP_CHANNEL_NEUTRAL 50
#define COLORTEMP_CHANNEL_R 0
#define COLORTEMP_CHANNEL_G 1
#define COLORTEMP_CHANNEL_B 2

extern uint16_t colortemp_lut_r[32];
extern uint16_t colortemp_lut_g[64];
extern uint16_t colortemp_lut_b[32];

static inline uint16_t colortemp_map_pixel(uint16_t px) {
	return (uint16_t)(colortemp_lut_r[px >> 11] | colortemp_lut_g[(px >> 5) & 0x3F] | colortemp_lut_b[px & 0x1F]);
}

int colortemp_get_level(void);
bool colortemp_is_neutral(void);
void colortemp_set_level(int level);
bool colortemp_get_rgb_enabled(void);
void colortemp_set_rgb_enabled(bool enabled);
int colortemp_get_channel(int channel);
void colortemp_set_channel(int channel, int value);
void colortemp_init(void);
void colortemp_map_rect(uint16_t *base, int stride, int x1, int y1, int x2, int y2);
void colortemp_map_span(uint16_t *pixels, int count);

#endif
