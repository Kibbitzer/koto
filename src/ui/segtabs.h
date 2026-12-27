/* The segmented control in a list's header: Audiobooks' Books, Authors and Series, Favourites' Tracks and Albums. */
#ifndef R1_UI_SEGTABS_H
#define R1_UI_SEGTABS_H

#include "lvgl.h"

#define SEGTABS_H 64

/* The bar at x, y, w wide, a tab for each of names (translated already) and none selected until segtabs_select. picked:
 * a tap on tab i, the selected one too; it may delete the bar. One callback a bar. */
lv_obj_t *segtabs_create(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const char *const *names, int n, void (*picked)(int i));
void segtabs_select(lv_obj_t *bar, int i);

#endif
