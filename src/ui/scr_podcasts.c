#include "src/ui/scr_podcasts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/app/podcasts.h"
#include "src/core/lang.h"
#include "src/ui/contcard.h"
#include "src/ui/emptypage.h"
#include "src/ui/fmt.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/kit.h"
#include "src/ui/nav.h"
#include "src/ui/podhold.h"
#include "src/ui/rows.h"
#include "src/ui/scr_podsearch.h"
#include "src/ui/sheet.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"
#include "src/ui/vlist.h"

#define BAND_H 48 /* the "Shows" label's band under the card */
#define STATUS_W (480 - 4 * KIT_BAR_TARGET) /* "Checking 3 of 12…" between the back target and the two icons */

/* A show as its row shows it. */
typedef struct {
	int64_t id;
	char title[256], cover[17], line[64];
} show_t;

static struct {
	nav_screen_t scr;
	lv_obj_t *body, *header, *status;
	vlist_t *list;
	show_t *shows;
	size_t n;
	contcard_t card;
	int32_t card_h; /* the card's height in the list's header; 0: it does not show */
	int64_t episode; /* the card's */
	char cover[17];  /* the card's show's */
	bool empty;
	emptypage_t none; /* in the list's header, when there are no shows */
	/* as the page was last read: a download's progress changes none of them, so the page is not read again */
	pod_busy_t busy;
	int busy_i, busy_n;
	size_t downloaded;
} s;

static bool visible(void) {
	return s.scr.root && !lv_obj_has_flag(s.scr.root, LV_OBJ_FLAG_HIDDEN);
}

/* ---- the shows ---------------------------------------------------------------------------------------------- */

/* "3 new · 1 downloaded", either part left out at 0; neither: the latest episode's date. A show kept for its
 * downloads: "Not subscribed · 2 downloaded". */
static void show_line(userdata_t *ud, const ud_show_t *sh, char *out, size_t cap) {
	size_t nw = 0, dl = 0;
	int64_t id = sh->id;
	userdata_show_counts(ud, id, &nw, &dl);
	char a[64], b[64];
	/* TR: %zu is a count of new (unheard) episodes of a show: "3 new". */
	snprintf(a, sizeof a, trn("%zu new", "%zu new", (long)nw), nw);
	/* TR: %zu is a count of downloaded episodes of a show: "1 downloaded". */
	snprintf(b, sizeof b, trn("%zu downloaded", "%zu downloaded", (long)dl), dl);
	/* a translated half may fill its buffer: the joined line is cut at cap, which is intended */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	/* TR: shown before the downloaded count of a show the person no longer follows ("Not subscribed · 2 downloaded"). */
	if (!sh->subscribed) snprintf(out, cap, "%s \xc2\xb7 %s", tr("Not subscribed"), b);
	else if (nw && dl) snprintf(out, cap, "%s \xc2\xb7 %s", a, b);
	else if (nw) snprintf(out, cap, "%s", a);
	else if (dl) snprintf(out, cap, "%s", b);
	else {
		int64_t at = userdata_show_latest(ud, id);
		if (at) podhold_date(out, cap, at, (int64_t)time(NULL));
		else snprintf(out, cap, "%s", "");
	}
#pragma GCC diagnostic pop
}

/* The shows from user.db, newest episode first. */
static void load(void) {
	free(s.shows);
	s.shows = NULL;
	s.n = 0;
	userdata_t *ud = ui_userdata();
	ud_show_t *v;
	size_t n = ud ? userdata_shows(ud, &v) : 0;
	if (!n) return;
	s.shows = malloc(n * sizeof *s.shows);
	if (s.shows) {
		for (size_t i = 0; i < n; i++) {
			show_t *sh = &s.shows[i];
			sh->id = v[i].id;
			snprintf(sh->title, sizeof sh->title, "%s", v[i].title);
			snprintf(sh->cover, sizeof sh->cover, "%s", v[i].cover_key);
			show_line(ud, &v[i], sh->line, sizeof sh->line);
		}
		s.n = n;
	}
	free(v);
}

static void bind_row(void *ud, lv_obj_t *row, size_t index) {
	(void)ud;
	if (index >= s.n) {
		rows_clear(row);
		return;
	}
	const show_t *sh = &s.shows[index];
	lib_album_t a;
	memset(&a, 0, sizeof a);
	snprintf(a.cover, sizeof a.cover, "%s", sh->cover);
	rows_art_bind(lv_obj_get_child(row, 0), &a);
	rows_bind(row, NULL, sh->title, ROLE_TEXT, sh->line, "");
}

static void on_row(lv_event_t *e) {
	size_t i = vlist_index_of(lv_event_get_current_target(e));
	if (i < s.n) nav_go(SCR_SHOW, (intptr_t)s.shows[i].id);
}

static lv_obj_t *make_row(void *ud, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_album(ud, parent);
	lv_obj_add_event_cb(r, on_row, LV_EVENT_CLICKED, NULL);
	return r;
}

/* ---- the Continue card -------------------------------------------------------------------------------------- */

static bool card_is_current(void) {
	return podhold_loaded(s.episode);
}

static void refresh_play_button(void) {
	contcard_set_playing(&s.card, card_is_current() && ui_is_playing());
}

static void on_card(lv_event_t *e) {
	(void)e;
	const ui_actions_t *a = ui_actions();
	if (!a || !s.card_h) return;
	if (card_is_current()) {
		if (a->playpause) a->playpause();
	} else if (a->play_episode) {
		a->play_episode(s.episode);
	}
}

static void on_card_hold(lv_event_t *e) {
	(void)e;
	if (s.card_h) podhold_episode(s.episode, NULL);
}

static void bind_card_art(void) {
	lib_album_t a;
	memset(&a, 0, sizeof a);
	snprintf(a.cover, sizeof a.cover, "%s", s.cover);
	rows_art_bind(s.card.art, &a);
}

/* ---- the page ----------------------------------------------------------------------------------------------- */

static void open_search(void) {
	nav_go(SCR_POD_SEARCH, 0);
}

/* The list with its scrolling header: the large title and then, while the Continue card shows (card: its height, else 0), room for the card
 * and the "Shows" label under it, or, with no shows, how to add one. The title, the card and the shows scroll together;
 * the bar's title follows the scroll. */
static void make_list(int32_t card, bool empty) {
	int32_t header_h = KIT_LARGE_TITLE_H + (card ? CONTCARD_Y - KIT_LARGE_TITLE_H + card + BAND_H : 0) + (empty ? EMPTYPAGE_TITLE_H : 0);
	s.list = vlist_create(s.body, KIT_ROW_H, header_h, make_row, bind_row, NULL);
	vlist_set_fastscroll(s.list, NULL, NULL);
	lv_obj_t *header = vlist_header(s.list);
	kit_large_title(header, tr("Podcasts"), 0);
	if (card) {
		int32_t y = CONTCARD_Y + card + BAND_H - lv_font_get_line_height(type_caption) - 8;
		kit_section_label(header, tr("Shows"), KIT_MARGIN, y);
	}
	if (empty) {
		emptypage_say_t say = {.glyph = ICON_MICROPHONE, .primary = {tr("Find a podcast"), ICON_MAGNIFYING_GLASS, open_search},
			.secondary = {tr("Import from file"), NULL, pod_import_sheet}};
		snprintf(say.head, sizeof say.head, "%s", tr("No podcasts yet"));
		snprintf(say.text, sizeof say.text, "%s", tr("Search for a show, or bring yours from another app as an .opml file on the card."));
		emptypage_show(&s.none, header, KIT_LARGE_TITLE_H, EMPTYPAGE_TITLE_H, &say);
	}
	if (card) {
		lv_obj_set_parent(s.card.card, header);
		lv_obj_set_pos(s.card.card, CONTCARD_X, CONTCARD_Y);
	}
	nav_header_track(s.header, vlist_scroller(s.list));
}

/* The list is made again only when its header changes (the card appears, goes, or the shows come or go). */
static void layout(int32_t card, bool empty) {
	if (s.list && card == s.card_h && empty == s.empty) return;
	int32_t y = s.list ? vlist_scroll_y(s.list) : 0;
	/* The card lives in the list's header: out to the page root before that goes. */
	lv_obj_set_parent(s.card.card, s.scr.root);
	lv_obj_add_flag(s.card.card, LV_OBJ_FLAG_HIDDEN);
	if (s.list) vlist_destroy(s.list);
	s.card_h = card;
	s.empty = empty;
	make_list(card, empty);
	vlist_scroll_to(s.list, y);
}

static void refresh_card(void) {
	userdata_t *ud = ui_userdata();
	ud_episode_t e;
	ud_show_t sh;
	bool show = ud && userdata_episode_continue(ud, &e) && userdata_show_get(ud, e.show, &sh);
	if (!show) {
		layout(0, s.n == 0);
		lv_obj_add_flag(s.card.card, LV_OBJ_FLAG_HIDDEN);
		return;
	}
	s.episode = e.id;
	char left[192] = "";
	if (e.duration_ms > e.pos_ms) fmt_left(left, sizeof left, e.duration_ms - e.pos_ms);
	contcard_set(&s.card, e.title, sh.title, left, e.pos_ms, e.duration_ms);
	layout(CONTCARD_H, s.n == 0);
	snprintf(s.cover, sizeof s.cover, "%s", sh.cover_key);
	bind_card_art();
	refresh_play_button();
	lv_obj_remove_flag(s.card.card, LV_OBJ_FLAG_HIDDEN);
}

/* "Checking 3 of 12…" or "Importing 3 of 14…" in the bar while one runs, in place of the title and the back
 * label. */
static void refresh_status(void) {
	int i, n;
	pod_busy_t b = pod_busy(&i, &n);
	bool on = (b == POD_CHECKING || b == POD_IMPORTING) && n > 0;
	char text[128]; /* snprintf, not lv_label_set_text_fmt: LVGL's printf has no %n$ */
	/* TR: shown in the top bar while shows are checked for new episodes: "Checking 3 of 12…". */
	if (on && b == POD_CHECKING) snprintf(text, sizeof text, tr("Checking %1$d of %2$d\xe2\x80\xa6"), i, n);
	/* TR: shown in the top bar while an OPML file is imported: "Importing 3 of 14…". */
	else if (on) snprintf(text, sizeof text, tr("Importing %1$d of %2$d\xe2\x80\xa6"), i, n);
	if (on) lv_label_set_text(s.status, text);
	if (on == lv_obj_has_flag(s.status, LV_OBJ_FLAG_HIDDEN)) {
		if (on) lv_obj_remove_flag(s.status, LV_OBJ_FLAG_HIDDEN);
		else lv_obj_add_flag(s.status, LV_OBJ_FLAG_HIDDEN);
		nav_header_set_labels(s.header, !on, !on); /* the chevron alone beside it, as Search's field */
	}
}

static void refresh(void) {
	s.busy = pod_busy(&s.busy_i, &s.busy_n);
	s.downloaded = ui_userdata() ? userdata_downloaded_count(ui_userdata()) : 0;
	load();
	refresh_card();
	vlist_set_count(s.list, s.n);
	vlist_rebind(s.list);
	refresh_status();
}

/* The podcasts changed: the page is read again, but not for a download's progress (it downloads still, and no
 * download has ended: the lines and the card stay as they are). */
static void pod_changed(void) {
	if (!visible()) return;
	int i, n;
	pod_busy_t b = pod_busy(&i, &n);
	if (b == POD_DOWNLOADING && b == s.busy && i == s.busy_i && n == s.busy_n &&
		userdata_downloaded_count(ui_userdata()) == s.downloaded)
		return;
	refresh();
}

static void on_refresh(lv_event_t *e) {
	(void)e;
	pod_refresh();
}

static void on_add_choice(void *ud, int choice) {
	(void)ud;
	if (choice == 0) nav_go(SCR_POD_SEARCH, 0);
	else if (choice == 1) pod_import_sheet();
}

static void on_add(lv_event_t *e) {
	sheet_pop_from(lv_event_get_current_target_obj(e));
	const sheet_row_t options[] = {
		{.kind = SHEET_ROW_ACTION, .text = tr("Search"), .icon = ICON_MAGNIFYING_GLASS},
		{.kind = SHEET_ROW_ACTION, .text = tr("Import from file"), .icon = ICON_FOLDER_SIMPLE},
	};
	sheet_open_rows(tr("Add a podcast"), options, 2, on_add_choice, NULL);
}

static void show(intptr_t arg, int32_t scroll_y) {
	(void)arg;
	refresh();
	vlist_scroll_to(s.list, scroll_y);
}

static int32_t scroll_y(void) {
	return vlist_scroll_y(s.list);
}

static void now_playing_changed(void) {
	if (visible() && s.card_h) refresh_play_button();
}

static void art_ready(void) {
	vlist_rebind(s.list);
	if (s.card_h) bind_card_art();
}

/* A place was saved, or an episode marked: the card, and the shows' lines. */
static void book_saved(void) {
	if (visible()) refresh();
}

static void appearance_changed(void) {
	if (s.card_h) bind_card_art(); /* its corners were blended into the old card colour */
}

void podcasts_create(void) {
	lv_obj_t *root = nav_make_root();
	s.scr = (nav_screen_t){
		.root = root,
		.show = show,
		.scroll_y = scroll_y,
		.now_playing_changed = now_playing_changed,
		.art_ready = art_ready,
		.book_saved = book_saved,
		.play_state_changed = now_playing_changed, /* the card's play button */
	};
	s.header = nav_header(root, tr("Podcasts"), true);
	nav_header_set_large_title(s.header, true);
	nav_header_set_right(s.header, 2 * KIT_BAR_TARGET);
	kit_icon_button(s.header, ICON_ARROWS_CLOCKWISE, 480 - 2 * KIT_BAR_TARGET, 0, on_refresh, NULL);
	kit_icon_button(s.header, ICON_PLUS, 480 - KIT_BAR_TARGET, 0, on_add, NULL);
	s.status = kit_label(s.header, type_secondary, ROLE_TEXT_DIM, STATUS_W);
	lv_obj_set_style_text_align(s.status, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_align(s.status, LV_ALIGN_CENTER, 0, 0);
	lv_obj_add_flag(s.status, LV_OBJ_FLAG_HIDDEN);
	s.body = rows_body(root);
	contcard_create(&s.card, root, on_card, on_card_hold);
	layout(0, false);
	pod_listen(pod_changed);
	style_listen(appearance_changed);
	nav_register(SCR_PODCASTS, &s.scr);
}
