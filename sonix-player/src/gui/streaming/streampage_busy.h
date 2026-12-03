#ifndef STREAMPAGE_BUSY_H
#define STREAMPAGE_BUSY_H

#include "lvgl/lvgl.h"

// The busy veil of the provider list pages: a spinner in the middle of the
// screen, no text, understood without reading and needing no translation. It
// only covers requests that lead to a list, and only to stop a second entry
// being tapped while the first is arriving.

typedef struct {
	lv_obj_t *layer;
} streampage_busy_t;

void streampage_busy_init(streampage_busy_t *busy);
void streampage_busy_show(streampage_busy_t *busy, const char *text);
void streampage_busy_hide(streampage_busy_t *busy);

#endif /* STREAMPAGE_BUSY_H */
