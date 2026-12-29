#include "src/ui/segtabs.h"

#include "src/ui/fonts/fonts.h"
#include "src/ui/kit.h"
#include "src/ui/style.h"
#include "src/ui/theme.h"

#define PAD 4
#define TITLE LV_OBJ_FLAG_USER_1 /* marks a bar that is a title */
#define TITLE_GAP 26 /* between two names */
#define TITLE_OFF LV_OPA_60 /* a name not selected: the only sign of it, yet it is to be read over a pale cover */
#define SLOP 12 /* a press this far outside the tabs is still theirs */

/* The tabs are one target: the bar and SLOP around it, split half way between the tabs, so a press near one is
 * never lost in a gap. A tap that wanders up to WANDER (more than LVGL's 10 px, where the list starts to scroll and
 * a click is dropped) still picks the tab it began on, if it ends on that tab. The tab under the finger shows pressed
 * until the finger wanders, a scroll or a swipe takes the touch, or it lifts. */
#define WANDER 24

static struct {
	lv_point_t at; /* where the press began */
	lv_obj_t *tab; /* the tab it began on; NULL once it wandered */
} tp;

static lv_obj_t *tab_at(lv_obj_t *bar, const lv_point_t *p) {
	lv_area_t a;
	int32_t n = (int32_t)lv_obj_get_child_count(bar), i = 0;
	for (; i < n - 1; i++) {
		lv_area_t b;
		lv_obj_get_coords(lv_obj_get_child(bar, i), &a);
		lv_obj_get_coords(lv_obj_get_child(bar, i + 1), &b);
		if (p->x < (a.x2 + 1 + b.x1) / 2) break;
	}
	return lv_obj_get_child(bar, i);
}

static void unpress(lv_obj_t *bar) {
	for (uint32_t i = 0; i < lv_obj_get_child_count(bar); i++) lv_obj_remove_state(lv_obj_get_child(bar, i), LV_STATE_PRESSED);
}

static void on_touch(lv_event_t *e) {
	lv_obj_t *bar = lv_event_get_current_target(e);
	lv_event_code_t code = lv_event_get_code(e);
	lv_indev_t *indev = lv_indev_active();
	lv_point_t p = tp.at;
	if (indev) lv_indev_get_point(indev, &p);
	if (code == LV_EVENT_PRESSED) {
		tp.at = p;
		tp.tab = tab_at(bar, &p);
	} else if (code == LV_EVENT_PRESSING || code == LV_EVENT_RELEASED) {
		int32_t dx = p.x - tp.at.x, dy = p.y - tp.at.y;
		if (tp.tab && (dx * dx + dy * dy > WANDER * WANDER || tab_at(bar, &p) != tp.tab)) tp.tab = NULL;
	} else { /* PRESS_LOST, INDEV_RESET (a swipe took the touch) */
		tp.tab = NULL;
	}
	unpress(bar);
	if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
		if (tp.tab) lv_obj_add_state(tp.tab, LV_STATE_PRESSED);
	} else if (code == LV_EVENT_RELEASED && tp.tab) {
		int i = lv_obj_get_index(tp.tab);
		tp.tab = NULL;
		void (*picked)(int) = (void (*)(int))lv_event_get_user_data(e);
		picked(i);
	}
}

void segtabs_select(lv_obj_t *bar, int sel) {
	for (int i = 0; i < (int)lv_obj_get_child_count(bar); i++) {
		bool on = i == sel;
		lv_obj_t *b = lv_obj_get_child(bar, i);
		if (lv_obj_has_flag(bar, TITLE)) {
			lv_obj_set_style_text_opa(b, on ? LV_OPA_COVER : TITLE_OFF, 0);
			continue;
		}
		if (on) style_pressable(b, ROLE_KEY_DOWN, ROLE_KEY_DOWN);
		else style_press_only(b, ROLE_PRESSED);
		style_text(lv_obj_get_child(b, 0), on ? &inter_semibold_26 : &inter_regular_24, on ? ROLE_TEXT : ROLE_TEXT_DIM);
	}
}

static lv_obj_t *make_bar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, void (*picked)(int i)) {
	lv_obj_t *c = lv_obj_create(parent);
	lv_obj_remove_style_all(c);
	lv_obj_set_size(c, w, h);
	lv_obj_set_pos(c, x, y);
	lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_ext_click_area(c, SLOP);
	static const lv_event_code_t codes[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST, LV_EVENT_INDEV_RESET};
	for (size_t k = 0; k < sizeof codes / sizeof codes[0]; k++) lv_obj_add_event_cb(c, on_touch, codes[k], (void *)picked);
	return c;
}

static int32_t name_w(const char *name, const lv_font_t *font) {
	lv_point_t sz;
	lv_text_get_size(&sz, name, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	return sz.x;
}

/* The largest title font in which the names fit side by side in w. */
static const lv_font_t *title_font(const char *const *names, int n, int32_t w) {
	const lv_font_t *const fonts[] = {type_tabs, type_display};
	for (size_t k = 0; k < sizeof fonts / sizeof fonts[0]; k++) {
		int32_t sum = (n - 1) * TITLE_GAP;
		for (int i = 0; i < n; i++) sum += name_w(names[i], fonts[k]);
		if (sum <= w) return fonts[k];
	}
	return type_title;
}

int32_t segtabs_title_h(void) {
	return lv_font_get_line_height(type_tabs);
}

lv_obj_t *segtabs_create_title(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const char *const *names, int n, void (*picked)(int i)) {
	const lv_font_t *font = title_font(names, n, w);
	int32_t h = segtabs_title_h(), foot = h - lv_font_get_line_height(font), at = 0;
	lv_obj_t *c = make_bar(parent, x, y, w, h, picked);
	lv_obj_add_flag(c, TITLE);
	for (int i = 0; i < n; i++) {
		lv_obj_t *l = lv_label_create(c);
		style_text(l, font, ROLE_TEXT);
		lv_obj_set_style_text_opa(l, LV_OPA_COVER, LV_STATE_PRESSED);
		lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
		lv_label_set_text(l, names[i]);
		int32_t tw = LV_MIN(name_w(names[i], font), LV_MAX(w - at, 0));
		lv_obj_set_pos(l, at, foot);
		lv_obj_set_size(l, tw, h - foot);
		at += tw + TITLE_GAP;
	}
	return c;
}

lv_obj_t *segtabs_create(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const char *const *names, int n, void (*picked)(int i)) {
	lv_obj_t *c = make_bar(parent, x, y, w, SEGTABS_H, picked);
	lv_obj_set_style_radius(c, KIT_R_BUTTON, 0);
	style_bg(c, ROLE_SURFACE);
	int32_t tw = (w - 2 * PAD) / n;
	for (int i = 0; i < n; i++) {
		lv_obj_t *b = lv_obj_create(c);
		lv_obj_remove_style_all(b);
		lv_obj_set_size(b, tw, SEGTABS_H - 2 * PAD);
		lv_obj_set_pos(b, PAD + i * tw, PAD);
		lv_obj_set_style_radius(b, KIT_R_BUTTON - PAD, 0);
		lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
		lv_obj_t *l = lv_label_create(b);
		lv_label_set_text(l, names[i]);
		lv_obj_center(l);
	}
	segtabs_select(c, -1);
	return c;
}
