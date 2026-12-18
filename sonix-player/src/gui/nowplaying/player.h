#ifndef PLAYER_H
#define PLAYER_H

#include "src/gui/nowplaying/cover.h"
#include "src/gui/shell/gui.h"
#include "src/system/library/library.h"
#include "src/system/library/lyrics.h"
#include "src/system/streaming/podcast.h" // podcast_feed_t

#include "lvgl/lvgl.h"

extern lv_obj_t *player_screen;

void player_init(gui_config_t *cfg);

// Start playing the given file and switch its now-playing info in the UI.
// Does not bring the player up; call player_sheet_open() separately.
void player_play_file(const char *filepath);

// Re-reads the loaded track and repaints the now-playing UI. For callers
// that set up playback through device_state directly (queue jumps, list
// playback).
void player_refresh_now_playing(void);

// Late artwork for the displayed track must not reset its clocks or slider.
void player_refresh_cover(const char *path);

// Redraws only the artist line, after "Use track artist" has been switched.
void player_refresh_artist(void);

// Re-evaluates the automatic sleep window and the sleep timer tick now. Call
// after changing the automatic setting or the clock: playback may have started
// while the option was off, and the tick may have been paused ever since.
void player_sleep_timer_sync(void);

// Reads the lyrics of `path` again, once an .lrc has been saved beside it, and
// brings their page in when it is the file playing.
void player_lyrics_reload(const char *path);

// The "4/12" under the progress bar: the place in the queue as the screen shows
// it (the deal's order under shuffle) and the length. False, with both zero,
// where the screen shows nothing -- one track, a book, DLNA, a stream.
bool player_queue_position(int *position, int *count);

// ---------------------------------------------------------------------------
// The three arrangements of the now-playing page
//
// Standard is the one this player has always had. Waveform moves the title and
// the star onto the sleeve and turns the progress bar into the shape of the
// track, all of it drawn in the sleeve's own colour. Studio centres the sleeve
// with the title across the top and the format under it, over a blurred copy of
// the same artwork filling the screen.
//
// The setting lives in Music > Display options; these are how that page reads
// and writes it. The numbers are what goes in the config, so the first two keep
// the values they have always had.
//
// Which one is actually in force also depends on what is playing: see the note
// on layout_alternative in player.c. Waveform is for a file on the card; Studio
// takes whatever is playing, a station included.
//
// The names below are the ones the code has always used; the pills say
// Normale, Waveform and Alternativo. ALTERNATIVE is the one the pill calls
// Waveform, and STUDIO the one it calls Alternativo.
// ---------------------------------------------------------------------------
typedef enum {
	PLAYER_LAYOUT_STANDARD = 0,
	PLAYER_LAYOUT_ALTERNATIVE = 1,
	PLAYER_LAYOUT_STUDIO = 2,
	PLAYER_LAYOUT_COMPACT = 3,
	PLAYER_LAYOUT_CAROUSEL = 4,
	PLAYER_LAYOUT_POD = 5, // podplayer.h: frosted glass card over blurred sleeve
} player_layout_t;

player_layout_t player_layout_get(void);
void player_layout_set(player_layout_t layout);

// Whether the Standard and Studio arrangements take the sleeve's colour as
// their accent, as Waveform always does. Off by default; saved in the config.
bool player_cover_accent(void);
void player_cover_accent_set(bool on);

// Player visual customization options (persisted in [screen]).
typedef enum {
	PLAYER_BACKDROP_BLUR = 0,  // blurred album art behind controls (default)
	PLAYER_BACKDROP_THEME = 1, // active theme panel/wallpaper
	PLAYER_BACKDROP_BLACK = 2, // pitch black (#000000)
} player_backdrop_mode_t;

typedef enum {
	PLAYER_ART_BORDER_NONE = 0,   // no border (default)
	PLAYER_ART_BORDER_THEME = 1,  // 1px subtle border
	PLAYER_ART_BORDER_ACCENT = 2, // 2px accent-coloured border
} player_art_border_t;

player_backdrop_mode_t player_backdrop_mode_get(void);
void player_backdrop_mode_set(player_backdrop_mode_t mode);

int player_art_radius_get(void); // 0, 8, 14 (default), 24
void player_art_radius_set(int px);

player_art_border_t player_art_border_get(void);
void player_art_border_set(player_art_border_t border);

bool player_show_format_get(void);
void player_show_format_set(bool show);

bool player_show_queue_pos_get(void);
// The level meter over the sleeve: 0 off, 1 bars, 2 dials, 3 spectrum.
int player_vu_mode(void);
void player_vu_mode_set(int mode);
void player_show_queue_pos_set(bool show);

typedef enum {
	PLAYER_DOUBLE_TAP_NEXT = 0,       // next track (default)
	PLAYER_DOUBLE_TAP_PLAY_PAUSE = 1, // toggle play/pause
	PLAYER_DOUBLE_TAP_FAVOURITE = 2,  // toggle favourite
	PLAYER_DOUBLE_TAP_OFF = 3,        // disabled
} player_double_tap_action_t;

// The cover screen: Now Playing opens on the artwork over the whole screen,
// and a swipe up shows the player under it. One picker, one of three.
typedef enum {
	PLAYER_COVER_SCREEN_OFF = 0,
	PLAYER_COVER_SCREEN_WHOLE = 1, // the square sleeve across the width, on its own blur
	PLAYER_COVER_SCREEN_FILL = 2,  // the sleeve cropped to fill the screen
} player_cover_screen_t;
player_cover_screen_t player_cover_screen_get(void);
void player_cover_screen_set(player_cover_screen_t mode);

player_double_tap_action_t player_double_tap_get(void);
void player_double_tap_set(player_double_tap_action_t action);

// The output the music was going to has just been unplugged -- a jack pulled
// out, a USB-C DAC removed, headphones that walked out of range. Pauses, so
// that taking the headphones off does not cost three tracks of an album, and
// so that nothing is left playing into a socket with nothing in it.
//
// Does nothing unless something is actually playing. `what` names the output
// for the log and is not shown to anyone. Callers decide whether the output
// that went away was the one in use; this only acts on the decision.
void player_output_unplugged(const char *what);

// ---------------------------------------------------------------------------
// The player as a sheet
//
// The player is not a page you navigate to but a panel that lives just off the
// right edge of the screen and is pulled across with a finger: drag left on
// the Music page and it slides in, drag right and it goes back. That only
// works if it can be drawn on top of whatever is behind it, so it is an object
// on the top layer rather than an LVGL screen.
// ---------------------------------------------------------------------------

// The hardware transport keys, dispatched here from the button threads.
void player_key_play_pause(void);

// Puts the smooth-animation extras (motion.h) in step after the switch changes.
void player_motion_refresh(void);
void player_key_next(void);
void player_key_prev(void);

// The headset's skip gestures while a book is loaded: the same two presses,
// but they move by chapter (or by folder-book part) instead of by track.
// Everything else falls through to the plain previous/next.
void player_key_next_chapter(void);
void player_key_prev_chapter(void);

// Starts part `index` of the folder book being played, with the book's parts
// as the ordered queue again. False when the index is out of range or the
// queue could not be rebuilt.
bool player_play_audiobook_part(int index);

// Pushes the seek intervals that match what is playing to the input thread,
// so a changed setting reaches the hold gestures without waiting for a poll.
void player_apply_seek_steps(void);

// What the player's on-screen prev/next buttons do: seconds-sized skips on an
// audiobook or podcast, previous/next track otherwise. The control centre
// calls these so that it behaves exactly like the player.
void player_screen_prev(void);
void player_screen_next(void);

// The feed of the episode being played, for the control centre's star button.
// Returns true and fills id/feed when a podcast is playing.
bool player_current_podcast_feed(long long *id_out, podcast_feed_t *feed_out);

bool player_sheet_is_open(void);

// True while the gesture in progress has been claimed as a sideways drag. The
// tap handlers on the pages behind check this so that swiping the player in
// across a button does not also press it.
bool player_sheet_drag_active(void);
void player_sheet_open(bool animate);
void player_sheet_close(bool animate);

// Makes `obj` a place the sheet can be dragged from. `opening` picks the
// direction: true for a surface behind the sheet (drag left to bring it in),
// false for the sheet itself (drag right to push it away).
void player_sheet_attach_drag(lv_obj_t *obj, bool opening);

// Boot-time "Remember track": loads the remembered track, paused at position.
void player_restore_track(const char *filepath, double position);

// The boot-time restore of a queue that was a library list: the handle takes
// the place of the list of paths, so next/prev work from the first press
// instead of landing back on the remembered track. Takes ownership of `ix`.
void player_restore_index(library_index_t *ix, int start_index, const char *const *extra, const int *extra_slots,
						  int extra_count, const char *filepath, double position);

// The same for a queue saved as a plain list of paths. `custom` restores the
// queue's own custom flag, which the list of paths on its own cannot carry.
void player_restore_list(const char *const *list, int count, int start_index, bool custom, const char *filepath,
						 double position);

// The loaded track's artwork, already decoded and scaled by the player: the
// cover itself, and the blurred copy the controls are drawn on. NULL when the
// track has no artwork (or its decode has not landed yet). Borrowed, not
// owned -- the player frees these at the next track change, so nothing may
// keep them across one.
const lv_image_dsc_t *player_cover_image(void);
const lv_image_dsc_t *player_backdrop_image(void);

// Registers a callback run immediately before that artwork is freed, so
// whoever borrowed it can drop its references first. One at a time; NULL
// clears it.
void player_set_cover_release_cb(void (*cb)(void));

// The size the standard arrangement draws the cover at. A page that shows the
// same cover asks for it at this size, so the player's table of covers serves
// both (coverloader_request_shared). 0 x 0 before the player is built.
void player_cover_box(int *w, int *h);

// The cover the player shows now, scaled to a square of `size`, with its
// colour; `id` is the picture's cover_source_id(), 0 while not known yet.
// False with no cover up, or one still on its way.
bool player_cover_copy(int size, cover_image_t *out, uint64_t *id);

// The status bar kept up over the player too (Settings > Appearance > Always
// show the status bar). Not saved here: the settings page writes the config.
void player_set_statusbar_always(bool on);
bool player_statusbar_always(void);

// Shared now-playing actions borrowed by full-screen player arrangements.
bool player_current_is_favourite(void);
void player_toggle_favourite(void);
// Worker callback shared by the YTM page and both stars.
void player_ytm_favorites_changed(void);
void player_mode_changed(void);
const lyrics_t *player_current_lyrics(void);
void player_lyrics_search(void);

// Whether the loaded track is a file on the card: not a stream, a podcast, an
// audiobook or a renderer's.
bool player_playing_local_file(void);
void player_open_more_menu(lv_obj_t *anchor);

typedef enum {
	PLAYER_KIND_MUSIC,
	PLAYER_KIND_BOOK,
	PLAYER_KIND_PODCAST,
} player_kind_t;
player_kind_t player_kind(void);
void player_skip_icons(const lv_image_dsc_t **prev, const lv_image_dsc_t **next);
int player_speed_permille(void);
void player_open_speed_menu(lv_obj_t *anchor);
bool player_book_has_chapters(void);
void player_book_chapters(void);
// Adds the chapter line -- previous chapter, "3/12 · name" (a tap opens the
// chapter list), next chapter -- centred in `parent`, hidden unless a book
// with chapters plays. Returns it so a page can recolour it.
lv_obj_t *player_chapter_bar_add(lv_obj_t *parent, const lv_font_t *font, int32_t width);
// The line and both steps in one colour, for a page with its own ink.
void player_chapter_bar_color(lv_obj_t *bar, lv_color_t color);
void player_book_add_bookmark(void);
bool player_cover_tone(uint32_t *tone);

#endif
