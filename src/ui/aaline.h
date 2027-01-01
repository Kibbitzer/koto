/* A smooth line as a mask of one byte a pixel (LVGL's A8). LVGL's own lines run from whole pixel to whole pixel, so a
 * curve of short ones goes in steps; these take points between pixels. A pixel's centre is at whole coordinates. Pure. */
#ifndef R1_UI_AALINE_H
#define R1_UI_AALINE_H

#include <stdint.h>

typedef struct {
	uint8_t *px; /* h rows of w, stride bytes apart */
	int w, h, stride;
} aaline_mask_t;

/* The smooth curve through n points (n >= 2) at even steps from x0 to x1, width wide with round ends: each pixel takes
 * the greater of what it has and how much of it the line covers. */
void aaline_curve(aaline_mask_t *m, const float *y, int n, float x0, float x1, float width);
/* The area between that curve and the level zero at opa (0 to 255), under what the mask has. */
void aaline_fill(aaline_mask_t *m, const float *y, int n, float x0, float x1, float zero, uint8_t opa);

#endif
