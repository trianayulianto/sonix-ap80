#ifndef YTM_FAVORITES_H
#define YTM_FAVORITES_H

#include "src/gui/shell/popover.h"
#include "src/system/streaming/ytm.h"

// GUI thread. A new list invalidates outstanding row actions; appending a
// continuation to the same list does not.
void ytm_favorites_new_list(void);
void ytm_favorites_menu(popover_item_t *item, const ytm_track_t *track, bool liked_list);
void ytm_favorites_star(long track_id);
void ytm_favorites_album(lv_obj_t *anchor, const ytm_album_t *album, bool want);
void ytm_favorites_playlist(lv_obj_t *anchor, const ytm_playlist_t *playlist, bool want);
void ytm_confirm_playlist_delete(const char *title, void (*on_delete)(void *), void *user);

#endif
