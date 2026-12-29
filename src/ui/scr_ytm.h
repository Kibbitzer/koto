#ifndef R1_UI_SCR_YTM_H
#define R1_UI_SCR_YTM_H

#include <stdbool.h>

/* YouTube Music page (MVP). Registers screen when screen_id >= 0.
 * Wiring (minimal, explicit): add SCR_YTM to ui.h enum, call ytm_page_create(SCR_YTM)
 * from ui.c, add menu entry in streaming/settings screen, and add src files to Makefile. */
void ytm_page_create(int screen_id);
void ytm_page_changed(void);

#endif
