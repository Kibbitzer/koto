#include "src/ui/scr_eqedit.h"

#include <stdio.h>
#include <string.h>

#include "src/core/lang.h"
#include "src/engine/dsp.h"
#include "src/ui/cplogic.h"
#include "src/ui/eqcurve.h"
#include "src/ui/eqtape.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/keyboard.h"
#include "src/ui/kit.h"
#include "src/ui/nav.h"
#include "src/ui/sheet.h"
#include "src/ui/style.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"

#define EQ_SEND_MS 60 /* a run of changes goes to the sound this often: each is a crossfade and a search for the headroom */
#define ROOT_H (800 - KIT_STATUS_H)
#define CARD_X 16
#define CARD_W 448
#define GAP 10
/* The curve, on the page itself: from under the bar to the cells, the EQ's switch over the plot. */
#define CURVE_X 8
#define CURVE_W (480 - 2 * CURVE_X)
#define CURVE_Y (KIT_TOPBAR_H + 2)
#define HEAD_H 40
#define SW_H 38 /* the switch's pill, its target KIT_TOUCH_MIN from the curve's top */
#define SW_Y 2
#define SW_PAD 14
#define SW_DOT 10
#define SW_GAP 8
/* The bands: two rows of five on one card. */
#define COLS 5
#define CELL_W 88
#define CELL_H KIT_TOUCH_MIN
#define CELLS_PAD 4
#define CELL_R (KIT_R_CARD - CELLS_PAD)
#define CELLS_H (2 * CELL_H + 2 * CELLS_PAD)
/* The control's card: a filter's four things over a minus, the scale and a plus; or a graphic band's gain between the
 * two, over the scale. */
#define PAD 6
#define TAB_H 66
#define TAB_R 14
#define CARET_W 12
#define CARET_GAP 6
#define STEP_H 74
#define TAPE_H 74
#define F_STEP_W 72 /* a filter's */
#define F_TAPE_X (PAD + F_STEP_W + 8)
#define F_PANEL_H (3 * PAD + TAB_H + STEP_H)
#define STEP_W 92 /* a graphic band's */
#define STEP_INSET 8
#define ROW_H 84
#define G_PANEL_H (ROW_H + TAPE_H + PAD)
#define NUM_W (CARD_W - 2 * (STEP_INSET + STEP_W + 8)) /* the value, between the two */
#define PENCIL_W 24
#define PENCIL_GAP 2
#define CAPTION_W (NUM_W - 2 * (PENCIL_W + PENCIL_GAP))
#define FIRST_GRAPHIC 5 /* 1 kHz: picked until another is */
#define HOLD_FAST 12    /* a held minus or plus: this many steps, then HOLD_BY at a time */
#define HOLD_BY 5
/* Typing (a value or the name): a field in the cells' place, the keyboard under it (screen y 470-800). */
#define TYPE_Y 278 /* the root's: the curve stays over it */
#define FIELD_Y 34
#define FIELD_H 64
#define FIELD_R 14
#define FIELD_PAD 18
#define FIELD_EDGE 1 /* its outline, which counts as padding */
#define HINT_Y (FIELD_Y + FIELD_H + 8)
#define LABEL_X 40

typedef enum { T_TYPE, T_HZ, T_GAIN, T_Q, T_COUNT } tab_t;
enum { TYPES = 4 }; /* Off, then the three of dsp_eq_type_t */

static const char *const tab_names[T_COUNT] = {TR_MARK("Type"), TR_MARK("Frequency"), TR_MARK("Gain"), TR_MARK("Q")};
static const char *const type_names[3] = {TR_MARK("Peak"), TR_MARK("Low shelf"), TR_MARK("High shelf")};
static const int32_t tab_w[T_COUNT] = {138, 128, 98, 72}; /* the card's width less its padding */
static const lv_point_precise_t caret[3] = {{1, 1}, {6, 6}, {11, 1}};

static struct {
	nav_screen_t scr;
	lv_obj_t *header;
	lv_obj_t *top, *curve; /* the curve and the switch over it */
	lv_obj_t *sw, *sw_dot, *sw_text;
	lv_obj_t *cells, *cell[DSP_EQ_BANDS], *hz[DSP_EQ_BANDS], *add; /* the bands' card; add: the next filter */
	lv_obj_t *panel, *tabs, *tab[T_COUNT], *tab_name[T_COUNT], *tab_value[T_COUNT], *tab_pencil[T_COUNT], *caret; /* the control's card */
	lv_obj_t *step[2], *tape, *mid, *caption, *pencil, *num;
	lv_obj_t *typing, *type_name, *ta, *unit, *hint; /* the field over the cells, hidden until something is typed */
	keyboard_t *kb;
	bool renaming; /* the field's text is the name, not a value */
	int id;
	bool known, graphic, used, on; /* the setting is there; its kind; it is the one chosen; it is heard */
	char name[UI_EQ_NAME_MAX + 1];
	dsp_eq_settings_t eq;
	int slot[DSP_EQ_BANDS]; /* the band each cell shows */
	int cur;                /* the cell picked */
	tab_t what;             /* what the control moves; never T_TYPE, which has a sheet */
	int held;               /* the steps of a held minus or plus */
	bool unsent;
	lv_timer_t *send;
} ed;

/* ---- the setting ------------------------------------------------------------ */

/* The setting's list entry (name, kind); false when there is none. */
static bool lookup(int id, ui_eq_item_t *out) {
	static ui_eq_item_t items[UI_EQ_MAX];
	const ui_actions_t *a = ui_actions();
	size_t n = a && a->eq_list ? a->eq_list(items, UI_EQ_MAX) : 0;
	for (size_t i = 0; i < n; i++) {
		if (items[i].id != id) continue;
		*out = items[i];
		return true;
	}
	return false;
}

static dsp_eq_band_t *band(void) {
	return &ed.eq.bands[ed.slot[ed.cur]];
}

static void send_now(void) {
	if (!ed.unsent) return;
	ed.unsent = false;
	const ui_actions_t *a = ui_actions();
	if (ed.known && a && a->eq_edit) a->eq_edit(ed.id, &ed.eq);
}

static void on_send(lv_timer_t *t) {
	if (ed.unsent) {
		send_now();
		return;
	}
	lv_timer_delete(t); /* the run is over */
	ed.send = NULL;
}

static void flush(void) {
	if (ed.send) lv_timer_delete(ed.send);
	ed.send = NULL;
	send_now();
}

/* The first change of a run is sent at once, the next ones each EQ_SEND_MS. */
static void send_soon(void) {
	ed.unsent = true;
	if (ed.send) return;
	send_now();
	ed.send = lv_timer_create(on_send, EQ_SEND_MS, NULL);
}

/* A filter that is off at 0 dB is not used: it has no cell until it is added. */
static bool in_use(const dsp_eq_band_t *b) {
	return ed.graphic || b->enabled || b->gain_tdb;
}

/* A filter's place in the cells: by frequency, those not used last. */
static int sort_key(const dsp_eq_band_t *b) {
	return b->hz + (in_use(b) ? 0 : 1 << 16);
}

static void sort_cells(void) {
	int was = ed.slot[ed.cur];
	for (int i = 0; i < DSP_EQ_BANDS; i++) {
		int k = i;
		for (; !ed.graphic && k > 0 && sort_key(&ed.eq.bands[ed.slot[k - 1]]) > sort_key(&ed.eq.bands[i]); k--) ed.slot[k] = ed.slot[k - 1];
		ed.slot[k] = i;
	}
	for (int i = 0; i < DSP_EQ_BANDS; i++)
		if (ed.slot[i] == was) ed.cur = i;
}

/* ---- what the control moves -------------------------------------------------- */

static eqtape_scale_t scale(void) {
	if (ed.graphic) return EQTAPE_HALF_DB;
	return ed.what == T_HZ ? EQTAPE_HZ : ed.what == T_Q ? EQTAPE_Q : EQTAPE_GAIN;
}

static int value(void) {
	return ed.what == T_HZ ? band()->hz : ed.what == T_Q ? band()->q_x100 : band()->gain_tdb;
}

static void value_text(int v, char *buf, size_t n) {
	if (ed.what == T_HZ) eq_fmt_hz(v, buf, n);
	else if (ed.what == T_Q) eq_fmt_q(v, buf, n);
	else eq_fmt_gain(v, buf, n);
}

/* ---- painting ----------------------------------------------------------------- */

static void paint_cell(int i) {
	const dsp_eq_band_t *b = &ed.eq.bands[ed.slot[i]];
	bool on = i == ed.cur;
	char t[24];
	eq_fmt_hz_short(b->hz, t, sizeof t);
	kit_label_set(ed.hz[i], t);
	style_text(ed.hz[i], NULL, on ? ROLE_ON_CTL : b->enabled ? ROLE_TEXT : ROLE_TEXT_FAINT);
	if (on) style_pressable(ed.cell[i], ROLE_CTL_FILL, ROLE_CTL_PRESSED);
	else style_press_only(ed.cell[i], ROLE_PRESSED);
}

/* The cells of the bands in use and the one picked, one after another, then the plus while there is another filter. */
static void place_cells(void) {
	int n = 0;
	for (int i = 0; i <= DSP_EQ_BANDS; i++) {
		bool plus = i == DSP_EQ_BANDS, shown = plus ? !ed.graphic && n < DSP_EQ_BANDS : i == ed.cur || in_use(&ed.eq.bands[ed.slot[i]]);
		lv_obj_t *o = plus ? ed.add : ed.cell[i];
		lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !shown);
		if (!shown) continue;
		lv_obj_set_pos(o, CELLS_PAD + n % COLS * CELL_W, CELLS_PAD + n / COLS * CELL_H);
		n++;
	}
}

static int type_choice(void) {
	return band()->enabled ? 1 + (int)band()->type : 0;
}

static const char *type_text(int choice) {
	return choice ? tr(type_names[choice - 1]) : trc("switch", "Off");
}

static int32_t text_w(const char *t, const lv_font_t *font) {
	return lv_text_get_width(t, (uint32_t)strlen(t), font, 0);
}

/* t in l, in the smaller of two fonts where it is wider than w ("12.345 kHz"). */
static void set_fitting(lv_obj_t *l, const char *t, const lv_font_t *font, const lv_font_t *smaller, int32_t w) {
	if (text_w(t, font) > w) font = smaller;
	if (lv_obj_get_style_text_font(l, 0) != font) lv_obj_set_style_text_font(l, font, 0);
	kit_label_set(l, t);
}

/* l (its text set) and what stands w wide after it, together in the middle of all; l is cut where they do not fit. */
static void centre_pair(lv_obj_t *l, const lv_font_t *font, lv_obj_t *after, int32_t w, int32_t gap, int32_t all, const char *t) {
	int32_t lw = LV_MIN(text_w(t, font), all - 4 - w - gap), x = (all - lw - gap - w) / 2;
	lv_obj_set_width(l, lw);
	lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, lv_obj_get_style_y(l, 0));
	lv_obj_align_to(after, l, LV_ALIGN_OUT_RIGHT_MID, gap, 0);
}

static void paint_tabs(void) {
	char t[24];
	for (int i = 0; i < T_COUNT; i++) {
		if (i == T_HZ) eq_fmt_hz(band()->hz, t, sizeof t);
		else if (i == T_GAIN) eq_fmt_gain(band()->gain_tdb, t, sizeof t);
		else if (i == T_Q) eq_fmt_q(band()->q_x100, t, sizeof t);
		if (i == T_TYPE) {
			const char *type = type_text(type_choice());
			set_fitting(ed.tab_value[i], type, type_secondary, type_caption, tab_w[i] - 4 - CARET_W - CARET_GAP);
			centre_pair(ed.tab_value[i], lv_obj_get_style_text_font(ed.tab_value[i], 0), ed.caret, CARET_W, CARET_GAP, tab_w[i], type);
			continue;
		}
		set_fitting(ed.tab_value[i], t, type_secondary, type_caption, tab_w[i] - 4);
		bool on = i == (int)ed.what;
		if (on) style_pressable(ed.tab[i], ROLE_PRESSED, ROLE_KEY_DOWN);
		else style_press_only(ed.tab[i], ROLE_PRESSED);
		lv_obj_set_flag(ed.tab_pencil[i], LV_OBJ_FLAG_HIDDEN, !on);
		if (on) {
			centre_pair(ed.tab_name[i], type_caption, ed.tab_pencil[i], PENCIL_W, PENCIL_GAP, tab_w[i], tr(tab_names[i]));
		} else {
			lv_obj_set_width(ed.tab_name[i], tab_w[i] - 4);
			lv_obj_align(ed.tab_name[i], LV_ALIGN_TOP_LEFT, 2, lv_obj_get_style_y(ed.tab_name[i], 0));
		}
	}
}

/* The control: the value picked; slide: the scale moves to it. */
static void paint_ctl(bool slide) {
	eqtape_set(scale(), value(), slide);
	if (!ed.graphic) {
		paint_tabs();
		return;
	}
	char t[48];
	eq_fmt_hz(band()->hz, t, sizeof t);
	kit_label_set(ed.caption, t);
	lv_obj_set_width(ed.caption, LV_MIN(text_w(t, type_caption), CAPTION_W));
	lv_obj_align_to(ed.pencil, ed.caption, LV_ALIGN_OUT_RIGHT_MID, PENCIL_GAP, 0);
	value_text(value(), t, sizeof t);
	set_fitting(ed.num, t, type_display, type_title, NUM_W);
}

static void paint_curve(void) {
	eqcurve_set(ed.curve, &ed.eq, ed.slot[ed.cur], !ed.graphic, ed.on);
}

static void paint_switch(void) {
	/* TR: the equalizer is on: the button that turns it off and on to compare */
	const char *t = ed.on ? tr("EQ on") : ed.used ? tr("EQ off") :
		/* TR: the equalizer setting shown is not the one chosen: the same button, which chooses it */
		tr("Not in use");
	int32_t w = text_w(t, type_secondary), all = 2 * SW_PAD + SW_DOT + SW_GAP + w;
	kit_label_set(ed.sw_text, t);
	lv_obj_set_width(ed.sw_text, w);
	lv_obj_set_width(ed.sw, all);
	lv_obj_set_x(ed.sw, 480 - CARD_X - all);
	style_text(ed.sw_text, NULL, ed.on ? ROLE_TEXT : ROLE_TEXT_DIM);
	style_bg(ed.sw_dot, ed.on ? ROLE_CTL_FILL : ROLE_TEXT_FAINT);
}

static void read_state(void) {
	const ui_actions_t *a = ui_actions();
	ui_eq_state_t st = {.active = -1};
	if (a && a->eq_state) a->eq_state(&st);
	ed.used = st.active == ed.id;
	ed.on = st.on && ed.used;
	paint_switch();
}

static void paint(void) {
	for (int i = 0; i < DSP_EQ_BANDS; i++) paint_cell(i);
	place_cells();
	paint_ctl(false);
	paint_curve();
}

/* The band picked is another by now: its cell, its control and the curve, then the sound. */
static void changed(bool slide) {
	paint_cell(ed.cur);
	paint_ctl(slide);
	paint_curve();
	send_soon();
}

/* ---- the control ---------------------------------------------------------------- */

static void set_value(int v, bool slide) {
	if (!ed.known || v == value()) return;
	dsp_eq_band_t *b = band();
	if (ed.what == T_HZ) b->hz = (uint16_t)v;
	else if (ed.what == T_Q) b->q_x100 = (uint16_t)v;
	else {
		if (!b->gain_tdb) b->enabled = true; /* a filter that was never used comes on with its first gain */
		b->gain_tdb = (int16_t)v;
	}
	changed(slide);
}

static void on_tape(int v) {
	set_value(v, false);
}

/* A step at a tap, not at the press; held, one after another. */
static void on_step(lv_event_t *e) {
	int dir = (int)(intptr_t)lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) ed.held = 0;
	else if (code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_LONG_PRESSED || code == LV_EVENT_LONG_PRESSED_REPEAT)
		set_value(eqtape_move(scale(), value(), ed.held++ < HOLD_FAST ? dir : dir * HOLD_BY), true);
}

static void on_cell(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e), was = ed.cur;
	if (i == was) return;
	ed.cur = i;
	paint_cell(was);
	paint_cell(i);
	place_cells(); /* the one left may be out of use by now */
	paint_ctl(false);
	paint_curve();
}

/* The plus: the next filter not in use comes on, flat, and is picked. In a setting with none in use the one shown comes
 * on too: it stays beside the new one. */
static void on_add(lv_event_t *e) {
	(void)e;
	if (!ed.known) return;
	bool none = true;
	int next = -1;
	for (int i = DSP_EQ_BANDS - 1; i >= 0; i--) {
		if (in_use(&ed.eq.bands[ed.slot[i]])) none = false;
		else if (i != ed.cur) next = i;
	}
	if (next < 0) return;
	if (none) band()->enabled = true;
	ed.cur = next;
	band()->enabled = true;
	ed.what = T_GAIN;
	paint();
	send_soon();
}

/* The filter picked goes out of use, its gain with it, and the next one in use (or, after the last, the one before) is
 * picked. With no other in use it stays as the one shown, off. */
static void on_remove(void *ud, int choice) {
	(void)ud;
	if (!ed.known || ed.graphic || choice != 0) return;
	int next = -1;
	for (int i = 0; i < DSP_EQ_BANDS; i++)
		if (i != ed.cur && in_use(&ed.eq.bands[ed.slot[i]]) && next < ed.cur) next = i;
	band()->enabled = false;
	band()->gain_tdb = 0;
	if (next >= 0) ed.cur = next;
	eqcurve_refit(ed.curve);
	paint();
	send_soon();
}

/* A filter's cell held: it is picked, and a sheet can take it out. */
static void on_cell_held(lv_event_t *e) {
	if (!ed.known || ed.graphic) return;
	on_cell(e);
	if (!in_use(band())) return;
	char hz[24];
	eq_fmt_hz(band()->hz, hz, sizeof hz);
	const sheet_row_t row = {.kind = SHEET_ROW_ACTION, .text = tr("Remove"), .icon = ICON_TRASH, .red = true};
	sheet_open_rows(hz, &row, 1, on_remove, NULL);
}

static void on_type(void *ud, int choice) {
	(void)ud;
	if (!ed.known || choice < 0 || choice == type_choice()) return;
	band()->enabled = choice > 0; /* off keeps the type */
	if (choice) band()->type = (dsp_eq_type_t)(choice - 1);
	changed(false);
}

static void type_value(void);

/* A tap picks what the control moves; on the one picked it types the value. The type has a sheet. */
static void on_tab(lv_event_t *e) {
	tab_t i = (tab_t)(intptr_t)lv_event_get_user_data(e);
	if (i == T_TYPE) {
		sheet_row_t rows[TYPES];
		for (int k = 0; k < TYPES; k++) rows[k] = (sheet_row_t){.kind = SHEET_ROW_CHECK, .text = type_text(k), .checked = k == type_choice()};
		if (ed.known) sheet_open_rows(tr(tab_names[T_TYPE]), rows, TYPES, on_type, NULL);
	} else if (i == ed.what) {
		type_value();
	} else {
		ed.what = i;
		paint_ctl(false);
	}
}

/* The EQ off and on again, to hear the difference; a setting not in use is put to use. */
static void on_switch(lv_event_t *e) {
	(void)e;
	const ui_actions_t *a = ui_actions();
	if (!ed.known || !a || !a->eq_set) return;
	flush();
	a->eq_set(!ed.on, ed.id);
	read_state();
	paint_curve();
}

/* ---- typing: a value, or the name ------------------------------------------------ */

static void layout(void);

static bool is_typing(void) {
	return !lv_obj_has_flag(ed.typing, LV_OBJ_FLAG_HIDDEN);
}

static void typing_show(bool on) {
	if (on == is_typing()) return;
	lv_obj_set_flag(ed.typing, LV_OBJ_FLAG_HIDDEN, !on);
	keyboard_show(ed.kb, on);
	lv_obj_set_state(ed.ta, LV_STATE_FOCUSED, on);
	layout();
}

/* Empty or only whitespace: not a name. */
static bool blank(const char *s) {
	while (*s == ' ' || *s == '\t') s++;
	return *s == '\0';
}

static void set_hint(const char *text, bool warn) {
	kit_label_set(ed.hint, text);
	style_text(ed.hint, NULL, warn ? ROLE_REMOVE_TEXT : ROLE_TEXT_DIM);
}

/* "From 20 Hz to 20 kHz", in the value's own words. */
static void hint_range(bool warn) {
	char lo[32], hi[32], t[160];
	value_text(eqtape_lo(scale()), lo, sizeof lo);
	value_text(eqtape_hi(scale()), hi, sizeof hi);
	snprintf(t, sizeof t, tr("From %1$s to %2$s"), lo, hi);
	set_hint(t, warn);
}

static void on_text(lv_event_t *e) {
	(void)e;
	keyboard_set_action_enabled(ed.kb, !blank(lv_textarea_get_text(ed.ta)));
	if (!ed.renaming) hint_range(false);
}

static void rename_done(const char *name) {
	const ui_actions_t *a = ui_actions();
	if (blank(name) || !a || !a->eq_rename) return;
	if (!a->eq_rename(ed.id, name)) {
		set_hint(tr("That name is taken"), true);
		return;
	}
	ui_eq_item_t it;
	if (lookup(ed.id, &it)) snprintf(ed.name, sizeof ed.name, "%s", it.name);
	nav_header_set_title(ed.header, ed.name);
	typing_show(false);
}

/* A typed value's units: Hz, tenths of a dB (half dB for a graphic band), hundredths. */
static int typed_scale(void) {
	return ed.graphic ? 2 : ed.what == T_HZ ? 1 : ed.what == T_Q ? 100 : 10;
}

static void on_done(void *ud) {
	(void)ud;
	const char *text = lv_textarea_get_text(ed.ta);
	if (ed.renaming) {
		rename_done(text);
		return;
	}
	int by = ed.graphic ? eqtape_step(EQTAPE_HALF_DB, 0) : 1, v;
	switch (sheet_typed_value(text, typed_scale(), eqtape_lo(scale()) / by, eqtape_hi(scale()) / by, &v)) {
	case SHEET_TYPED_OK:
		typing_show(false);
		set_value(v * by, true);
		break;
	case SHEET_TYPED_RANGE:
		hint_range(true);
		break;
	default:
		set_hint(tr("Not a number"), true);
		break;
	}
}

static void type_open(bool rename, const char *label, const char *text, const char *placeholder, const char *unit) {
	ed.renaming = rename;
	kit_label_set(ed.type_name, label);
	kit_label_set(ed.unit, unit);
	lv_textarea_set_accepted_chars(ed.ta, rename ? NULL : "0123456789.-");
	lv_textarea_set_max_length(ed.ta, rename ? UI_EQ_NAME_MAX : 8); /* the store cuts a name at 40 bytes, at a character */
	lv_textarea_set_placeholder_text(ed.ta, placeholder);
	lv_textarea_set_text(ed.ta, text);
	keyboard_set_page(ed.kb, rename ? KBD_PAGE_LETTERS : KBD_PAGE_PAD);
	set_hint("", false);
	on_text(NULL);
	typing_show(true);
}

static void type_value(void) {
	if (!ed.known) return;
	char now[24], hz[24], label[96];
	int by = ed.graphic ? eqtape_step(EQTAPE_HALF_DB, 0) : 1;
	sheet_typed_text(value() / by, typed_scale(), now, sizeof now);
	eq_fmt_hz(band()->hz, hz, sizeof hz);
	snprintf(label, sizeof label, "%s \xc2\xb7 %s", hz, tr(tab_names[ed.what]));
	type_open(false, label, "", now, ed.what == T_HZ ? "Hz" : ed.what == T_Q ? "" : "dB");
}

/* A tap on a graphic band's value. */
static void on_num(lv_event_t *e) {
	(void)e;
	type_value();
}

/* A tap over the field: as it was. */
static void on_top(lv_event_t *e) {
	(void)e;
	typing_show(false);
}

/* ---- the bar's three dots ----------------------------------------------------------- */

static void on_delete_choice(void *ud, int choice) {
	(void)ud;
	const ui_actions_t *a = ui_actions();
	if (choice != 0 || !ed.known || !a || !a->eq_delete) return;
	ed.unsent = false;
	a->eq_delete(ed.id);
	ed.known = false;
	nav_back(); /* to the Equalizer page */
}

static void reset_flat(void) {
	for (int i = 0; i < DSP_EQ_BANDS; i++) ed.eq.bands[i].gain_tdb = 0;
	eqcurve_refit(ed.curve);
	paint();
	send_soon();
}

typedef enum { M_RENAME, M_DUPLICATE, M_RESET, M_DELETE, M_COUNT } more_t;

static void on_more_choice(void *ud, int choice) {
	(void)ud;
	const ui_actions_t *a = ui_actions();
	if (!ed.known || !a || choice < 0) return;
	if (!ed.graphic && choice >= M_RESET) choice++; /* no such row for filters */
	if (choice == M_RENAME) {
		type_open(true, tr("Name"), ed.name, "", "");
	} else if (choice == M_DUPLICATE && a->eq_duplicate) {
		flush();
		int id = a->eq_duplicate(ed.id); /* -1 is toasted */
		if (id < 0) return;
		nav_back(); /* the copy's editor in this one's place: back from it is the Equalizer page */
		nav_go(SCR_EQ_EDIT, id);
	} else if (choice == M_RESET) {
		reset_flat();
	} else if (choice == M_DELETE) {
		char title[UI_EQ_NAME_MAX + 64];
		/* TR: the title of the confirmation; %s is the name of an equalizer preset */
		snprintf(title, sizeof title, tr("Delete %s?"), ed.name);
		sheet_open_confirm(title, tr("Delete"), true, on_delete_choice, NULL);
	}
}

static void on_more(lv_event_t *e) {
	(void)e;
	if (!ed.known || is_typing()) return;
	sheet_row_t rows[M_COUNT] = {{.kind = SHEET_ROW_ACTION, .text = tr("Rename")}, {.kind = SHEET_ROW_ACTION, .text = tr("Duplicate")}};
	size_t n = M_RESET;
	if (ed.graphic) rows[n++] = (sheet_row_t){.kind = SHEET_ROW_ACTION, .text = tr("Reset to flat")};
	rows[n++] = (sheet_row_t){.kind = SHEET_ROW_ACTION, .text = tr("Delete"), .red = true};
	sheet_open_rows(ed.name, rows, n, on_more_choice, NULL);
}

/* ---- the page ------------------------------------------------------------------------ */

/* The cells and the control end where the page's content does; the curve has what is left over them, or over the field. */
static void layout(void) {
	int32_t bottom = kit_content_bottom() - KIT_STATUS_H;
	int32_t panel_h = ed.graphic ? G_PANEL_H : F_PANEL_H, step_w = ed.graphic ? STEP_W : F_STEP_W, inset = ed.graphic ? STEP_INSET : PAD;
	int32_t step_y = ed.graphic ? STEP_INSET : 2 * PAD + TAB_H;
	lv_obj_set_flag(ed.tabs, LV_OBJ_FLAG_HIDDEN, ed.graphic);
	lv_obj_set_flag(ed.mid, LV_OBJ_FLAG_HIDDEN, !ed.graphic);
	lv_obj_set_pos(ed.panel, CARD_X, bottom - panel_h);
	lv_obj_set_height(ed.panel, panel_h);
	for (int i = 0; i < 2; i++) {
		lv_obj_set_width(ed.step[i], step_w);
		lv_obj_set_pos(ed.step[i], i ? CARD_W - inset - step_w : inset, step_y);
	}
	lv_obj_set_width(ed.tape, ed.graphic ? CARD_W : CARD_W - 2 * F_TAPE_X);
	lv_obj_set_pos(ed.tape, ed.graphic ? 0 : F_TAPE_X, ed.graphic ? ROW_H : step_y);
	int32_t cells_y = bottom - panel_h - GAP - CELLS_H;
	lv_obj_set_flag(ed.cells, LV_OBJ_FLAG_HIDDEN, is_typing());
	lv_obj_set_y(ed.cells, cells_y);
	int32_t h = (is_typing() ? TYPE_Y : cells_y - GAP) - CURVE_Y;
	lv_obj_set_height(ed.top, h);
	eqcurve_set_height(ed.curve, h - HEAD_H);
	paint_curve();
}

static void editor_show(intptr_t arg, int32_t scroll_y) {
	(void)scroll_y;
	flush();
	lv_obj_add_flag(ed.typing, LV_OBJ_FLAG_HIDDEN);
	keyboard_show(ed.kb, false);
	bool other = (int)arg != ed.id;
	ed.id = (int)arg;
	const ui_actions_t *a = ui_actions();
	ui_eq_item_t it = {.graphic = true};
	ed.known = lookup(ed.id, &it) && a->eq_get && a->eq_get(ed.id, &ed.eq);
	if (!ed.known) { /* a setting that is gone: neutral bands, which edit nothing */
		ed.eq = dsp_eq_neutral();
		it.name[0] = '\0';
	}
	snprintf(ed.name, sizeof ed.name, "%s", it.name);
	ed.graphic = it.graphic;
	nav_header_set_title(ed.header, ed.name);
	sort_cells();
	if (other || ed.graphic) ed.what = T_GAIN;
	if (other) ed.cur = ed.graphic ? FIRST_GRAPHIC : 0;
	eqcurve_refit(ed.curve);
	read_state();
	paint();
	layout();
}

static bool editor_up(void) {
	if (!is_typing()) return false;
	typing_show(false); /* back closes the keyboard first */
	return true;
}

static void editor_hide(void) {
	flush();
	lv_obj_add_flag(ed.typing, LV_OBJ_FLAG_HIDDEN);
	keyboard_show(ed.kb, false);
}

/* The scale and the two buttons: a drag there is never a swipe back. */
static bool editor_owns_touch(int32_t x, int32_t y) {
	if (is_typing()) return keyboard_owns_touch(ed.kb, x, y);
	if (sheet_is_open()) return false;
	lv_area_t step, tape;
	lv_obj_get_coords(ed.step[0], &step);
	lv_obj_get_coords(ed.tape, &tape);
	return y >= step.y1 && y <= tape.y2;
}

void eqedit_state_changed(void) {
	read_state();
	paint_curve();
}

/* ---- making it ------------------------------------------------------------------------ */

static lv_obj_t *plain(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h) {
	lv_obj_t *o = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_pos(o, x, y);
	lv_obj_set_size(o, w, h);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
	return o;
}

static lv_obj_t *button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, lv_event_cb_t cb, lv_event_code_t code, int ud) {
	lv_obj_t *b = plain(parent, x, y, w, h);
	lv_obj_set_style_radius(b, r, 0);
	lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(b, cb, code, (void *)(intptr_t)ud);
	return b;
}

static lv_obj_t *card(lv_obj_t *root, int32_t y, int32_t h) {
	lv_obj_t *c = plain(root, CARD_X, y, CARD_W, h);
	style_bg(c, ROLE_CARD);
	lv_obj_set_style_radius(c, KIT_R_CARD, 0);
	return c;
}

static lv_obj_t *centred(lv_obj_t *parent, const lv_font_t *font, role_t r, int32_t y, int32_t w) {
	lv_obj_t *l = kit_label(parent, font, r, w);
	lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
	return l;
}

static void make_curve(lv_obj_t *root) {
	ed.top = plain(root, 0, CURVE_Y, 480, HEAD_H + CELL_H);
	lv_obj_add_flag(ed.top, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(ed.top, on_top, LV_EVENT_CLICKED, NULL);
	ed.curve = eqcurve_create(ed.top, CURVE_W, CELL_H, false);
	lv_obj_set_pos(ed.curve, CURVE_X, HEAD_H);

	ed.sw = button(ed.top, 0, SW_Y, SW_H, SW_H, SW_H / 2, on_switch, LV_EVENT_CLICKED, 0); /* paint_switch: as wide as its text */
	style_pressable(ed.sw, ROLE_CARD, ROLE_PRESSED);
	lv_obj_set_ext_click_area(ed.sw, KIT_TOUCH_MIN - SW_Y - SW_H);
	ed.sw_dot = plain(ed.sw, SW_PAD, (SW_H - SW_DOT) / 2, SW_DOT, SW_DOT);
	lv_obj_set_style_radius(ed.sw_dot, LV_RADIUS_CIRCLE, 0);
	ed.sw_text = kit_label(ed.sw, type_secondary, ROLE_TEXT, 0);
	lv_obj_set_pos(ed.sw_text, SW_PAD + SW_DOT + SW_GAP, (SW_H - lv_font_get_line_height(type_secondary)) / 2);
}

static void make_cells(lv_obj_t *root) {
	ed.cells = card(root, 0, CELLS_H);
	for (int i = 0; i < DSP_EQ_BANDS; i++) {
		lv_obj_t *b = ed.cell[i] = button(ed.cells, 0, 0, CELL_W, CELL_H, CELL_R, on_cell, LV_EVENT_CLICKED, i);
		ed.hz[i] = centred(b, type_secondary, ROLE_TEXT, (CELL_H - lv_font_get_line_height(type_secondary)) / 2, CELL_W - 4);
		lv_obj_add_event_cb(b, on_cell_held, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
	}
	ed.add = button(ed.cells, 0, 0, CELL_W, CELL_H, CELL_R, on_add, LV_EVENT_CLICKED, 0);
	style_press_only(ed.add, ROLE_PRESSED);
	lv_obj_center(kit_icon(ed.add, &icons_r28, ICON_PLUS, ROLE_ACCENT));
}

static void make_tabs(void) {
	ed.tabs = plain(ed.panel, PAD, PAD, CARD_W - 2 * PAD, TAB_H);
	int32_t h1 = lv_font_get_line_height(type_caption), h2 = lv_font_get_line_height(type_secondary), y = (TAB_H - h1 - h2) / 2;
	for (int i = 0, x = 0; i < T_COUNT; x += tab_w[i++]) {
		ed.tab[i] = button(ed.tabs, x, 0, tab_w[i], TAB_H, TAB_R, on_tab, LV_EVENT_CLICKED, i);
		ed.tab_name[i] = centred(ed.tab[i], type_caption, ROLE_TEXT_DIM, y, tab_w[i] - 4);
		lv_label_set_text(ed.tab_name[i], tr(tab_names[i]));
		ed.tab_value[i] = centred(ed.tab[i], type_secondary, ROLE_TEXT, y + h1, tab_w[i] - 4);
		if (i != T_TYPE) ed.tab_pencil[i] = kit_icon(ed.tab[i], &icons_r24, ICON_PENCIL_SIMPLE, ROLE_TEXT_DIM);
	}
	style_press_only(ed.tab[T_TYPE], ROLE_PRESSED);
	ed.caret = lv_line_create(ed.tab[T_TYPE]);
	lv_obj_remove_flag(ed.caret, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_size(ed.caret, CARET_W, 8);
	lv_obj_set_style_line_width(ed.caret, 2, 0);
	lv_obj_set_style_line_rounded(ed.caret, true, 0);
	style_apply(ed.caret, PROP_LINE, ROLE_TEXT_DIM, 0);
	lv_line_set_points(ed.caret, caret, 3);
	lv_obj_set_height(kit_hairline(ed.tabs, tab_w[T_TYPE] - 1, 14, 1, ROLE_SEP_CARD), TAB_H - 28);
}

static void make_ctl(void) {
	for (int i = 0; i < 2; i++) {
		lv_obj_t *b = ed.step[i] = button(ed.panel, 0, 0, STEP_W, STEP_H, TAB_R, on_step, LV_EVENT_ALL, i ? 1 : -1);
		style_pressable(b, ROLE_PRESSED, ROLE_KEY_DOWN);
		lv_obj_center(kit_icon(b, &icons_r28, i ? ICON_PLUS : ICON_MINUS, ROLE_TEXT));
	}
	lv_obj_t *mid = ed.mid = button(ed.panel, (CARD_W - NUM_W) / 2, STEP_INSET, NUM_W, STEP_H, TAB_R, on_num, LV_EVENT_CLICKED, 0);
	style_press_only(mid, ROLE_PRESSED);
	int32_t h1 = lv_font_get_line_height(type_caption), h2 = lv_font_get_line_height(type_display), y = (STEP_H - h1 - h2) / 2;
	ed.caption = centred(mid, type_caption, ROLE_TEXT_DIM, y, CAPTION_W);
	ed.pencil = kit_icon(mid, &icons_r24, ICON_PENCIL_SIMPLE, ROLE_TEXT_DIM);
	ed.num = centred(mid, type_display, ROLE_TEXT, y + h1, NUM_W);
	ed.tape = eqtape_create(ed.panel, CARD_W, TAPE_H, on_tape);
}

static void make_typing(lv_obj_t *root) {
	lv_obj_t *l = ed.typing = plain(root, 0, TYPE_Y, 480, ROOT_H - TYPE_Y);
	style_bg(l, ROLE_BG_GROUPED);
	lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN); /* the cells under it take no taps */
	ed.type_name = kit_label(l, type_caption, ROLE_TEXT_DIM, 480 - 2 * LABEL_X);
	lv_obj_set_pos(ed.type_name, LABEL_X, FIELD_Y - lv_font_get_line_height(type_caption) - 4);

	lv_obj_t *f = ed.ta = lv_textarea_create(l);
	lv_obj_set_pos(f, CARD_X, FIELD_Y);
	lv_obj_set_size(f, CARD_W, FIELD_H);
	lv_textarea_set_one_line(f, true);
	style_text(f, type_body, ROLE_TEXT);
	style_apply(f, PROP_TEXT, ROLE_TEXT_FAINT, LV_PART_TEXTAREA_PLACEHOLDER);
	style_bg(f, ROLE_CARD);
	style_apply(f, PROP_BORDER, ROLE_SEP_CARD, 0);
	style_apply(f, PROP_BORDER, ROLE_SEP_CARD, LV_STATE_FOCUSED);
	lv_obj_set_style_radius(f, FIELD_R, 0);
	lv_obj_set_style_border_width(f, FIELD_EDGE, 0);
	lv_obj_set_style_border_width(f, FIELD_EDGE, LV_STATE_FOCUSED);
	lv_obj_set_style_outline_width(f, 0, LV_STATE_FOCUS_KEY);
	lv_obj_set_style_pad_hor(f, FIELD_PAD - FIELD_EDGE, 0);
	lv_obj_set_style_pad_ver(f, (FIELD_H - lv_font_get_line_height(type_body)) / 2 - FIELD_EDGE, 0);
	lv_obj_set_scrollbar_mode(f, LV_SCROLLBAR_MODE_OFF);
	style_apply(f, PROP_BORDER, ROLE_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
	lv_obj_set_style_border_width(f, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
	/* A steady cursor: a blinking one is an endless animation, which keeps the main loop waking. */
	lv_obj_set_style_anim_duration(f, 0, LV_PART_CURSOR | LV_STATE_FOCUSED);
	lv_obj_remove_flag(f, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
	lv_obj_add_event_cb(f, on_text, LV_EVENT_VALUE_CHANGED, NULL);
	ed.unit = kit_label(l, type_body, ROLE_TEXT_DIM, 60);
	lv_obj_set_style_text_align(ed.unit, LV_TEXT_ALIGN_RIGHT, 0);
	lv_obj_set_pos(ed.unit, CARD_X + CARD_W - FIELD_PAD - 60, FIELD_Y + (FIELD_H - lv_font_get_line_height(type_body)) / 2);
	ed.hint = kit_label(l, type_secondary, ROLE_TEXT_DIM, 480 - 2 * LABEL_X);
	lv_obj_set_pos(ed.hint, LABEL_X, HINT_Y);

	ed.kb = keyboard_create(root, f, tr("Done"), on_done, NULL);
	keyboard_show(ed.kb, false);
}

void eqedit_create(void) {
	lv_obj_t *root = nav_make_root();
	ed.scr = (nav_screen_t){.root = root, .show = editor_show, .up = editor_up, .hide = editor_hide,
		.owns_touch = editor_owns_touch, .grouped = true};
	style_bg(root, ROLE_BG_GROUPED);
	ed.header = nav_header(root, "", true);
	nav_header_set_right(ed.header, KIT_BAR_TARGET);
	kit_icon_button(ed.header, ICON_DOTS_THREE, 480 - KIT_BAR_TARGET, 0, on_more, NULL);
	make_curve(root);
	make_cells(root);
	ed.panel = card(root, 0, 0);
	make_tabs();
	make_ctl();
	make_typing(root);
	ed.eq = dsp_eq_neutral();
	ed.id = -1;
	nav_register(SCR_EQ_EDIT, &ed.scr);
}
