#include "src/ui/huewheel.h"

#include <math.h>
#include <stdlib.h>

#include "src/core/lang.h"
#include "src/ui/nighttint.h"
#include "src/ui/palette.h"
#include "src/ui/style.h"
#include "src/ui/theme.h"
#include "src/ui/touch.h"

#define GRAB 24       /* a press this far either side of the ring still takes it */
#define KNOB_OVER 8   /* the knob: a disc of the hue in a white ring, this much wider than the ring */
#define KNOB_BORDER 4

/* Each pixel the colour of the hue at its angle, its alpha how much of it the ring covers (smooth edges on any
 * background). */
void huewheel_bake(huewheel_t *wh, int set) {
	int warmth = nighttint_warmth();
	if (wh->px && wh->baked_set == set && wh->baked_warmth == warmth) return;
	const int32_t D = wh->ops->ring_d;
	if (!wh->px) wh->px = malloc((size_t)D * (size_t)D * 3);
	if (!wh->px) return;
	uint16_t table[ACCENT_HUES];
	for (int h = 0; h < ACCENT_HUES; h++) {
		uint32_t fill, on;
		wh->ops->colours(h, &fill, &on);
		table[h] = nighttint_px(fill);
	}
	uint16_t *rgb = (uint16_t *)wh->px;
	uint8_t *alpha = wh->px + (size_t)D * (size_t)D * 2;
	const double r = D / 2.0, r_in = r - wh->ops->ring_w;
	for (int32_t y = 0; y < D; y++)
		for (int32_t x = 0; x < D; x++) {
			double dx = x + 0.5 - r, dy = y + 0.5 - r, d = sqrt(dx * dx + dy * dy);
			double out = r - d + 0.5, in = d - r_in + 0.5;
			double a = out < in ? out : in;
			size_t i = (size_t)y * (size_t)D + (size_t)x;
			if (a <= 0) {
				rgb[i] = 0;
				alpha[i] = 0;
				continue;
			}
			int h = (int)lround(atan2(dx, -dy) * 180.0 / M_PI);
			rgb[i] = table[(h + ACCENT_HUES) % ACCENT_HUES];
			alpha[i] = a >= 1 ? 255 : (uint8_t)(a * 255);
		}
	wh->dsc = (lv_image_dsc_t){
		.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = (uint32_t)D, .h = (uint32_t)D, .stride = (uint32_t)D * 2},
		.data_size = (uint32_t)D * (uint32_t)D * 3,
		.data = wh->px,
	};
	lv_image_cache_drop(&wh->dsc); /* the pixels changed under the same source */
	lv_image_set_src(wh->ring, &wh->dsc);
	lv_obj_invalidate(wh->ring);
	wh->baked_set = set;
	wh->baked_warmth = warmth;
}

/* The knob at the hue on the ring's middle, and it and the disc in its colours. Local colours: they are the hue being
 * dragged, not a palette role. */
static void show_hue(huewheel_t *wh) {
	const huewheel_ops_t *o = wh->ops;
	double a = wh->hue * M_PI / 180.0, mid = (o->ring_d - o->ring_w) / 2.0;
	int32_t knob = o->ring_w + KNOB_OVER, cx = lv_obj_get_style_width(wh->box, 0) / 2, cy = lv_obj_get_style_height(wh->box, 0) / 2;
	lv_obj_set_pos(wh->knob, cx + (int32_t)lround(mid * sin(a)) - knob / 2, cy - (int32_t)lround(mid * cos(a)) - knob / 2);
	uint32_t fill, on;
	o->colours(wh->hue, &fill, &on);
	lv_obj_set_style_bg_color(wh->knob, nighttint_color(fill), 0);
	lv_obj_set_style_bg_color(wh->swatch, nighttint_color(fill), 0);
	lv_obj_set_style_text_color(wh->name, nighttint_color(on), 0);
	lv_label_set_text(wh->name, tr(palette_accent_label((accent_t)wh->hue)));
}

void huewheel_set(huewheel_t *wh, int hue) {
	if (!wh->dragging) wh->hue = hue;
	show_hue(wh);
}

/* The hue at screen point x y and its distance from the ring's centre. */
static int hue_at(const huewheel_t *wh, int32_t x, int32_t y, double *dist) {
	lv_area_t c;
	lv_obj_get_coords(wh->ring, &c);
	double dx = x - (c.x1 + wh->ops->ring_d / 2), dy = y - (c.y1 + wh->ops->ring_d / 2);
	*dist = sqrt(dx * dx + dy * dy);
	int h = (int)lround(atan2(dx, -dy) * 180.0 / M_PI);
	return (h + ACCENT_HUES) % ACCENT_HUES;
}

static double inner_r(const huewheel_t *wh) {
	return wh->ops->ring_d / 2.0 - wh->ops->ring_w;
}

static bool on_ring(const huewheel_t *wh, double d) {
	return d >= inner_r(wh) - GRAB && d <= wh->ops->ring_d / 2.0 + GRAB;
}

bool huewheel_owns(const huewheel_t *wh, int32_t x, int32_t y) {
	double d;
	hue_at(wh, x, y, &d);
	return on_ring(wh, d);
}

/* A press on the ring (or near it) takes the knob there and holds the page still while it drags. A press elsewhere in
 * the box scrolls the page. */
static void on_box(lv_event_t *e) {
	huewheel_t *wh = lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_DELETE) {
		lv_image_cache_drop(&wh->dsc);
		free(wh->px); /* the ring goes with the box */
		*wh = (huewheel_t){0};
		return;
	}
	if (code == LV_EVENT_PRESSED || (code == LV_EVENT_PRESSING && wh->dragging)) {
		lv_point_t pt;
		double d;
		lv_indev_get_point(lv_indev_active(), &pt);
		int h = hue_at(wh, pt.x, pt.y, &d);
		if (code == LV_EVENT_PRESSED) {
			wh->dragging = on_ring(wh, d);
			lv_obj_set_flag(wh->box, LV_OBJ_FLAG_SCROLL_CHAIN, !wh->dragging);
			if (!wh->dragging) return;
		} else if (d < inner_r(wh) / 3 || h == wh->hue) { /* near the centre the angle jumps about */
			return;
		}
		wh->hue = h;
		show_hue(wh);
		wh->ops->moved(h, false);
	} else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET) && wh->dragging) {
		wh->dragging = false;
		wh->ops->moved(wh->hue, true);
	}
}

static lv_obj_t *disc(lv_obj_t *parent, int32_t d) {
	lv_obj_t *o = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_size(o, d, d);
	lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
	return o;
}

void huewheel_create(huewheel_t *wh, lv_obj_t *parent, int32_t w, int32_t h, const huewheel_ops_t *ops) {
	*wh = (huewheel_t){.ops = ops};
	wh->box = lv_obj_create(parent);
	lv_obj_remove_style_all(wh->box);
	lv_obj_set_size(wh->box, w, h);
	lv_obj_remove_flag(wh->box, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(wh->box, LV_OBJ_FLAG_CLICKABLE | TOUCH_FLAG_DRAGS); /* a drag that scrolls nothing is still the knob's */
	touch_set_read_at_frame(wh->box);
	lv_obj_add_event_cb(wh->box, on_box, LV_EVENT_ALL, wh);

	wh->ring = lv_image_create(wh->box);
	lv_obj_set_size(wh->ring, ops->ring_d, ops->ring_d);
	lv_obj_center(wh->ring);
	lv_obj_remove_flag(wh->ring, LV_OBJ_FLAG_CLICKABLE);

	wh->swatch = disc(wh->box, ops->swatch_d);
	lv_obj_center(wh->swatch);
	wh->name = lv_label_create(wh->swatch);
	lv_obj_set_style_text_font(wh->name, type_body, 0);
	lv_obj_center(wh->name);

	wh->knob = disc(wh->box, ops->ring_w + KNOB_OVER);
	style_apply(wh->knob, PROP_BORDER, ROLE_WHITE, 0);
	lv_obj_set_style_border_width(wh->knob, KNOB_BORDER, 0);
	lv_obj_set_style_border_opa(wh->knob, LV_OPA_COVER, 0);
	lv_obj_set_style_shadow_width(wh->knob, 12, 0);
	lv_obj_set_style_shadow_opa(wh->knob, LV_OPA_40, 0);
	lv_obj_set_style_shadow_color(wh->knob, lv_color_black(), 0);
}
