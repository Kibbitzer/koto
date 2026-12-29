/* YouTube Music MVP glue (slice 4): account state, browse/search cache, queue metadata,
 * and download manager. Network/stream resolve is delegated to an external helper
 * (same shape as r1spot/r1tidal) when available; this module owns state, persistence,
 * safe paths, retry/backoff, and UI-facing status. No tokens are logged. */
#ifndef R1_APP_YTM_H
#define R1_APP_YTM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "src/core/loop.h"

typedef enum {
	YTM_IDLE = 0,
	YTM_SIGNED_OUT,
	YTM_SIGNING_IN,
	YTM_SIGNED_IN,
	YTM_ERROR
} ytm_auth_state_t;

typedef enum {
	YTM_DL_QUEUED = 0,
	YTM_DL_RUNNING,
	YTM_DL_PAUSED,
	YTM_DL_FAILED,
	YTM_DL_DONE,
	YTM_DL_CANCELED
} ytm_dl_state_t;

typedef struct {
	char video_id[32];
	char title[256];
	char artist[256];
	char album[256];
	char cover_url[512];
	uint32_t duration_ms;
} ytm_track_t;

typedef struct {
	char id[64];          /* stable id: ytm:<video_id> */
	char video_id[32];
	char title[256];
	char artist[256];
	char path[1024];      /* final output path */
	char part_path[1024]; /* partial download path */
	uint64_t bytes_have;
	uint64_t bytes_total;
	int attempts;
	uint64_t next_retry_ms;
	ytm_dl_state_t state;
	int last_err;         /* errno-like or app code; 0 none */
} ytm_download_t;

typedef struct {
	ytm_auth_state_t auth;
	char user[128];       /* display name/email label, no secrets */
	char last_error[128]; /* sanitized user-facing code */
	size_t downloads;
	size_t downloads_active;
} ytm_status_t;

/* Lifecycle. dir is state dir (prefs already loaded). */
void ytm_start(loop_t *loop, const char *state_dir);
void ytm_shutdown(void);
void ytm_wifi_changed(bool connected);

/* Auth. Token material is stored under <state_dir>/ytm/auth.json (0600 best-effort), never logged. */
void ytm_sign_in_begin(const char *code_or_cookie);
void ytm_sign_out(void);
bool ytm_signed_in(void);
void ytm_status_get(ytm_status_t *out);

/* Browse/search MVP (cached, async refresh through helper when wired). */
size_t ytm_search(const char *query, const ytm_track_t **out); /* returns cached results */
size_t ytm_liked(const ytm_track_t **out);
size_t ytm_albums(const ytm_track_t **out);
size_t ytm_playlists(const ytm_track_t **out);
bool ytm_refresh(const char *kind); /* "search","liked","albums","playlists","home" */

/* Playback integration points. */
bool ytm_track_path(const ytm_track_t *t, char *out, size_t cap); /* "ytm:track:<video_id>" */
bool ytm_resolve_stream(const char *video_id, char *url_out, size_t cap); /* stub/hook */

/* Downloads (essential). */
bool ytm_download_enqueue(const ytm_track_t *t);
bool ytm_download_cancel(const char *video_id);
bool ytm_download_retry(const char *video_id);
bool ytm_download_pause(const char *video_id);
bool ytm_download_resume(const char *video_id);
size_t ytm_downloads(const ytm_download_t **out);
bool ytm_download_path_for(const char *video_id, char *out, size_t cap);
/* Helper/progress hooks (call from main loop / helper callbacks). */
void ytm_download_tick(uint64_t now_ms);
void ytm_download_set_running(const char *video_id);
void ytm_download_progress(const char *video_id, uint64_t have, uint64_t total);
void ytm_download_done(const char *video_id);
void ytm_download_fail(const char *video_id, int err, const char *code);

/* Internal/test helpers exposed for host tests. */
bool ytm_safe_filename(const char *in, char *out, size_t cap);
const char *ytm_redact(const char *in, char *out, size_t cap); /* redacts token/cookie-like values */
uint32_t ytm_backoff_ms(int attempts);

#endif
