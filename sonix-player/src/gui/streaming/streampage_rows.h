#ifndef STREAMPAGE_ROWS_H
#define STREAMPAGE_ROWS_H

#include "lvgl/lvgl.h"
#include "streampage_art.h"

// One list row of the provider pages: cover, title, subtitle, and the ellipsis
// where the list has something to offer on a single entry.
//
// The two labels form a flex column with a declared gap, each exactly one line
// high: that is what forces an ellipsis as the only outcome for text that is
// too long, instead of letting it wrap over the subtitle.

lv_obj_t *streampage_make_row(streampage_art_t *art, lv_obj_t *list, const char *name, const char *detail,
			      const char *cover_url, bool dimmed, int index, bool show_menu, lv_event_cb_t click_cb,
			      lv_event_cb_t menu_cb);

#endif /* STREAMPAGE_ROWS_H */
