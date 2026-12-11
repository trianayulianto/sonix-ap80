#ifndef TAGSEARCH_H
#define TAGSEARCH_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Tags for the playing track's album from MusicBrainz: the releases that match
// it, to pick one from; picking one shows what the tracks would be called, with
// Apply to keep that as the album's corrections (tagfix.h). The files on the
// card are not written. A row on top puts the files' own tags back when the
// album has corrections.

extern lv_obj_t *tagsearch_screen;

void tagsearch_init(gui_config_t *cfg);

// Looks the playing track's album up, then opens the list over the player.
void tagsearch_start(void);

// The same for the album the file at `path` belongs to, from a library list;
// back from the page returns to that list.
void tagsearch_open_album(const char *path);

#endif /* TAGSEARCH_H */
