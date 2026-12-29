#include "src/ui/corners.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "src/core/prefs.h"

#define CORNER_MAX 40
#define CORNER_AA 4
#define CORNER_SIZE (CORNER_MAX * CORNER_MAX)

enum { CORNER_TL, CORNER_TR, CORNER_BL, CORNER_BR, CORNER_N };

static struct {
	lv_obj_t *img[CORNER_N];
	lv_image_dsc_t dsc[CORNER_N];
	uint8_t buf[CORNER_N][CORNER_SIZE];
	bool inited;
	bool on;
	bool moving;
	int r;
} c;

static int pref_radius(void) {
	const char *v = prefs_get("ui.corner_radius", "");
	if (v && *v) {
		int r = atoi(v);
		if (r < 0) r = 0;
		if (r > CORNER_MAX) r = CORNER_MAX;
		return r;
	}
	/* compat: old bool pref */
	return strcmp(prefs_get("ui.rounded_corners", "0"), "1") == 0 ? 28 : 0;
}

static uint8_t corner_alpha(int x, int y, int r) {
	/* Superellipse (squircle, n=4): smoother/G2-like than circle. */
	int inside = 0;
	float rr = (float)r;
	for (int ay = 0; ay < CORNER_AA; ay++) {
		for (int ax = 0; ax < CORNER_AA; ax++) {
			float px = (float)x + ((float)ax + 0.5f) / (float)CORNER_AA;
			float py = (float)y + ((float)ay + 0.5f) / (float)CORNER_AA;
			float dx = (rr - 0.5f) - px;
			float dy = (rr - 0.5f) - py;
			float nx = dx / rr;
			float ny = dy / rr;
			float v = nx * nx * nx * nx + ny * ny * ny * ny;
			if (v <= 1.0f) inside++;
		}
	}
	int cov = inside * 255 / (CORNER_AA * CORNER_AA);
	return (uint8_t)(255 - cov);
}

static void make_masks(int r) {
	memset(c.buf, 0, sizeof(c.buf));
	for (int y = 0; y < r; y++) {
		for (int x = 0; x < r; x++) {
			uint8_t a = corner_alpha(x, y, r);
			c.buf[CORNER_TL][y * r + x] = a;
			c.buf[CORNER_TR][y * r + (r - 1 - x)] = a;
			c.buf[CORNER_BL][(r - 1 - y) * r + x] = a;
			c.buf[CORNER_BR][(r - 1 - y) * r + (r - 1 - x)] = a;
		}
	}
	for (int i = 0; i < CORNER_N; i++) {
		c.dsc[i] = (lv_image_dsc_t){
			.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8,
				.w = r, .h = r, .stride = r},
			.data_size = (uint32_t)(r * r),
			.data = c.buf[i],
		};
	}
}

static void place_imgs(int r) {
	lv_obj_set_pos(c.img[CORNER_TL], 0, 0);
	lv_obj_set_pos(c.img[CORNER_TR], 480 - r, 0);
	lv_obj_set_pos(c.img[CORNER_BL], 0, 800 - r);
	lv_obj_set_pos(c.img[CORNER_BR], 480 - r, 800 - r);
}

static void bring_top(void) {
	if (c.moving) return;
	c.moving = true;
	for (int i = 0; i < CORNER_N; i++)
		if (c.img[i]) lv_obj_move_foreground(c.img[i]);
	c.moving = false;
}

static void on_sys_child_changed(lv_event_t *e) {
	(void)e;
	if (c.on) bring_top();
}

void corners_init(void) {
	if (c.inited) return;
	c.inited = true;
	c.r = pref_radius();
	if (c.r <= 0) c.r = 28; /* mask size default; visibility controlled by on */
	make_masks(c.r);

	lv_obj_t *layer = lv_layer_sys();
	for (int i = 0; i < CORNER_N; i++) {
		c.img[i] = lv_image_create(layer);
		lv_image_set_src(c.img[i], &c.dsc[i]);
		lv_obj_remove_style_all(c.img[i]);
		lv_obj_set_style_image_recolor(c.img[i], lv_color_black(), 0);
		lv_obj_set_style_image_recolor_opa(c.img[i], LV_OPA_COVER, 0);
		lv_obj_remove_flag(c.img[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_add_flag(c.img[i], LV_OBJ_FLAG_IGNORE_LAYOUT);
		lv_obj_add_flag(c.img[i], LV_OBJ_FLAG_HIDDEN);
	}
	place_imgs(c.r);
	lv_obj_add_event_cb(layer, on_sys_child_changed, LV_EVENT_CHILD_CHANGED, NULL);
	corners_apply_radius(pref_radius());
}

void corners_apply_radius(int r) {
	if (r < 0) r = 0;
	if (r > CORNER_MAX) r = CORNER_MAX;
	c.on = r > 0;
	if (!c.inited) return;
	if (r > 0 && r != c.r) {
		c.r = r;
		make_masks(r);
		for (int i = 0; i < CORNER_N; i++) {
			if (!c.img[i]) continue;
			lv_image_set_src(c.img[i], &c.dsc[i]);
		}
		place_imgs(r);
	} else if (r > 0) {
		place_imgs(r);
	}
	for (int i = 0; i < CORNER_N; i++) {
		if (!c.img[i]) continue;
		if (c.on) lv_obj_remove_flag(c.img[i], LV_OBJ_FLAG_HIDDEN);
		else lv_obj_add_flag(c.img[i], LV_OBJ_FLAG_HIDDEN);
	}
	if (c.on) bring_top();
}

void corners_apply(bool on) {
	corners_apply_radius(on ? (c.r > 0 ? c.r : 28) : 0);
}

bool corners_enabled(void) {
	return c.on;
}

int corners_radius(void) {
	return c.on ? c.r : 0;
}
