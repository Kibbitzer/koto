/* The tabs in a list's header: a segmented control (Audiobooks' Books, Authors and Series), or the page's title itself
 * (Favourites' Tracks and Albums). */
#ifndef R1_UI_SEGTABS_H
#define R1_UI_SEGTABS_H

#include "lvgl.h"

#define SEGTABS_H 64

/* The bar at x, y, w wide, a tab for each of names (translated already) and none selected until segtabs_select. picked:
 * a tap on tab i, the selected one too; it may delete the bar. One callback a bar. */
lv_obj_t *segtabs_create(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const char *const *names, int n, void (*picked)(int i));
/* The same as a title: the names in type_tabs, side by side from the left, the selected one in full and the others
 * fainter. In a smaller size when they are too wide together. segtabs_title_h() high; what is right of the last name is
 * its tab too. */
int32_t segtabs_title_h(void);
lv_obj_t *segtabs_create_title(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const char *const *names, int n, void (*picked)(int i));
void segtabs_select(lv_obj_t *bar, int i);

#endif
