#ifndef R1_LIBRARY_LRC_H
#define R1_LIBRARY_LRC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Lyrics text, plain or synced (.lrc). Pure: nothing here touches the filesystem. */

#define LRC_MAX_BYTES 65536 /* text read; the rest is ignored */
#define LRC_MAX_LINES 2000

typedef struct {
	int64_t ms;		  /* the line's time, -1 for plain text */
	const char *text; /* NUL-terminated, in the lrc_t's buffer; "" for an empty line */
} lrc_line_t;

typedef struct {
	lrc_line_t *lines;
	size_t n;
	bool synced;
	char *buf; /* owns the text */
} lrc_t;

/* Parses up to LRC_MAX_BYTES of UTF-8, skipping a leading byte order mark and stopping at a NUL.
 * Synced if at least half the non-empty, non-metadata lines start with [mm:ss] or [mm:ss.f] (1-3
 * fractional digits). Spaces and tabs are allowed before and between timestamps. Each timestamp
 * gives one line, sorted by time with ties in file order. Untimed lines and enhanced LRC word tags
 * <mm:ss.xx> are dropped. The case-insensitive [offset:+-ms] shifts times by at most an hour,
 * clamping negative times to zero.
 * Plain text keeps tags and gives one line per CRLF, CR or LF with ms -1.
 * False only when out of memory (*out empty). */
bool lrc_parse(const char *text, size_t len, lrc_t *out);
void lrc_free(lrc_t *l);

/* The index of the last line whose ms <= ms, or -1 before the first (and for plain text). */
long lrc_line_at(const lrc_t *l, int64_t ms);

#endif
