#ifndef STREAMSYNC_H
#define STREAMSYNC_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

// What the player writes back to a streaming account, off the UI thread.
//
// Tidal, YouTube Music and Qobuz all need the same thing: a favourites mirror
// the star can read without waiting for the network, and one worker with a
// single-slot queue for the taps that have to land on the account. Only the
// provider calls differ, so they live in streamsync_ops_t and the rest is
// here.
//
// Each provider owns one streamsync_t. They are separate accounts and must
// not share a mirror or a queue.

// How many favourites fit in the local mirror. Beyond this the oldest show an
// empty star until touched: the price of not asking the provider whether each
// track is a favourite on every track change, which would be one extra request
// per song.
#define STREAMSYNC_FAVORITES_MAX 500

// One job carries its playlist/album id by value, so the caller can free its
// string as soon as submit() returns. This is the widest id the providers use.
#define STREAMSYNC_JOB_ID_MAX 64

typedef void (*streamsync_done_cb)(bool ok, const char *error, void *user);

typedef struct {
	// Log prefix and thread name, e.g. "tidalsync" and "tidal sync".
	const char *label;
	const char *thread_name;

	// Longest playlist/album id, including the terminating NUL. The job buffer
	// is wider; this is the truncation point the old code used per provider.
	int id_max;

	// The playlist record this provider returns, copied through the mirror.
	size_t playlist_size;
	int playlists_max;

	// Qobuz addresses playlists by number: no empty-id check, and the facade
	// converts to and from the string form the worker carries.
	bool numeric_playlist_ids;

	// Translation keys for the refusals, looked up when the tap happens.
	const char *msg_track_without_id;
	const char *msg_playlist_without_id;
	const char *msg_album_without_id;

	const char *(*last_error)(void);
	bool (*logged_in)(void);

	// --- the favourites mirror -------------------------------------------
	int (*favorite_track_ids)(long *out, int max);
	bool (*favorite_add_track)(long track_id);
	bool (*favorite_remove_track)(long track_id);
	// Providers with replaceable sessions bind a write to the login at tap
	// time instead of looking up whoever is signed in when it runs.
	unsigned (*session_generation)(void);
	bool (*favorite_set_track)(long track_id, bool want, unsigned generation);
	bool (*favorite_add_album)(const char *album_id);
	bool (*favorite_remove_album)(const char *album_id);
	// The caller owns this provider's selection until the completion callback.
	bool (*collection_favorite)(void *selection, bool prepare);

	// --- the account's playlists ------------------------------------------
	// May be NULL when the provider does not expose its playlist list.
	int (*user_playlists)(int offset, void *out, int max);
	bool (*playlist_add_track)(const char *playlist_id, long track_id);
	// Returns the new playlist's id in out_id; out_id may be NULL when the
	// caller only wants the playlist created.
	bool (*playlist_create)(const char *name, char *out_id, size_t out_size);
	bool (*playlist_delete)(const char *playlist_id);
} streamsync_ops_t;

typedef enum {
	STREAMSYNC_JOB_NONE = 0,
	STREAMSYNC_JOB_FAVORITES_LOAD,
	STREAMSYNC_JOB_FAVORITE_TOGGLE,
	STREAMSYNC_JOB_PLAYLISTS_LOAD,
	STREAMSYNC_JOB_PLAYLIST_ADD,
	STREAMSYNC_JOB_PLAYLIST_CREATE,
	STREAMSYNC_JOB_ALBUM_FAVORITE,
	STREAMSYNC_JOB_COLLECTION_FAVORITE,
	STREAMSYNC_JOB_PLAYLIST_REMOVE,
} streamsync_job_kind_t;

typedef struct {
	streamsync_job_kind_t kind;
	unsigned generation;
	long track_id;
	char playlist_id[STREAMSYNC_JOB_ID_MAX];
	bool want;
	char name[128];
	char album_id[STREAMSYNC_JOB_ID_MAX];
	void *selection;
	bool prepare;
	streamsync_done_cb done;
	void *user;
	void (*changed)(void);
} streamsync_job_t;

typedef struct {
	const streamsync_ops_t *ops;

	pthread_mutex_t lock;
	long favorites[STREAMSYNC_FAVORITES_MAX];
	int favorites_count;
	bool favorites_loaded;
	long optimistic_id;
	bool optimistic_want;

	void *playlists;
	int playlists_count;
	bool playlists_loaded;

	pthread_mutex_t job_lock;
	pthread_cond_t job_ready;
	streamsync_job_t pending;
	bool have_pending;
	bool worker_started;
} streamsync_t;

// A statically initialised instance. ops_ptr must outlive the instance, which
// it does when both are file statics in the provider's facade.
#define STREAMSYNC_STATE(ops_ptr)                                                                                      \
	{                                                                                                              \
		.ops = (ops_ptr), .lock = PTHREAD_MUTEX_INITIALIZER, .job_lock = PTHREAD_MUTEX_INITIALIZER,              \
		.job_ready = PTHREAD_COND_INITIALIZER                                                                   \
	}

// --- the favourites mirror -------------------------------------------------

bool streamsync_favorites_known(streamsync_t *sync);
bool streamsync_is_favorite(streamsync_t *sync, long track_id);
void streamsync_forget(streamsync_t *sync);
void streamsync_favorites_refresh(streamsync_t *sync, void (*done)(void));

// --- the jobs --------------------------------------------------------------

// Adds or removes the track from the account's favourites. The mirror is
// updated immediately, before the network, so the star responds to the tap,
// and put back if the request fails.
void streamsync_favorite_toggle(streamsync_t *sync, long track_id, bool want, streamsync_done_cb done, void *user);

void streamsync_playlist_add(streamsync_t *sync, const char *playlist_id, long track_id, streamsync_done_cb done,
			     void *user);
void streamsync_playlist_create_with(streamsync_t *sync, const char *name, long track_id, streamsync_done_cb done,
				     void *user);
void streamsync_album_favorite(streamsync_t *sync, const char *album_id, bool want, streamsync_done_cb done,
			       void *user);
void streamsync_collection_favorite(streamsync_t *sync, void *selection, bool prepare,
									streamsync_done_cb done, void *user);
void streamsync_playlist_remove(streamsync_t *sync, const char *playlist_id, streamsync_done_cb done, void *user);

// --- the account's playlists -----------------------------------------------

void streamsync_playlists_refresh(streamsync_t *sync, void (*done)(void));
bool streamsync_playlists_known(streamsync_t *sync);
int streamsync_playlists(streamsync_t *sync, void *out, int max);

#endif /* STREAMSYNC_H */
