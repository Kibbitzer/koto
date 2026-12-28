#ifndef R1_LIBRARY_SCANNER_H
#define R1_LIBRARY_SCANNER_H

#include "src/library/library.h"
#include "src/library/thumb.h"

#include <stdatomic.h>

/* Between library.c and scan.c (not for other callers): the scanner state
 * every library_t owns, and what of the library the scan thread reads (set
 * at open, never changed). */
typedef struct lib_scanner lib_scanner_t;

/* NULL on failure. */
lib_scanner_t *lib_scanner_create(library_t *l);
/* Cancels a running scan and joins its thread. */
void lib_scanner_destroy(lib_scanner_t *s);

lib_scanner_t *library_scanner(library_t *l);
const char *library_db_path(library_t *l);

/* Sends an event to the library's reader, from the scan thread: PROGRESS
 * kinds are dropped when the queue is full, the others held. */
void lib_scanner_emit(lib_scanner_t *s, const lib_event_t *ev);
void lib_scanner_preview_album(lib_scanner_t *s, const char *artist, const char *album);

/* The image files that may be albums' covers, at most one a folder, noted by the walk as it lists the folders and looks
 * at their files (to list them again for the covers doubles a scan's time on the R1). */
typedef struct {
	char *rel;	   /* its path, relative to the root */
	size_t folder; /* of which its folder's: the bytes before the last slash (0: the root) */
	int64_t mtime, size;
	bool named; /* one of the names of a cover; else the folder's only image */
} lib_folder_image_t;
typedef struct {
	lib_folder_image_t *v;
	size_t n, cap;
	bool failed; /* memory ran out: one is missing */
} lib_folder_images_t;
/* The best of a folder's files so far; start with lib_folder_pick_none. */
typedef struct {
	size_t rank, others;
	const char *name; /* the caller's */
	int64_t mtime, size;
} lib_folder_pick_t;
extern const lib_folder_pick_t lib_folder_pick_none;
/* The next of a folder's regular files, in bytewise order of their names. */
void lib_folder_pick(lib_folder_pick_t *pick, const char *name, int64_t mtime, int64_t size);
/* The folder (relative to the root, "" for it) is done: adds its image, when it has one. */
void lib_folder_images_add(lib_folder_images_t *im, const char *folder, const lib_folder_pick_t *pick);
void lib_folder_images_free(lib_folder_images_t *im);

/* The cover pass (src/library/covers.c), run by the scan thread with its
 * writer after a walk that read every directory and its removals. For each
 * album it finds the cover's source (the first of cover.jpg, cover.jpeg,
 * folder.jpg, folder.jpeg, front.jpg, front.jpeg, cover.png, folder.png,
 * front.png in any case in its cover track's folder; else that track's
 * embedded cover; else the only JPEG or PNG in the folder. The embedded one
 * comes first for a book, and where the folder has several albums) and the
 * source's key
 * (thumb_key). An album whose key is its cover_src and whose state is ready,
 * none or failed is skipped (a ready one only while its .r1c is there). One
 * without a source becomes none. Else, when the key's .r1c is there and whole
 * (thumb_check), the album is ready (with its colour); when the key's four old
 * .r1t files are
 * there and whole (a library from before covers were packed), they are
 * converted (thumb_convert, the source not read): ready, or a write that
 * failed (below); otherwise the cover is read and decoded by thumb_make_file
 * (cancel checked between its rows) and written by thumb_write_set: ready;
 * failed when the source is refused (not an image, too large, empty, cut
 * short); else still pending, to be retried next
 * scan (the file could not be opened or read, memory ran out, or a thumbnail
 * could not be written). Each but ready logs "covers: <title>: <why>". After
 * an album that does not show its folder's image, and whose songs have
 * several embedded ones, come those that are not its cover's
 * (library_writer_song_images), each brought up to date the same way
 * (logged by its track's path). It
 * commits every 20 albums or songs' covers made, their files synced first (thumb_sync, one for all),
 * and sends COVERS_PROGRESS, and checks cancel
 * between albums and between songs. A thumbnail not written ends the pass early (the covers
 * directory is full or read-only), keeping what it did. A pass that ran to
 * its end deletes the files in covers_dir ending .r1c that no ready cover
 * uses, and those ending .tmp or .r1t. *made (unless NULL) is the number of
 * thumbnail sets it made, and *times (unless NULL) gains where the time of
 * the covers it made went. Either sends COVERS_DONE; so does a covers_dir
 * that cannot be made, which skips the pass. */
typedef enum { COVERS_DONE, COVERS_CANCELLED, COVERS_FAILED } covers_outcome_t;
/* In microseconds: opening the covers' files (they are read as they decode),
 * and thumb_times_t's decode, scale, encode, write and sync. */
typedef struct {
	int64_t read_us;
	thumb_times_t thumb;
} lib_covers_times_t;
covers_outcome_t lib_covers_pass(lib_scanner_t *s, library_writer_t *w, const char *root, const char *covers_dir,
								 lib_folder_images_t *images, /* the walk's; put in order */
								 const atomic_bool *cancel, size_t *made, lib_covers_times_t *times);
/* For the unit tests (NULL otherwise): called on the scan thread after each
 * COVERS_PROGRESS the pass sends, with its cancel flag. Set it before the
 * scan starts. */
extern void (*lib_covers_progress_hook)(const atomic_bool *cancel);

#endif
