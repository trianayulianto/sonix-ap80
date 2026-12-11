#ifndef TAGFIX_H
#define TAGFIX_H

#include <stdbool.h>

#include "metadata.h"

// Tag corrections kept by the player instead of written into the files.
//
// A correction names a track by its path and gives new values for some of its
// tags; whatever it leaves empty (or 0) keeps what the file says. They are read
// over the file's own tags by metadata_read(), so the library, the player and
// everything else see the corrected track, and they survive a rescan.
//
// They live in tag_fixes.txt beside device_config.ini, one track per line, so
// a damaged or rebuilt library database does not take them with it.

typedef struct {
	char title[256];
	char artist[256];
	char album_artist[256];
	char album[256];
	int year;		  // 0: keep the file's
	int track_number; // 0: keep the file's
	int disc_number;  // 0: keep the file's
	char release_id[40]; // the MusicBrainz release the values came from, or empty
} tagfix_t;

// Lays the correction for `path`, if there is one, over `tags`. Safe from any
// thread.
void tagfix_apply(const char *path, song_metadata_t *tags);

// Whether `path` has a correction.
bool tagfix_has(const char *path);

// Sets (or replaces) the corrections of `count` tracks and writes the file.
// False when it could not be written; nothing changes then.
bool tagfix_set_many(const char *const *paths, const tagfix_t *fixes, int count);

// Removes the corrections of `count` tracks and writes the file.
bool tagfix_remove_many(const char *const *paths, int count);

#endif /* TAGFIX_H */
