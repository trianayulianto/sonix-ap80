#ifndef YTMPAGE_H
#define YTMPAGE_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The YouTube Music pages: the main one, login, search and the results list (a single
// list, reused for tracks, albums, artists and playlists).
void ytmpage_init(gui_config_t *cfg);

// The main page, for the streaming grid.
extern lv_obj_t *ytm_screen;

// Opens the track list of a YouTube Music album from outside: the player's "show album"
// when what is playing came from YouTube Music. False when it cannot be done (not
// logged in, missing id).
bool ytmpage_open_album(const char *album_id, const char *title);

// Searches YouTube Music for `query` ("artist title") and plays the first
// track it finds, followed by YouTube Music's mix for it; the player opens when
// the music starts. Needs no sign-in. False when there is nothing to search for.
bool ytmpage_play_search(const char *query);

// The list page, for callers that need to know where back leads.
extern lv_obj_t *ytm_list_screen;
void ytmpage_remove_liked(long id);
void ytmpage_remove_collection(lv_obj_t *anchor, const char *id, bool playlist);

// "Can this file be played right now?", for the queue. ytmpage_init()
// registers it itself with device_state_add_prepare_cb(); it is declared here
// because it is defined elsewhere in the file than where it is registered.
bool ytmpage_prepare_track(const char *path);

#endif /* YTMPAGE_H */
