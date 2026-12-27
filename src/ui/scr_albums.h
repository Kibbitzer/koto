#ifndef R1_UI_SCR_ALBUMS_H
#define R1_UI_SCR_ALBUMS_H

#include "src/library/library.h"

/* Builds and registers Albums (all albums, A-Z). */
void albums_create(void);
/* The order chosen on it (albums.sort), which Favourites' albums take too. */
lib_album_sort_t albums_sort(void);

#endif
