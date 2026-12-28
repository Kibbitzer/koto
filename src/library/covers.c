#include "src/core/msgq.h"
#include "src/library/library.h"
#include "src/library/scanner.h"
#include "src/library/thumb.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BATCH 20 /* albums, and songs' own covers made, per transaction */
#define PATH_CAP 4096

/* The images in an album's folder that may be its cover, best first: JPEGs
 * before PNGs, and .jpg before .jpeg of the same name. */
static const char *const folder_images[] = {"cover.jpg",  "cover.jpeg", "folder.jpg", "folder.jpeg", "front.jpg",
											"front.jpeg", "cover.png",  "folder.png", "front.png"};
#define FOLDER_IMAGES (sizeof folder_images / sizeof *folder_images)

typedef struct {
	lib_scanner_t *s;
	library_writer_t *w;
	const char *root, *dir;
	int64_t t0;
	lib_event_t totals;
	lib_covers_times_t *times; /* NULL: not timed */
	struct present *present; /* the keys with a thumbnail file on the card, by hex */
	size_t n_present;
	bool listed; /* present is the directory's whole list (it was read in full) */
	const lib_folder_images_t *images; /* by folder */
	size_t batch; /* albums and songs' covers in this transaction */
	bool unsynced; /* sets were written since the last thumb_sync */
} pass_t;

/* A key with a thumbnail file in the covers directory: PACKED in mask when
 * its .r1c is there. */
typedef struct present {
	char hex[17];
	unsigned mask;
} present_t;
#define PACKED (1u << THUMB_SIZES)

static int cmp_present(const void *a, const void *b) {
	return strcmp(((const present_t *)a)->hex, ((const present_t *)b)->hex);
}

/* Lists the covers directory once: which keys have a "<hex>.r1c" file. A
 * ready album whose file is gone (the folder cleared by hand, a file lost) is
 * then made again although its source has not changed. If the directory
 * cannot be listed in full, every ready album counts as present, as before
 * this check. */
static void list_present(pass_t *p) {
	DIR *d = opendir(p->dir);
	struct dirent *de;
	size_t cap = 0;
	p->listed = d != NULL;
	while (d && (de = readdir(d))) {
		const char *name = de->d_name;
		size_t nl = strlen(name);
		unsigned bit = 0;
		if (nl == 20 && strcmp(name + 16, ".r1c") == 0)
			bit = PACKED;
		if (!bit)
			continue;
		if (p->n_present == cap) {
			size_t nc = cap ? 2 * cap : 256;
			present_t *np = realloc(p->present, nc * sizeof *np);
			if (!np) {
				free(p->present);
				p->present = NULL;
				p->n_present = 0;
				p->listed = false;
				break;
			}
			p->present = np;
			cap = nc;
		}
		present_t *e = &p->present[p->n_present++];
		memcpy(e->hex, name, 16);
		e->hex[16] = '\0';
		e->mask = bit;
	}
	if (d)
		closedir(d);
	if (!p->n_present)
		return;
	qsort(p->present, p->n_present, sizeof *p->present, cmp_present);
	size_t out = 0;
	for (size_t i = 0; i < p->n_present; i++) {
		if (out && strcmp(p->present[out - 1].hex, p->present[i].hex) == 0)
			p->present[out - 1].mask |= p->present[i].mask;
		else
			p->present[out++] = p->present[i];
	}
	p->n_present = out;
}

/* hex's .r1c is in the covers directory, by list_present. Without a list (it
 * failed) every key counts as there. */
static bool files_present(const pass_t *p, const char *hex) {
	if (!p->listed)
		return true;
	if (!p->n_present)
		return false;
	present_t k;
	snprintf(k.hex, sizeof k.hex, "%s", hex);
	const present_t *e = bsearch(&k, p->present, p->n_present, sizeof *p->present, cmp_present);
	return e && e->mask & PACKED;
}

/* Where a cover lies: a track's embedded cover, or a whole image file
 * (offset and length 0). */
typedef struct {
	char rel[PATH_CAP]; /* relative to the root */
	uint64_t offset;
	uint32_t length;
	int64_t mtime, size;
	uint64_t key;
	char hex[17];
} source_t;

static int64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return msgq_timespec_ms(ts);
}

static int64_t now_us(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void emit(pass_t *p, lib_event_type_t type) {
	lib_event_t ev = p->totals;
	ev.type = type;
	ev.ms = (uint64_t)(now_ms() - p->t0);
	lib_scanner_emit(p->s, &ev);
}

/* root + "/" + rel ("" for the root) into out; false when it does not fit. */
static bool abs_path(const pass_t *p, const char *rel, char *out, size_t cap) {
	int n = rel[0] ? snprintf(out, cap, "%s/%s", p->root, rel) : snprintf(out, cap, "%s", p->root);
	return n >= 0 && (size_t)n < cap;
}

static bool is_image_name(const char *name) {
	const char *dot = strrchr(name, '.');
	return name[0] != '.' && dot &&
		   (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0 || strcasecmp(dot, ".png") == 0);
}

const lib_folder_pick_t lib_folder_pick_none = {.rank = FOLDER_IMAGES};

/* The first name of folder_images (any case), the smallest bytewise among names alike (the first to come); else the
 * folder's only JPEG or PNG, whatever its name (of several, which is the cover is not known). */
void lib_folder_pick(lib_folder_pick_t *pick, const char *name, int64_t mtime, int64_t size) {
	if (!is_image_name(name))
		return;
	size_t rank = 0;
	while (rank < FOLDER_IMAGES && strcasecmp(name, folder_images[rank]) != 0)
		rank++;
	pick->others += rank == FOLDER_IMAGES;
	if (pick->name && rank >= pick->rank)
		return;
	pick->rank = rank;
	pick->name = name;
	pick->mtime = mtime;
	pick->size = size;
}

void lib_folder_images_add(lib_folder_images_t *im, const char *folder, const lib_folder_pick_t *pick) {
	if (!pick->name || (pick->rank == FOLDER_IMAGES && pick->others != 1) || im->failed)
		return;
	if (im->n == im->cap) {
		size_t cap = im->cap ? 2 * im->cap : 64;
		lib_folder_image_t *v = realloc(im->v, cap * sizeof *v);
		if (!v) {
			im->failed = true;
			return;
		}
		im->v = v;
		im->cap = cap;
	}
	size_t fl = strlen(folder), cap = fl + 1 + strlen(pick->name) + 1;
	char *rel = malloc(cap);
	if (!rel) {
		im->failed = true;
		return;
	}
	snprintf(rel, cap, "%s%s%s", folder, fl ? "/" : "", pick->name);
	im->v[im->n++] = (lib_folder_image_t){.rel = rel, .folder = fl, .mtime = pick->mtime, .size = pick->size};
}

void lib_folder_images_free(lib_folder_images_t *im) {
	for (size_t i = 0; i < im->n; i++)
		free(im->v[i].rel);
	free(im->v);
	*im = (lib_folder_images_t){0};
}

static int cmp_folder(const void *a, const void *b) {
	const lib_folder_image_t *x = a, *y = b;
	int c = memcmp(x->rel, y->rel, x->folder < y->folder ? x->folder : y->folder);
	return c ? c : (x->folder > y->folder) - (x->folder < y->folder);
}

/* The image of the folder of the track at rel (relative to the root) into src. False when there is none. */
static bool find_folder_image(const pass_t *p, char *rel, source_t *src) {
	const char *slash = strrchr(rel, '/');
	lib_folder_image_t k = {.rel = rel, .folder = slash ? (size_t)(slash - rel) : 0};
	const lib_folder_image_t *f =
		p->images->n ? bsearch(&k, p->images->v, p->images->n, sizeof k, cmp_folder) : NULL;
	if (!f || strlen(f->rel) >= sizeof src->rel)
		return false;
	strcpy(src->rel, f->rel);
	src->offset = 0;
	src->length = 0;
	src->mtime = f->mtime;
	src->size = f->size;
	return true;
}

static void set_key(source_t *src) {
	src->key = thumb_key(src->rel, src->offset, src->length, src->mtime, src->size);
	snprintf(src->hex, sizeof src->hex, "%016" PRIx64, src->key);
}

/* The image embedded in a's track into src; false when it has none. */
static bool embedded_source(const lib_cover_album_t *a, source_t *src) {
	if (!a->has_track || !a->cover_length)
		return false;
	snprintf(src->rel, sizeof src->rel, "%s", a->track);
	src->offset = a->cover_offset;
	src->length = a->cover_length;
	src->mtime = a->mtime;
	src->size = a->size;
	set_key(src);
	return true;
}

/* The image in the folder of a's track that is the album's cover: 1 with src filled in, 0 for none, -1 on a database
 * error. Music's comes before an embedded one, unless the folder has other albums too (whose is it?) or it is the
 * embedded image (the same size: its thumbnails are there already). A book's is for want of an embedded one. */
static int folder_source(const pass_t *p, lib_cover_album_t *a, source_t *src) {
	if (!a->has_track || (a->book && a->cover_length) || !find_folder_image(p, a->track, src))
		return 0;
	if (a->cover_length) {
		if (src->size == (int64_t)a->cover_length)
			return 0;
		int shared = library_writer_folder_shared(p->w, a->track, a->id);
		if (shared)
			return shared < 0 ? -1 : 0;
	}
	set_key(src);
	return 1;
}

static void set_err(char *err, size_t errlen, const char *msg) {
	snprintf(err, errlen, "%s", msg);
}

/* What became of a cover: made; refused (the source itself is bad: not an
 * image, too large, empty, cut short); not read for now (the file could not
 * be opened or read, or memory ran out: retried next scan); not written (the
 * covers directory cannot take it: the pass stops). */
typedef enum { MADE, REFUSED, NOT_READ, NOT_WRITTEN, NO_OLD_SET } made_t;

/* "<what>: <strerror(errno)>" into err. */
static void set_errno(char *err, size_t errlen, const char *what) {
	snprintf(err, errlen, "%s: %s", what, strerror(errno));
}

/* True when key's .r1c is there and whole (one a power cut left in part is
 * made again); its colour goes to *color. */
static bool have_thumbs(const pass_t *p, uint64_t key, uint32_t *color) {
	char path[PATH_CAP];
	thumb_path(path, sizeof path, p->dir, key);
	return thumb_check(path, color);
}

/* Reads and decodes the cover at src (thumb_make_file: read as it decodes,
 * cancel checked between its rows) and writes its thumbnails; when not MADE, a
 * message in err. A file that cannot be opened or read, memory that ran out and a pass cancelled mid-cover are NOT_READ;
 * the source refused (not an image, too large, empty, shorter than the index
 * says when it changed since its tags were read) is REFUSED. */
static made_t make_thumbs(pass_t *p, const source_t *src, const atomic_bool *cancel, uint32_t *color,
						  char *err, size_t errlen) {
	char path[PATH_CAP];
	if (!abs_path(p, src->rel, path, sizeof path)) {
		set_err(err, errlen, "path too long");
		return REFUSED;
	}
	int64_t t0 = now_us();
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	if (fd < 0 || (src->length == 0 && fstat(fd, &st) != 0)) {
		set_errno(err, errlen, fd < 0 ? "cannot open" : "cannot stat");
		if (fd >= 0)
			close(fd);
		return NOT_READ;
	}
	uint64_t length = src->length ? src->length : (uint64_t)st.st_size;
	if (p->times)
		p->times->read_us += now_us() - t0;
	thumb_times_t *tt = p->times ? &p->times->thumb : NULL;
	thumb_t t[THUMB_SIZES];
	bool ok = thumb_make_file(fd, src->offset, length, p->dir, cancel, t, tt, err, errlen);
	close(fd);
	made_t made = ok ? MADE
				  : strcmp(err, "out of memory") == 0 || strcmp(err, "cancelled") == 0 ||
						  strncmp(err, "cannot read", 11) == 0
					  ? NOT_READ
					  : REFUSED;
	if (made == MADE && !thumb_write_set(p->dir, src->key, t, tt)) {
		char what[PATH_CAP + 32];
		snprintf(what, sizeof what, "cannot write %s/%s.r1c", p->dir, src->hex);
		set_errno(err, errlen, what);
		made = NOT_WRITTEN;
	}
	p->unsynced = p->unsynced || made == MADE;
	*color = made == MADE ? t[0].color : 0;
	thumb_free(t);
	return made;
}

/* Converts key's old files (four .r1t, from before covers were packed) into
 * its .r1c, without reading the source: MADE; NO_OLD_SET when they are not
 * all there and whole (the cover is then made from its source); NOT_READ
 * when memory ran out; NOT_WRITTEN when the .r1c could not be written (the
 * old files stay, and the loader still shows them). */
static made_t convert_thumbs(const pass_t *p, const source_t *src, uint32_t *color, char *err, size_t errlen) {
	thumb_times_t *tt = p->times ? &p->times->thumb : NULL;
	if (thumb_convert(p->dir, src->key, color, tt))
		return MADE;
	int e = errno;
	if (e == ENOENT || e == EINVAL)
		return NO_OLD_SET;
	char what[PATH_CAP + 32];
	snprintf(what, sizeof what, "cannot convert %s/%s-*.r1t", p->dir, src->hex);
	errno = e;
	set_errno(err, errlen, what);
	return e == ENOMEM ? NOT_READ : NOT_WRITTEN;
}

typedef enum { ALBUM_OK, ALBUM_STOP, ALBUM_DB_ERROR } album_t;

/* Records a cover's state: an album's, or (song) that of the image of a->cover_length bytes in the album's songs. */
static bool set_cover(const pass_t *p, const lib_cover_album_t *a, bool song, const char *hex, int state, uint32_t color) {
	return song ? library_writer_set_song_cover(p->w, a->id, a->cover_length, hex, state, color)
				: library_writer_set_cover(p->w, a->id, hex, state, color);
}

/* Brings a cover up to date with its source, found (NULL: it has none): an album's, or a song's own (song; title names
 * it in the log). A cover refused makes it failed (*refused true; NULL: not wanted); one not read or not written leaves
 * it pending (retried next scan, not counted as failed), and one not written stops the pass. a is kept as its row. */
static album_t check_cover(pass_t *p, lib_cover_album_t *a, bool song, const char *title, const source_t *found,
						   const atomic_bool *cancel, bool *refused) {
	const char *hex = found ? found->hex : "";
	if (refused)
		*refused = found && strcmp(hex, a->cover_src) == 0 && a->cover_state == LIB_COVER_FAILED;
	if (strcmp(hex, a->cover_src) == 0 && a->cover_state >= LIB_COVER_READY && a->cover_state <= LIB_COVER_FAILED &&
		(a->cover_state != LIB_COVER_READY || files_present(p, hex)))
		return ALBUM_OK;
	int state = found ? LIB_COVER_READY : LIB_COVER_NONE;
	uint32_t color = 0;
	made_t made = MADE;
	/* Thumbnails already there were made before the index was rebuilt, or
	 * before covers were packed. */
	if (found && !have_thumbs(p, found->key, &color)) {
		char err[2 * PATH_CAP];
		made = convert_thumbs(p, found, &color, err, sizeof err);
		/* A ready cover whose conversion failed keeps its row as it was: its
		 * old files are still there for the loader, and the next pass tries
		 * again. */
		if ((made == NOT_WRITTEN || made == NOT_READ) && a->cover_state == LIB_COVER_READY &&
			strcmp(hex, a->cover_src) == 0) {
			fprintf(stderr, "covers: %s: %s\n", title, err);
			return made == NOT_WRITTEN ? ALBUM_STOP : ALBUM_OK;
		}
		if (made == NO_OLD_SET)
			made = make_thumbs(p, found, cancel, &color, err, sizeof err);
		if (made == MADE) {
			p->totals.added++;
		} else {
			fprintf(stderr, "covers: %s: %s\n", title, err);
			state = made == REFUSED ? LIB_COVER_FAILED : LIB_COVER_PENDING;
			p->totals.failed += made == REFUSED;
			if (refused)
				*refused = made == REFUSED;
		}
	}
	if (!set_cover(p, a, song, hex, state, color))
		return ALBUM_DB_ERROR;
	snprintf(a->cover_src, sizeof a->cover_src, "%s", hex); /* as the row now is */
	a->cover_state = state;
	return made == NOT_WRITTEN ? ALBUM_STOP : ALBUM_OK;
}

void (*lib_covers_progress_hook)(const atomic_bool *cancel);

static bool commit(pass_t *p);

/* One more of what a transaction holds: after BATCH of them it is committed, the next begun and the progress sent. */
static bool batched(pass_t *p, const atomic_bool *cancel) {
	if (++p->batch < BATCH)
		return true;
	p->batch = 0;
	if (!commit(p) || !library_writer_begin(p->w))
		return false;
	emit(p, LIB_COVERS_PROGRESS);
	if (lib_covers_progress_hook)
		lib_covers_progress_hook(cancel);
	return true;
}

/* The songs' own covers: each of the images embedded in a's songs but the album cover's, of `shown` bytes. There may be
 * thousands (loose files in one folder), so those made, refused or found on the card count towards the batch as albums do. */
static album_t check_songs(pass_t *p, const lib_cover_album_t *a, const lib_song_image_t *images, size_t n,
						   uint32_t shown, const atomic_bool *cancel) {
	if (!library_writer_drop_song_cover(p->w, a->id, shown)) /* one that has become the album's */
		return ALBUM_DB_ERROR;
	album_t r = ALBUM_OK;
	for (size_t i = 0; i < n && r == ALBUM_OK && !atomic_load(cancel); i++) {
		lib_cover_album_t song;
		source_t src;
		if (images[i].length == shown)
			continue;
		if (!library_writer_song_image(p->w, a->id, &images[i], &song))
			return ALBUM_DB_ERROR;
		if (!embedded_source(&song, &src))
			continue;
		size_t added = p->totals.added, failed = p->totals.failed;
		r = check_cover(p, &song, true, song.track, &src, cancel, NULL);
		if (r != ALBUM_OK || (p->totals.added == added && p->totals.failed == failed &&
							  song.cover_state == images[i].cover_state && strcmp(song.cover_src, images[i].cover_src) == 0))
			continue;
		if (p->totals.added != added)
			emit(p, LIB_COVERS_PROGRESS); /* as for an album's */
		if (!batched(p, cancel))
			return ALBUM_DB_ERROR;
	}
	return r;
}

/* An album's cover (its folder's image; its embedded one when there is none or it could not be had), then its songs' own. Songs that all have one image are
 * an album with a cover, and show the folder's, most often the same picture made larger; where they have several, each
 * shows its own. Most albums have one image throughout: that costs them one look at their tracks. */
static album_t check_album(pass_t *p, lib_cover_album_t *a, const atomic_bool *cancel) {
	source_t src;
	lib_song_image_t *images = NULL;
	size_t n = 0;
	int folder = folder_source(p, a, &src);
	if (folder < 0 || !library_writer_drop_stale_song_covers(p->w, a->id))
		return ALBUM_DB_ERROR;
	if (folder && a->cover_length) {
		/* A folder image refused before, and not changed since: the embedded one stands in for it. */
		char refused_src[17];
		int state = 0, noted = library_writer_song_cover(p->w, a->id, 0, refused_src, &state);
		if (noted < 0)
			return ALBUM_DB_ERROR;
		folder = !(noted && state == LIB_COVER_FAILED && strcmp(refused_src, src.hex) == 0);
	}
	uint32_t shown = a->cover_length;
	bool refused = false;
	album_t r = ALBUM_OK;
	if (folder) {
		r = check_cover(p, a, false, a->title, &src, cancel, &refused);
		if (r == ALBUM_DB_ERROR || !a->cover_length)
			return r;
		if (refused && !library_writer_set_song_cover(p->w, a->id, 0, src.hex, LIB_COVER_FAILED, 0))
			return ALBUM_DB_ERROR;
		folder = a->cover_state == LIB_COVER_READY;
		if (folder)
			shown = src.size <= UINT32_MAX ? (uint32_t)src.size : 0;
	}
	if (!folder) {
		bool embedded = embedded_source(a, &src);
		album_t e = check_cover(p, a, false, a->title, embedded ? &src : NULL, cancel, NULL);
		r = r == ALBUM_STOP && e == ALBUM_OK ? ALBUM_STOP : e;
		if (r != ALBUM_OK || !embedded)
			return r;
	}
	if (r != ALBUM_OK)
		return r;
	if (!library_writer_song_images(p->w, a->id, &images, &n))
		return ALBUM_DB_ERROR;
	if (n > 1)
		r = check_songs(p, a, images, n, shown, cancel);
	else if (!library_writer_drop_album_song_covers(p->w, a->id))
		r = ALBUM_DB_ERROR;
	free(images);
	return r;
}

static bool ends_with(const char *s, size_t n, const char *suffix) {
	size_t sl = strlen(suffix);
	return n > sl && strcmp(s + n - sl, suffix) == 0;
}

static int cmp_keys(const void *a, const void *b) {
	return strcmp(((const lib_cover_key_t *)a)->hex, ((const lib_cover_key_t *)b)->hex);
}

/* Deletes the thumbnail files no ready cover uses, every .tmp file (a write
 * cut short) and every old .r1t file (a pass that ran to its end converted
 * those it could). False on a database error. */
static bool remove_orphans(const pass_t *p) {
	lib_cover_key_t *keys;
	size_t n;
	if (!library_writer_cover_keys(p->w, &keys, &n))
		return false;
	DIR *d = opendir(p->dir);
	struct dirent *de;
	while (d && (de = readdir(d))) {
		size_t nl = strlen(de->d_name);
		bool orphan = ends_with(de->d_name, nl, ".tmp") || ends_with(de->d_name, nl, ".r1t");
		if (!orphan && ends_with(de->d_name, nl, ".r1c")) {
			/* "<key>.r1c" */
			lib_cover_key_t k;
			memcpy(k.hex, de->d_name, nl < 16 ? nl : 16);
			k.hex[nl < 16 ? nl : 16] = '\0';
			orphan = nl != 20 || n == 0 || !bsearch(&k, keys, n, sizeof *keys, cmp_keys);
		}
		char path[PATH_CAP];
		if (orphan && snprintf(path, sizeof path, "%s/%s", p->dir, de->d_name) < (int)sizeof path &&
			unlink(path) != 0 && errno != ENOENT)
			fprintf(stderr, "covers: cannot delete %s: %s\n", path, strerror(errno));
	}
	if (d)
		closedir(d);
	free(keys);
	return true;
}

/* Commits the batch's rows, the covers they say are ready on the card first
 * (one sync for all of them): a power cut never leaves a ready cover without
 * its file. */
static bool commit(pass_t *p) {
	if (p->unsynced && !thumb_sync(p->dir, p->times ? &p->times->thumb : NULL))
		fprintf(stderr, "covers: cannot sync %s: %s\n", p->dir, strerror(errno));
	p->unsynced = false;
	return library_writer_commit(p->w);
}

/* The pass's end: *made is the thumbnail sets it made (NULL: not wanted). */
static covers_outcome_t ended(pass_t *p, size_t *made, covers_outcome_t out) {
	if (made)
		*made = p->totals.added;
	free(p->present);
	p->present = NULL;
	return out;
}

covers_outcome_t lib_covers_pass(lib_scanner_t *s, library_writer_t *w, const char *root, const char *covers_dir,
								 lib_folder_images_t *images, const atomic_bool *cancel, size_t *made, lib_covers_times_t *times) {
	pass_t p = {.s = s, .w = w, .root = root, .dir = covers_dir, .images = images, .t0 = now_ms(), .times = times};
	if (images->n > 1)
		qsort(images->v, images->n, sizeof *images->v, cmp_folder);
	struct stat st;
	int e = 0;
	if (mkdir(covers_dir, 0755) != 0 && errno != EEXIST)
		e = errno;
	else if (stat(covers_dir, &st) != 0)
		e = errno;
	else if (!S_ISDIR(st.st_mode))
		e = ENOTDIR;
	if (e) {
		fprintf(stderr, "covers: cannot create %s: %s\n", covers_dir, strerror(e));
		emit(&p, LIB_COVERS_DONE);
		return ended(&p, made, COVERS_DONE);
	}
	if (!library_writer_begin(w))
		return ended(&p, made, COVERS_FAILED);
	if (!library_writer_retry_refused_covers(w, THUMB_COVER_GEN))
		return ended(&p, made, COVERS_FAILED);
	if (!library_writer_album_count(w, &p.totals.total))
		return ended(&p, made, COVERS_FAILED);
	emit(&p, LIB_COVERS_PROGRESS); /* files 0: the total is known */
	list_present(&p);
	lib_cover_album_t a;
	int64_t after = 0;
	int rc = 0;
	bool cancelled = false, stopped = false;
	while (!(cancelled = atomic_load(cancel)) && (rc = library_writer_next_album(w, after, &a)) == 1) {
		after = a.id;
		lib_scanner_preview_album(s, a.artist, a.title);
		size_t added = p.totals.added;
		album_t r = check_album(&p, &a, cancel);
		if (r == ALBUM_DB_ERROR)
			return ended(&p, made, COVERS_FAILED); /* rolled back as the writer closes */
		p.totals.files++;
		if (p.totals.added != added)
			emit(&p, LIB_COVERS_PROGRESS); /* a set made, for a display that waits for one */
		/* The covers directory takes no more (full, read-only): every album
		 * after would decode its cover only to fail. */
		if ((stopped = r == ALBUM_STOP))
			break;
		if (!batched(&p, cancel))
			return ended(&p, made, COVERS_FAILED);
	}
	/* (Before the files no cover uses are removed.) */
	if (rc == 0 && !cancelled && !stopped && !library_writer_drop_lost_song_covers(w))
		return ended(&p, made, COVERS_FAILED);
	/* A pass cancelled or stopped keeps what it has done. */
	if (rc < 0 || !commit(&p))
		return ended(&p, made, COVERS_FAILED);
	if (cancelled)
		return ended(&p, made, COVERS_CANCELLED);
	if (!stopped && !remove_orphans(&p))
		return ended(&p, made, COVERS_FAILED);
	emit(&p, LIB_COVERS_DONE);
	return ended(&p, made, COVERS_DONE);
}
