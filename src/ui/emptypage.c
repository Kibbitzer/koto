#include "src/ui/emptypage.h"

#include <stdio.h>
#include <string.h>

#include "src/app/lsrules.h"
#include "src/core/lang.h"
#include "src/library/library.h"
#include "src/library/text.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/kit.h"
#include "src/ui/scr_settings.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"

#define CHIP 64
#define CHIP_R 18
#define TEXT_W 400
#define BUTTON_W 320
#define HEAD_GAP 20    /* the chip to the headline */
#define TEXT_GAP 8     /* the headline to the text */
#define BUTTONS_GAP 28 /* the text to the first button */
#define BUTTON_GAP 12

static void on_button(lv_event_t *ev) {
	emptypage_t *e = lv_event_get_user_data(ev);
	void (*tap)(void) = lv_event_get_current_target_obj(ev) == e->primary ? e->say_primary.tap : e->say_secondary.tap;
	if (tap) tap();
}

static void on_delete(lv_event_t *ev) {
	memset(lv_event_get_user_data(ev), 0, sizeof(emptypage_t));
}

static lv_obj_t *make_text(lv_obj_t *box, const lv_font_t *font, role_t role, int32_t gap) {
	lv_obj_t *l = lv_label_create(box);
	style_text(l, font, role);
	lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(l, TEXT_W);
	lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_margin_top(l, gap, 0);
	return l;
}

static void make(emptypage_t *e, lv_obj_t *parent) {
	e->box = lv_obj_create(parent);
	lv_obj_remove_style_all(e->box);
	lv_obj_remove_flag(e->box, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_remove_flag(e->box, LV_OBJ_FLAG_CLICKABLE); /* the page under it takes the swipes */
	lv_obj_set_flex_flow(e->box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(e->box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_add_event_cb(e->box, on_delete, LV_EVENT_DELETE, e);
	e->chip = kit_icon_chip(e->box, "", false);
	lv_obj_set_size(e->chip, CHIP, CHIP);
	lv_obj_set_style_radius(e->chip, CHIP_R, 0);
	lv_obj_set_style_text_font(lv_obj_get_child(e->chip, 0), &icons_r32, 0);
	e->head = make_text(e->box, type_headline, ROLE_TEXT, HEAD_GAP);
	e->text = make_text(e->box, type_label, ROLE_TEXT_DIM, TEXT_GAP);
}

/* A button is made again when it says something else: its glyph comes and goes. */
static void set_button(emptypage_t *e, lv_obj_t **button, emptypage_button_t *had, const emptypage_button_t *want,
	kit_button_t kind, int32_t gap) {
	bool same = *button && had->text == want->text && had->glyph == want->glyph;
	*had = *want;
	if (same) return;
	if (*button) lv_obj_delete_async(*button); /* its own tap may be what changed it */
	if (*button) lv_obj_add_flag(*button, LV_OBJ_FLAG_HIDDEN);
	*button = NULL;
	if (!want->text) return;
	*button = kit_button(e->box, kind, want->glyph, want->text, 0, 0, BUTTON_W, on_button, e);
	lv_obj_set_style_margin_top(*button, gap, 0);
}

void emptypage_show(emptypage_t *e, lv_obj_t *parent, int32_t y, int32_t h, const emptypage_say_t *say) {
	if (!e->box) make(e, parent);
	lv_obj_set_pos(e->box, 0, y);
	lv_obj_set_size(e->box, 480, h);
	kit_label_set(lv_obj_get_child(e->chip, 0), say->glyph);
	kit_label_set(e->head, say->head);
	kit_label_set(e->text, say->text);
	lv_obj_set_flag(e->text, LV_OBJ_FLAG_HIDDEN, !say->text[0]);
	set_button(e, &e->primary, &e->say_primary, &say->primary, KIT_BUTTON_PRIMARY, BUTTONS_GAP);
	set_button(e, &e->secondary, &e->say_secondary, &say->secondary, KIT_BUTTON_SECONDARY,
		say->primary.text ? BUTTON_GAP : BUTTONS_GAP);
	lv_obj_remove_flag(e->box, LV_OBJ_FLAG_HIDDEN);
}

void emptypage_hide(emptypage_t *e) {
	if (e->box) lv_obj_add_flag(e->box, LV_OBJ_FLAG_HIDDEN);
}

bool emptypage_shown(const emptypage_t *e) {
	return e->box && !lv_obj_has_flag(e->box, LV_OBJ_FLAG_HIDDEN);
}

/* ---- the library's pages ------------------------------------------------------------------------ */

/* Scan again was tapped: a scan of a card with nothing on it is over at once, and its end says so, or the button
 * seems to do nothing. */
static bool asked;

static void tap_rescan(void) {
	const ui_actions_t *a = ui_actions();
	if (!a || !a->rescan) return;
	asked = a->rescan();
	if (!asked) ui_toast("%s", ui_scanning() ? tr("Already scanning") : tr("Can't scan right now"));
}

bool emptypage_no_music(void) {
	size_t tracks = 0;
	if (ui_library()) library_music_counts(ui_library(), NULL, &tracks);
	return tracks == 0;
}

void emptypage_scan_ended(bool done) {
	if (asked && done && emptypage_no_music()) ui_toast("%s", tr("No music found on the card"));
	asked = false;
}

static void tap_music_folder(void) {
	settings_pick_library_folder(false);
}

static void tap_books_folder(void) {
	settings_pick_library_folder(true);
}

void emptypage_music_help(char *out, size_t cap, bool brief) {
	char rel[LIB_DIR_MAX], shown[3 * LIB_DIR_MAX + 16];
	lib_music_dir(rel, sizeof rel);
	if (!rel[0]) {
		snprintf(out, cap, "%s", brief ? tr("Connect the R1 to a computer to copy music onto the card.")
			: tr("Connect the R1 to a computer and copy your music onto the card. It's added when you disconnect."));
		return;
	}
	ls_folder_label(rel, shown, sizeof shown);
	/* TR: %s is a folder on the card, as "Music" or "Music › New". */
	snprintf(out, cap, tr("koto only looks for music in this folder on the card: %s"), shown);
}

static void books_help(char *out, size_t cap) {
	char rel[LIB_DIR_MAX], shown[3 * LIB_DIR_MAX + 16];
	lib_books_dir(rel, sizeof rel);
	bool by_tag = !rel[0]; /* no folder of their own: books are told apart in what is scanned for music */
	if (by_tag) lib_music_dir(rel, sizeof rel);
	if (!rel[0]) {
		snprintf(out, cap, "%s", tr("Copy .m4b files onto the card, or files with the genre Audiobook."));
		return;
	}
	ls_folder_label(rel, shown, sizeof shown);
	/* TR: %s is a folder on the card, as "Music" or "Music › New". */
	if (by_tag) snprintf(out, cap, tr("Copy .m4b files, or files with the genre Audiobook, into this folder on the card: %s"), shown);
	/* TR: %s is a folder on the card, as "Audiobooks" or "Books › New". */
	else snprintf(out, cap, tr("Copy your books into this folder on the card: %s"), shown);
}

void emptypage_library(emptypage_library_t page, emptypage_say_t *say) {
	static const char *const glyphs[] = {[EMPTY_ALBUMS] = ICON_VINYL_RECORD, [EMPTY_ARTISTS] = ICON_MICROPHONE_STAGE,
		[EMPTY_TRACKS] = ICON_MUSIC_NOTE, [EMPTY_GENRES] = ICON_MUSIC_NOTES, [EMPTY_BOOKS] = ICON_BOOKS};
	bool books = page == EMPTY_BOOKS;
	memset(say, 0, sizeof *say);
	say->glyph = glyphs[page];
	if (ui_scanning()) {
		/* One sentence per page, so a language can inflect the page's name. */
		const char *text = "";
		switch (page) {
		case EMPTY_ALBUMS: text = tr("Albums appear here as they're found."); break;
		case EMPTY_ARTISTS: text = tr("Artists appear here as they're found."); break;
		case EMPTY_TRACKS: text = tr("Tracks appear here as they're found."); break;
		case EMPTY_GENRES: text = tr("Genres appear here as they're found."); break;
		case EMPTY_BOOKS: text = tr("Books appear here as they're found."); break;
		}
		snprintf(say->head, sizeof say->head, "%s", books ? tr("Looking for audiobooks\xe2\x80\xa6") : tr("Looking for music\xe2\x80\xa6"));
		snprintf(say->text, sizeof say->text, "%s", text);
		return;
	}
	snprintf(say->head, sizeof say->head, "%s", books ? tr("No audiobooks yet") : tr("No music yet"));
	if (books) {
		books_help(say->text, sizeof say->text);
		say->secondary = (emptypage_button_t){.text = tr("Choose another folder"), .tap = tap_books_folder};
		return;
	}
	emptypage_music_help(say->text, sizeof say->text, false);
	char rel[LIB_DIR_MAX];
	lib_music_dir(rel, sizeof rel);
	if (rel[0]) say->secondary = (emptypage_button_t){.text = tr("Choose another folder"), .tap = tap_music_folder};
	else say->secondary = (emptypage_button_t){.text = tr("Scan again"), .tap = tap_rescan};
}
