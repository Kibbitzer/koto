/* The header of the liked songs' pages (Favourites, Spotify's Liked Songs, TIDAL's Tracks): the covers of the songs liked
 * last fill the top of the screen (pagebg.h's wall, in the page's backdrop), and over their foot stand the page's name
 * with a heart, a line about the songs, and Play and Shuffle. In a list's header, as pagehdr.h's, which such a page
 * shows in its place while no song has a cover. Favourites', whose name is its tabs, stays this one with no covers: it
 * then starts right under the bar. */
#ifndef R1_UI_WALLHDR_H
#define R1_UI_WALLHDR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"
#include "src/library/library.h"
#include "src/ui/pagebg.h"
#include "src/ui/style.h"
#include "src/ui/vlist.h"

typedef struct {
	lv_obj_t *bar;
	vlist_t *list;
	pagebg_view_t *bg;
	lv_obj_t *box, *name, *heart, *meta, *play, *shuffle, *line;
	pagebg_wall_t wall; /* the covers it shows */
	uint32_t color[PAGEBG_WALL]; /* their dominant colours, 0 not known */
	style_ink_t ink;    /* Back's */
	bool on;            /* the list's header is this one */
	lv_obj_t *tabs;     /* a title that is a switch (segtabs.h) in the name's place, or NULL */
	int32_t lift;       /* the covers' height, taken off when there are tabs and no covers */
	int32_t extra;      /* room under it for the page's own (why there are no rows), 0 at first */
} wallhdr_t;

/* The header in list's (whose bar and backdrop these are), not shown until wallhdr_show. */
void wallhdr_create(wallhdr_t *h, lv_obj_t *bar, vlist_t *list, pagebg_view_t *bg, lv_event_cb_t on_play,
	lv_event_cb_t on_shuffle, void *ud);
/* Tabs in place of the name and its heart; they are segtabs_select's to light. */
void wallhdr_tabs(wallhdr_t *h, const char *const *names, int n, void (*picked)(int i));
/* Shown in the list's header, at its height (after wallhdr_covers); or not, and the caller sets the height and the bar's title for its own. */
void wallhdr_show(wallhdr_t *h, bool on);
/* The header goes to another list of the page's, under the same bar: before the wallhdr_show that sizes it there. */
void wallhdr_move(wallhdr_t *h, vlist_t *list);
/* Its height without extra, as last shown. */
int32_t wallhdr_h(const wallhdr_t *h);
/* The scroll that takes the name, or the tabs, under the bar. */
int32_t wallhdr_name_gone(const wallhdr_t *h);
/* The name, the line under it, and Play and Shuffle (buttons: there are songs), Play in Spotify's green or the accent. */
void wallhdr_set(wallhdr_t *h, const char *name, const char *meta, bool buttons, bool green);
/* The albums whose covers it shows, the newest first (their cover and color; one without a cover is passed over). */
void wallhdr_covers(wallhdr_t *h, const lib_album_t *albums, size_t n);
/* The backdrop from the covers that can be read by now, and what changes over it; line: the hairline at the foot. Cheap
 * when nothing changed. */
void wallhdr_bind_bg(wallhdr_t *h, bool line);
/* The list scrolled. */
void wallhdr_scrolled(wallhdr_t *h);
/* The first row under the name: a ring or a line stands below it while the songs are on their way. */
int32_t wallhdr_wait_y(void);

/* Pure. Which of n colours (0xRRGGBB, 0 not known) the page takes: the first that is a colour, not a grey or near black;
 * else the first known; 0 none. */
uint32_t wallhdr_color(const uint32_t *colors, size_t n);

#endif
