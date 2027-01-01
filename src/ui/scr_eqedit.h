#ifndef R1_UI_SCR_EQEDIT_H
#define R1_UI_SCR_EQEDIT_H

/* The equalizer's editor (SCR_EQ_EDIT, arg a setting's id), opened from the Equalizer page: one page, which never
 * scrolls, for both kinds. From the top: the response curve and the EQ's switch; the ten bands (a graphic one's, or the
 * filters a parametric one uses, by frequency, and a plus for another) as two rows of cells, a tap on one picks it, and
 * a filter's held asks to remove it; and the control of the band picked: a minus, a scale to drag (eqtape.h) and a plus,
 * with a graphic band's gain large between the two, or over them the four things a filter has: its type, which opens a
 * sheet, and its frequency, gain and Q, a tap on one of which picks what the control moves. A tap on the value itself (a
 * filter's: on the one picked) types it on a number pad. The bar's three dots: Rename, Duplicate, Reset to flat
 * (graphic) and Delete.
 * Every change shows at once, is heard within EQ_SEND_MS and saved 1 s later. */
void eqedit_create(void);
/* The EQ was turned on or off, or another setting made active, from outside the page. */
void eqedit_state_changed(void);

#endif
