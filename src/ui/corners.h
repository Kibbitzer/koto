#ifndef R1_UI_CORNERS_H
#define R1_UI_CORNERS_H

#include <stdbool.h>

void corners_init(void);
void corners_apply(bool on);
void corners_apply_radius(int r);
bool corners_enabled(void);
int corners_radius(void);

#endif
