#ifndef COVERCHOICE_H
#define COVERCHOICE_H

#include <stdbool.h>
#include <stddef.h>

// Album covers found online and saved by the player.
//
// The picture goes into the album's folder as cover.jpg, where any player
// finds it; a cover.jpg already there is kept beside it as cover.old.jpg. The
// music files themselves are never written. A folder whose cover was chosen
// this way shows that picture even where its tracks carry one of their own:
// the folder is listed in cover_choices.txt beside device_config.ini, with when
// the choice was made, and the artwork code asks here (see albumart.c, and the
// cache keys in cover.c, which change with each choice).

// When the cover of the folder holding `track_path` was chosen (seconds since
// the epoch, never 0), or 0 when it was not. Safe from any thread, and cheap.
long coverchoice_epoch(const char *track_path);

// Saves `jpeg` as the cover of every folder the `count` tracks are in. False
// when nothing could be written.
bool coverchoice_save(const char *const *track_paths, int count, const void *jpeg, size_t size);

// Puts back the covers the folders of these tracks had before a choice, and
// forgets the choice. True when there was one.
bool coverchoice_remove(const char *const *track_paths, int count);

#endif /* COVERCHOICE_H */
