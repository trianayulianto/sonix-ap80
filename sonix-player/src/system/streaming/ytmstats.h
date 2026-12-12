#ifndef YTMSTATS_H
#define YTMSTATS_H

#include <stdbool.h>
#include <stddef.h>

// Reporting a play to the YouTube account's history.
//
// YouTube's own player pings playbackTracking.videostatsPlaybackUrl when a
// track starts and videostatsWatchtimeUrl as it goes; the history page is
// built from those pings. Signed in with a browser session (ytm_auth.h), the
// same two pings reach the same place from here. They are the endpoints
// yt-dlp's --mark-watched uses: undocumented, and free to change.
//
// Best effort by construction. The requests go out on their own threads, a
// failure is a line in the log, and nothing here is on the playback path or
// waits for a reply. So a YouTube policy change can stop the reporting and
// leave search and playback untouched.
//
// The cache calls ytmstats_arm() when it starts a track, with the file it will
// write and the URLs from the player response; playcount.c calls
// ytmstats_note_play() once a second with whatever file is currently playing.
// A track plays only when both agree.

// Remembers where to report `path`. Overwrites the oldest entry once the
// small table is full: prefetch keeps at most three tracks armed at a time.
// Worker threads; never blocks on the network.
void ytmstats_arm(const char *path, const char *play_url, const char *watch_url);

// Called once a second from the GUI thread. `generation` moves when the same
// file is started again, so a replay is reported as a new play.
void ytmstats_note_play(const char *path, unsigned generation, bool playing, int position);

#endif /* YTMSTATS_H */
