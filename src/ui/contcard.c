#include "src/ui/contcard.h"

#include "src/core/lang.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/rows.h"
#include "src/ui/theme.h"

#define H_MIN 144
#define COVER 112
#define THUMB 160 /* the thumbnail the cover is scaled from, once, when bound */
#define PLAY 64
#define PAD 16
#define TEXT_X (PAD + COVER + PAD)                    /* 144 */
#define FULL_W (CONTCARD_W - PAD - TEXT_X)            /* 288: to the card's edge */
#define TEXT_W (FULL_W - PLAY - PAD)                  /* 208: to the button */
#define BAR_H 5 /* rows.c's progress bar */
#define BAR_GAP 8 /* between a text line and the bar */
#define WIDE_PAD 12 /* over and under the texts of a card with a long title */

void contcard_create(contcard_t *c, lv_obj_t *parent, lv_event_cb_t tap, lv_event_cb_t hold) {
	lv_obj_t *o = c->card = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_size(o, CONTCARD_W, H_MIN);
	lv_obj_set_style_radius(o, KIT_R_CARD, 0);
	style_pressable(o, ROLE_SURFACE, ROLE_PRESSED);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(o, tap, LV_EVENT_SHORT_CLICKED, NULL); /* not after a hold */
	lv_obj_add_event_cb(o, hold, LV_EVENT_LONG_PRESSED, NULL);

	/* The 160 px thumbnail, scaled once to COVER when bound and rounded against the card. */
	c->art = rows_art_create(o, THUMB);
	rows_art_set_bg(c->art, ROLE_SURFACE);
	rows_art_set_shown(c->art, COVER);

	c->head = kit_section_label(o, tr("Continue"), TEXT_X, 0);
	style_apply(c->head, PROP_TEXT, ROLE_ACCENT, 0);
	c->title = kit_label(o, type_headline, ROLE_TEXT, TEXT_W);
	c->line = kit_label(o, type_secondary, ROLE_TEXT_DIM, TEXT_W);
	c->bar = rows_bar_create(o, TEXT_X, 0, TEXT_W);
	c->left = kit_label(o, type_caption, ROLE_TEXT_DIM, TEXT_W);

	lv_obj_t *p = c->play = lv_obj_create(o);
	lv_obj_remove_style_all(p);
	lv_obj_set_size(p, PLAY, PLAY);
	lv_obj_set_style_radius(p, LV_RADIUS_CIRCLE, 0);
	style_pressable(p, ROLE_CTL_FILL, ROLE_CTL_PRESSED);
	lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(p, tap, LV_EVENT_SHORT_CLICKED, NULL);
	lv_obj_add_event_cb(p, hold, LV_EVENT_LONG_PRESSED, NULL);
	c->play_label = kit_icon(p, &icons_f36, ICON_PLAY, ROLE_ON_CTL);
	contcard_set_playing(c, false);
	contcard_set(c, "", "", "", 0, 0);
}

static int32_t text_h(const char *text, const lv_font_t *font, int32_t w) {
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
	return size.y;
}

void contcard_set(contcard_t *c, const char *title, const char *line, const char *left, uint64_t done, uint64_t total) {
	int32_t cap = lv_font_get_line_height(type_caption), sec = lv_font_get_line_height(type_secondary);
	bool wide = text_h(title, type_headline, TEXT_W) > lv_font_get_line_height(type_headline);
	const lv_font_t *font = wide ? type_button : type_headline; /* a little smaller: more of a long title fits */
	int32_t one = lv_font_get_line_height(font), title_h = one;
	if (wide && text_h(title, font, FULL_W) > one) title_h = 2 * one;
	int32_t texts = cap + title_h + sec + BAR_GAP + BAR_H + BAR_GAP + cap;
	c->h = wide ? LV_MAX(texts + 2 * WIDE_PAD, H_MIN) : H_MIN;

	lv_obj_set_height(c->card, c->h);
	lv_obj_set_pos(c->art, PAD, (c->h - COVER) / 2);
	int32_t y = (c->h - texts) / 2;
	lv_obj_set_y(c->head, y);
	y += cap;
	style_text(c->title, font, ROLE_TEXT);
	lv_obj_set_size(c->title, wide ? FULL_W : TEXT_W, title_h);
	lv_obj_set_pos(c->title, TEXT_X, y);
	kit_label_set(c->title, title);
	y += title_h;
	/* Beside every text, or beside those under a long title. */
	int32_t play_y = wide ? y + (c->h - WIDE_PAD - y - PLAY) / 2 : (c->h - PLAY) / 2;
	lv_obj_set_pos(c->play, CONTCARD_W - PAD - PLAY, play_y);
	lv_obj_set_pos(c->line, TEXT_X, y);
	kit_label_set(c->line, line);
	y += sec + BAR_GAP;
	lv_obj_set_y(c->bar, y);
	rows_bar_set(c->bar, done, total);
	y += BAR_H + BAR_GAP;
	lv_obj_set_pos(c->left, TEXT_X, y);
	kit_label_set(c->left, left);
}

void contcard_set_playing(contcard_t *c, bool playing) {
	lv_label_set_text(c->play_label, playing ? ICON_PAUSE : ICON_PLAY);
	/* The triangle's visual weight sits left of its bounding-box centre. */
	lv_obj_align(c->play_label, LV_ALIGN_CENTER, playing ? 0 : 1, 0);
}
