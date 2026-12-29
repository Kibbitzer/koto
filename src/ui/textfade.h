/* A text's fade from one colour to another down its rows (lv_draw_text_ramp_t, lvgl-patches/0014). */
#ifndef R1_UI_TEXTFADE_H
#define R1_UI_TEXTFADE_H

#include <stdint.h>

/* h rows of 2 RGB565 pixels, a row's even and odd columns: from top to foot (0xRRGGBB), under the night tint. Mixed in
 * OKLab, so the way between two colours that read is as bright as they are; and half round the hues between them, as
 * straight from a blue to an orange is through grey, and all the way round is a rainbow. Dithered, two
 * columns by two rows: the panel's levels are far enough apart to show as stripes down a big digit. */
void textfade_build(uint32_t top, uint32_t foot, int32_t h, uint16_t *px);

#endif
