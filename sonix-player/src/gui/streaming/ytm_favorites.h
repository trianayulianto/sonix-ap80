#ifndef YTM_FAVORITES_H
#define YTM_FAVORITES_H

#include "src/gui/shell/popover.h"
#include "src/system/streaming/ytm.h"

// GUI thread. A new list invalidates outstanding row actions; appending a
// continuation to the same list does not.
void ytm_favorites_new_list(void);
void ytm_favorites_menu(popover_item_t *item, const ytm_track_t *track, bool liked_list);
void ytm_favorites_star(long track_id);
void ytm_favorites_collection(lv_obj_t *anchor, const char *id, const char *target, const char *title,
							  bool playlist, bool want);

#endif
