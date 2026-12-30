#ifndef R1_UI_SCR_SPSEARCH_H
#define R1_UI_SCR_SPSEARCH_H

/* Builds and registers SCR_SP_SEARCH, the search of a streaming service (the route's arg, sp_service_t): a text field
 * and the keyboard as the podcasts' and the stations' search, whose Search key asks the service (the list
 * search:<text>), not each key: it answers so many requests and no more. What it finds is in sections (scr_sp_lists.h,
 * sp_results_create); until then "Searching…", then "No results", or a list's line when it fails, which a tap asks
 * again. With nothing asked, the service's own recent searches, as Search has. */
void sp_search_create(void);
/* The services' state or a list of theirs changed (sp_lists_changed's): the results are read again (while shown). */
void sp_search_changed(void);

#endif
