#ifndef DISCOVER_H
#define DISCOVER_H

#include <stdbool.h>
#include <stddef.h>

// Recommendations without an account: artists similar to the ones played most
// on this device, or to one artist (what is playing), each with its best known
// track, the cover of that track's album and its number of fans.
//
// The seeds are the device's own listening statistics: the artists played most
// in the last month, filled up from all time, or a handful of the card's
// artists while nothing has been counted yet. Deezer's public catalogue, which
// needs no key and no sign-in, gives the neighbours of each seed; an artist
// near several seeds ranks higher, and artists already on the card are left
// out. Only artist names leave the device, as search words.
//
// Everything runs on a thread of its own; the page asks and polls the serial.

#define DISCOVER_MAX 12
#define DISCOVER_SIMILAR_MAX 3

typedef struct {
	char artist[128];
	char track[192];  // the artist's best known track, "" when unknown
	char album[192];  // the album the image belongs to
	char image[512];  // URL of the album cover (the artist's picture without one)
	long listeners;	  // the artist's fans
	int duration;	  // of the track in seconds, 0 when unknown
	int similar_count;
	char similar_to[DISCOVER_SIMILAR_MAX][128]; // the seeds it is close to
} discover_rec_t;

typedef enum {
	DISCOVER_IDLE,
	DISCOVER_LOADING,
	DISCOVER_READY,
	DISCOVER_NO_HISTORY, // nothing played and nothing on the card to start from
	DISCOVER_FAILED,	 // `why` says what went wrong ("Wi-Fi" = not connected)
} discover_state_t;

// Starts building the list. `seed_artist` NULL or "" = from the device's own
// listening; otherwise artists similar to that one. The personal list is kept
// for a few hours (and across restarts, beside the configuration) and served
// again unless `force`, which also moves on to artists not shown lately.
void discover_request(const char *seed_artist, bool force);

// A list is being built: the Wi-Fi is wanted.
bool discover_busy(void);

// Moves whenever the list or the state changes.
unsigned discover_serial(void);

// A copy of the list as it is now: cards fill in one by one while loading.
// Returns how many were written into `out`.
int discover_get(discover_rec_t *out, int max, discover_state_t *state, char *why, size_t why_size,
				 char *seed_out, size_t seed_size);

#endif /* DISCOVER_H */
