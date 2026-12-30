#include "src/ui/lyricsearch.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lvgl.h"
#include "src/app/player.h"
#include "src/core/lang.h"
#include "src/decoders/tags.h"
#include "src/library/lrc.h"
#include "src/ui/kit.h"
#include "src/ui/style.h"
#include "src/ui/theme.h"

#define MAX_RESULTS 12
#define MAX_TEXT (LRC_MAX_BYTES)
#define HTTP_TIMEOUT 10
#define HTTP_MAX_BYTES (128 * 1024)

typedef struct {
	char title[256];
	char artist[256];
	char album[256];
	char source[32];
	char *synced; /* malloc'd, may be NULL */
	char *plain;  /* malloc'd, may be NULL */
	int score;
	int dur_s;
} ls_result_t;

typedef struct {
	char title[256];
	char artist[256];
	char album[256];
	int dur_s;
	char path[4096];
} ls_query_t;

typedef struct {
	pthread_t thread;
	atomic_bool done;
	atomic_bool cancel;
	ls_query_t q;
	ls_result_t res[MAX_RESULTS];
	int n;
	char err[128];
} ls_job_t;

typedef struct {
	lv_obj_t *scr;
	lv_obj_t *panel;
	lv_obj_t *status;
	lv_obj_t *list;
	lv_obj_t *confirm;
	lv_obj_t *confirm_msg;
	ls_result_t *pending;
	lyricsview_t *view;
	lv_timer_t *poll;
	ls_job_t *job;
	ls_result_t res[MAX_RESULTS];
	int n;
	char path[4096];
	bool busy;
	bool close_when_done;
} ls_ui_t;

static ls_ui_t g;

static void ui_close(void);
static void show_results(void);

static void set_status(const char *s) {
	if (g.status) lv_label_set_text(g.status, s ? s : "");
}

static char *xstrdup(const char *s) {
	if (!s || !*s) return NULL;
	size_t n = strlen(s);
	if (n > MAX_TEXT) n = MAX_TEXT;
	char *p = malloc(n + 1);
	if (!p) return NULL;
	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

static void free_result(ls_result_t *r) {
	free(r->synced); r->synced = NULL;
	free(r->plain); r->plain = NULL;
}

static void clear_results(void) {
	for (int i = 0; i < g.n; i++) free_result(&g.res[i]);
	g.n = 0;
}

/* ---- small helpers --------------------------------------------------------- */

static void trim_copy(char *dst, size_t cap, const char *src) {
	if (!dst || cap == 0) return;
	dst[0] = '\0';
	if (!src) return;
	while (*src == ' ' || *src == '\t' || *src == '\n' || *src == '\r') src++;
	size_t n = strlen(src);
	while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == '\t' || src[n - 1] == '\n' || src[n - 1] == '\r')) n--;
	if (n >= cap) n = cap - 1;
	memcpy(dst, src, n);
	dst[n] = '\0';
}

static int lower_cmp(const char *a, const char *b) {
	if (!a) a = ""; if (!b) b = "";
	while (*a && *b) {
		int ca = tolower((unsigned char)*a++);
		int cb = tolower((unsigned char)*b++);
		if (ca != cb) return ca - cb;
	}
	return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static bool contains_i(const char *hay, const char *needle) {
	if (!needle || !*needle) return true;
	if (!hay) return false;
	size_t n = strlen(needle);
	for (const char *p = hay; *p; p++) {
		size_t i = 0;
		while (i < n && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
		if (i == n) return true;
	}
	return false;
}

static void url_encode(const char *in, char *out, size_t cap) {
	static const char hex[] = "0123456789ABCDEF";
	size_t o = 0;
	if (cap == 0) return;
	for (size_t i = 0; in && in[i] && o + 4 < cap; i++) {
		unsigned char c = (unsigned char)in[i];
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c;
		else if (c == ' ') out[o++] = '+';
		else { out[o++] = '%'; out[o++] = hex[(c >> 4) & 15]; out[o++] = hex[c & 15]; }
	}
	out[o] = '\0';
}

static void json_unescape(const char *in, size_t len, char *out, size_t cap) {
	size_t o = 0;
	for (size_t i = 0; i < len && o + 1 < cap; i++) {
		if (in[i] == '\\' && i + 1 < len) {
			char c = in[++i];
			if (c == 'n') out[o++] = '\n';
			else if (c == 'r') out[o++] = '\r';
			else if (c == 't') out[o++] = '\t';
			else if (c == '"' || c == '\\' || c == '/') out[o++] = c;
			else if (c == 'u' && i + 4 < len) {
				/* minimal: decode BMP codepoint as UTF-8 */
				unsigned v = 0;
				for (int k = 0; k < 4; k++) {
					char h = in[++i]; v <<= 4;
					if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
					else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
					else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
				}
				if (v < 0x80) out[o++] = (char)v;
				else if (v < 0x800 && o + 2 < cap) { out[o++] = (char)(0xC0 | (v >> 6)); out[o++] = (char)(0x80 | (v & 0x3F)); }
				else if (o + 3 < cap) { out[o++] = (char)(0xE0 | (v >> 12)); out[o++] = (char)(0x80 | ((v >> 6) & 0x3F)); out[o++] = (char)(0x80 | (v & 0x3F)); }
			} else out[o++] = c;
		} else out[o++] = in[i];
	}
	out[o] = '\0';
}

/* extract JSON string value for key; returns malloc'd or NULL */
static char *json_get_string(const char *obj, const char *key) {
	char pat[128];
	snprintf(pat, sizeof pat, "\"%s\"", key);
	const char *p = strstr(obj, pat);
	if (!p) return NULL;
	p = strchr(p + strlen(pat), ':');
	if (!p) return NULL;
	p++;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
	if (*p == 'n') return NULL; /* null */
	if (*p != '"') return NULL;
	p++;
	const char *start = p;
	while (*p) {
		if (*p == '\\') { if (p[1]) p += 2; else p++; continue; }
		if (*p == '"') break;
		p++;
	}
	size_t len = (size_t)(p - start);
	char *tmp = malloc(len + 1);
	if (!tmp) return NULL;
	json_unescape(start, len, tmp, len + 1);
	return tmp;
}

static int json_get_int(const char *obj, const char *key) {
	char pat[128];
	snprintf(pat, sizeof pat, "\"%s\"", key);
	const char *p = strstr(obj, pat);
	if (!p) return 0;
	p = strchr(p + strlen(pat), ':');
	if (!p) return 0;
	p++;
	while (*p == ' ' || *p == '\t') p++;
	return atoi(p);
}

static void shell_escape_single(const char *in, char *out, size_t cap) {
	/* wrap with single quotes and escape embedded ' */
	size_t o = 0;
	if (o + 2 >= cap) { out[0] = '\0'; return; }
	out[o++] = '\'';
	for (size_t i = 0; in && in[i] && o + 6 < cap; i++) {
		if (in[i] == '\'') {
			const char *rep = "'\\''"; /* end quote, escaped quote, start quote */
			while (*rep && o + 1 < cap) out[o++] = *rep++;
		} else out[o++] = in[i];
	}
	if (o + 2 < cap) out[o++] = '\'';
	out[o] = '\0';
}

static char *run_cmd_capture(const char *cmd, size_t *out_n) {
	*out_n = 0;
	FILE *p = popen(cmd, "r");
	if (!p) return NULL;
	size_t cap = 8192, n = 0;
	char *buf = malloc(cap);
	if (!buf) { pclose(p); return NULL; }
	for (;;) {
		if (n + 4096 > cap) {
			size_t ncap = cap * 2;
			if (ncap > HTTP_MAX_BYTES + 4096) ncap = HTTP_MAX_BYTES + 4096;
			if (ncap <= n + 1) break;
			char *nb = realloc(buf, ncap);
			if (!nb) break;
			buf = nb; cap = ncap;
		}
		size_t want = cap - 1 - n;
		if (want > 4096) want = 4096;
		size_t r = fread(buf + n, 1, want, p);
		n += r;
		if (r == 0) break;
		if (n >= HTTP_MAX_BYTES) break;
	}
	buf[n] = '\0';
	int st = pclose(p);
	(void)st;
	if (n == 0) { free(buf); return NULL; }
	*out_n = n;
	return buf;
}

static char *http_get(const char *url, size_t *out_n, char *err, size_t errcap) {
	if (err && errcap) err[0] = '\0';
	*out_n = 0;
	char eurl[1024];
	shell_escape_single(url, eurl, sizeof eurl);
	char cmd0[1400], cmd1[1400], cmd2[1400];
	snprintf(cmd0, sizeof cmd0,
		"curl -fsSLk --connect-timeout 5 --max-time %d -A 'koto-lyricsearch/1.0' %s 2>/dev/null",
		HTTP_TIMEOUT, eurl);
	snprintf(cmd1, sizeof cmd1,
		"wget -q -T %d -O - --no-check-certificate --header='User-Agent: koto-lyricsearch/1.0' %s 2>/dev/null",
		HTTP_TIMEOUT, eurl);
	snprintf(cmd2, sizeof cmd2,
		"busybox wget -q -T %d -O - %s 2>/dev/null",
		HTTP_TIMEOUT, eurl);
	const char *cmds[3] = {cmd0, cmd1, cmd2};
	for (int i = 0; i < 3; i++) {
		char *buf = run_cmd_capture(cmds[i], out_n);
		if (buf) return buf;
	}
	if (err && errcap) snprintf(err, errcap, "network error (curl/wget failed)");
	return NULL;
}

static int score_result(const ls_query_t *q, const ls_result_t *r) {
	int score = 0;
	if (q->title[0] && lower_cmp(q->title, r->title) == 0) score += 100;
	else if (q->title[0] && contains_i(r->title, q->title)) score += 40;
	if (q->artist[0] && lower_cmp(q->artist, r->artist) == 0) score += 80;
	else if (q->artist[0] && contains_i(r->artist, q->artist)) score += 30;
	if (q->album[0] && r->album[0] && lower_cmp(q->album, r->album) == 0) score += 20;
	if (q->dur_s > 0 && r->dur_s > 0) {
		int d = q->dur_s - r->dur_s; if (d < 0) d = -d;
		if (d <= 2) score += 40;
		else if (d <= 5) score += 20;
		else if (d <= 15) score += 5;
	}
	if (r->synced && r->synced[0]) score += 25;
	else if (r->plain && r->plain[0]) score += 10;
	return score;
}

static void sort_results(ls_result_t *a, int n) {
	for (int i = 0; i < n; i++) {
		for (int j = i + 1; j < n; j++) {
			if (a[j].score > a[i].score) { ls_result_t t = a[i]; a[i] = a[j]; a[j] = t; }
		}
	}
}

static bool result_empty(const ls_result_t *r) {
	return (!r->synced || !r->synced[0]) && (!r->plain || !r->plain[0]);
}

static void push_result(ls_job_t *job, ls_result_t *r) {
	if (result_empty(r)) { free_result(r); return; }
	r->score = score_result(&job->q, r);
	if (job->n < MAX_RESULTS) {
		job->res[job->n++] = *r;
	} else {
		/* replace worst */
		int worst = 0;
		for (int i = 1; i < job->n; i++) if (job->res[i].score < job->res[worst].score) worst = i;
		if (r->score > job->res[worst].score) { free_result(&job->res[worst]); job->res[worst] = *r; }
		else free_result(r);
	}
}

static void parse_lrclib_array(ls_job_t *job, const char *buf) {
	const char *p = buf;
	while (*p && job->n < MAX_RESULTS) {
		const char *obj = strchr(p, '{');
		if (!obj) break;
		/* find matching end of object (shallow, strings aware) */
		int depth = 0; bool in_str = false; bool esc = false;
		const char *end = obj;
		for (; *end; end++) {
			char c = *end;
			if (esc) { esc = false; continue; }
			if (c == '\\' && in_str) { esc = true; continue; }
			if (c == '"') { in_str = !in_str; continue; }
			if (in_str) continue;
			if (c == '{') depth++;
			else if (c == '}') { depth--; if (depth == 0) { end++; break; } }
		}
		if (depth != 0) break;
		size_t len = (size_t)(end - obj);
		char *chunk = malloc(len + 1);
		if (!chunk) break;
		memcpy(chunk, obj, len); chunk[len] = '\0';

		ls_result_t r; memset(&r, 0, sizeof r);
		char *v;
		v = json_get_string(chunk, "trackName"); if (v) { trim_copy(r.title, sizeof r.title, v); free(v); }
		v = json_get_string(chunk, "artistName"); if (v) { trim_copy(r.artist, sizeof r.artist, v); free(v); }
		v = json_get_string(chunk, "albumName"); if (v) { trim_copy(r.album, sizeof r.album, v); free(v); }
		r.dur_s = (int)(json_get_int(chunk, "duration") + 0);
		r.synced = json_get_string(chunk, "syncedLyrics");
		r.plain = json_get_string(chunk, "plainLyrics");
		snprintf(r.source, sizeof r.source, "LRCLIB");
		/* sanitize: drop empty strings */
		if (r.synced && !r.synced[0]) { free(r.synced); r.synced = NULL; }
		if (r.plain && !r.plain[0]) { free(r.plain); r.plain = NULL; }
		push_result(job, &r);
		free(chunk);
		p = end;
	}
}

static void provider_lrclib(ls_job_t *job) {
	char qt[512], qa[512], qal[512];
	url_encode(job->q.title, qt, sizeof qt);
	url_encode(job->q.artist, qa, sizeof qa);
	url_encode(job->q.album, qal, sizeof qal);
	char url[1600];
	if (job->q.artist[0])
		snprintf(url, sizeof url,
			"https://lrclib.net/api/search?track_name=%s&artist_name=%s&album_name=%s",
			qt, qa, qal);
	else
		snprintf(url, sizeof url, "https://lrclib.net/api/search?q=%s", qt);
	/* append duration when known */
	if (job->q.dur_s > 0) {
		char tail[64]; snprintf(tail, sizeof tail, "&duration=%d", job->q.dur_s);
		strncat(url, tail, sizeof url - strlen(url) - 1);
	}
	size_t n = 0; char err[128] = {0};
	char *buf = http_get(url, &n, err, sizeof err);
	if (!buf) return;
	parse_lrclib_array(job, buf);
	free(buf);
}

static void provider_lyrics_ovh(ls_job_t *job) {
	if (!job->q.title[0] || !job->q.artist[0]) return;
	char qa[512], qt[512];
	url_encode(job->q.artist, qa, sizeof qa);
	url_encode(job->q.title, qt, sizeof qt);
	char url[1200];
	snprintf(url, sizeof url, "https://api.lyrics.ovh/v1/%s/%s", qa, qt);
	size_t n = 0; char err[128] = {0};
	char *buf = http_get(url, &n, err, sizeof err);
	if (!buf) return;
	char *lyrics = json_get_string(buf, "lyrics");
	free(buf);
	if (!lyrics) return;
	/* lyrics.ovh sometimes prefixes \r\n\r\n */
	char *s = lyrics;
	while (*s == '\r' || *s == '\n') s++;
	if (!*s) { free(lyrics); return; }
	ls_result_t r; memset(&r, 0, sizeof r);
	trim_copy(r.title, sizeof r.title, job->q.title);
	trim_copy(r.artist, sizeof r.artist, job->q.artist);
	snprintf(r.source, sizeof r.source, "lyrics.ovh");
	r.plain = xstrdup(s);
	free(lyrics);
	push_result(job, &r);
}

static void job_free(ls_job_t *j) {
	if (!j) return;
	for (int i = 0; i < j->n; i++) free_result(&j->res[i]);
	free(j);
}

static void *job_run(void *arg) {
	ls_job_t *job = arg;
	/* read tags for query if title missing */
	if (!job->q.title[0] && job->q.path[0]) {
		media_tags_t t; char err[64];
		if (tags_read(job->q.path, &t, err, sizeof err)) {
			trim_copy(job->q.title, sizeof job->q.title, t.title);
			trim_copy(job->q.artist, sizeof job->q.artist, t.artist[0] ? t.artist : t.album_artist);
			trim_copy(job->q.album, sizeof job->q.album, t.album);
			if (t.duration_ms > 0) job->q.dur_s = (int)(t.duration_ms / 1000);
		}
	}
	if (job->q.title[0]) {
		provider_lrclib(job);
		if (!atomic_load(&job->cancel)) provider_lyrics_ovh(job);
	}
	sort_results(job->res, job->n);
	atomic_store(&job->done, true);
	return NULL;
}

/* ---- save ------------------------------------------------------------------ */

static bool make_lrc_path(const char *track, char *out, size_t cap) {
	if (!track || !*track) return false;
	const char *dot = strrchr(track, '.');
	const char *slash = strrchr(track, '/');
	if (dot && slash && dot < slash) dot = NULL;
	size_t stem = dot ? (size_t)(dot - track) : strlen(track);
	if (stem + 5 > cap) return false;
	snprintf(out, cap, "%.*s.lrc", (int)stem, track);
	return true;
}

static bool write_file(const char *path, const char *text) {
	if (!path || !text) return false;
	char tmp[4200];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	if (!f) return false;
	size_t n = strlen(text);
	bool ok = fwrite(text, 1, n, f) == n && fflush(f) == 0;
	if (fclose(f) != 0) ok = false;
	if (ok) {
		struct stat st;
		if (stat(path, &st) == 0) {
			/* keep same mode best-effort; not critical */
		}
		if (rename(tmp, path) != 0) ok = false;
	}
	if (!ok) unlink(tmp);
	return ok;
}

static void reload_view(void) {
	if (!g.view) return;
	const char *path = player_loaded_path();
	if (!path || !*path) return;
	char *text = NULL;
	tags_read_lyrics(path, &text);
	lyricsview_set(g.view, text); /* takes ownership */
	lyricsview_position(g.view, 0, false); /* nowplaying will update pos; minimal refresh */
}

static void do_save(ls_result_t *r, bool overwrite_ok) {
	char lrcpath[4096];
	if (!make_lrc_path(g.path, lrcpath, sizeof lrcpath)) { set_status("No track path"); return; }
	if (!overwrite_ok && access(lrcpath, F_OK) == 0) {
		/* ask confirm */
		g.pending = r;
		if (g.confirm_msg) lv_label_set_text(g.confirm_msg, "Overwrite existing .lrc?");
		if (g.confirm) lv_obj_remove_flag(g.confirm, LV_OBJ_FLAG_HIDDEN);
		return;
	}
	const char *text = (r->synced && r->synced[0]) ? r->synced : r->plain;
	if (!text || !*text) { set_status("No lyrics text"); return; }
	if (write_file(lrcpath, text)) {
		set_status("Saved. Reloaded lyrics.");
		reload_view();
	} else {
		set_status("Save failed");
	}
}

static void on_close(lv_event_t *e) { (void)e; ui_close(); }

static void on_confirm_no(lv_event_t *e) {
	(void)e;
	g.pending = NULL;
	if (g.confirm) lv_obj_add_flag(g.confirm, LV_OBJ_FLAG_HIDDEN);
}

static void on_confirm_yes(lv_event_t *e) {
	(void)e;
	ls_result_t *r = g.pending;
	g.pending = NULL;
	if (g.confirm) lv_obj_add_flag(g.confirm, LV_OBJ_FLAG_HIDDEN);
	if (r) do_save(r, true);
}

static void on_result_click(lv_event_t *e) {
	ls_result_t *r = lv_event_get_user_data(e);
	if (!r) return;
	do_save(r, false);
}

static lv_obj_t *mk_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, void *ud) {
	lv_obj_t *b = lv_obj_create(parent);
	lv_obj_remove_style_all(b);
	lv_obj_set_size(b, LV_PCT(100), 56);
	lv_obj_set_style_bg_opa(b, LV_OPA_20, 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(0xffffff), 0);
	lv_obj_set_style_radius(b, 10, 0);
	lv_obj_set_style_pad_hor(b, 12, 0);
	lv_obj_set_style_pad_ver(b, 8, 0);
	lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
	lv_obj_t *l = lv_label_create(b);
	lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
	lv_obj_set_style_text_font(l, type_body, 0);
	lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
	lv_obj_set_width(l, LV_PCT(100));
	lv_label_set_text(l, txt ? txt : "");
	lv_obj_center(l);
	return b;
}

static void clear_list(void) {
	if (g.list) lv_obj_clean(g.list);
}

static void show_results(void) {
	clear_list();
	if (!g.list) return;
	if (g.n == 0) {
		set_status("No lyrics found. Check Wi-Fi/connection.");
		return;
	}
	set_status("Tap a result to save");
	for (int i = 0; i < g.n; i++) {
		ls_result_t *r = &g.res[i];
		char line[320];
		snprintf(line, sizeof line, "%s - %s [%s]%s", r->artist[0] ? r->artist : "?",
			r->title[0] ? r->title : "?", r->source[0] ? r->source : "?",
			(r->synced && r->synced[0]) ? " synced" : " plain");
		lv_obj_t *btn = mk_btn(g.list, line, on_result_click, r);
		(void)btn;
	}
}

static void ui_destroy(void) {
	if (g.poll) { lv_timer_delete(g.poll); g.poll = NULL; }
	if (g.confirm) { lv_obj_delete(g.confirm); g.confirm = NULL; }
	if (g.panel) { lv_obj_delete(g.panel); g.panel = NULL; }
	g.scr = NULL; g.status = NULL; g.list = NULL; g.confirm_msg = NULL; g.pending = NULL;
	g.close_when_done = false;
}

static void ui_close(void) {
	if (g.job) {
		atomic_store(&g.job->cancel, true);
		g.close_when_done = true;
		if (g.status) set_status("Closing...");
		/* hide but keep poll to reap thread */
		if (g.panel) lv_obj_add_flag(g.panel, LV_OBJ_FLAG_HIDDEN);
		return;
	}
	ui_destroy();
	clear_results();
	g.busy = false;
	g.path[0] = '\0';
}

static void poll_cb(lv_timer_t *t) {
	(void)t;
	if (!g.job) return;
	if (!atomic_load(&g.job->done)) return;
	ls_job_t *job = g.job;
	pthread_join(job->thread, NULL);
	g.job = NULL;
	g.busy = false;
	if (g.close_when_done) {
		for (int i = 0; i < job->n; i++) free_result(&job->res[i]);
		job_free(job);
		ui_destroy();
		clear_results();
		g.path[0] = '\0';
		return;
	}
	clear_results();
	g.n = job->n;
	if (g.n > MAX_RESULTS) g.n = MAX_RESULTS;
	for (int i = 0; i < g.n; i++) {
		g.res[i] = job->res[i];
		job->res[i].synced = NULL;
		job->res[i].plain = NULL;
	}
	job->n = 0;
	job_free(job);
	show_results();
}

static void build_ui(void) {
	g.panel = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(g.panel);
	lv_obj_set_size(g.panel, 440, 700);
	lv_obj_center(g.panel);
	lv_obj_set_style_bg_color(g.panel, lv_color_hex(0x1a1a1a), 0);
	lv_obj_set_style_bg_opa(g.panel, LV_OPA_90, 0);
	lv_obj_set_style_radius(g.panel, 16, 0);
	lv_obj_set_style_pad_all(g.panel, 14, 0);
	lv_obj_set_flex_flow(g.panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(g.panel, 10, 0);

	lv_obj_t *title = lv_label_create(g.panel);
	lv_obj_set_style_text_font(title, type_body, 0);
	lv_obj_set_style_text_color(title, lv_color_hex(0xffffff), 0);
	lv_label_set_text(title, "Lyrics search");

	g.status = lv_label_create(g.panel);
	lv_obj_set_style_text_font(g.status, type_body, 0);
	lv_obj_set_style_text_color(g.status, lv_color_hex(0xcccccc), 0);
	lv_label_set_long_mode(g.status, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(g.status, LV_PCT(100));
	lv_label_set_text(g.status, "Starting...");

	g.list = lv_obj_create(g.panel);
	lv_obj_remove_style_all(g.list);
	lv_obj_set_width(g.list, LV_PCT(100));
	lv_obj_set_flex_grow(g.list, 1);
	lv_obj_set_flex_flow(g.list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(g.list, 8, 0);
	lv_obj_set_scroll_dir(g.list, LV_DIR_VER);

	lv_obj_t *close = mk_btn(g.panel, "Close", on_close, NULL);
	lv_obj_set_size(close, LV_PCT(100), 48);

	/* confirm overlay */
	g.confirm = lv_obj_create(g.panel);
	lv_obj_remove_style_all(g.confirm);
	lv_obj_set_size(g.confirm, LV_PCT(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_color(g.confirm, lv_color_hex(0x333333), 0);
	lv_obj_set_style_bg_opa(g.confirm, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(g.confirm, 10, 0);
	lv_obj_set_style_pad_all(g.confirm, 10, 0);
	lv_obj_set_flex_flow(g.confirm, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(g.confirm, 8, 0);
	lv_obj_add_flag(g.confirm, LV_OBJ_FLAG_HIDDEN);
	g.confirm_msg = lv_label_create(g.confirm);
	lv_obj_set_style_text_color(g.confirm_msg, lv_color_hex(0xffffff), 0);
	lv_obj_set_style_text_font(g.confirm_msg, type_body, 0);
	lv_label_set_text(g.confirm_msg, "Overwrite existing .lrc?");
	lv_obj_t *row = lv_obj_create(g.confirm);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, LV_PCT(100), 48);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(row, 8, 0);
	lv_obj_t *no = mk_btn(row, "No", on_confirm_no, NULL);
	lv_obj_set_size(no, LV_PCT(50), 48);
	lv_obj_t *yes = mk_btn(row, "Yes", on_confirm_yes, NULL);
	lv_obj_set_size(yes, LV_PCT(50), 48);
}

void lyricsearch_open(lyricsview_t *view) {
	if (g.panel || g.job) {
		/* already open; just bring to front */
		if (g.panel) lv_obj_move_foreground(g.panel);
		return;
	}
	const char *path = player_loaded_path();
	if (!path || !*path) return;

	memset(&g, 0, sizeof g);
	g.view = view;
	trim_copy(g.path, sizeof g.path, path);

	build_ui();

	ls_job_t *job = calloc(1, sizeof *job);
	if (!job) { set_status("Out of memory"); return; }
	trim_copy(job->q.path, sizeof job->q.path, path);
	/* prefill from tags for display/robustness */
	media_tags_t t; char err[64];
	if (tags_read(path, &t, err, sizeof err)) {
		trim_copy(job->q.title, sizeof job->q.title, t.title);
		trim_copy(job->q.artist, sizeof job->q.artist, t.artist[0] ? t.artist : t.album_artist);
		trim_copy(job->q.album, sizeof job->q.album, t.album);
		if (t.duration_ms > 0) job->q.dur_s = (int)(t.duration_ms / 1000);
	}
	if (!job->q.title[0]) {
		/* fallback to basename */
		const char *base = strrchr(path, '/'); base = base ? base + 1 : path;
		trim_copy(job->q.title, sizeof job->q.title, base);
		char *dot = strrchr(job->q.title, '.'); if (dot) *dot = '\0';
	}
	{
		char msg[320];
		snprintf(msg, sizeof msg, "Searching: %s%s%s", job->q.title, job->q.artist[0]?" - ":"", job->q.artist);
		set_status(msg);
	}

	g.job = job;
	g.busy = true;
	g.poll = lv_timer_create(poll_cb, 200, NULL);
	if (pthread_create(&job->thread, NULL, job_run, job) != 0) {
		g.job = NULL;
		g.busy = false;
		job_free(job);
		set_status("Cannot start search");
		return;
	}
}
