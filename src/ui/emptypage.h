/* What a page shows with nothing in it yet: the chip of the row that leads there, a headline, how to fill the page, and
 * up to two buttons that do it, centred in the page's room. */
#ifndef R1_UI_EMPTYPAGE_H
#define R1_UI_EMPTYPAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

typedef struct {
	const char *text;  /* NULL: no button */
	const char *glyph; /* of icons_r24, NULL for none */
	void (*tap)(void);
} emptypage_button_t;

typedef struct {
	const char *glyph; /* the chip's, of icons_r32 */
	char head[256];
	char text[400]; /* "" for none */
	emptypage_button_t primary, secondary;
} emptypage_say_t;

/* One page's, all zero until it first shows: nothing is made for a page that never is empty. It goes with its parent (a
 * list's header, made again), and is then all zero once more, so it must outlive the parent. */
typedef struct {
	lv_obj_t *box, *chip, *head, *text, *primary, *secondary;
	emptypage_button_t say_primary, say_secondary;
} emptypage_t;

/* Shows say at y in parent, h tall (EMPTYPAGE_H and its like). Only its buttons take a touch. */
void emptypage_show(emptypage_t *e, lv_obj_t *parent, int32_t y, int32_t h, const emptypage_say_t *say);
void emptypage_hide(emptypage_t *e);
bool emptypage_shown(const emptypage_t *e);
/* A page's room from its top bar to the mini player's place: with and without a large title. */
#define EMPTYPAGE_H (KIT_CONTENT_BOTTOM - KIT_STATUS_H - KIT_TOPBAR_H)
#define EMPTYPAGE_TITLE_H (EMPTYPAGE_H - KIT_LARGE_TITLE_H)

/* The library has no music (or is not there): then a list with a filter on is empty for that, not for the filter. */
bool emptypage_no_music(void);
/* A scan ended (done), or failed: after a tap on Scan again, that it found nothing. */
void emptypage_scan_ended(bool done);
/* What a library page with nothing in it and no filter to blame says: while a scan runs, that koto looks and that the
 * page's items show as they are found (a sentence per page); else how to add some, and the way to look again or in
 * another folder. The pages hear LIB_SCAN_STARTED as a library change too. */
typedef enum { EMPTY_ALBUMS, EMPTY_ARTISTS, EMPTY_TRACKS, EMPTY_GENRES, EMPTY_BOOKS } emptypage_library_t;
void emptypage_library(emptypage_library_t page, emptypage_say_t *say);
/* How to put music where koto looks for it: emptypage_library's text or, brief, Library's lines under its rows. */
void emptypage_music_help(char *out, size_t cap, bool brief);

#endif
