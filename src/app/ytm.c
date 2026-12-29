#include "src/app/ytm.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "src/core/fsutil.h"
#include "src/core/prefs.h"

#define YTM_MAX_TRACKS 200
#define YTM_MAX_DL 64
#define YTM_NAME_MAX 96

static struct {
	loop_t *loop;
	bool started;
	bool wifi;
	char dir[768];
	char auth_path[900];
	char dl_state_path[900];
	char dl_dir[900];
	ytm_status_t st;
	ytm_track_t search[YTM_MAX_TRACKS];
	size_t nsearch;
	ytm_track_t liked[YTM_MAX_TRACKS];
	size_t nliked;
	ytm_track_t albums[YTM_MAX_TRACKS];
	size_t nalbums;
	ytm_track_t playlists[YTM_MAX_TRACKS];
	size_t nplaylists;
	ytm_download_t dls[YTM_MAX_DL];
	size_t ndl;
	uint64_t last_tick_ms;
} G;

static uint64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void ytm_log(const char *msg) {
	/* Never log tokens/cookies. */
	fprintf(stderr, "ytm: %s\n", msg ? msg : "(null)");
}

static void ytm_set_error(const char *code) {
	if (!code) code = "error";
	snprintf(G.st.last_error, sizeof(G.st.last_error), "%s", code);
	G.st.auth = YTM_ERROR;
}

static void path_join2(char *out, size_t cap, const char *a, const char *b) {
	if (!a) a = "";
	if (!b) b = "";
	snprintf(out, cap, "%s/%s", a, b);
}

static bool write_file_0600(const char *path, const char *data) {
	if (!path || !data) return false;
	char tmp[1024];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) return false;
	size_t n = strlen(data);
	ssize_t wr = write(fd, data, n);
	if (wr < 0 || (size_t)wr != n) {
		close(fd);
		unlink(tmp);
		return false;
	}
	fsync(fd);
	close(fd);
	if (rename(tmp, path) != 0) {
		unlink(tmp);
		return false;
	}
	fs_sync_dir(G.dir);
	return true;
}

static bool read_file_small(const char *path, char *out, size_t cap) {
	if (!path || !out || cap == 0) return false;
	out[0] = 0;
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	size_t n = fread(out, 1, cap - 1, f);
	fclose(f);
	out[n] = 0;
	return true;
}

const char *ytm_redact(const char *in, char *out, size_t cap) {
	/* Redact common secret-bearing patterns. Keeps shape but hides value. */
	if (!out || cap == 0) return "";
	out[0] = 0;
	if (!in) return out;
	size_t j = 0;
	for (size_t i = 0; in[i] && j + 1 < cap; i++) {
		/* redact after token/cookie/auth= */
		const char *p = in + i;
		if ((strncmp(p, "token=", 6) == 0) || (strncmp(p, "cookie=", 7) == 0) ||
		    (strncmp(p, "Authorization:", 14) == 0) || (strncmp(p, "auth=", 5) == 0)) {
			const char *eq = strchr(p, '=');
			const char *colon = strchr(p, ':');
			const char *sep = eq ? eq : colon;
			size_t k = sep ? (size_t)(sep - p + 1) : strlen(p);
			if (j + k + 8 >= cap) k = cap - j - 9;
			memcpy(out + j, p, k);
			j += k;
			out[j] = 0;
			const char *tag = "[REDACTED]";
			size_t t = strlen(tag);
			if (j + t + 1 < cap) {
				memcpy(out + j, tag, t);
				j += t;
				out[j] = 0;
			}
			/* skip until whitespace/end */
			while (in[i] && !isspace((unsigned char)in[i]) && in[i] != '&' && in[i] != ',') i++;
			if (!in[i]) break;
			i--; /* loop will increment */
			continue;
		}
		out[j++] = in[i];
		out[j] = 0;
	}
	return out;
}

bool ytm_safe_filename(const char *in, char *out, size_t cap) {
	if (!out || cap < 2) return false;
	out[0] = 0;
	if (!in || !*in) {
		snprintf(out, cap, "track");
		return true;
	}
	size_t j = 0;
	for (size_t i = 0; in[i] && j + 1 < cap && j < YTM_NAME_MAX; i++) {
		unsigned char c = (unsigned char)in[i];
		if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
		    c == '<' || c == '>' || c == '|' || c < 0x20) {
			if (j && out[j - 1] != '_') out[j++] = '_';
		} else if (isspace(c)) {
			if (j && out[j - 1] != ' ') out[j++] = ' ';
		} else if (c == '.') {
			if (j && out[j - 1] == '.') continue;
			out[j++] = '.';
		} else {
			out[j++] = (char)c;
		}
	}
	while (j > 0 && (out[j - 1] == ' ' || out[j - 1] == '.' || out[j - 1] == '_')) j--;
	size_t start = 0;
	while (start < j && (out[start] == '.' || out[start] == ' ' || out[start] == '_')) start++;
	if (start > 0) {
		size_t n = j - start;
		memmove(out, out + start, n);
		j = n;
	}
	out[j] = 0;
	if (j == 0 || strcmp(out, ".") == 0 || strcmp(out, "..") == 0) snprintf(out, cap, "track");
	return true;
}

uint32_t ytm_backoff_ms(int attempts) {
	if (attempts < 1) attempts = 1;
	/* 1s,2s,4s,8s,16s,30s cap */
	uint32_t ms = 1000u;
	for (int i = 1; i < attempts && ms < 30000u; i++) {
		if (ms > 15000u) { ms = 30000u; break; }
		ms *= 2u;
	}
	if (ms > 30000u) ms = 30000u;
	return ms;
}

static void ytm_ensure_dirs(void) {
	if (G.dir[0]) fs_make_dirs(G.dir);
	if (G.dl_dir[0]) fs_make_dirs(G.dl_dir);
}

static void ytm_load_auth(void) {
	char buf[1024];
	G.st.auth = YTM_SIGNED_OUT;
	G.st.user[0] = 0;
	if (!read_file_small(G.auth_path, buf, sizeof(buf))) return;
	/* Minimal parse: look for "user":"..." and presence of token marker. */
	char *u = strstr(buf, "\"user\":\"");
	if (u) {
		u += 8;
		size_t i = 0;
		while (u[i] && u[i] != '"' && i + 1 < sizeof(G.st.user)) {
			G.st.user[i] = u[i];
			i++;
		}
		G.st.user[i] = 0;
	}
	if (strstr(buf, "\"token\"") || strstr(buf, "\"cookie\"") || strstr(buf, "\"oauth\"")) {
		G.st.auth = YTM_SIGNED_IN;
	}
}

static void ytm_save_auth(const char *user, const char *secret_blob) {
	/* Store minimally. Real impl should encrypt; we at least keep 0600 and never log. */
	char json[2048];
	const char *u = user ? user : "";
	const char *s = secret_blob ? secret_blob : "";
	/* secret_blob expected as already-structured json fragment/value; keep simple */
	snprintf(json, sizeof(json), "{\"user\":\"%s\",\"token\":\"%s\"}\n", u, s);
	if (write_file_0600(G.auth_path, json)) {
		snprintf(G.st.user, sizeof(G.st.user), "%s", u);
		G.st.auth = YTM_SIGNED_IN;
		G.st.last_error[0] = 0;
	} else {
		ytm_set_error("auth-save-failed");
	}
}

static void ytm_clear_auth(void) {
	unlink(G.auth_path);
	G.st.user[0] = 0;
	G.st.auth = YTM_SIGNED_OUT;
	G.st.last_error[0] = 0;
}

static const char *dl_state_name(ytm_dl_state_t s) {
	switch (s) {
	case YTM_DL_QUEUED: return "queued";
	case YTM_DL_RUNNING: return "running";
	case YTM_DL_PAUSED: return "paused";
	case YTM_DL_FAILED: return "failed";
	case YTM_DL_DONE: return "done";
	case YTM_DL_CANCELED: return "canceled";
	}
	return "queued";
}

static ytm_dl_state_t dl_state_parse(const char *s) {
	if (!s) return YTM_DL_QUEUED;
	if (strcmp(s, "running") == 0) return YTM_DL_RUNNING;
	if (strcmp(s, "paused") == 0) return YTM_DL_PAUSED;
	if (strcmp(s, "failed") == 0) return YTM_DL_FAILED;
	if (strcmp(s, "done") == 0) return YTM_DL_DONE;
	if (strcmp(s, "canceled") == 0) return YTM_DL_CANCELED;
	return YTM_DL_QUEUED;
}

static void ytm_save_downloads(void) {
	char tmp[1024];
	snprintf(tmp, sizeof(tmp), "%s.tmp", G.dl_state_path);
	FILE *f = fopen(tmp, "wb");
	if (!f) return;
	for (size_t i = 0; i < G.ndl; i++) {
		ytm_download_t *d = &G.dls[i];
		/* tab-separated; fields sanitized (no tabs/newlines) */
		fprintf(f, "%s\t%s\t%s\t%s\t%s\t%s\t%llu\t%llu\t%d\t%llu\t%s\t%d\n",
			d->id, d->video_id, d->title, d->artist, d->path, d->part_path,
			(unsigned long long)d->bytes_have, (unsigned long long)d->bytes_total,
			d->attempts, (unsigned long long)d->next_retry_ms,
			dl_state_name(d->state), d->last_err);
	}
	fflush(f);
	fsync(fileno(f));
	fclose(f);
	if (rename(tmp, G.dl_state_path) != 0) {
		unlink(tmp);
		return;
	}
	fs_sync_dir(G.dir);
}

static void cut_tabs(char *s) {
	for (char *p = s; p && *p; p++) {
		if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
	}
}

static void ytm_load_downloads(void) {
	G.ndl = 0;
	FILE *f = fopen(G.dl_state_path, "rb");
	if (!f) return;
	char line[4096];
	while (fgets(line, sizeof(line), f) && G.ndl < YTM_MAX_DL) {
		char *cols[12] = {0};
		int n = 0;
		char *p = line;
		cols[n++] = p;
		for (; *p && n < 12; p++) {
			if (*p == '\n' || *p == '\r') { *p = 0; break; }
			if (*p == '\t') { *p = 0; cols[n++] = p + 1; }
		}
		if (n < 11) continue;
		ytm_download_t *d = &G.dls[G.ndl++];
		memset(d, 0, sizeof(*d));
		snprintf(d->id, sizeof(d->id), "%.63s", cols[0] ? cols[0] : "");
		snprintf(d->video_id, sizeof(d->video_id), "%.31s", cols[1] ? cols[1] : "");
		snprintf(d->title, sizeof(d->title), "%.255s", cols[2] ? cols[2] : "");
		snprintf(d->artist, sizeof(d->artist), "%.255s", cols[3] ? cols[3] : "");
		snprintf(d->path, sizeof(d->path), "%.1023s", cols[4] ? cols[4] : "");
		snprintf(d->part_path, sizeof(d->part_path), "%.1023s", cols[5] ? cols[5] : "");
		d->bytes_have = (uint64_t)strtoull(cols[6], NULL, 10);
		d->bytes_total = (uint64_t)strtoull(cols[7], NULL, 10);
		d->attempts = atoi(cols[8]);
		d->next_retry_ms = (uint64_t)strtoull(cols[9], NULL, 10);
		d->state = dl_state_parse(cols[10]);
		d->last_err = (n > 11) ? atoi(cols[11]) : 0;
		/* Running jobs from previous crash become queued/paused for recovery. */
		if (d->state == YTM_DL_RUNNING) d->state = YTM_DL_QUEUED;
	}
	fclose(f);
}

static ytm_download_t *find_dl(const char *video_id) {
	if (!video_id) return NULL;
	for (size_t i = 0; i < G.ndl; i++) {
		if (strcmp(G.dls[i].video_id, video_id) == 0) return &G.dls[i];
	}
	return NULL;
}

static void ytm_update_counts(void) {
	size_t active = 0;
	for (size_t i = 0; i < G.ndl; i++) {
		if (G.dls[i].state == YTM_DL_QUEUED || G.dls[i].state == YTM_DL_RUNNING) active++;
	}
	G.st.downloads = G.ndl;
	G.st.downloads_active = active;
}

static void ytm_reconcile_download(ytm_download_t *d) {
	if (!d) return;
	struct stat st;
	if (d->state == YTM_DL_DONE) {
		if (stat(d->path, &st) != 0 || st.st_size <= 0) {
			/* DB/state mismatch: output missing => mark failed for retry. */
			d->state = YTM_DL_FAILED;
			d->last_err = ENOENT;
		} else {
			d->bytes_have = (uint64_t)st.st_size;
			if (d->bytes_total < d->bytes_have) d->bytes_total = d->bytes_have;
		}
		return;
	}
	if (d->part_path[0] && stat(d->part_path, &st) == 0 && st.st_size >= 0) {
		d->bytes_have = (uint64_t)st.st_size;
	} else if (d->path[0] && stat(d->path, &st) == 0 && st.st_size > 0) {
		/* Completed file exists but state wasn't saved. */
		d->state = YTM_DL_DONE;
		d->bytes_have = (uint64_t)st.st_size;
		if (d->bytes_total < d->bytes_have) d->bytes_total = d->bytes_have;
		d->last_err = 0;
	}
}

static void ytm_reconcile_all(void) {
	for (size_t i = 0; i < G.ndl; i++) ytm_reconcile_download(&G.dls[i]);
	ytm_update_counts();
}

void ytm_start(loop_t *loop, const char *state_dir) {
	memset(&G, 0, sizeof(G));
	G.loop = loop;
	G.started = true;
	G.st.auth = YTM_SIGNED_OUT;
	if (state_dir) snprintf(G.dir, sizeof(G.dir), "%s/ytm", state_dir);
	else snprintf(G.dir, sizeof(G.dir), "ytm");
	path_join2(G.auth_path, sizeof(G.auth_path), G.dir, "auth.json");
	path_join2(G.dl_state_path, sizeof(G.dl_state_path), G.dir, "downloads.tsv");
	/* Downloads land under music dir by default; caller may override later via prefs. */
	const char *music = prefs_get("library.path", "/media");
	snprintf(G.dl_dir, sizeof(G.dl_dir), "%s/YouTube Music", music ? music : "/media");
	ytm_ensure_dirs();
	ytm_load_auth();
	ytm_load_downloads();
	ytm_reconcile_all();
	ytm_save_downloads();
	ytm_log("started");
}

void ytm_shutdown(void) {
	if (!G.started) return;
	ytm_save_downloads();
	G.started = false;
	ytm_log("shutdown");
}

void ytm_wifi_changed(bool connected) {
	G.wifi = connected;
	if (!connected) {
		/* Pause running network transfers; keep partial files. */
		for (size_t i = 0; i < G.ndl; i++) {
			if (G.dls[i].state == YTM_DL_RUNNING) {
				G.dls[i].state = YTM_DL_QUEUED;
				G.dls[i].last_err = ENETDOWN;
			}
		}
		ytm_save_downloads();
		ytm_update_counts();
		return;
	}
	/* On reconnect, queued items become eligible; actual fetch is helper-driven. */
	ytm_update_counts();
}

void ytm_sign_in_begin(const char *code_or_cookie) {
	if (!code_or_cookie || !*code_or_cookie) {
		ytm_set_error("missing-auth");
		return;
	}
	/* MVP: accept opaque token/cookie blob and store. Real impl should exchange via helper. */
	G.st.auth = YTM_SIGNING_IN;
	/* do not log secret */
	ytm_save_auth("YouTube Music", code_or_cookie);
	if (G.st.auth == YTM_SIGNED_IN) ytm_log("signed in");
}

void ytm_sign_out(void) {
	ytm_clear_auth();
	ytm_log("signed out");
}

bool ytm_signed_in(void) {
	return G.st.auth == YTM_SIGNED_IN;
}

void ytm_status_get(ytm_status_t *out) {
	if (!out) return;
	*out = G.st;
}


size_t ytm_search(const char *query, const ytm_track_t **out) {
	/* MVP: no built-in HTTP; return cached results. Query stored for helper refresh. */
	if (query && *query) prefs_set("ytm.last_query", query);
	if (out) *out = G.search;
	return G.nsearch;
}

size_t ytm_liked(const ytm_track_t **out) { if (out) *out = G.liked; return G.nliked; }
size_t ytm_albums(const ytm_track_t **out) { if (out) *out = G.albums; return G.nalbums; }
size_t ytm_playlists(const ytm_track_t **out) { if (out) *out = G.playlists; return G.nplaylists; }

bool ytm_refresh(const char *kind) {
	/* Hook: real refresh requires helper process / API client.
	 * Return false when not wired, but keep state safe. */
	if (!kind) kind = "";
	if (!G.wifi) {
		snprintf(G.st.last_error, sizeof(G.st.last_error), "no-network");
		return false;
	}
	if (G.st.auth != YTM_SIGNED_IN) {
		snprintf(G.st.last_error, sizeof(G.st.last_error), "not-signed-in");
		return false;
	}
	/* Placeholder: no helper wired in this slice build. */
	char msg[128];
	snprintf(msg, sizeof(msg), "refresh %s: helper not wired", kind);
	ytm_log(msg);
	snprintf(G.st.last_error, sizeof(G.st.last_error), "helper-not-wired");
	return false;
}

bool ytm_track_path(const ytm_track_t *t, char *out, size_t cap) {
	if (!t || !out || cap == 0 || !t->video_id[0]) return false;
	snprintf(out, cap, "ytm:track:%s", t->video_id);
	return true;
}

bool ytm_resolve_stream(const char *video_id, char *url_out, size_t cap) {
	/* Hook: helper resolves signed stream URL. Never log URL with tokens. */
	if (!video_id || !*video_id || !url_out || cap == 0) return false;
	url_out[0] = 0;
	(void)video_id;
	return false;
}

bool ytm_download_path_for(const char *video_id, char *out, size_t cap) {
	ytm_download_t *d = find_dl(video_id);
	if (!d || !out || cap == 0) return false;
	snprintf(out, cap, "%s", d->path);
	return d->path[0] != 0;
}

static void make_dl_paths(ytm_download_t *d) {
	char name[YTM_NAME_MAX + 1];
	char base[320];
	char tmp[256];
	if (d->title[0])
		snprintf(tmp, sizeof(tmp), "%.100s - %.120s", d->artist[0] ? d->artist : "YouTube Music", d->title);
	else
		snprintf(tmp, sizeof(tmp), "ytm-%.31s", d->video_id);
	ytm_safe_filename(tmp, name, sizeof(name));
	/* stable id-based suffix avoids collisions */
	snprintf(base, sizeof(base), "%s [%.8s]", name, d->video_id[0] ? d->video_id : "track");
	ytm_safe_filename(base, name, sizeof(name));
	snprintf(d->path, sizeof(d->path), "%s/%s.m4a", G.dl_dir, name);
	snprintf(d->part_path, sizeof(d->part_path), "%s/%s.m4a.part", G.dl_dir, name);
}

bool ytm_download_enqueue(const ytm_track_t *t) {
	if (!t || !t->video_id[0]) return false;
	ytm_ensure_dirs();
	ytm_download_t *d = find_dl(t->video_id);
	if (d) {
		if (d->state == YTM_DL_DONE) return true;
		if (d->state == YTM_DL_CANCELED || d->state == YTM_DL_FAILED) {
			d->state = YTM_DL_QUEUED;
			d->last_err = 0;
			d->next_retry_ms = 0;
		}
		ytm_update_counts();
		ytm_save_downloads();
		return true;
	}
	if (G.ndl >= YTM_MAX_DL) {
		snprintf(G.st.last_error, sizeof(G.st.last_error), "download-queue-full");
		return false;
	}
	d = &G.dls[G.ndl++];
	memset(d, 0, sizeof(*d));
	snprintf(d->id, sizeof(d->id), "ytm:%s", t->video_id);
	snprintf(d->video_id, sizeof(d->video_id), "%s", t->video_id);
	snprintf(d->title, sizeof(d->title), "%s", t->title);
	snprintf(d->artist, sizeof(d->artist), "%s", t->artist);
	cut_tabs(d->title);
	cut_tabs(d->artist);
	make_dl_paths(d);
	d->state = YTM_DL_QUEUED;
	d->bytes_have = 0;
	d->bytes_total = 0;
	d->attempts = 0;
	d->next_retry_ms = 0;
	d->last_err = 0;
	ytm_reconcile_download(d);
	ytm_update_counts();
	ytm_save_downloads();
	ytm_log("download queued");
	return true;
}

bool ytm_download_cancel(const char *video_id) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return false;
	d->state = YTM_DL_CANCELED;
	d->next_retry_ms = 0;
	/* keep partial file for resume? cancel means user canceled; remove partial. */
	if (d->part_path[0]) unlink(d->part_path);
	d->bytes_have = 0;
	ytm_update_counts();
	ytm_save_downloads();
	return true;
}

bool ytm_download_retry(const char *video_id) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return false;
	if (d->state == YTM_DL_DONE) return true;
	d->state = YTM_DL_QUEUED;
	d->next_retry_ms = 0;
	d->last_err = 0;
	ytm_update_counts();
	ytm_save_downloads();
	return true;
}

bool ytm_download_pause(const char *video_id) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return false;
	if (d->state == YTM_DL_RUNNING || d->state == YTM_DL_QUEUED) {
		d->state = YTM_DL_PAUSED;
		ytm_update_counts();
		ytm_save_downloads();
	}
	return true;
}

bool ytm_download_resume(const char *video_id) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return false;
	if (d->state == YTM_DL_PAUSED || d->state == YTM_DL_FAILED || d->state == YTM_DL_CANCELED) {
		d->state = YTM_DL_QUEUED;
		d->next_retry_ms = 0;
		ytm_update_counts();
		ytm_save_downloads();
	}
	return true;
}

size_t ytm_downloads(const ytm_download_t **out) {
	if (out) *out = G.dls;
	return G.ndl;
}

void ytm_download_set_running(const char *video_id) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return;
	d->state = YTM_DL_RUNNING;
	d->last_err = 0;
	ytm_update_counts();
}

void ytm_download_progress(const char *video_id, uint64_t have, uint64_t total) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return;
	d->bytes_have = have;
	if (total) d->bytes_total = total;
	if (d->state == YTM_DL_QUEUED) d->state = YTM_DL_RUNNING;
}

void ytm_download_done(const char *video_id) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return;
	/* Promote .part to final path atomically when present. */
	if (d->part_path[0]) {
		struct stat st;
		if (stat(d->part_path, &st) == 0) {
			if (rename(d->part_path, d->path) != 0) {
				d->state = YTM_DL_FAILED;
				d->last_err = errno ? errno : EIO;
				d->attempts++;
				d->next_retry_ms = now_ms() + ytm_backoff_ms(d->attempts);
				ytm_save_downloads();
				ytm_update_counts();
				return;
			}
			d->bytes_have = (uint64_t)st.st_size;
			if (d->bytes_total < d->bytes_have) d->bytes_total = d->bytes_have;
		}
	}
	ytm_reconcile_download(d);
	d->state = YTM_DL_DONE;
	d->last_err = 0;
	d->next_retry_ms = 0;
	ytm_update_counts();
	ytm_save_downloads();
	ytm_log("download done");
}

void ytm_download_fail(const char *video_id, int err, const char *code) {
	ytm_download_t *d = find_dl(video_id);
	if (!d) return;
	d->state = YTM_DL_FAILED;
	d->last_err = err ? err : EIO;
	d->attempts++;
	d->next_retry_ms = now_ms() + ytm_backoff_ms(d->attempts);
	if (code && *code) snprintf(G.st.last_error, sizeof(G.st.last_error), "%s", code);
	/* keep partial for resume */
	ytm_update_counts();
	ytm_save_downloads();
	ytm_log("download failed");
}

void ytm_download_tick(uint64_t now) {
	if (!G.started) return;
	bool changed = false;
	for (size_t i = 0; i < G.ndl; i++) {
		ytm_download_t *d = &G.dls[i];
		ytm_reconcile_download(d);
		if (d->state == YTM_DL_FAILED && d->next_retry_ms && now >= d->next_retry_ms) {
			/* auto-retry with backoff; only when wifi up */
			if (G.wifi) {
				d->state = YTM_DL_QUEUED;
				d->next_retry_ms = 0;
				changed = true;
			}
		}
		/* Rate/queue guard: only one RUNNING at a time in this simple manager. */
	}
	/* enforce single active running */
	bool has_running = false;
	for (size_t i = 0; i < G.ndl; i++) {
		ytm_download_t *d = &G.dls[i];
		if (d->state == YTM_DL_RUNNING) {
			if (has_running) { d->state = YTM_DL_QUEUED; changed = true; }
			else has_running = true;
		}
	}
	if (changed) ytm_save_downloads();
	ytm_update_counts();
}
