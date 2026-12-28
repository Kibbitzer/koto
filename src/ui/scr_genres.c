#include "src/ui/scr_genres.h"

#include <stdio.h>
#include <string.h>

#include "src/core/lang.h"
#include "src/core/prefs.h"
#include "src/ui/emptypage.h"
#include "src/ui/fmt.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/kit.h"
#include "src/ui/nav.h"
#include "src/ui/rowcache.h"
#include "src/ui/rows.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"
#include "src/ui/vlist.h"

static struct {
	nav_screen_t scr;
	vlist_t *list;
	rowcache_t *cache;
	emptypage_t none; /* the library has no genre tags (or no music) */
	const char *pref; /* the preference this visit picks */
} s = {.pref = "albums.genre"};

/* Row 0 is "All genres"; row i is genre i - 1. */
static size_t fetch(void *ud, size_t offset, size_t limit, void *out) {
	(void)ud;
	return ui_library() ? library_genres(ui_library(), offset, limit, out) : 0;
}

static void on_tap(lv_event_t *e) {
	size_t i = vlist_index_of(lv_event_get_current_target(e));
	const lib_genre_t *g = i ? rowcache_get(s.cache, i - 1) : NULL;
	if (i && !g) return;
	prefs_set(s.pref, g ? g->key : "");
	nav_back();
}

static lv_obj_t *make_row(void *ud, lv_obj_t *parent) {
	lv_obj_t *r = rows_make_text(ud, parent);
	lv_obj_add_event_cb(r, on_tap, LV_EVENT_CLICKED, NULL);
	return r;
}

static void bind_row(void *ud, lv_obj_t *row, size_t index) {
	(void)ud;
	const char *saved = prefs_get(s.pref, "");
	if (index == 0) {
		rows_bind(row, NULL, tr("All genres"), *saved ? ROLE_TEXT : ROLE_ACCENT, "", NULL);
		return;
	}
	const lib_genre_t *g = rowcache_get(s.cache, index - 1);
	if (!g) {
		rows_clear(row);
		return;
	}
	char line[64];
	fmt_albums(line, sizeof line, (size_t)g->albums);
	rows_bind(row, NULL, g->name, strcmp(saved, g->key) == 0 ? ROLE_ACCENT : ROLE_TEXT, line, NULL);
}

static void refresh(void) {
	rowcache_clear(s.cache);
	size_t genres = ui_library() ? library_genre_count(ui_library()) : 0;
	vlist_set_count(s.list, 1 + genres);
	if (genres) {
		emptypage_hide(&s.none);
		return;
	}
	lib_counts_t c = {0};
	if (ui_library()) library_counts(ui_library(), &c);
	emptypage_say_t say = {.glyph = ICON_MUSIC_NOTES};
	if (c.tracks) snprintf(say.head, sizeof say.head, "%s", tr("No genre tags in your library"));
	else emptypage_library(EMPTY_GENRES, &say); /* scanning, or no music on the card */
	emptypage_show(&s.none, s.scr.root, KIT_TOPBAR_H + KIT_ROW_H, EMPTYPAGE_H - KIT_ROW_H, &say); /* under "All genres" */
}

static void show(intptr_t arg, int32_t scroll_y) {
	s.pref = arg == GENRES_TRACKS ? "tracks.genre" : arg == GENRES_ARTISTS ? "artists.genre" : "albums.genre";
	refresh();
	vlist_scroll_to(s.list, scroll_y);
}

static int32_t scroll_y(void) {
	return vlist_scroll_y(s.list);
}

static void library_changed(void) {
	if (!lv_obj_has_flag(s.scr.root, LV_OBJ_FLAG_HIDDEN)) refresh();
}

void genres_create(void) {
	lv_obj_t *root = nav_make_root();
	s.scr = (nav_screen_t){.root = root, .show = show, .scroll_y = scroll_y, .library_changed = library_changed};
	lv_obj_t *bar = nav_header(root, tr("Genres"), true);
	s.cache = rowcache_create(sizeof(lib_genre_t), 32, 4, fetch, NULL);
	lv_obj_t *body = rows_body(root);
	s.list = vlist_create(body, KIT_ROW_H, 0, make_row, bind_row, NULL);
	vlist_set_fastscroll(s.list, NULL, NULL);
	nav_header_track(bar, vlist_scroller(s.list));
	nav_register(SCR_GENRES, &s.scr);
}
