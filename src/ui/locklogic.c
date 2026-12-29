#include "src/app/clock.h"
#include "src/ui/locklogic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/core/lang.h"
#include "src/core/prefs.h"
#include "src/ui/fonts/fonts.h"
#include "src/ui/palette.h"

static const char *const layout_names[] = {"cover", "full", "clock"};
static const char *const font_names[] = {"bold", "serif", "rounded", "tall"}; /* once also light, regular and mono: bold now */
static const char *const date_names[] = {"long", "short", "none"}; /* and numeric: long */
static const char *const colour_names[] = {"tint", "gradient", "white", "accent", "custom"};
#define LOCK_TONE_GAP 56 /* two tones closer than this in every channel read as one (a grey cover's tint and white) */
_Static_assert(sizeof colour_names / sizeof colour_names[0] == LOCK_COLOUR_COUNT, "a name each");
#define N(a) (sizeof(a) / sizeof((a)[0]))

/* The index of value in names, or def for anything else. */
static int parse(const char *value, const char *const *names, size_t n, int def) {
	for (size_t i = 0; i < n; i++)
		if (strcmp(value, names[i]) == 0) return (int)i;
	return def;
}

/* value as a whole number from 0 to max, or def for anything else. */
static int number(const char *value, int max, int def) {
	char *end;
	long v = strtol(value, &end, 10);
	return end == value || *end || v < 0 || v > max ? def : (int)v;
}

void lock_prefs_read(lock_prefs_t *out) {
	out->on = strcmp(prefs_get("lock.on", "1"), "0") != 0;
	out->layout = (lock_layout_t)parse(prefs_get("lock.layout", ""), layout_names, N(layout_names), LOCK_LAYOUT_COVER);
	out->font = (lock_font_t)parse(prefs_get("lock.clock_style", ""), font_names, N(font_names), LOCK_FONT_BOLD);
	out->date = (lock_date_t)parse(prefs_get("lock.date_fmt", "long"), date_names, N(date_names), LOCK_DATE_LONG);
	out->colour = (lock_colour_t)parse(prefs_get("lock.colour", ""), colour_names, N(colour_names), LOCK_COLOUR_GRADIENT);
	out->hue = number(prefs_get("lock.hue", ""), ACCENT_HUES - 1, LOCK_HUE_DEF);
	out->blur = number(prefs_get("lock.full_blur", ""), 100, LOCK_BLUR_DEF);
}

/* Each set is a write, fsync and rename: only a key that changed pays it. */
static void put(const char *key, const char *value) {
	if (strcmp(prefs_get(key, ""), value) != 0) prefs_set(key, value);
}

static void put_number(const char *key, int value) {
	char v[12];
	snprintf(v, sizeof v, "%d", value);
	put(key, v);
}

void lock_prefs_write(const lock_prefs_t *p) {
	lock_prefs_t cur;
	lock_prefs_read(&cur);
	if (cur.on != p->on) put("lock.on", p->on ? "1" : "0");
	if (cur.layout != p->layout) put("lock.layout", layout_names[p->layout]);
	if (cur.font != p->font) put("lock.clock_style", font_names[p->font]);
	if (cur.date != p->date) put("lock.date_fmt", date_names[p->date]);
	if (cur.colour != p->colour) put("lock.colour", colour_names[p->colour]);
	if (cur.hue != p->hue) put_number("lock.hue", p->hue);
	if (cur.blur != p->blur) put_number("lock.full_blur", p->blur);
}

void lock_time_text(int hour, int minute, bool h24, char *hm, size_t n, char *ampm, size_t an) {
	if (h24) {
		snprintf(hm, n, "%02d:%02d", hour, minute);
		if (an) ampm[0] = '\0';
		return;
	}
	int h = hour % 12;
	snprintf(hm, n, "%d:%02d", h ? h : 12, minute);
	snprintf(ampm, an, "%s", clock_ampm(hour >= 12));
}

void lock_date_text(lock_date_t f, int month, int day, int wday, char *buf, size_t n) {
	if (n == 0) return;
	buf[0] = '\0';
	if (f == LOCK_DATE_NONE || wday < 0 || wday > 6 || month < 1 || month > 12) return;
	switch (f) {
	/* TR: weekday, day of month, month, all in full: "Friday, 23 October". */
	case LOCK_DATE_LONG:
		snprintf(buf, n, tr("%1$s, %2$d %3$s"), lang_weekday(wday, false), day, lang_month_in_date(month - 1, false));
		break;
	/* TR: short weekday, day of month, short month: "Fri 23 Oct". */
	case LOCK_DATE_SHORT:
		snprintf(buf, n, tr("%1$s %2$d %3$s"), lang_weekday(wday, true), day, lang_month_in_date(month - 1, true));
		break;
	default: break;
	}
}

void lock_big_text(int hour, int minute, bool h24, char *h, size_t hn, char *m, size_t mn) {
	int h12 = hour % 12 ? hour % 12 : 12;
	snprintf(h, hn, "%02d", h24 ? hour : h12);
	snprintf(m, mn, "%02d", minute);
}

uint32_t lock_minutes_rgb(uint32_t hours, uint32_t text, uint32_t dim) {
	for (int shift = 0; shift <= 16; shift += 8)
		if (abs((int)(hours >> shift & 255) - (int)(text >> shift & 255)) >= LOCK_TONE_GAP) return text;
	return dim;
}

lock_layout_t lock_layout_shown(lock_layout_t chosen, bool cover, bool clock) {
	if (!cover) return LOCK_LAYOUT_CLOCK;
	return chosen == LOCK_LAYOUT_CLOCK && !clock ? LOCK_LAYOUT_COVER : chosen;
}

const lv_font_t *lock_font(lock_font_t f, bool big) {
	static const lv_font_t *const fonts[][2] = {
		[LOCK_FONT_BOLD] = {&lock_bold, &lock_bold_big},
		[LOCK_FONT_SERIF] = {&lock_serif, &lock_serif_big},
		[LOCK_FONT_ROUNDED] = {&lock_rounded, &lock_rounded_big},
		[LOCK_FONT_TALL] = {&lock_tall, &lock_tall_big},
	};
	if ((int)f < 0 || (int)f >= (int)N(fonts)) f = LOCK_FONT_BOLD;
	return fonts[f][big];
}
