#ifndef YTMSYNC_H
#define YTMSYNC_H

#include <stdbool.h>
#include <stddef.h>

#include "src/system/streaming/ytm.h"

// What the player writes back to the YouTube Music account, off the UI thread.
//
// The shared worker owns the mirrors and sends account writes in tap order.
// Callbacks must use gui_post() before touching widgets.

// --- the favourites mirror -------------------------------------------------

bool ytmsync_favorites_known(void);
bool ytmsync_is_favorite(long track_id);
void ytmsync_forget(void);
void ytmsync_favorites_refresh(void (*done)(void));

// --- the jobs --------------------------------------------------------------

typedef void (*ytmsync_done_cb)(bool ok, const char *error, void *user);

// Adds or removes the track from the account's favourites. The mirror is
// updated immediately, before the network, so the star responds to the tap, and
// put back if the request fails.
void ytmsync_favorite_toggle(long track_id, bool want, ytmsync_done_cb done, void *user);

// The provider resolves album browse ids and updates the menu state after
// a successful write. Library removals can also pass the playlist id directly.
void ytmsync_album_favorite(const char *album_id, bool want, ytmsync_done_cb done, void *user);

void ytmsync_playlist_remove(const char *playlist_id, ytmsync_done_cb done, void *user);

// --- the account's playlists -----------------------------------------------

#define YTMSYNC_PLAYLISTS_MAX 60

void ytmsync_playlists_refresh(void (*done)(void));
bool ytmsync_playlists_known(void);
int ytmsync_playlists(ytm_playlist_t *out, int max);
void ytmsync_playlist_add(const char *playlist_id, long track_id, ytmsync_done_cb done, void *user);
void ytmsync_playlist_create_with(const char *name, long track_id, ytmsync_done_cb done, void *user);
void ytmsync_playlist_remove_track(const char *playlist_id, long track_id, const char *entry_id,
								   ytmsync_done_cb done, void *user);

#endif /* YTMSYNC_H */
