#ifndef YTM_H
#define YTM_H

#include <stdbool.h>
#include <stddef.h>

#include "src/system/streaming/ytm_auth.h"

// YouTube Music.
//
// Same shape as qobuz.h -- search, browse, ask for a track's address, write to
// the account -- so both pages behave the same way. Underneath, three
// differences explain every odd choice in here.
//
// One: there is no username and password, and signing in is not done here.
//
// YouTube closed direct login to third-party clients years ago, and the OAuth
// device flow's tokens are minted for the Data API -- InnerTube, the API
// behind music.youtube.com, does not accept them. What it does accept is the
// browser's own session: the user exports a Cookie header from music.youtube.com
// and drops it on the card, and every account request is signed with
// SAPISIDHASH. ytm_auth.h holds that part; ytm_import_session() below moves the
// exported file into the player's own session file.
//
// Two: the session can die under us.
//
// A cookie lasts about two years, not forever: when it is revoked or stale,
// YouTube starts refusing the signed requests. The player then retries the
// request anonymously and stops signing for the rest of the run, so a dead
// session degrades to the signed-out player instead of breaking search and
// playback. The session file is kept, so a transient refusal does not sign the
// user out for good.
//
// Three: a track's address may not be an address.
//
// Qobuz answers with a URL and that is that. YouTube Music answers with a base64-encoded
// manifest holding one of two things:
//
//   * BTS (application/vnd.ytm.bts) -- JSON containing a single address: one
//     file, downloadable and playable as is. This is what LOW, HIGH and LOSSLESS
//     return;
//   * DASH (application/dash+xml) -- an MPD, a list of segments to download and
//     reassemble. This is what hi-res returns.
//
// Which one arrives cannot be predicted from the requested quality. Never
// guess -- read `manifestMimeType` and decide afterwards. ytm_stream_t below
// carries both cases, and ytmcache.c can download either.
//
// Every function that talks to the network blocks. Call them from a worker
// thread, never from the GUI thread -- same rule as http.h, radio.c and
// qobuz.c.

// ---------------------------------------------------------------------------
// Quality
// ---------------------------------------------------------------------------

// Without Premium YouTube Music hands out two audio streams worth having on
// this player: itag 140, AAC-LC 128 kbps in a fragmented MP4 (rewritten as
// ADTS, see mp4adts.h), and itag 251, Opus around 130-160 kbps in WebM
// (rewritten as Ogg Opus, see webmogg.h). Opus sounds better at the same rate
// and is the default; when a track has no 251 the other one is taken.
typedef enum {
	YTM_QUALITY_AAC128 = 0, // itag 140, AAC-LC ~128 kbps
	YTM_QUALITY_OPUS160 = 1, // itag 251, Opus ~130-160 kbps VBR
} ytm_quality_t;

int ytm_get_quality(void);
void ytm_set_quality(int quality);

// Always "audio/aac": the cache rewrites the fragmented MP4 into plain ADTS,
// which the AAC decoder plays directly.
const char *ytm_expected_mime(void);

// ---------------------------------------------------------------------------
// What the lists show
// ---------------------------------------------------------------------------

#define YTM_TITLE_MAX 200
#define YTM_NAME_MAX 128
#define YTM_URL_MAX 2048 // stream addresses: googlevideo URLs run past a kilobyte
#define YTM_COVER_MAX 512
#define YTM_ID_MAX 64
#define YTM_ENTRY_MAX 128

typedef struct {
	long id;
	char title[YTM_TITLE_MAX];
	char artist[YTM_NAME_MAX];
	char album[YTM_TITLE_MAX];
	// Text rather than a number, for the same reason as Qobuz: both pages then
	// pass the album identifier to the same functions.
	char album_id[YTM_ID_MAX];
	// Only an editable playlist row has an occurrence id. Two copies of
	// the same song have the same video id but different setVideoIds.
	char set_video_id[YTM_ENTRY_MAX];
	char cover[YTM_COVER_MAX]; // already built, see ytm_cover_url()
	int duration;			   // seconds
	int track_number;
	bool hires;
	bool streamable; // false = present but not playable on this subscription
	int bit_depth;
	int sample_rate; // Hz
} ytm_track_t;

typedef struct {
	long id;
	char id_text[YTM_ID_MAX];
	char remove_id[YTM_ID_MAX]; // audio playlist from the Library menu, not the album browse id
	char title[YTM_TITLE_MAX];
	char artist[YTM_NAME_MAX];
	char cover[YTM_COVER_MAX];
	char released[16]; // year only: that is all a row shows
	int track_count;
	bool hires;
} ytm_album_t;

typedef struct {
	long id;
	char name[YTM_NAME_MAX];
	char image[YTM_COVER_MAX];
	int album_count;
} ytm_artist_t;

typedef struct {
	char id[YTM_ID_MAX]; // browse id, including the VL prefix
	bool can_edit;
	bool can_delete;
	bool can_remove;
	char name[YTM_TITLE_MAX];
	char owner[YTM_NAME_MAX];
	char image[YTM_COVER_MAX];
	int track_count;
} ytm_playlist_t;

// ---------------------------------------------------------------------------
// Identifiers
//
// YouTube names a song by an 11-character video id and an artist by a channel
// id, but the page, the cache and the sync code (all born from Tidal's) carry
// tracks and artists as a `long`. Rather than rewrite all of it, the string is
// hashed to a positive 31-bit number (FNV-1a), which is stable across restarts
// -- a cache file "123456.aac" means the same song tomorrow -- and the string
// is remembered so the number can be turned back into the id it came from.
// ---------------------------------------------------------------------------

long ytm_id_for(const char *key);
// The string behind a number seen earlier, false when unknown.
bool ytm_key_for(long id, char *out, size_t size);

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------

// Reads the stored session. Once at startup, after config_init().
void ytm_init(void);

// False when the keys file is missing: the service is not broken, it is off,
// and the menu entry has to say so instead of trying and failing.
bool ytm_configured(void);

bool ytm_logged_in(void);

// The cookie session, for the playback reporter (ytmstats.c). False when
// signed out, and `*out` is cleared.
bool ytm_auth_copy(ytm_auth_t *out);
const char *ytm_display_name(void); // empty when not signed in

// Forgets the session, both here and on the card.
void ytm_logout(void);

// Imports a browser session dropped in the card's root folder (where Wi-Fi
// Transfer's upload puts it) or beside device_config.ini: browser.json (or
// ytmusic-browser.json, ytmusicapi's export) or ytmusic-cookie.txt (the raw
// Cookie header). False with `why` empty when there is no such file; false
// with `why` set when there is one but it cannot be used. The file is removed
// once imported. Blocks (reads a file); call from a worker thread.
bool ytm_import_session(char *why, size_t why_size);

// Why the last call failed, already in a form fit to display. Empty on success.
// Per thread, like http_last_error().
const char *ytm_last_error(void);

// ---------------------------------------------------------------------------
// Requests. Each returns how many items it wrote, or -1 on error
// (`ytm_last_error()` says what happened). All of them block.
// ---------------------------------------------------------------------------

int ytm_search_tracks(const char *query, int offset, ytm_track_t *out, int max);
int ytm_search_albums(const char *query, int offset, ytm_album_t *out, int max);
int ytm_search_artists(const char *query, int offset, ytm_artist_t *out, int max);
// Featured (curated) playlists only. The account's own playlists are
// ytm_user_playlists(); community playlists are not offered at all.
int ytm_search_playlists(const char *query, int offset, ytm_playlist_t *out, int max);

// True when the previous request on this thread left a next page behind. Only
// useful for the lists whose rows are not as many as the page limit (the
// search filters), where the caller would otherwise never ask for page two.
bool ytm_more_pages(void);

// The contents of a single item are paged too: a three-hundred-track playlist
// does not fit in one response, and neither does a prolific artist. `offset`
// says which entry to start from, as for searches.
int ytm_album_tracks(const char *album_id, int offset, ytm_track_t *out, int max);
int ytm_artist_albums(long artist_id, int offset, ytm_album_t *out, int max);
int ytm_playlist_tracks(const char *playlist_id, int offset, ytm_track_t *out, int max);

int ytm_favorite_tracks(int offset, ytm_track_t *out, int max);
int ytm_favorite_albums(int offset, ytm_album_t *out, int max);
int ytm_user_playlists(int offset, ytm_playlist_t *out, int max);
// The account picker filters out read-only cards before applying the limit.
int ytm_editable_playlists(ytm_playlist_t *out, int max);

// The collections YouTube Music features. `type` is one of the local short names, not
// one of YouTube Music's: "new", "top", "recommended". See the table in ytm.c for how
// they become URLs.
int ytm_featured_albums(const char *type, int offset, ytm_album_t *out, int max);

// One mix from a song: what YouTube Music suggests after it. `out[0]` is not
// the tapped song -- the page already has that row and puts it at the front
// itself. At most `max` entries, in the order the service returned them. One
// request, one page: a shorter answer is valid and there is no refill.
int ytm_start_mix(long track_id, ytm_track_t *out, int max);

// ---------------------------------------------------------------------------
// Where the file is
// ---------------------------------------------------------------------------

typedef enum {
	// A single file at `url`. Download and play, like Qobuz.
	YTM_STREAM_FILE = 0,

	// Segments to reassemble: first `init_url`, then `media_template` with
	// $Number$ replaced, from start_number to start_number+count-1.
	YTM_STREAM_DASH,
} ytm_stream_kind_t;

typedef struct {
	ytm_stream_kind_t kind;

	char mime[64];	  // "audio/flac", "audio/mp4"...
	char codecs[24];  // "flac", "mp4a.40.2"...
	int sample_rate;  // Hz, 0 when not declared
	int bit_depth;	  // 16 or 24, 0 when not declared
	// From videoDetails.lengthSeconds in the player response: the length the
	// service itself states, present even when the list row this track came
	// from carried no duration text. 0 when the response did not say.
	int duration_secs;

	// YTM_STREAM_FILE
	char url[YTM_URL_MAX];
	long content_length; // bytes, from the player response; 0 when unknown
	char user_agent[200]; // the client the URL was issued to: googlevideo checks it

	// YTM_STREAM_DASH
	char init_url[YTM_URL_MAX];
	char media_template[YTM_URL_MAX]; // still contains "$Number$"
	int start_number;
	int segment_count;

	// Where YouTube's own player reports a play, from playbackTracking in the
	// player response. Empty when the response carried none. Used by
	// ytmstats.c to put the track in the account's history; failure there is
	// silent and never touches playback.
	char play_url[YTM_URL_MAX];
	char watch_url[YTM_URL_MAX];
} ytm_stream_t;

// Asks where the track is. Blocks. False on error.
//
// The struct is large (kilobytes of signed URLs: DASH ones run past five
// hundred characters each, and the two history URLs are of the same order).
// The caller allocates it, and it must not go on the stack of a small thread.
bool ytm_track_stream(long track_id, ytm_stream_t *out);

// The URL of a DASH segment: `media_template` with $Number$ substituted. False
// when it does not fit.
bool ytm_dash_segment_url(const ytm_stream_t *stream, int number, char *out, size_t size);

// ---------------------------------------------------------------------------
// Cover art
// ---------------------------------------------------------------------------

// YouTube Music does not send image URLs: it sends a UUID, and the URL is built by
// replacing the dashes with slashes. Valid sizes for album covers are 80, 160,
// 320, 640 and 1280; artist photos take different ones (160, 320, 480, 750) and
// answer 404 for 80 or 1280.
void ytm_cover_url(const char *uuid, int size_px, char *out, size_t out_size);

// The size currently being requested. Used by whoever writes the cover cache
// file: the size is part of the name, so changing it yields a new file instead
// of keeping the old one forever.
int ytm_cover_px(void);

// ---------------------------------------------------------------------------
// Writing to the account
//
// Same reason as Qobuz: for a YouTube Music track, the player's star and "add to
// playlist" must land here and not in the local database -- the cache file
// being played is transient, and a favorite pointing at a path that will
// disappear is not a favorite.
// ---------------------------------------------------------------------------

bool ytm_favorite_add_track(long track_id);
bool ytm_favorite_remove_track(long track_id);

// The identifiers of the favorite tracks, so the star can be drawn correctly:
// follows continuations up to max. Returns the count, or -1 on any failed page.
int ytm_favorite_track_ids(long *out, int max);

bool ytm_favorite_add_album(const char *album_id);
bool ytm_favorite_remove_album(const char *playlist_id);

bool ytm_playlist_delete(const char *playlist_id);
bool ytm_playlist_create(const char *name, char *out_id, size_t out_size);
bool ytm_playlist_add_track(const char *playlist_id, long track_id);
bool ytm_playlist_remove_track(const char *playlist_id, long track_id, const char *set_video_id);

// The words of a song as YouTube Music shows them on its Lyrics tab, plain
// text without times; NULL when it has none. `video_id` is the song's key (see
// ytm_key_for()). `source`, when given, gets the credit line under them
// ("Source: LyricFind"). Blocks on the network; free the result.
char *ytm_lyrics(const char *video_id, char *source, size_t source_size);

#endif /* YTM_H */
