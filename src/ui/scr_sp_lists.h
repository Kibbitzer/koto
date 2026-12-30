#ifndef R1_UI_SCR_SP_LISTS_H
#define R1_UI_SCR_SP_LISTS_H

#include <stdbool.h>

#include "src/core/spproto.h"
#include "src/ui/ui.h"
#include "src/ui/vlist.h"

/* Builds and registers the three screens that show the services' lists (Spotify's, TIDAL's; the route's arg is the
 * service for the first two, the key names it for the third): SCR_SP_PLAYLISTS (rows with the cover, name
 * and "<n> songs · <owner>"; SP_ARG_MIXES + service: Made For You or Mixes & Radio in the same rows), SCR_SP_ALBUMS (the Albums grid) and SCR_SP_LIST (a track list under a Play and
 * Shuffle header; two copies, SCR_SP_LIST and SCR_SP_LIST2, so that a list opened from a list slides over it). Each shows a ring until its list arrives, a line when it is empty and one with the reason if it fails, until the connection is back or a tap asks again.
 * SCR_SP_LIST has the album pages' backdrop from its header's cover (none for Liked Songs); an album's rows are numbered,
 * the others' have their covers, and an artist's sections stand on bands. */
#define SP_ARG_MIXES SVC_COUNT
#define SP_ARG_ARTISTS (3 * SVC_COUNT)
#define SP_ARG_RECENT (2 * SVC_COUNT) /* Spotify only, each row carries a complete list key */
void sp_lists_create(void);
/* Whether key's list stands failed (false: read it again), and the line that says so. */
bool sp_list_failed(const char *key, const char **line);
/* ui_spotify_changed: the shown one reads its list again (the others read on show), and so does the search page. */
void sp_lists_changed(void);
/* The search page's results (scr_spsearch.c): the list search:<text> in rows as an artist's page has them, with what
 * those do: a song plays, is held and swiped, an album, a playlist or an artist opens its page. The first section's name
 * is the list's header, with a button to the songs when three rows or more are above them. root: the page; body: what
 * holds the rows. There is one. */
vlist_t *sp_results_create(lv_obj_t *root, lv_obj_t *body);
/* Shows what the service found for text ("": nothing was asked), asking sp_list for it; n: how many rows it has. */
ui_sp_list_t sp_results_show(sp_service_t svc, const char *text, size_t *n);
/* sp_list_failed of the search shown. */
bool sp_results_failed(const char **line);
/* A cover came, or another track plays: the rows are bound again, if the page is shown. */
void sp_results_rebind(void);
/* Opens SCR_SP_LIST for a list key (liked, playlist:<id>, album:<id>, mix:<id>, radio:<track id>; TIDAL's after "tidal:") under the title, its header showing the
 * cover key ("": the first song's cover); all three copied into the route's state, so each history entry shows its
 * own list. */
void sp_list_open(const char *key, const char *cover, const char *title);
/* As sp_list_open, from Now Playing: close it and jump to the list. */
void sp_list_jump(const char *key, const char *cover, const char *title);
/* Opens a Spotify song's radio (radio:<track id>) as sp_list_open does, under "<title> Radio" ("Song Radio" for no
 * title). from_now_playing: Now Playing closes and the list replaces the page under it, as its "Go to album" does. */
void sp_radio_open(const char *track_id, const char *title, bool from_now_playing);

#endif
