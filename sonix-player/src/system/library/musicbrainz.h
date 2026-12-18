#ifndef MUSICBRAINZ_H
#define MUSICBRAINZ_H

#include <stdbool.h>
#include <stddef.h>

// Album tags from MusicBrainz (musicbrainz.org), the free music database: a
// search for the releases that match an album's name and artist, and one
// release read in full, with its discs and tracks.
//
// No key is needed. MusicBrainz asks for at most one request a second from a
// client and for a User-Agent that names the program; both are kept here.
// Everything blocks on the network: call it on a thread of its own, never on
// the interface thread.

typedef enum {
	MB_OK,
	MB_NOT_FOUND, // nothing matched
	MB_NO_TAGS,	  // nothing to search with
	MB_NETWORK,	  // no answer, or not one that could be read
} mb_result_t;

typedef struct {
	char id[40];
	char title[256];
	char artist[256]; // the release's artist credit, as one line
	int year;		  // 0 when the release has no date
	char country[8];
	char format[32]; // of the first disc ("CD", "Digital Media", ...)
	int discs;
	int tracks;
	int score; // how well it matched, MusicBrainz's 0-100 plus the bonuses in rank_of()
} mb_release_t;

typedef struct {
	int disc;	  // from 1
	int position; // on its disc, from 1
	char title[256];
	char artist[256];
	int length_secs; // 0 when unknown
} mb_track_t;

typedef struct {
	mb_release_t release;
	mb_track_t *tracks; // in disc and track order
	int track_count;
} mb_release_full_t;

// Searches by album name and artist (which may be empty), likeliest first:
// MusicBrainz's own score, then a release with `local_tracks` tracks, then an
// official one. Free *releases with free().
mb_result_t musicbrainz_search(const char *album, const char *artist, int local_tracks, mb_release_t **releases,
							   int *count);

// Reads release `id` with its tracks. Free with musicbrainz_release_free().
mb_result_t musicbrainz_release(const char *id, mb_release_full_t *out);

void musicbrainz_release_free(mb_release_full_t *release);

// The front cover of release `id` from the Cover Art Archive, as JPEG bytes,
// `size` pixels across (250, 500 or 1200, the nearest at or below). MB_NOT_FOUND
// when the release has no picture there. Free *jpeg with free().
mb_result_t musicbrainz_cover(const char *id, int size, char **jpeg, size_t *len);

#endif /* MUSICBRAINZ_H */
