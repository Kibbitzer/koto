#include "src/ui/scr_ytm.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "src/app/ytm.h"
#include "src/core/lang.h"
#include "src/ui/fonts/icons.h"
#include "src/ui/kit.h"
#include "src/ui/nav.h"
#include "src/ui/style.h"
#include "src/ui/theme.h"
#include "src/ui/ui.h"

#define ROWS_TOP (KIT_TOPBAR_H + KIT_LARGE_TITLE_H)

typedef struct {
	nav_screen_t scr;
	lv_obj_t *root;
	lv_obj_t *row_auth;
	lv_obj_t *row_refresh;
	lv_obj_t *row_downloads;
	lv_obj_t *row_retry;
	lv_obj_t *hint;
	char auth_line[96];
	char dl_line[96];
} ytm_page_t;

static ytm_page_t page;

static void on_auth(lv_event_t *e) {
	(void)e;
	if (ytm_signed_in()) {
		ytm_sign_out();
	} else {
		/* No real sign-in flow wired: keep stub state, show clear status. */
		ytm_status_t st;
		ytm_status_get(&st);
		(void)st;
	}
	ytm_page_changed();
}

static void on_refresh(lv_event_t *e) {
	(void)e;
	ytm_refresh("home"); /* safe stub: reports helper-not-wired when unavailable */
	ytm_page_changed();
}

static void on_retry(lv_event_t *e) {
	(void)e;
	const ytm_download_t *dls = NULL;
	size_t n = ytm_downloads(&dls);
	for (size_t i = 0; i < n; i++) {
		if (dls[i].state == YTM_DL_FAILED || dls[i].state == YTM_DL_PAUSED || dls[i].state == YTM_DL_CANCELED) {
			ytm_download_retry(dls[i].video_id);
		}
	}
	ytm_page_changed();
}

static void on_downloads(lv_event_t *e) {
	(void)e;
	ytm_download_tick(0);
	ytm_page_changed();
}

static void show(intptr_t arg, int32_t scroll_y) {
	(void)arg;
	(void)scroll_y;
	ytm_page_changed();
}

void ytm_page_changed(void) {
	if (!page.root) return;
	ytm_status_t st;
	ytm_status_get(&st);

	char auth[96];
	if (st.auth == YTM_SIGNED_IN)
		snprintf(auth, sizeof(auth), "%s", st.user[0] ? st.user : "Signed in");
	else if (st.auth == YTM_SIGNING_IN)
		snprintf(auth, sizeof(auth), "Connecting (helper)...");
	else if (st.auth == YTM_ERROR)
		snprintf(auth, sizeof(auth), "Error: %.60s", st.last_error);
	else
		snprintf(auth, sizeof(auth), "Not signed in (helper needed)");

	if (strcmp(auth, page.auth_line) != 0) {
		snprintf(page.auth_line, sizeof(page.auth_line), "%s", auth);
		kit_hub_row_set(page.row_auth, auth, ROLE_TEXT_DIM, NULL);
	}

	char dl[96];
	snprintf(dl, sizeof(dl), "%u total, %u active", (unsigned)st.downloads, (unsigned)st.downloads_active);
	if (strcmp(dl, page.dl_line) != 0) {
		snprintf(page.dl_line, sizeof(page.dl_line), "%s", dl);
		kit_hub_row_set(page.row_downloads, dl, ROLE_TEXT_DIM, NULL);
	}

	if (page.hint) {
		const ytm_track_t *t = NULL;
		size_t nsearch = ytm_search(NULL, &t);
		size_t nliked = ytm_liked(&t);
		size_t nalbums = ytm_albums(&t);
		size_t nplaylists = ytm_playlists(&t);
		char buf[192];
		if (st.last_error[0]) {
			char red[128];
			ytm_redact(st.last_error, red, sizeof(red));
			snprintf(buf, sizeof(buf), "Status: %s. Cached: search %u, liked %u, albums %u, playlists %u.",
				red, (unsigned)nsearch, (unsigned)nliked, (unsigned)nalbums, (unsigned)nplaylists);
			lv_label_set_text(page.hint, buf);
		} else {
			snprintf(buf, sizeof(buf),
				"Sign-in/stream helper not wired. Cached: search %u, liked %u, albums %u, playlists %u. Downloads keep local queue/retry state.",
				(unsigned)nsearch, (unsigned)nliked, (unsigned)nalbums, (unsigned)nplaylists);
			lv_label_set_text(page.hint, buf);
		}
	}
}

void ytm_page_create(int screen_id) {
	if (screen_id < 0) return;
	memset(&page, 0, sizeof(page));
	page.root = nav_make_root();
	page.scr.root = page.root;
	page.scr.show = show;

	lv_obj_t *header = nav_header(page.root, "YouTube Music", true);
	nav_header_set_large_title(header, true);
	kit_large_title(page.root, "YouTube Music", KIT_TOPBAR_H);

	page.row_auth = kit_hub_row(page.root, ICON_MUSIC_NOTES, "Account", ROWS_TOP, false, on_auth, NULL);
	page.row_refresh = kit_hub_row(page.root, ICON_ARROWS_CLOCKWISE, "Refresh", ROWS_TOP + KIT_ROW_HUB_H, false, on_refresh, NULL);
	page.row_downloads = kit_hub_row(page.root, ICON_DOWNLOAD_SIMPLE, "Downloads", ROWS_TOP + 2 * KIT_ROW_HUB_H, false, on_downloads, NULL);
	page.row_retry = kit_hub_row(page.root, ICON_ARROW_COUNTER_CLOCKWISE, "Retry failed", ROWS_TOP + 3 * KIT_ROW_HUB_H, true, on_retry, NULL);

	page.hint = kit_label(page.root, type_secondary, ROLE_TEXT_FAINT, 448);
	lv_obj_set_pos(page.hint, 16, ROWS_TOP + 4 * KIT_ROW_HUB_H + 20);
	lv_label_set_long_mode(page.hint, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_width(page.hint, 448);

	nav_register((screen_id_t)screen_id, &page.scr);
}
