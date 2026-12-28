/* The Continue card of the Audiobooks and Podcasts pages: the cover, CONTINUE, the title, a line under it (the chapter
 * or the show), the bar and the time left, and a Play button. A title of one line has Play beside it; a longer one
 * takes the card's whole width beside the cover, with Play under it. A second line of it, the most it has, takes the
 * place of the line under the title and makes the button smaller, so the card is as tall for every title. */
#ifndef R1_UI_CONTCARD_H
#define R1_UI_CONTCARD_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "src/ui/kit.h"

#define CONTCARD_X 16
#define CONTCARD_H 144
#define CONTCARD_W (480 - 2 * CONTCARD_X)
#define CONTCARD_Y (KIT_LARGE_TITLE_H + 16) /* in the list's header, under the large title */

typedef struct {
	lv_obj_t *card, *art; /* art: rows_art_create's, for the page to bind */
	lv_obj_t *head, *title, *line, *bar, *left, *play, *play_label;
} contcard_t;

/* Made hidden on parent. tap: a tap on the card or its button; hold: a hold on either. */
void contcard_create(contcard_t *c, lv_obj_t *parent, lv_event_cb_t tap, lv_event_cb_t hold);
/* What it says; lays the card out. */
void contcard_set(contcard_t *c, const char *title, const char *line, const char *left, uint64_t done, uint64_t total);
/* The button is Pause (playing) or Play. */
void contcard_set_playing(contcard_t *c, bool playing);

#endif
