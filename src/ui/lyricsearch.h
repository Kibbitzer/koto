/* Lyrics search/download: multiple sources, ranked results, save as sidecar .lrc.
 * UI thread only. Uses worker thread for HTTP; polls with lv_timer. */
#ifndef R1_UI_LYRICSEARCH_H
#define R1_UI_LYRICSEARCH_H

#include "src/ui/lyricsview.h"

void lyricsearch_open(lyricsview_t *view);

#endif
