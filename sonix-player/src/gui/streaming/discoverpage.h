#ifndef DISCOVERPAGE_H
#define DISCOVERPAGE_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The Discover page: one big card per recommended artist, with the cover of
// their best known track's album, the track, the artist's fans and the artists
// of yours they are similar to. A tap plays the track on YouTube Music,
// followed by its mix.
void discoverpage_init(gui_config_t *cfg);

// Opens the page: from the device's own listening, or `like_playing` = artists
// similar to the one playing now.
void discoverpage_open(bool like_playing);

lv_obj_t *discoverpage_screen(void);

#endif /* DISCOVERPAGE_H */
