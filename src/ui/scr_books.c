#include "src/ui/scr_books.h"

#include <stdio.h>
#include <string.h>

#include "src/core/lang.h"
#include "src/core/prefs.h"
#include "src/library/text.h"
#include "src/ui/azstrip.h"
#include "src/ui/bookhold.h"
#include "src/ui/bookload.h"
#include "src/ui/bookprog.h"
#include "src/ui/contcard.h"
#include "src/ui/emptypage.h"
#include "src/ui/fmt.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/kit.h"
#include "src/ui/nav.h"
#include "src/ui/rowcache.h"
#include "src/ui/rows.h"
#include "src/ui/segtabs.h"
#include "src/ui/sheet.h"
#include "src/ui/sortsheet.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"
#include "src/ui/vlist.h"

#define BAND_H 48 /* the "Unfinished" label's band under the card */
#define FINISHED_H KIT_ROW_TEXT_H /* the "Finished" row after the books */
#define SEG_H SEGTABS_H /* the Books / Authors / Series tabs */
#define SEG_GAP 16 /* above the tabs */
#define SEG_BELOW 8 /* between the tabs and the first row, which has room of its own over its texts */
#define SEG_BELOW_GRID SEG_GAP /* and the first covers, which have none */
#define STATE_SEP '\x1f' /* an author's or a series' page state: the key, this, the name */
#define NOTHING_H 156 /* the note and its button when no book is what the filter shows */
#define NOTHING_BTN_Y 68
#define NOTHING_BTN_W 260

enum { TAB_BOOKS, TAB_AUTHORS, TAB_SERIES };
enum { VIEW_GRID, VIEW_LIST, VIEW_AUTHORS, VIEW_SERIES };

/* The sort button's sheet: the sorts, then which books show. */
#define SORTS 4
#define SHOWS 4
enum { R_SORT0, R_SHOW = R_SORT0 + SORTS, R_SHOW0, R_COUNT = R_SHOW0 + SHOWS };

static const struct {
	const char *pref, *label;
	lib_book_sort_t sort;
} sorts[SORTS] = {
	{"title", TR_MARK("Title"), LIB_BOOK_SORT_TITLE},
	{"author", TR_MARK("Author"), LIB_BOOK_SORT_AUTHOR},
	{"played", TR_MARK("Recently played"), LIB_BOOK_SORT_PLAYED},
	{"added", TR_MARK("Recently added"), LIB_BOOK_SORT_ADDED},
};

static const struct {
	const char *pref, *label;
	lib_book_show_t show;
} shows[SHOWS] = {
	{"all", TR_MARK("Unfinished"), LIB_BOOKS_UNFINISHED},
	{"begun", TR_MARK("In progress"), LIB_BOOKS_BEGUN},
	{"new", TR_MARK("Not started"), LIB_BOOKS_NEW},
	{"finished", TR_MARK("Finished"), LIB_BOOKS_FINISHED},
};

/* One of the two views: a body and its vlist. The header scrolls with the list (the large title, the card
 * and the "Unfinished" band), so each list has its own; the one card moves between them. So does the
 * "Finished" row, in the list's scroller after its last row. */
typedef struct {
	lv_obj_t *body;
	vlist_t *list;
	lv_obj_t *finished, *nothing; /* nothing: the note (its first child) and a button */
	emptypage_t none; /* in the header, with no books */
	int32_t header_h, tabs_y; /* tabs_y: the scroll at which the tabs reach the top */
} view_t;

static struct {
	nav_screen_t scr;
	view_t grid, list, auth, ser;
	lv_obj_t *header, *toggle, *toggle_label, *sort_button;
	rowcache_t *cache, *acache, *scache;
	int tab;
	int sort, show; /* indexes into sorts and shows */
	int laid_show; /* as the lists' headers were made for */
	contcard_t card;
	int32_t card_h; /* the card's height in the lists' headers; 0: it does not show */
	lib_book_t book;
	bool grid_shown, empty, authors_shown, series_shown;
	size_t count; /* the books listed */
	size_t authors, series; /* the Authors and Series tabs' counts, as refresh_card read them */
} s;

static view_t *active(void) {
	if (s.tab == TAB_AUTHORS) return &s.auth;
	if (s.tab == TAB_SERIES) return &s.ser;
	return s.grid_shown ? &s.grid : &s.list;
}

static size_t shelf_count(lib_shelf_t shelf) {
	return ui_library() ? library_shelf_count(ui_library(), shelf) : 0;
}

static size_t fetch(void *ud, size_t offset, size_t limit, void *out) {
	(void)ud;
	return ui_library() ? library_books_of(ui_library(), sorts[s.sort].sort, shows[s.show].show, offset, limit, out) : 0;
}

/* ---- the book rows, shared with the Finished page ---------------------------------------------- */

static void play(const lib_book_t *b) {
	if (b && ui_actions() && ui_actions()->play_book) ui_actions()->play_book(b->key);
}

/* The book of a row or a cell (the event's target). */
static const lib_book_t *row_book(lv_event_t *e) {
	return rowcache_get(lv_event_get_user_data(e), vlist_index_of(lv_event_get_current_target(e)));
}

static const lib_book_t *cell_book(lv_event_t *e) {
	lv_obj_t *cell = lv_event_get_current_target(e);
	lv_obj_t *row = lv_obj_get_parent(cell);
	return rowcache_get(lv_event_get_user_data(e), vlist_index_of(row) * 2 + (size_t)lv_obj_get_index(cell));
}

static void on_tap(lv_event_t *e) {
	play(row_book(e));
}

static void on_cell_tap(lv_event_t *e) {
	play(cell_book(e));
}

static void on_hold(lv_event_t *e) {
	bookhold_open(row_book(e));
}

static void on_cell_hold(lv_event_t *e) {
	bookhold_open(cell_book(e));
}

/* A tap plays the book (SHORT_CLICKED: LVGL sends CLICKED after a hold too); a hold opens its sheet. */

/* A book row's width (narrower beside the fast-scroll bar) is the Finished row's too, so its count and caret keep to
 * the books' right edge and the bar's column stays the bar's. The Finished page's list has no such row. */
static void size_nav_row(lv_obj_t *o, int32_t w) {
	if (o && lv_obj_get_style_width(o, LV_PART_MAIN) != w) lv_obj_set_width(o, w);
}

static void book_row_size(lv_event_t *e) {
	lv_obj_t *r = lv_event_get_target(e), *scroller = lv_obj_get_parent(r);
	int32_t w = lv_obj_get_width(r);
	if (w <= 0) return;
	view_t *views[2] = {&s.grid, &s.list};
	for (int i = 0; i < 2; i++) {
		view_t *v = views[i];
		if (!v->list || vlist_scroller(v->list) != scroller) continue;
		size_nav_row(v->finished, w);
	}
}

lv_obj_t *books_make_row(void *cache, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_book(NULL, parent);
	lv_obj_add_event_cb(r, book_row_size, LV_EVENT_SIZE_CHANGED, NULL);
	lv_obj_add_event_cb(r, on_tap, LV_EVENT_SHORT_CLICKED, cache);
	lv_obj_add_event_cb(r, on_hold, LV_EVENT_LONG_PRESSED, cache);
	return r;
}

lv_obj_t *books_make_lead_row(void *cache, lv_obj_t *parent) {
	return books_make_row(cache, parent);
}

lv_obj_t *books_make_pair(void *cache, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_book_pair(NULL, parent);
	for (int c = 0; c < 2; c++) {
		lv_obj_add_event_cb(lv_obj_get_child(r, c), on_cell_tap, LV_EVENT_SHORT_CLICKED, cache);
		lv_obj_add_event_cb(lv_obj_get_child(r, c), on_cell_hold, LV_EVENT_LONG_PRESSED, cache);
	}
	return r;
}

static const userdata_book_t *saved_of(const lib_book_t *b, userdata_book_t *buf) {
	return ui_userdata() && userdata_book_get(ui_userdata(), b->key, buf) ? buf : NULL;
}

void books_bind_row(void *cache, lv_obj_t *row, size_t index) {
	const lib_book_t *b = rowcache_get(cache, index);
	if (!b) {
		rows_clear(row);
		return;
	}
	userdata_book_t saved;
	rows_bind_book(row, b, saved_of(b, &saved));
}

void books_bind_lead_row(void *cache, lv_obj_t *row, size_t index) {
	const lib_book_t *b = rowcache_get(cache, index);
	if (!b) {
		rows_clear(row);
		return;
	}
	char lead[48];
	lib_series_lead(b->series_part, lead, sizeof lead);
	userdata_book_t saved;
	rows_bind_book_lead(row, b, saved_of(b, &saved), lead);
}

void books_bind_pair(void *cache, lv_obj_t *row, size_t index) {
	for (int c = 0; c < 2; c++) {
		const lib_book_t *b = rowcache_get(cache, index * 2 + (size_t)c);
		userdata_book_t saved;
		rows_bind_book_cell(row, c, b, b ? saved_of(b, &saved) : NULL);
	}
}

/* ---- the Audiobooks page ------------------------------------------------------------------------ */

/* Only the card's book controls this button, even while music is playing. */
static bool card_is_current(void) {
	return ui_playing_path()[0] && strcmp(ui_playing_book(), s.book.key) == 0;
}

static void refresh_play_button(void) {
	contcard_set_playing(&s.card, card_is_current() && ui_is_playing());
}

static void on_card(lv_event_t *e) {
	(void)e;
	const ui_actions_t *a = ui_actions();
	if (!a) return;
	if (card_is_current()) {
		if (a->playpause) a->playpause();
	} else if (a->play_book) {
		a->play_book(s.book.key);
	}
}

static void on_card_hold(lv_event_t *e) {
	(void)e;
	if (s.card_h) bookhold_open(&s.book);
}

/* The card goes into the shown view's header, under the large title. */
static void place_card(void) {
	if (!s.card_h) return;
	lv_obj_set_parent(s.card.card, vlist_header(active()->list));
	lv_obj_set_pos(s.card.card, CONTCARD_X, CONTCARD_Y);
}

static void on_finished(lv_event_t *e) {
	(void)e;
	nav_go(SCR_FINISHED, 0);
}

/* ---- the Authors and Series tabs' rows --------------------------------------------------------- */

static size_t author_fetch(void *ud, size_t offset, size_t limit, void *out) {
	(void)ud;
	return ui_library() ? library_book_authors(ui_library(), offset, limit, out) : 0;
}

static size_t series_fetch(void *ud, size_t offset, size_t limit, void *out) {
	(void)ud;
	return ui_library() ? library_book_series(ui_library(), offset, limit, out) : 0;
}

static void open_state(screen_id_t id, const char *key, const char *name) {
	char state[64 + 128 + 2];
	snprintf(state, sizeof state, "%s%c%s", key, STATE_SEP, name);
	nav_go_state(id, 0, state);
}

static void on_author_row(lv_event_t *e) {
	const lib_book_author_t *a = rowcache_get(s.acache, vlist_index_of(lv_event_get_current_target(e)));
	if (a) open_state(SCR_BOOK_AUTHOR, a->key, a->name);
}

static void on_series_row(lv_event_t *e) {
	const lib_book_series_t *b = rowcache_get(s.scache, vlist_index_of(lv_event_get_current_target(e)));
	if (b) open_state(SCR_BOOK_SERIES, b->key, b->name);
}

#define CARET_GAP 8

/* An author row's name and count end short of its caret. */
static void author_size(lv_event_t *e) {
	static int32_t caret_w;
	lv_obj_t *r = lv_event_get_target(e);
	if (!caret_w) caret_w = lv_text_get_width(ICON_CARET_RIGHT, (uint32_t)strlen(ICON_CARET_RIGHT), &icons_r24, 0);
	for (int32_t c = 1; c <= 2; c++) {
		lv_obj_t *l = lv_obj_get_child(r, c);
		int32_t w = lv_obj_get_width(r) - KIT_MARGIN - caret_w - CARET_GAP - lv_obj_get_style_x(l, 0);
		if (w > 0 && lv_obj_get_style_width(l, 0) != w) lv_obj_set_width(l, w);
	}
}

static lv_obj_t *make_author_row(void *ud, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_text(ud, parent);
	lv_obj_add_event_cb(r, on_author_row, LV_EVENT_SHORT_CLICKED, NULL);
	lv_obj_add_event_cb(r, author_size, LV_EVENT_SIZE_CHANGED, NULL);
	lv_obj_t *caret = kit_icon(r, &icons_r24, ICON_CARET_RIGHT, ROLE_TEXT_FAINT);
	lv_obj_align(caret, LV_ALIGN_RIGHT_MID, -KIT_MARGIN, 0);
	return r;
}

static void bind_author_row(void *ud, lv_obj_t *row, size_t index) {
	(void)ud;
	const lib_book_author_t *a = rowcache_get(s.acache, index);
	if (!a) {
		rows_clear(row);
		return;
	}
	char line[64];
	snprintf(line, sizeof line, trn("%d book", "%d books", (long)a->books), (int)a->books);
	char shown[128];
	rows_bind(row, NULL, fmt_shown_name(a->name, shown, sizeof shown), ROLE_TEXT, line, NULL);
}

#define BAR_CHILD 5 /* the book row's progress bar, which a series row has no use for */

static lv_obj_t *make_series_row(void *ud, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_book(ud, parent);
	lv_obj_add_flag(lv_obj_get_child(r, BAR_CHILD), LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(r, on_series_row, LV_EVENT_SHORT_CLICKED, NULL);
	return r;
}

static void bind_series_row(void *ud, lv_obj_t *row, size_t index) {
	(void)ud;
	const lib_book_series_t *b = rowcache_get(s.scache, index);
	if (!b) {
		rows_clear(row);
		return;
	}
	lib_album_t a;
	memset(&a, 0, sizeof a);
	snprintf(a.cover, sizeof a.cover, "%s", b->cover);
	rows_art_bind(lv_obj_get_child(row, 0), &a);
	char count[64], line[300];
	snprintf(count, sizeof count, trn("%d book", "%d books", (long)b->books), (int)b->books);
	char shown[128];
	if (b->author[0]) snprintf(line, sizeof line, "%s \xc2\xb7 %s", fmt_shown_name(b->author, shown, sizeof shown), count);
	else snprintf(line, sizeof line, "%s", count);
	rows_bind(row, NULL, b->name, ROLE_TEXT, line, NULL);
}

static void on_author_label(void *ud, size_t row, char *buf, size_t cap) {
	(void)ud;
	const lib_book_author_t *a = rowcache_get(s.acache, row);
	snprintf(buf, cap, "%s", a ? a->name : "");
}

static void on_series_label(void *ud, size_t row, char *buf, size_t cap) {
	(void)ud;
	const lib_book_series_t *b = rowcache_get(s.scache, row);
	snprintf(buf, cap, "%s", b ? b->name : "");
}

static void show_view(void);
static void refresh(void);
static void choose(int sort, int show);

static void clear_filter(void *ud) {
	(void)ud;
	choose(s.sort, 0);
}

/* The button goes with its list as that is made again: not in its own event. */
static void on_show_unfinished(lv_event_t *e) {
	(void)e;
	lv_async_call(clear_filter, NULL);
}

static void switch_tab(int tab) {
	if (tab == s.tab) return;
	int32_t y = vlist_scroll_y(active()->list), top = active()->tabs_y;
	s.tab = tab;
	show_view();
	refresh();
	vlist_scroll_to(active()->list, y < top ? y : top); /* the tabs stay where they were, or higher */
}

/* The tabs shown, by their place in the bar. */
static int bar_tabs[3];

static void on_tab(int i) {
	switch_tab(bar_tabs[i]);
}

/* The segmented control: Books, then Authors and Series while the library has them; the view's own tab selected. */
static void make_tabs(lv_obj_t *header, int32_t y, int selected) {
	const char *names[3];
	int n = 0, sel = 0;
	bar_tabs[n] = TAB_BOOKS;
	names[n++] = tr("Books");
	if (s.authors_shown) {
		if (selected == TAB_AUTHORS) sel = n;
		bar_tabs[n] = TAB_AUTHORS;
		names[n++] = tr("Authors");
	}
	if (s.series_shown) {
		if (selected == TAB_SERIES) sel = n;
		bar_tabs[n] = TAB_SERIES;
		names[n++] = tr("Series");
	}
	segtabs_select(segtabs_create(header, CONTCARD_X, y, CONTCARD_W, names, n, on_tab), sel);
}

enum { NAV_NAME, NAV_CARET, NAV_COUNT }; /* a nav row's children */

lv_obj_t *books_nav_row(lv_obj_t *parent, const char *name, int32_t y, lv_event_cb_t cb) {
	lv_obj_t *r = lv_obj_create(parent);
	lv_obj_remove_style_all(r);
	lv_obj_set_size(r, 480, KIT_ROW_TEXT_H);
	lv_obj_set_y(r, y);
	style_press_only(r, ROLE_SURFACE);
	lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *label = kit_label(r, type_body, ROLE_TEXT, 240);
	lv_label_set_text(label, name);
	lv_obj_align(label, LV_ALIGN_LEFT_MID, KIT_MARGIN, 0);
	lv_obj_t *caret = kit_icon(r, &icons_r24, ICON_CARET_RIGHT, ROLE_TEXT_FAINT);
	lv_obj_align(caret, LV_ALIGN_RIGHT_MID, -KIT_MARGIN, 0);
	lv_obj_update_layout(caret); /* its width, to place the count */
	lv_obj_t *count = kit_label(r, type_secondary, ROLE_TEXT_DIM, 120);
	lv_obj_set_style_text_align(count, LV_TEXT_ALIGN_RIGHT, 0);
	lv_obj_align(count, LV_ALIGN_RIGHT_MID, -KIT_MARGIN - lv_obj_get_width(caret) - 8, 0);
	return r;
}

void books_nav_row_set(lv_obj_t *row, size_t count, bool shown) {
	char text[24];
	snprintf(text, sizeof text, "%zu", count);
	lv_label_set_text(lv_obj_get_child(row, NAV_COUNT), text);
	if (shown) lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
	else lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
}

/* "Finished" in the list's scroller after its last row, and the note where the rows would be; hidden. */
static void make_finished_row(view_t *v) {
	v->finished = books_nav_row(vlist_scroller(v->list), tr("Finished"), 0, on_finished);
	lv_obj_add_flag(v->finished, LV_OBJ_FLAG_HIDDEN);
	lv_obj_t *n = v->nothing = lv_obj_create(vlist_scroller(v->list));
	lv_obj_remove_style_all(n);
	lv_obj_set_size(n, 480, NOTHING_H);
	lv_obj_set_y(n, v->header_h);
	lv_obj_remove_flag(n, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(n, LV_OBJ_FLAG_HIDDEN);
	lv_obj_set_pos(kit_label(n, type_body, ROLE_TEXT_DIM, 480 - 2 * KIT_MARGIN), KIT_MARGIN, 16);
	kit_button(n, KIT_BUTTON_SECONDARY, NULL, tr("Show unfinished"), KIT_MARGIN, NOTHING_BTN_Y, NOTHING_BTN_W, on_show_unfinished, NULL);
}

/* The cover grid's fast-scroll bubble: the place of the top row's first book. */
static void on_grid_label(void *ud, size_t row, char *buf, size_t cap) {
	(void)ud;
	fmt_place(buf, cap, row * 2 + 1, s.count);
}

/* No books: looking for some, or how to add them. */
static void say_empty(view_t *v) {
	emptypage_say_t say;
	emptypage_library(EMPTY_BOOKS, &say);
	emptypage_show(&v->none, vlist_header(v->list), KIT_LARGE_TITLE_H, EMPTYPAGE_TITLE_H, &say);
}

/* A view's list with its scrolling header: the large title, the Continue card (card: its height, 0 none), then the tabs while
 * the library has authors or series (else what the list shows under the card), or, with no books, how to add some. */
static void make_view(view_t *v, int kind, int32_t card, bool empty, bool authors, bool series) {
	bool tabs = !empty && (authors || series);
	int32_t below = card ? CONTCARD_Y + card : KIT_LARGE_TITLE_H, header_h;
	v->tabs_y = tabs ? below + SEG_GAP : 0;
	if (tabs) header_h = v->tabs_y + SEG_H + (kind == VIEW_GRID ? SEG_BELOW_GRID : SEG_BELOW);
	else header_h = below + (card ? BAND_H : 0) + (empty ? EMPTYPAGE_TITLE_H : 0);
	vlist_t *list;
	if (kind == VIEW_GRID) list = vlist_create(v->body, ROWS_BOOK_GRID_H, header_h, books_make_pair, books_bind_pair, s.cache);
	else if (kind == VIEW_LIST) list = vlist_create(v->body, KIT_ROW_BOOK_H, header_h, books_make_row, books_bind_row, s.cache);
	else if (kind == VIEW_AUTHORS) list = vlist_create(v->body, KIT_ROW_H, header_h, make_author_row, bind_author_row, NULL);
	else list = vlist_create(v->body, KIT_ROW_BOOK_H, header_h, make_series_row, bind_series_row, NULL);
	v->list = list;
	v->finished = v->nothing = NULL;
	v->header_h = header_h;
	if (kind == VIEW_GRID) vlist_set_fastscroll_overlay(list, true, azstrip_autohide()); /* on the covers, as Albums' strip */
	vlist_set_fastscroll(list, kind == VIEW_GRID ? on_grid_label : kind == VIEW_AUTHORS ? on_author_label
							   : kind == VIEW_SERIES ? on_series_label : NULL, NULL);
	if (kind == VIEW_GRID || kind == VIEW_LIST) make_finished_row(v);
	lv_obj_t *header = vlist_header(list);
	kit_large_title(header, tr("Audiobooks"), 0);
	if (tabs) make_tabs(header, v->tabs_y, kind == VIEW_AUTHORS ? TAB_AUTHORS : kind == VIEW_SERIES ? TAB_SERIES : TAB_BOOKS);
	else if (card) kit_section_label(header, tr(shows[s.show].label), KIT_MARGIN, below + BAND_H - lv_font_get_line_height(type_caption) - 8);
	if (empty) say_empty(v);
}

static void make_list(view_t *v, bool grid, int32_t card, bool empty, bool authors, bool series) {
	make_view(v, grid ? VIEW_GRID : VIEW_LIST, card, empty, authors, series);
}

/* The books' rows (or that the filter leaves none), then the "Finished" row while any book is
 * finished and no filter is on. */
static void set_count(void) {
	view_t *v = active();
	if (v == &s.auth || v == &s.ser) {
		vlist_set_bottom_extra(v->list, 0);
		vlist_set_count(v->list, v == &s.auth ? s.authors : s.series);
		return;
	}
	lib_book_show_t which = shows[s.show].show;
	size_t n = ui_library() ? library_books_count_of(ui_library(), which) : 0, rows = s.grid_shown ? (n + 1) / 2 : n;
	size_t finished = which == LIB_BOOKS_UNFINISHED ? shelf_count(LIB_SHELF_FINISHED) : 0;
	bool nothing = n == 0 && !s.empty && which != LIB_BOOKS_UNFINISHED;
	s.count = n;
	if (nothing) lv_label_set_text(lv_obj_get_child(v->nothing, 0), which == LIB_BOOKS_BEGUN ? tr("No books in progress") :
		which == LIB_BOOKS_NEW ? tr("No books left to start") : tr("No finished books"));
	lv_obj_set_flag(v->nothing, LV_OBJ_FLAG_HIDDEN, !nothing);
	vlist_set_bottom_extra(v->list, nothing ? NOTHING_H : finished ? FINISHED_H : 0);
	vlist_set_count(v->list, rows);
	if (finished) {
		books_nav_row_set(v->finished, finished, true);
		lv_obj_set_y(v->finished, v->header_h + (int32_t)rows * (s.grid_shown ? ROWS_BOOK_GRID_H : KIT_ROW_BOOK_H));
	} else {
		lv_obj_add_flag(v->finished, LV_OBJ_FLAG_HIDDEN);
	}
}

/* Only the view in use is visible, and the top bar's hairline follows its scroll. The grid's list (its
 * pool of 312 px rows is the larger) is made the first time the grid is shown: a user who stays in the
 * list never pays for it. */
static void show_view(void) {
	view_t *v = active();
	if (!v->list) {
		int kind = v == &s.grid ? VIEW_GRID : v == &s.list ? VIEW_LIST : v == &s.auth ? VIEW_AUTHORS : VIEW_SERIES;
		make_view(v, kind, s.card_h, s.empty, s.authors_shown, s.series_shown);
	}
	view_t *all[4] = {&s.grid, &s.list, &s.auth, &s.ser};
	for (int i = 0; i < 4; i++) {
		if (all[i] == v) lv_obj_remove_flag(all[i]->body, LV_OBJ_FLAG_HIDDEN);
		else lv_obj_add_flag(all[i]->body, LV_OBJ_FLAG_HIDDEN);
	}
	lv_obj_set_flag(s.toggle, LV_OBJ_FLAG_HIDDEN, s.tab != TAB_BOOKS);
	lv_obj_set_flag(s.sort_button, LV_OBJ_FLAG_HIDDEN, s.tab != TAB_BOOKS);
	sortsheet_set_dot(s.sort_button, shows[s.show].show != LIB_BOOKS_UNFINISHED);
	place_card();
	if (s.grid.list) vlist_set_fastscroll_overlay(s.grid.list, true, azstrip_autohide()); /* the pref may have changed */
	nav_header_track(s.header, vlist_scroller(active()->list));
	lv_label_set_text(s.toggle_label, s.grid_shown ? ICON_LIST : ICON_SQUARES_FOUR); /* the view it switches to */
}

/* Rebuild the lists only when their header changes (the card appears or goes, the books come or go, the filter, or the Authors or Series tab). */
static void layout(int32_t card, bool empty, bool authors, bool series) {
	if (card == s.card_h && empty == s.empty && authors == s.authors_shown && series == s.series_shown &&
		s.show == s.laid_show)
		return;
	int32_t y = active()->list ? vlist_scroll_y(active()->list) : 0;
	/* The card lives in a list's header: out to the page root before that goes. */
	lv_obj_set_parent(s.card.card, lv_obj_get_parent(s.grid.body));
	lv_obj_add_flag(s.card.card, LV_OBJ_FLAG_HIDDEN);
	/* The Finished rows go with their lists; a row resized while its list goes must not reach them. */
	s.grid.finished = s.list.finished = s.grid.nothing = s.list.nothing = NULL;
	vlist_destroy(s.grid.list); /* made again by show_view when shown */
	vlist_destroy(s.list.list);
	vlist_destroy(s.auth.list);
	vlist_destroy(s.ser.list);
	s.grid.list = s.list.list = s.auth.list = s.ser.list = NULL;
	s.card_h = card;
	s.empty = empty;
	s.authors_shown = authors;
	s.series_shown = series;
	s.laid_show = s.show;
	show_view();
	set_count();
	vlist_scroll_to(active()->list, y);
}

/* The chapter line: the saved file's title for a book of several files (its file name without the
 * extension when the library does not know it), else the author. */
static void chapter_line(const userdata_book_t *saved, char *out, size_t cap) {
	library_t *lib = ui_library();
	char shown[128];
	snprintf(out, cap, "%s", fmt_shown_name(s.book.author, shown, sizeof shown));
	if (s.book.files <= 1 || !lib || !saved->file[0]) return;
	char path[1100];
	lib_track_t t;
	snprintf(path, sizeof path, "%s/%s", library_root(lib), saved->file);
	if (library_track_by_path(lib, path, &t) && t.title[0]) {
		snprintf(out, cap, "%s", t.title);
		return;
	}
	const char *name = strrchr(saved->file, '/');
	name = name ? name + 1 : saved->file;
	const char *dot = strrchr(name, '.');
	snprintf(out, cap, "%.*s", (int)(dot && dot != name ? (size_t)(dot - name) : strlen(name)), name);
}

static void refresh_card(void) {
	library_t *lib = ui_library();
	char key[512];
	userdata_book_t saved;
	bool show = bookload_latest(lib, key, sizeof key, &saved, &s.book);
	s.authors = lib ? library_book_author_count(lib) : 0; /* once a refresh: layout and set_count read them */
	s.series = lib ? library_book_series_count(lib) : 0;
	bool empty = !lib || library_book_count(lib) == 0;
	if (empty || (s.tab == TAB_AUTHORS && !s.authors) || (s.tab == TAB_SERIES && !s.series)) s.tab = TAB_BOOKS; /* its tab went */
	if (show) {
		uint64_t done, total;
		char left[64], chapter[160], title[sizeof s.book.title];
		bookload_progress(lib, &s.book, &saved, &done, &total);
		bookprog_time(left, sizeof left, done, total, &saved);
		chapter_line(&saved, chapter, sizeof chapter);
		contcard_set(&s.card, fmt_book_title(s.book.title, title, sizeof title), chapter, left, done, total);
	}
	layout(show ? CONTCARD_H : 0, empty, s.authors > 0, s.series > 0);
	if (show) {
		rows_art_bind_book(s.card.art, &s.book);
		refresh_play_button();
	}
	lv_obj_set_flag(s.card.card, LV_OBJ_FLAG_HIDDEN, !show);
}

static void refresh(void) {
	rowcache_clear(s.cache);
	rowcache_clear(s.acache);
	rowcache_clear(s.scache);
	refresh_card();
	set_count();
	if (s.empty) say_empty(active()); /* a scan started or ended, or the folder is another */
}

/* Keep the same book in view when changing layout. */
static void on_toggle(lv_event_t *e) {
	(void)e;
	vlist_place_t place = vlist_place(active()->list, s.grid_shown ? 2 : 1);
	s.grid_shown = !s.grid_shown;
	prefs_set("books.view", s.grid_shown ? "grid" : "list");
	show_view();
	refresh();
	vlist_restore_place(active()->list, s.grid_shown ? 2 : 1, place);
}

static void choose(int sort, int show) {
	if (sort == s.sort && show == s.show) return;
	if (sort != s.sort) prefs_set("books.sort", sorts[sort].pref);
	if (show != s.show) prefs_set("books.show", shows[show].pref);
	s.sort = sort;
	s.show = show;
	/* A different list, from its top: the tabs stay where they were, or higher. */
	int32_t y = vlist_scroll_y(active()->list);
	show_view();
	refresh();
	vlist_scroll_to(active()->list, LV_MIN(y, active()->tabs_y));
}

static void on_sheet(void *ud, int choice) {
	(void)ud;
	if (choice >= R_SORT0 && choice < R_SORT0 + SORTS) choose(choice - R_SORT0, s.show);
	else if (choice >= R_SHOW0 && choice < R_SHOW0 + SHOWS) choose(s.sort, choice - R_SHOW0);
	else if (choice == R_SHOW) choose(s.sort, 0);
	else return;
	sortsheet_select(R_SORT0, SORTS, s.sort);
	sortsheet_select(R_SHOW0, SHOWS, s.show);
	sheet_set_checked(R_SHOW, s.show != 0);
}

static void on_sort(lv_event_t *e) {
	sheet_row_t rows[R_COUNT] = {[R_SHOW] = sortsheet_filters(s.show != 0)};
	for (int i = 0; i < SORTS; i++)
		rows[R_SORT0 + i] = (sheet_row_t){.kind = SHEET_ROW_CHECK, .text = tr(sorts[i].label), .checked = i == s.sort};
	for (int i = 0; i < SHOWS; i++)
		rows[R_SHOW0 + i] = (sheet_row_t){.kind = SHEET_ROW_CHECK, .text = tr(shows[i].label), .checked = i == s.show};
	sheet_pop_from(lv_event_get_current_target_obj(e));
	sheet_set_keep_open();
	sheet_open_rows(tr("Sort by"), rows, R_COUNT, on_sheet, NULL);
}

static void show(intptr_t arg, int32_t scroll_y) {
	(void)arg;
	const char *sort = prefs_get("books.sort", ""), *which = prefs_get("books.show", "");
	s.sort = s.show = 0;
	for (int i = 0; i < SORTS; i++)
		if (strcmp(sort, sorts[i].pref) == 0) s.sort = i;
	for (int i = 0; i < SHOWS; i++)
		if (strcmp(which, shows[i].pref) == 0) s.show = i;
	s.grid_shown = strcmp(prefs_get("books.view", "list"), "grid") == 0; /* anything else is the list */
	show_view();
	refresh();
	vlist_scroll_to(active()->list, scroll_y);
}

static int32_t scroll_y(void) {
	return vlist_scroll_y(active()->list);
}

static void library_changed(void) {
	if (!lv_obj_has_flag(s.scr.root, LV_OBJ_FLAG_HIDDEN)) refresh();
}

/* The saved place moved as a book played, paused or ended: one that ended, or began again, changes shelf. */
static void book_saved(void) {
	if (!lv_obj_has_flag(s.scr.root, LV_OBJ_FLAG_HIDDEN)) refresh();
}

static void art_ready(void) {
	vlist_rebind(active()->list);
	if (s.card_h) rows_art_bind_book(s.card.art, &s.book);
}

static void now_playing_changed(void) {
	if (!lv_obj_has_flag(s.scr.root, LV_OBJ_FLAG_HIDDEN)) refresh_play_button();
}

/* An appearance switch changes what the card is drawn on: its art's corners are rounded against the
 * new colour (the lists' rows are bound again by rows.c). */
static void appearance_changed(void) {
	if (s.card_h) rows_art_bind_book(s.card.art, &s.book);
}

void books_create(void) {
	lv_obj_t *root = nav_make_root();
	s.scr = (nav_screen_t){
		.root = root,
		.show = show,
		.scroll_y = scroll_y,
		.library_changed = library_changed,
		.now_playing_changed = now_playing_changed,
		.art_ready = art_ready,
		.book_saved = book_saved,
		.play_state_changed = now_playing_changed, /* the card's play button */
	};
	s.header = nav_header(root, tr("Audiobooks"), true);
	nav_header_set_large_title(s.header, true);
	nav_header_set_right(s.header, 2 * KIT_BAR_TARGET); /* as Albums: the toggle, then sort */
	s.toggle = kit_icon_button(s.header, ICON_SQUARES_FOUR, 480 - 2 * KIT_BAR_TARGET, 0, on_toggle, NULL);
	s.sort_button = sortsheet_button(s.header, 480 - KIT_BAR_TARGET, on_sort, NULL);
	s.toggle_label = lv_obj_get_child(s.toggle, 0);
	s.cache = rowcache_create(sizeof(lib_book_t), 32, 4, fetch, NULL);
	s.acache = rowcache_create(sizeof(lib_book_author_t), 32, 4, author_fetch, NULL);
	s.scache = rowcache_create(sizeof(lib_book_series_t), 32, 4, series_fetch, NULL);
	s.grid.body = rows_body(root);
	s.list.body = rows_body(root);
	s.auth.body = rows_body(root);
	s.ser.body = rows_body(root);
	make_list(&s.list, false, 0, false, false, false);
	contcard_create(&s.card, root, on_card, on_card_hold);
	style_listen(appearance_changed);
	show_view();
	nav_register(SCR_BOOKS, &s.scr);
}
