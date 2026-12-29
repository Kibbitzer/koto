/* A colour wheel: a ring of hues, 0 at the top and clockwise, a knob on it to drag, and in the middle a disc of the
 * knob's hue with its name. The Accent page's, and the lock screen's clock colour (lockcustom). */
#ifndef R1_UI_HUEWHEEL_H
#define R1_UI_HUEWHEEL_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

typedef struct {
	int32_t ring_d, ring_w; /* the ring's outer diameter and its thickness */
	int32_t swatch_d;       /* the disc's diameter */
	/* A hue's colour, 0xRRGGBB, and the name's on it, before the night tint. */
	void (*colours)(int hue, uint32_t *fill, uint32_t *on);
	/* The finger has the knob at hue; done: it let go of it there. */
	void (*moved)(int hue, bool done);
} huewheel_ops_t;

typedef struct {
	const huewheel_ops_t *ops;
	lv_obj_t *box, *ring, *knob, *swatch, *name;
	uint8_t *px; /* the ring's RGB565 plane then its A8 plane, from the first bake until the box is deleted */
	lv_image_dsc_t dsc;
	int baked_set, baked_warmth;
	bool dragging;
	int hue; /* the knob's */
} huewheel_t;

/* A box w x h in parent with the wheel in its middle: it takes the ring's drags. ops must stay. The ring shows from the
 * first huewheel_bake. */
void huewheel_create(huewheel_t *wh, lv_obj_t *parent, int32_t w, int32_t h, const huewheel_ops_t *ops);
/* Makes the ring's pixels in ops->colours, unless they are made for this set and the night tint now. set: which colours
 * those are at the moment (an appearance), 0 or more. */
void huewheel_bake(huewheel_t *wh, int set);
/* The knob and the disc at hue, or painted again; while a finger has the knob it stays under it. */
void huewheel_set(huewheel_t *wh, int hue);
/* A press at screen point x y takes the knob (nav's owns_touch). */
bool huewheel_owns(const huewheel_t *wh, int32_t x, int32_t y);

#endif
