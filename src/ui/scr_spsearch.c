#include "src/ui/scr_spsearch.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "src/core/lang.h"
#include "src/core/prefs.h"
#include "src/core/spproto.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/keyboard.h"
#include "src/ui/kit.h"
#include "src/ui/nav.h"
#include "src/ui/recents.h"
#include "src/ui/rows.h"
#include "src/ui/scr_sp_lists.h"
#include "src/ui/scr_spotify.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"
#include "src/ui/vlist.h"

#define ROOT_H (800 - KIT_STATUS_H)
#define BODY_H (ROOT_H - KIT_TOPBAR_H)
#define STATE_SEP '\x1f' /* between the field's text and the search made, in the route's state */
/* The field: as Search's. */
#define FIELD_X KIT_BAR_TARGET
#define FIELD_W (464 - FIELD_X)
#define FIELD_BOX_H 48
#define FIELD_PAD 16
#define FIELD_GAP 12
#define CLEAR_SIZE 48
/* The recent searches, as Search has them. */
#define RECENT_HEAD_H KIT_TOUCH_MIN
#define RECENT_TEXT_X (KIT_MARGIN + 28 + 16) /* after its icon */

static struct {
	nav_screen_t scr;
	lv_obj_t *header, *ta, *clear, *status;
	lv_obj_t *body[2]; /* the results' and the recent searches'; one shows */
	vlist_t *list, *recent_list;
	keyboard_t *kb;
	sp_service_t svc;
	bool kb_up; /* the keyboard was up when the page was left, or as restore_state says */
	bool fresh; /* the next show starts afresh */
	char asked[LIB_SEARCH_MAX_BYTES + 1]; /* the search the results are for; "" none */
	ui_sp_list_t state; /* its list's, as last read */
	bool save_due; /* it was just made: kept in the recent searches if it finds anything */
	int32_t scroll_due; /* where the page was left, while what it showed is asked for again */
	recents_t recents;
	bool recent; /* they show */
} s;

static bool visible(void) {
	return s.scr.root && !lv_obj_has_flag(s.scr.root, LV_OBJ_FLAG_HIDDEN);
}

static bool has_text(const char *t) {
	for (; *t; t++)
		if (*t != ' ') return true;
	return false;
}

/* ---- the results ------------------------------------------------------------------ */

static void set_status(const char *text, bool retry) {
	if (strcmp(lv_label_get_text(s.status), text) != 0) lv_label_set_text(s.status, text);
	lv_obj_set_flag(s.status, LV_OBJ_FLAG_CLICKABLE, retry);
	lv_obj_set_flag(s.status, LV_OBJ_FLAG_HIDDEN, !text[0]);
}

/* The recent searches in the results' place, or the results. */
static void show_recents(bool on) {
	s.recent = on;
	lv_obj_set_flag(s.body[0], LV_OBJ_FLAG_HIDDEN, on);
	lv_obj_set_flag(s.body[1], LV_OBJ_FLAG_HIDDEN, !on);
	nav_header_track(s.header, vlist_scroller(on ? s.recent_list : s.list));
	if (!on) return;
	vlist_set_count(s.recent_list, s.recents.n);
	vlist_rebind(s.recent_list);
}

static void save_query(void) {
	char line[RECENTS_LINE_CAP];
	if (!recents_add(&s.recents, s.asked)) return;
	recents_line(&s.recents, line, sizeof line);
	prefs_set(sp_search_pref(s.svc), line);
}

/* What the service found, asked for when it is not there; one that failed is asked for again. */
static void refresh(void) {
	size_t n;
	const char *line;
	s.state = sp_results_show(s.svc, s.asked, &n);
	bool recents = !s.asked[0] && s.recents.n;
	if (recents || s.recent) show_recents(recents);
	if (!s.asked[0]) set_status("", false);
	else if (s.state == UI_SP_LOADING) set_status(tr("Searching\xe2\x80\xa6"), false);
	else if (s.state == UI_SP_FAILED) sp_results_failed(&line), set_status(line, true);
	else set_status(n ? "" : tr("No results"), false);
	if (s.state != UI_SP_READY) return;
	if (s.scroll_due) vlist_scroll_to(s.list, s.scroll_due);
	s.scroll_due = 0;
	if (s.save_due && n) save_query();
	s.save_due = false;
}

void sp_search_changed(void) {
	const char *line;
	if (!visible()) return;
	/* As the lists' pages: a failure on show is asked for again by a tap, or once the connection is back. */
	if (s.asked[0] && s.state == UI_SP_FAILED && sp_results_failed(&line)) set_status(line, true);
	else refresh();
}

static void on_status(lv_event_t *e) {
	(void)e;
	refresh();
}

/* The field's words, a single space between them, are the search. */
static void send_search(void) {
	size_t k = 0;
	for (const char *t = lv_textarea_get_text(s.ta); *t && k < sizeof s.asked - 1; t++)
		if (*t != ' ' || (k && s.asked[k - 1] != ' ')) s.asked[k++] = *t;
	if (k && s.asked[k - 1] == ' ') k--;
	s.asked[k] = '\0';
	s.save_due = true;
	s.scroll_due = 0;
	refresh();
	vlist_scroll_to(s.list, 0);
}

/* ---- the keyboard ----------------------------------------------------------------- */

static void kb_show(bool on) {
	keyboard_show(s.kb, on);
	if (on) lv_obj_add_state(s.ta, LV_STATE_FOCUSED);
	else lv_obj_remove_state(s.ta, LV_STATE_FOCUSED);
	for (int i = 0; i < 2; i++) lv_obj_set_height(s.body[i], on ? BODY_H - KBD_H : BODY_H);
}

/* The Search key: the words go, and the keyboard down so the results show. */
static void on_kb_action(void *ud) {
	(void)ud;
	if (!has_text(lv_textarea_get_text(s.ta))) return;
	kb_show(false);
	send_search();
}

static void on_field_click(lv_event_t *e) {
	(void)e;
	if (!keyboard_shown(s.kb)) kb_show(true);
}

static bool owns_touch(int32_t x, int32_t y) {
	return keyboard_owns_touch(s.kb, x, y);
}

static void sync_field(void) {
	const char *text = lv_textarea_get_text(s.ta);
	lv_obj_set_flag(s.clear, LV_OBJ_FLAG_HIDDEN, !text[0]);
	keyboard_set_action_enabled(s.kb, has_text(text));
}

/* The results stay while the text is edited; an empty field has the recent searches again. */
static void on_changed(lv_event_t *e) {
	(void)e;
	if (!s.kb) return; /* the page is being built */
	sync_field();
	if (!s.asked[0] || lv_textarea_get_text(s.ta)[0]) return;
	s.asked[0] = '\0';
	s.scroll_due = 0;
	refresh();
}

/* The field holds at most LIB_SEARCH_MAX_BYTES of UTF-8 (max_length counts characters). */
static void on_insert(lv_event_t *e) {
	const char *add = lv_event_get_param(e);
	/* a delete comes through here too */
	if (!add || ((add[0] == LV_KEY_DEL || add[0] == LV_KEY_BACKSPACE) && !add[1])) return;
	if (strlen(lv_textarea_get_text(s.ta)) + strlen(add) > LIB_SEARCH_MAX_BYTES) lv_textarea_set_insert_replace(s.ta, "");
}

static void on_clear(lv_event_t *e) {
	(void)e;
	lv_textarea_set_text(s.ta, "");
}

/* ---- the recent searches ---------------------------------------------------------- */

static void on_recents_clear(lv_event_t *e) {
	(void)e;
	s.recents.n = 0;
	prefs_set(sp_search_pref(s.svc), "");
	refresh();
}

/* One again: its text in the field, searched for at once. */
static void on_recent(lv_event_t *e) {
	size_t i = vlist_index_of(lv_event_get_current_target(e));
	char text[sizeof s.recents.q[0]];
	if (i >= s.recents.n) return;
	snprintf(text, sizeof text, "%s", s.recents.q[i]);
	lv_textarea_set_text(s.ta, text);
	kb_show(false);
	send_search();
}

static lv_obj_t *make_recent(void *ud, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_text(ud, parent);
	rows_text_inset(r, RECENT_TEXT_X);
	lv_obj_align(kit_icon(r, &icons_r28, ICON_CLOCK_COUNTER_CLOCKWISE, ROLE_TEXT_DIM), LV_ALIGN_LEFT_MID, KIT_MARGIN, 0);
	lv_obj_add_event_cb(r, on_recent, LV_EVENT_SHORT_CLICKED, NULL);
	return r;
}

static void bind_recent(void *ud, lv_obj_t *row, size_t i) {
	(void)ud;
	rows_bind(row, NULL, i < s.recents.n ? s.recents.q[i] : "", ROLE_TEXT, NULL, NULL);
}

static void make_recent_head(lv_obj_t *head) {
	lv_obj_t *l = kit_section_label(head, tr("Recent"), KIT_MARGIN, (RECENT_HEAD_H - lv_font_get_line_height(type_caption)) / 2);
	lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_t *b = lv_obj_create(head);
	lv_obj_remove_style_all(b);
	lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(b, on_recents_clear, LV_EVENT_CLICKED, NULL);
	kit_press_fade(b);
	lv_obj_t *t = lv_label_create(b);
	style_text(t, type_secondary, ROLE_ACCENT);
	lv_label_set_text(t, tr("Clear"));
	lv_obj_center(t);
	lv_obj_update_layout(t);
	lv_obj_set_size(b, lv_obj_get_width(t) + 2 * KIT_MARGIN, RECENT_HEAD_H);
	lv_obj_align(b, LV_ALIGN_TOP_RIGHT, 0, 0);
}

/* ---- the screen ------------------------------------------------------------------- */

static void show(intptr_t arg, int32_t scroll_y) {
	char hint[64];
	s.svc = arg == SVC_TIDAL ? SVC_TIDAL : SVC_SPOTIFY;
	sp_family_show(s.svc);
	/* TR: The empty search field of a streaming service. %s is its name, Spotify or TIDAL. */
	snprintf(hint, sizeof hint, tr("Search %s"), s.svc == SVC_TIDAL ? "TIDAL" : "Spotify");
	lv_textarea_set_placeholder_text(s.ta, hint);
	recents_parse(&s.recents, prefs_get(sp_search_pref(s.svc), ""));
	if (s.fresh) {
		s.fresh = false;
		s.save_due = false;
		s.asked[0] = '\0';
		lv_textarea_set_text(s.ta, "");
		keyboard_set_page(s.kb, KBD_PAGE_LETTERS);
		s.kb_up = true;
		scroll_y = 0;
	}
	sync_field();
	kb_show(s.kb_up);
	s.scroll_due = 0;
	refresh();
	if (s.asked[0] && s.state != UI_SP_READY) s.scroll_due = scroll_y;
	else vlist_scroll_to(s.recent ? s.recent_list : s.list, scroll_y);
}

/* "<keyboard up><keyboard page><text>\x1f<the search made>" */
static void save_state(char *out, size_t cap) {
	snprintf(out, cap, "%c%c%s%c%s", keyboard_shown(s.kb) ? '1' : '0', '0' + (int)keyboard_page(s.kb),
			 lv_textarea_get_text(s.ta), STATE_SEP, s.asked);
}

static void restore_state(const char *state) {
	if (strlen(state) < 2) return;
	const char *text = state + 2, *sep = strchr(text, STATE_SEP);
	char field[LIB_SEARCH_MAX_BYTES + 1];
	snprintf(field, sizeof field, "%.*s", (int)(sep ? sep - text : (int)strlen(text)), text);
	s.fresh = false; /* Forward must not clear the text */
	s.asked[0] = '\0'; /* before the text: an empty one would read the list */
	lv_textarea_set_text(s.ta, field);
	snprintf(s.asked, sizeof s.asked, "%s", sep ? sep + 1 : field);
	keyboard_set_page(s.kb, (kbd_page_t)(state[1] - '0'));
	s.kb_up = state[0] == '1';
}

/* Left: the keyboard goes down so the next page has the mini player, and the next visit is afresh. */
static void hide(void) {
	s.kb_up = keyboard_shown(s.kb);
	kb_show(false);
	s.fresh = true;
	sp_family_hide();
}

static int32_t scroll_y(void) {
	return s.scroll_due ? s.scroll_due : vlist_scroll_y(s.recent ? s.recent_list : s.list);
}

/* Signed in, as the lists' pages. */
static bool available(intptr_t arg, const char *state) {
	(void)state;
	const ui_actions_t *a = ui_actions();
	ui_sp_state_t st;
	if (!a || !a->sp_state) return false;
	a->sp_state(arg == SVC_TIDAL ? SVC_TIDAL : SVC_SPOTIFY, &st);
	return st.state == UI_SP_SIGNED_IN;
}

static void style_field(lv_obj_t *ta, int text_x) {
	int pad = (FIELD_BOX_H - lv_font_get_line_height(type_body)) / 2;
	style_text(ta, type_body, ROLE_TEXT);
	style_bg(ta, ROLE_SURFACE);
	lv_obj_set_style_radius(ta, 12, 0);
	lv_obj_set_style_border_width(ta, 0, 0);
	lv_obj_set_style_border_width(ta, 0, LV_STATE_FOCUSED);
	lv_obj_set_style_outline_width(ta, 0, LV_STATE_FOCUS_KEY);
	lv_obj_set_style_pad_left(ta, text_x, 0);
	lv_obj_set_style_pad_right(ta, CLEAR_SIZE, 0);
	lv_obj_set_style_pad_ver(ta, pad, 0);
	lv_obj_set_scrollbar_mode(ta, LV_SCROLLBAR_MODE_OFF);
	style_apply(ta, PROP_TEXT, ROLE_TEXT_DIM, LV_PART_TEXTAREA_PLACEHOLDER);
	style_apply(ta, PROP_BORDER, ROLE_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
	lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
	lv_obj_set_style_anim_duration(ta, 0, LV_PART_CURSOR | LV_STATE_FOCUSED); /* a steady cursor: no endless animation */
}

static void make_field(lv_obj_t *header) {
	/* As tall as the bar, under the box: a tap just above or below it is the field's too. */
	lv_obj_t *target = lv_obj_create(header);
	lv_obj_remove_style_all(target);
	lv_obj_set_pos(target, FIELD_X, 0);
	lv_obj_set_size(target, FIELD_W, KIT_TOPBAR_H);
	lv_obj_remove_flag(target, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(target, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(target, on_field_click, LV_EVENT_CLICKED, NULL);

	int box_y = (KIT_TOPBAR_H - FIELD_BOX_H) / 2;
	lv_obj_t *mag = kit_icon(header, &icons_r24, ICON_MAGNIFYING_GLASS, ROLE_TEXT_DIM);
	lv_obj_update_layout(mag);
	s.ta = lv_textarea_create(header);
	style_field(s.ta, FIELD_PAD + lv_obj_get_width(mag) + FIELD_GAP);
	lv_textarea_set_one_line(s.ta, true);
	lv_textarea_set_max_length(s.ta, LIB_SEARCH_MAX_BYTES);
	lv_obj_set_pos(s.ta, FIELD_X, box_y);
	lv_obj_set_size(s.ta, FIELD_W, FIELD_BOX_H);
	lv_obj_add_event_cb(s.ta, on_insert, LV_EVENT_INSERT, NULL);
	lv_obj_add_event_cb(s.ta, on_changed, LV_EVENT_VALUE_CHANGED, NULL);
	lv_obj_add_event_cb(s.ta, on_field_click, LV_EVENT_CLICKED, NULL);
	lv_obj_move_foreground(mag);
	lv_obj_set_pos(mag, FIELD_X + FIELD_PAD, box_y + (FIELD_BOX_H - lv_obj_get_height(mag)) / 2);

	s.clear = lv_obj_create(header);
	lv_obj_remove_style_all(s.clear);
	lv_obj_set_size(s.clear, CLEAR_SIZE, CLEAR_SIZE);
	lv_obj_set_pos(s.clear, FIELD_X + FIELD_W - CLEAR_SIZE, box_y);
	lv_obj_remove_flag(s.clear, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(s.clear, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(s.clear, on_clear, LV_EVENT_CLICKED, NULL);
	lv_obj_center(kit_icon(s.clear, &icons_f24, ICON_X_CIRCLE, ROLE_TEXT_DIM));
	lv_obj_add_flag(s.clear, LV_OBJ_FLAG_HIDDEN);
}

void sp_search_create(void) {
	s.fresh = true;
	lv_obj_t *root = nav_make_root();
	s.scr = (nav_screen_t){.root = root, .show = show, .scroll_y = scroll_y, .now_playing_changed = sp_results_rebind,
						   .art_ready = sp_results_rebind, .hide = hide, .save_state = save_state,
						   .restore_state = restore_state, .owns_touch = owns_touch, .available = available};
	s.header = nav_header(root, tr("Search"), true); /* the next page's back label */
	nav_header_set_labels(s.header, false, false);
	make_field(s.header);

	s.body[1] = rows_body(root);
	s.recent_list = vlist_create(s.body[1], KIT_ROW_H, RECENT_HEAD_H, make_recent, bind_recent, NULL);
	make_recent_head(vlist_header(s.recent_list));
	s.body[0] = rows_body(root);
	s.list = sp_results_create(root, s.body[0]);
	s.status = lv_label_create(s.body[0]);
	style_text(s.status, type_body, ROLE_TEXT_DIM);
	lv_label_set_long_mode(s.status, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(s.status, 480 - 2 * KIT_MARGIN);
	lv_obj_set_style_text_align(s.status, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_ver(s.status, 20, 0); /* a target tall enough for the retry */
	lv_label_set_text(s.status, "");
	lv_obj_align(s.status, LV_ALIGN_TOP_MID, 0, 12);
	lv_obj_add_event_cb(s.status, on_status, LV_EVENT_CLICKED, NULL);
	lv_obj_add_flag(s.status, LV_OBJ_FLAG_HIDDEN);

	s.kb = keyboard_create(root, s.ta, tr("Search"), on_kb_action, NULL);
	keyboard_set_action_enabled(s.kb, false);
	kb_show(false);
	show_recents(false);
	nav_register(SCR_SP_SEARCH, &s.scr);
}
