#include "screensaver.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "lvgl/lvgl.h"

#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/clocklabel.h"
#include "src/gui/shell/icons.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/theme.h"
#include "src/system/device/clock.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/playback/device_state.h"
#include "src/system/device/power.h"
#include "src/system/device/screensaverpics.h"
#include "src/system/audio/visualizer.h"

// Movement that turns a press into a drag, and how long the slide that follows
// the release lasts. The dismiss threshold itself is a quarter of the screen,
// applied in drag_cb; short of it the panel slides back down, like the control
// centre.
#define DRAG_ENGAGE_PX 8
#define DISMISS_ANIM_MS 180

static lv_obj_t *saver;		 // the whole thing, full screen on the top layer
static lv_obj_t *cover_img;	 // the artwork, filling what is above the strip
static lv_obj_t *cover_placeholder; // the note, for a track that has none
static lv_obj_t *info_strip; // the blurred block along the bottom
static lv_obj_t *cover_box;	 // the artwork's frame, everything above the strip
static lv_obj_t *title_label;
static lv_obj_t *artist_label;
static lv_obj_t *date_label;
static lv_obj_t *clock_label;
static lv_timer_t *clock_timer;

static bool enabled;
static bool show_date;

// The spectrum that can take the artwork's place: Neon (eight bars in the
// accent colour) or LED (sixteen bars on a dark red field, with peak caps).
// Adapted from mr-f0xx's Sonix fork (mr-f0xx/sonix-player-tempotec-v1).
static screensaver_visualizer_t viz_style;
static lv_obj_t *spectrum, *spectrum_segments[VISUALIZER_BANDS][24];
static lv_timer_t *spectrum_timer;
static lv_obj_t *spectrum_rail; // Neon's floor line; LED has none
// Fixed-point bar heights, and the last rendered segment count.
static int spectrum_level[VISUALIZER_BANDS], spectrum_height[VISUALIZER_BANDS];
static uint8_t spectrum_target[VISUALIZER_BANDS];
static unsigned spectrum_frame;

// The LED style is built the first time it is wanted rather than at init,
// so a player that never leaves Neon carries none of it.
#define LED_SEGMENTS 24
// How fast the caps fall, in the same fixed point the bars use: 32 a tick at
// 20 Hz is a touch over two seconds from full height to the floor.
#define LED_PEAK_FALL 32
static bool led_built;
static lv_obj_t *led_segments[VISUALIZER_LED_BANDS][LED_SEGMENTS];
static lv_obj_t *led_peak_obj[VISUALIZER_LED_BANDS];
static int led_level[VISUALIZER_LED_BANDS], led_height[VISUALIZER_LED_BANDS];
static int led_peak[VISUALIZER_LED_BANDS], led_peak_shown[VISUALIZER_LED_BANDS];
static uint8_t led_target[VISUALIZER_LED_BANDS];
static int led_step, led_base_y; // the grid's geometry, worked out when built
static int screen_w, screen_h;
static int strip_h;

// What the strip falls back to when there is no artwork to size it from, and
// the height it always has over a picture from the folder -- there the block
// is built to order rather than borrowed, so there is nothing to measure.
#define DEFAULT_STRIP_H 290

// ---------------------------------------------------------------------------
// Pictures from the card
//
// The other thing the screensaver can show: one of the JPEGs in the card's
// Screensaver folder, a different one each time the screen lights up. Which
// files qualify and which one comes up is screensaverpics.h; what is left here
// is the drawing and the pixels it owns.
//
// Nothing is decoded on this thread. The picture for the next wake is asked of
// the cover loader as the panel goes dark and is waiting, decoded, by the time
// the screen comes back -- so a wake costs a pointer swap rather than a card
// read, a JPEG and a blur with the interface thread standing still and the
// audio decoder sharing the one core with it.
// ---------------------------------------------------------------------------

static screensaver_source_t source;
// The picture on screen and the blurred block over its lower part. Owned here,
// not by the player: freed here whenever a different one is chosen or the
// screensaver goes away.
static cover_image_t image_pic, image_strip;
static char image_file[512]; // what image_pic was built from

// The one being prepared for the next wake: `next_file` while it is out with
// the loader, and the pixels once they have been collected.
static cover_image_t next_pic, next_strip;
static char next_file[512];
static bool next_ready;	  // next_pic/next_strip hold a collected picture
static bool next_pending; // a request is out with the loader

// Resizes the strip and gives the picture whatever it should have.
//
// LVGL draws a background image at its own size, centred, and paints whatever
// is left over in the background colour, so a strip even a few pixels taller
// than the blurred block would show a black bar above it and another below.
// The height is therefore taken from the picture, leaving nothing to paint.
//
// Over an album cover the picture's box stops where the strip starts. Over a
// photograph from the folder it is the whole screen: there the strip is drawn
// ON TOP of a picture that fills the panel, which is what "the blurred part
// hides the bottom of the image" means.
//
// Cheap, and a no-op unless something has actually changed.
static int cover_box_h;

static void set_strip_height(int height) {
	if (height <= 0 || height >= screen_h) {
		return;
	}
	if (height != strip_h) {
		strip_h = height;
		lv_obj_set_height(info_strip, strip_h);
		lv_obj_align(info_strip, LV_ALIGN_BOTTOM_MID, 0, 0);
	}
	int want = source == SCREENSAVER_SOURCE_IMAGES ? screen_h : screen_h - strip_h;
	if (want != cover_box_h) {
		cover_box_h = want;
		lv_obj_set_height(cover_box, cover_box_h);
	}
}

bool screensaver_is_visible(void) { return saver && !lv_obj_is_hidden(saver); }
bool screensaver_get_enabled(void) { return enabled; }
bool screensaver_get_show_date(void) { return show_date; }

screensaver_source_t screensaver_source(void) { return source; }

static void request_next(void);
static void drop_next(void);
static void refresh_content(void);

// The spectrum only replaces the album artwork: pictures from the card stay
// pictures.
static bool spectrum_now(void) { return viz_style != SCREENSAVER_VIZ_OFF && source == SCREENSAVER_SOURCE_ALBUM; }
static bool led_now(void) { return spectrum_now() && viz_style == SCREENSAVER_VIZ_LED; }
static void spectrum_reset(void);
static void spectrum_apply_backdrop(void);
static void led_build(void);

// Starts or stops the PCM capture and the bar animation to match what is on
// screen now.
static void spectrum_sync(void) {
	bool run = spectrum_now() && screensaver_is_visible() && power_screen_is_on();
	visualizer_enable(VISUALIZER_SCREENSAVER, run);
	if (!spectrum_timer) {
		return;
	}
	if (run) {
		lv_timer_resume(spectrum_timer);
	} else {
		lv_timer_pause(spectrum_timer);
		spectrum_reset();
	}
}

screensaver_visualizer_t screensaver_visualizer(void) { return viz_style; }

void screensaver_set_visualizer(screensaver_visualizer_t chosen) {
	viz_style = chosen == SCREENSAVER_VIZ_NEON || chosen == SCREENSAVER_VIZ_LED ? chosen : SCREENSAVER_VIZ_OFF;
	config_set_int("screen", "screensaver_visualizer", (int)viz_style);
	config_save();
	if (viz_style == SCREENSAVER_VIZ_LED) {
		led_build();
	}
	if (screensaver_is_visible()) {
		spectrum_reset();
		spectrum_apply_backdrop();
		refresh_content();
		spectrum_sync();
	}
}

void screensaver_set_source(screensaver_source_t chosen) {
	source = chosen == SCREENSAVER_SOURCE_IMAGES ? SCREENSAVER_SOURCE_IMAGES : SCREENSAVER_SOURCE_ALBUM;
	config_set_int("screen", "screensaver_source", (int)source);
	config_save();
	if (source == SCREENSAVER_SOURCE_IMAGES) {
		// Asked for now rather than at the first screen-off, so the first wake
		// after the option is chosen already has a picture to show.
		request_next();
	} else {
		drop_next();
	}
	if (screensaver_is_visible()) {
		refresh_content();
		spectrum_sync();
	}
}

void screensaver_set_card_root(const char *root) { screensaverpics_set_root(root); }

bool screensaver_has_images(void) { return screensaverpics_any(screen_w, screen_h); }

// Picks the next picture and puts it out to decode. Called as the panel goes
// dark, which is the whole point: the card read and the JPEG happen on the
// loader thread at background priority over a screen nobody is looking at.
//
// A no-op while one is already in hand or in flight, so the repeated wake-hook
// calls cost nothing.
static void request_next(void) {
	if (source != SCREENSAVER_SOURCE_IMAGES || next_ready || next_pending) {
		return;
	}
	char chosen[sizeof(next_file)];
	if (!screensaverpics_pick(image_file, screen_w, screen_h, chosen, sizeof(chosen))) {
		// The folder gave nothing at all -- emptied, or the card taken out.
		// What is already up stays up: it is still a picture, and black is not.
		return;
	}
	snprintf(next_file, sizeof(next_file), "%s", chosen);
	next_pending = true;
	coverloader_request_screensaver(next_file, screen_w, screen_h, screen_w, DEFAULT_STRIP_H);
}

// Takes delivery of a finished decode, if there is one. Cheap and non-blocking:
// called at every wake and on the tick while the screensaver is up.
static void collect_next(void) {
	if (!next_pending) {
		return;
	}
	bool finished = false;
	cover_image_t pic = {0}, strip = {0};
	bool found = coverloader_take_screensaver(&pic, &strip, &finished);
	if (!finished) {
		return;
	}
	next_pending = false;
	if (!found) {
		// It passed the header check and still would not decode. Forgotten, so
		// the next request picks another rather than retrying this one.
		next_file[0] = '\0';
		return;
	}
	cover_free(&next_pic);
	cover_free(&next_strip);
	next_pic = pic;
	next_strip = strip;
	next_ready = true;
}

static void drop_next(void) {
	if (next_pending) {
		coverloader_release_screensaver();
		next_pending = false;
	}
	cover_free(&next_pic);
	cover_free(&next_strip);
	next_ready = false;
	next_file[0] = '\0';
}

static void drop_image(void) {
	cover_free(&image_pic);
	cover_free(&image_strip);
	image_file[0] = '\0';
}

void screensaver_set_enabled(bool on) {
	enabled = on;
	config_set_bool("screen", "screensaver", on);
	config_save();
	if (!on) {
		if (screensaver_is_visible()) {
			screensaver_hide(); // frees what is held on its way out
		} else {
			drop_next();
		}
	}
}

static void refresh_date(void);

void screensaver_set_show_date(bool on) {
	show_date = on;
	config_set_bool("screen", "screensaver_show_date", on);
	config_save();
	refresh_date();
}

// ---------------------------------------------------------------------------
// what it shows
// ---------------------------------------------------------------------------

static void refresh_date(void) {
	if (!date_label) {
		return;
	}
	if (!show_date || !clock_is_set()) {
		lv_label_set_text(date_label, "");
		lv_obj_set_hidden(date_label, true);
		return;
	}

	static const char *const MONTHS[12] = {"podcast_january", "podcast_february", "podcast_march",
										   "podcast_april", "podcast_may", "podcast_june",
										   "podcast_july", "podcast_august", "podcast_september",
										   "podcast_october", "podcast_november", "podcast_december"};
	time_t now = time(NULL);
	struct tm tm_now;
	if (!localtime_r(&now, &tm_now)) {
		lv_label_set_text(date_label, "");
		lv_obj_set_hidden(date_label, true);
		return;
	}
	char buf[64];
	snprintf(buf, sizeof(buf), "%d %s %d", tm_now.tm_mday, tr(MONTHS[tm_now.tm_mon % 12]), tm_now.tm_year + 1900);
	lv_label_set_text(date_label, buf);
	lv_obj_set_hidden(date_label, false);
}

static void refresh_clock(void) {
	clocklabel_refresh(clock_label);
	refresh_date();
}

// What refresh_content() last drew, so the tick below can tell an idle moment
// from a track that changed while the screensaver was up.
static char shown_file[512];
static const void *shown_cover;

static void refresh_content(void);

// Runs while the screensaver is up. The clock is the obvious reason, but the
// important one is the track: the player frees its artwork at every track
// change and calls screensaver_release_artwork(), which blanks the picture, so
// this check is what puts the new one back.
static void clock_timer_cb(lv_timer_t *timer) {
	(void)timer;

	// Takes delivery of a decode that landed after the wake had already given
	// up on it -- a short dark spell, or a slow card. It is only stored, never
	// swapped in: the picture must not change while it is being looked at.
	collect_next();

	if (!screensaver_is_visible()) {
		refresh_clock();
		return;
	}

	device_state_t state;
	device_state_get(&state);
	const void *cover = player_cover_image();

	const char *now = state.live ? state.metadata.title : state.current_file;
	if (strcmp(now, shown_file) != 0 || cover != shown_cover) {
		refresh_content(); // refreshes the clock on its way through
		return;
	}

	refresh_clock();
}

// Puts the prepared picture on screen. Unlike the album source this owns its
// pixels, so the swap is the careful part: LVGL keeps drawing from the buffer
// it was given, and freeing the old one while it is still the widget's source
// is a use-after-free at the next redraw. Off the screen first, then free.
static void promote_next(void) {
	if (!next_ready) {
		return;
	}
	lv_image_set_src(cover_img, NULL);
	lv_obj_set_style_bg_image_src(info_strip, NULL, 0);
	cover_free(&image_pic);
	cover_free(&image_strip);
	image_pic = next_pic;
	image_strip = next_strip;
	snprintf(image_file, sizeof(image_file), "%s", next_file);

	memset(&next_pic, 0, sizeof(next_pic));
	memset(&next_strip, 0, sizeof(next_strip));
	next_ready = false;
	next_file[0] = '\0';
}

// Draws whatever is currently held. Nothing is decoded here.
static void draw_from_folder(void) {
	set_strip_height(DEFAULT_STRIP_H);

	if (image_pic.pixels) {
		lv_image_set_src(cover_img, &image_pic.dsc);
		// Already built at screen size by cover_load_screensaver_images: no
		// zoom to apply, and none to leave over from the album source.
		lv_image_set_scale(cover_img, 256);
		lv_obj_set_hidden(cover_img, false);
		lv_obj_set_hidden(cover_placeholder, true);
	} else {
		// An empty folder, or a card that is not there. The note in the middle
		// of a black screen, which is what the album source shows for a track
		// with no artwork -- the same screen, missing the same thing.
		lv_image_set_src(cover_img, NULL);
		lv_obj_set_hidden(cover_img, true);
		lv_obj_set_hidden(cover_placeholder, false);
	}

	if (image_strip.pixels) {
		lv_obj_set_style_bg_image_src(info_strip, &image_strip.dsc, 0);
		lv_obj_set_style_bg_opa(info_strip, LV_OPA_TRANSP, 0);
	} else {
		lv_obj_set_style_bg_image_src(info_strip, NULL, 0);
		lv_obj_set_style_bg_color(info_strip, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(info_strip, LV_OPA_60, 0);
	}
}

// The artwork is the player's own, already decoded for this track: borrowed
// for as long as the screensaver is up and dropped the moment it goes down,
// so a track change while it is hidden can never leave a stale pointer here.
// A picture from the folder is the other way round -- owned here, decoded here
// and freed here.
static void refresh_content(void) {
	device_state_t state;
	device_state_get(&state);

	// Recorded before anything is drawn from it, so what the tick above
	// compares against is exactly what ended up on screen. A live stream has no
	// file, so the station name stands in; without it every radio would look
	// identical to the tick and a change of station would never redraw.
	snprintf(shown_file, sizeof(shown_file), "%s",
			 state.live ? state.metadata.title : state.current_file);

	// The placeholder behind a missing cover says what kind of thing is
	// playing: a note for a track, a radio for a stream.
	if (cover_placeholder) {
		lv_image_set_src(cover_placeholder, state.live ? &icon_radio_player : &icon_music_note);
	}

	if (state.live) {
		scrolltext_set(title_label, state.metadata.title);
		scrolltext_set(artist_label, state.metadata.artist);
	} else if (state.current_file[0]) {
		const char *slash = strrchr(state.current_file, '/');
		scrolltext_set(title_label, state.metadata.title[0] ? state.metadata.title
															: (slash ? slash + 1 : state.current_file));
		const char *artist = metadata_shown_artist(&state.metadata);
		scrolltext_set(artist_label, artist);
	} else {
		scrolltext_set(title_label, "");
		scrolltext_set(artist_label, "");
	}

	// Recorded whatever is being drawn: the tick above compares it to notice a
	// track change, and in Images mode a track change still has to redraw the
	// title -- it just must not change the picture.
	shown_cover = player_cover_image();

	lv_obj_set_hidden(spectrum, !spectrum_now());
	lv_obj_set_hidden(cover_box, spectrum_now());
	if (spectrum_now()) {
		// The bars in place of the artwork, the strip's text on plain black.
		spectrum_apply_backdrop();
		set_strip_height(DEFAULT_STRIP_H);
		lv_obj_set_style_bg_image_src(info_strip, NULL, 0);
		lv_obj_set_style_bg_opa(info_strip, LV_OPA_TRANSP, 0);
		refresh_clock();
		return;
	}

	if (source == SCREENSAVER_SOURCE_IMAGES) {
		draw_from_folder();
		refresh_clock();
		return;
	}

	// The strip first: the artwork below is scaled to whatever is left above
	// it, so its height has to be settled before that sum is done.
	const lv_image_dsc_t *backdrop = player_backdrop_image();
	// The player's blurred copy is as tall as whatever shows it, and one
	// arrangement shows it behind the whole screen: a strip that tall is the
	// screen, so that one keeps the default height and takes the top of the
	// picture instead.
	int strip_from_backdrop = backdrop ? (int)backdrop->header.h : 0;
	set_strip_height(strip_from_backdrop > 0 && strip_from_backdrop < screen_h ? strip_from_backdrop
																			  : DEFAULT_STRIP_H);

	const lv_image_dsc_t *cover = shown_cover;
	if (cover) {
		lv_image_set_src(cover_img, cover);
		// Fill the whole area above the strip, cropping the overflow: a
		// letterboxed cover with black bars would look like a bug, not a
		// screensaver.
		int32_t zoom_w = (256 * screen_w) / (int32_t)cover->header.w;
		int32_t zoom_h = (256 * (screen_h - strip_h)) / (int32_t)cover->header.h;
		lv_image_set_scale(cover_img, zoom_w > zoom_h ? zoom_w : zoom_h);
		lv_obj_set_hidden(cover_img, false);
		lv_obj_set_hidden(cover_placeholder, true);
	} else {
		lv_image_set_src(cover_img, NULL);
		lv_obj_set_hidden(cover_img, true);
		lv_obj_set_hidden(cover_placeholder, false);
	}

	if (backdrop) {
		lv_obj_set_style_bg_image_src(info_strip, backdrop, 0);
		lv_obj_set_style_bg_opa(info_strip, LV_OPA_TRANSP, 0);
	} else {
		// No artwork at all: a plain dark strip carries the text instead.
		lv_obj_set_style_bg_image_src(info_strip, NULL, 0);
		lv_obj_set_style_bg_color(info_strip, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(info_strip, LV_OPA_60, 0);
	}

	refresh_clock();
}

// ---------------------------------------------------------------------------
// raising and dismissing
// ---------------------------------------------------------------------------

static void anim_y_cb(void *obj, int32_t v);

void screensaver_show(void) {
	if (!saver || !enabled || screensaver_is_visible()) {
		return;
	}

	collect_next();
	promote_next();
	refresh_content();
	lv_anim_delete(saver, anim_y_cb);
	lv_obj_set_y(saver, 0);
	lv_obj_set_hidden(saver, false);
	lv_obj_move_foreground(saver);
	lv_timer_resume(clock_timer);
	spectrum_sync();
}

// Everything that has to happen once it is really gone, whether it was
// dismissed by a tap, by a finished swipe, or by switching the option off.
static void finish_hide(void) {
	lv_obj_set_hidden(saver, true);
	lv_obj_set_y(saver, 0);
	lv_timer_pause(clock_timer);
	spectrum_sync();
	// Let go of the player's pixels: it frees them at the next track change,
	// and nothing here may still be pointing at them by then. The picture owned
	// here goes too -- about a megabyte, and the device is in use again, which
	// is exactly when that megabyte is worth having back.
	lv_image_set_src(cover_img, NULL);
	lv_obj_set_style_bg_image_src(info_strip, NULL, 0);
	drop_image();
	// The one being prepared goes too. It is another megabyte, the device is in
	// use again, and the next screen-off asks for a fresh one anyway.
	drop_next();
	power_notify_activity(); // dismissing it counts as using the device
}

static void anim_y_cb(void *obj, int32_t v) { lv_obj_set_y((lv_obj_t *)obj, v); }

// Where the slide currently running is headed. Held explicitly rather than read
// back from the final coordinate: LVGL can finish an animation a pixel or four
// short of its end value, which would answer "did it leave?" with a no and
// leave the screensaver technically visible off-screen forever.
static bool sliding_out;

static void slide_done_cb(lv_anim_t *a) {
	(void)a;
	if (sliding_out) {
		finish_hide();
	} else {
		lv_obj_set_y(saver, 0); // exactly home, whatever the last frame did
	}
}

// Animates the last stretch after the finger lets go: up and away, or back
// down into place.
static void slide_to(int y) {
	lv_anim_delete(saver, anim_y_cb);
	sliding_out = (y != 0);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, saver);
	lv_anim_set_exec_cb(&a, anim_y_cb);
	lv_anim_set_values(&a, lv_obj_get_y(saver), y);
	lv_anim_set_duration(&a, DISMISS_ANIM_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, slide_done_cb);
	lv_anim_start(&a);
}

bool screensaver_prepare(void) {
	if (!saver || !enabled) {
		return false;
	}
	// Called once as the panel goes dark and again as it lights up, and the two
	// do different work. Going dark is when the next picture is asked for: the
	// screen is about to be off, the loader thread has it to itself, and nobody
	// is waiting. Lighting up is when it is collected and swapped in -- no card,
	// no decode, nothing between the button and the backlight.
	bool waking = power_screen_is_on();

	if (screensaver_is_visible()) {
		collect_next();
		if (waking) {
			promote_next();
		}
		refresh_content();
	} else {
		screensaver_show(); // collects and promotes on its way through
	}
	// No capture while the panel is dark: nobody would see the bars.
	spectrum_sync();

	if (!waking) {
		request_next();
	}
	return screensaver_is_visible();
}

void screensaver_release_artwork(void) {
	if (!cover_img) {
		return;
	}
	if (source == SCREENSAVER_SOURCE_IMAGES) {
		// Nothing here is the player's: it can free its artwork without this
		// screen losing anything, and blanking the picture would put a black
		// screen up for no reason.
		return;
	}

	// Whatever was on screen is gone; the tick above has to see a difference
	// so it puts the new track's picture up rather than leaving black.
	shown_cover = NULL;
	shown_file[0] = '\0';
	// Whatever happens next, nothing here may still be pointing at the
	// player's buffers when it frees them.
	lv_image_set_src(cover_img, NULL);
	lv_obj_set_hidden(cover_img, true);
	lv_obj_set_hidden(cover_placeholder, false);
	lv_obj_set_style_bg_image_src(info_strip, NULL, 0);
	lv_obj_set_style_bg_color(info_strip, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(info_strip, LV_OPA_60, 0);
}

void screensaver_hide(void) {
	if (!saver || !screensaver_is_visible()) {
		return;
	}
	slide_to(-screen_h);
}

// The swipe up, following the finger the whole way: the screensaver slides
// with it, and the release decides whether it carries on off the top or falls
// back into place. Same feel as the control centre.
static void drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;
	static bool engaged;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}

	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		lv_anim_delete(saver, anim_y_cb);
		tracking = true;
		engaged = false;
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t point;
	lv_indev_get_point(indev, &point);
	int dy = point.y - start.y;

	if (code == LV_EVENT_PRESSING) {
		if (!engaged) {
			if (dy > -DRAG_ENGAGE_PX) {
				return; // not (yet) an upward drag
			}
			engaged = true;
		}
		// Only upward: dragging down does not pull it off the bottom.
		lv_obj_set_y(saver, dy < 0 ? dy : 0);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		if (!engaged) {
			return;
		}
		engaged = false;
		// A quarter of the screen of travel and it goes; short of that it
		// falls back.
		slide_to(dy < -screen_h / 4 ? -screen_h : 0);
	}
}

// The field the spectrum is drawn on: plain black for Neon, whose bars carry
// the theme's own colour, and the analyzer's dark red for LED -- darker at the
// top, glowing toward the floor the way a backlit LED board does.
static void spectrum_apply_backdrop(void) {
	if (!spectrum) {
		return;
	}
	if (spectrum_rail) {
		lv_obj_set_hidden(spectrum_rail, led_now());
	}
	if (led_now()) {
		lv_obj_set_style_bg_color(spectrum, lv_color_make(10, 0, 0), 0);
		lv_obj_set_style_bg_grad_color(spectrum, lv_color_make(44, 2, 2), 0);
		lv_obj_set_style_bg_grad_dir(spectrum, LV_GRAD_DIR_VER, 0);
	} else {
		lv_obj_set_style_bg_color(spectrum, lv_color_black(), 0);
		lv_obj_set_style_bg_grad_dir(spectrum, LV_GRAD_DIR_NONE, 0);
	}
}

// The fire gradient, sampled off the reference frame: cream where a bar
// meets the floor, through amber and orange to red at the top.
static lv_color_t led_segment_color(int seg) {
	if (seg < 3) {
		return lv_color_make(255, 245, 200);
	}
	if (seg < 6) {
		return lv_color_make(255, 220, 100);
	}
	if (seg < 10) {
		return lv_color_make(255, 176, 40);
	}
	if (seg < 15) {
		return lv_color_make(255, 128, 10);
	}
	if (seg < 20) {
		return lv_color_make(255, 78, 0);
	}
	return lv_color_make(255, 42, 0);
}

// The LED grid: sixteen bars across the panel, their segments stacked from a
// baseline just above the metadata strip to a breath below the top -- the
// reference frame's proportions at this panel's size. Built the first time
// the style is wanted (see led_built); every segment and cap is fixed in
// colour and place from then on, so only the hidden flag ever moves.
static void led_build(void) {
	if (led_built) {
		return;
	}
	led_built = true;

	int area_h = screen_h - DEFAULT_STRIP_H;
	int margin = screen_w / 60;
	if (margin < 2) {
		margin = 2;
	}
	int cell = (screen_w - 2 * margin) / VISUALIZER_LED_BANDS;
	if (cell < 4) {
		cell = 4;
	}
	int bottom = screen_h / 40;
	int top = screen_h / 60;
	led_step = (area_h - bottom - top) / LED_SEGMENTS;
	if (led_step < 3) {
		led_step = 3;
	}
	led_base_y = area_h - bottom;

	for (int b = 0; b < VISUALIZER_LED_BANDS; b++) {
		for (int y = 0; y < LED_SEGMENTS; y++) {
			lv_obj_t *segment = lv_obj_create(spectrum);
			lv_obj_remove_style_all(segment);
			led_segments[b][y] = segment;
			lv_obj_set_pos(segment, margin + b * cell + 1, led_base_y - (y + 1) * led_step);
			lv_obj_set_size(segment, cell - 2, led_step - 1);
			lv_obj_set_style_bg_color(segment, led_segment_color(y), 0);
			lv_obj_set_style_bg_opa(segment, LV_OPA_COVER, 0);
			lv_obj_set_style_border_width(segment, 0, 0);
			lv_obj_set_style_radius(segment, 0, 0);
			lv_obj_set_clickable(segment, false);
			lv_obj_set_hidden(segment, true);
		}
		// The cap: a bright sliver that rides the peak above the bar while
		// the music falls away under it, then goes with it.
		lv_obj_t *cap = lv_obj_create(spectrum);
		lv_obj_remove_style_all(cap);
		led_peak_obj[b] = cap;
		lv_obj_set_pos(cap, margin + b * cell + 1, led_base_y - LED_SEGMENTS * led_step);
		lv_obj_set_size(cap, cell - 2, led_step - 1);
		lv_obj_set_style_bg_color(cap, lv_color_make(255, 250, 225), 0);
		lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
		lv_obj_set_style_border_width(cap, 0, 0);
		lv_obj_set_style_radius(cap, 0, 0);
		lv_obj_set_clickable(cap, false);
		lv_obj_set_hidden(cap, true);
		led_peak_shown[b] = -1;
	}
}

// The LED bars: the same attack and release Neon eases with, plus the caps
// that ride each bar's peak and sink behind the bar as it falls.
static void spectrum_tick_led(void) {
	for (int b = 0; b < VISUALIZER_LED_BANDS; b++) {
		int target = led_target[b] * LED_SEGMENTS * 256 / 255;
		int delta = target - led_level[b];
		int divisor = delta > 0 ? 3 : 6;
		int step = delta / divisor;
		if (!step && delta) {
			step = delta > 0 ? 1 : -1;
		}
		led_level[b] += step;
		int height = (led_level[b] + 255) / 256;
		int old = led_height[b];
		for (int y = old; y < height; y++) {
			lv_obj_set_hidden(led_segments[b][y], false);
		}
		for (int y = height; y < old; y++) {
			lv_obj_set_hidden(led_segments[b][y], true);
		}
		led_height[b] = height;

		// The cap snaps up with the music and falls a fixed step every
		// frame -- slow enough to stay readable over a falling bar.
		if (target >= led_peak[b]) {
			led_peak[b] = target;
		} else if ((led_peak[b] -= LED_PEAK_FALL) < 0) {
			led_peak[b] = 0;
		}
		int cap = (led_peak[b] + 255) / 256;
		if (cap > LED_SEGMENTS) {
			cap = LED_SEGMENTS;
		}
		// Drawn only above the bar: within it the bar's own top segment is
		// the cap, the way the reference frame draws it.
		if (cap > height) {
			if (led_peak_shown[b] != cap) {
				lv_obj_set_y(led_peak_obj[b], led_base_y - cap * led_step);
				if (led_peak_shown[b] < 0) {
					lv_obj_set_hidden(led_peak_obj[b], false);
				}
				led_peak_shown[b] = cap;
			}
		} else if (led_peak_shown[b] >= 0) {
			lv_obj_set_hidden(led_peak_obj[b], true);
			led_peak_shown[b] = -1;
		}
	}
}

// The visual shape stays the same: only the heights ease toward the latest
// measurements. Analyse at 10 Hz and animate at 20 Hz, so the extra frames
// cost just a few integer operations and only changed segments are invalidated.
static void spectrum_tick(lv_timer_t *timer) {
	(void)timer;
	if (!screensaver_is_visible() || !spectrum_now() || !power_screen_is_on()) return;
	if ((spectrum_frame++ & 1u) == 0) {
		if (led_now()) visualizer_led_levels(led_target);
		else visualizer_levels(spectrum_target);
	}
	if (led_now()) { spectrum_tick_led(); return; }
	for (int b = 0; b < VISUALIZER_BANDS; b++) {
		int target = spectrum_target[b] * 24 * 256 / 255;
		int delta = target - spectrum_level[b];
		// A quick attack and slower release avoid flicker while still following
		// the music; round toward the target so the bars eventually settle.
		int divisor = delta > 0 ? 3 : 6;
		int step = delta / divisor;
		if (!step && delta) step = delta > 0 ? 1 : -1;
		spectrum_level[b] += step;
		int height = (spectrum_level[b] + 255) / 256;
		int old = spectrum_height[b];
		for (int y = old; y < height; y++) lv_obj_set_hidden(spectrum_segments[b][y], false);
		for (int y = height; y < old; y++) lv_obj_set_hidden(spectrum_segments[b][y], true);
		spectrum_height[b] = height;
	}
}

static void spectrum_reset(void) {
	for (int b = 0; b < VISUALIZER_BANDS; b++) {
		for (int y = 0; y < spectrum_height[b]; y++) lv_obj_set_hidden(spectrum_segments[b][y], true);
		spectrum_level[b] = spectrum_height[b] = 0;
		spectrum_target[b] = 0;
	}
	if (led_built) {
		for (int b = 0; b < VISUALIZER_LED_BANDS; b++) {
			for (int y = 0; y < led_height[b]; y++) lv_obj_set_hidden(led_segments[b][y], true);
			if (led_peak_shown[b] >= 0) {
				lv_obj_set_hidden(led_peak_obj[b], true);
				led_peak_shown[b] = -1;
			}
			led_level[b] = led_height[b] = led_peak[b] = 0;
			led_target[b] = 0;
		}
	}
	spectrum_frame = 0;
}

void screensaver_init(gui_config_t *cfg) {
	screen_w = cfg->screen_width;
	screen_h = cfg->screen_height;
	strip_h = DEFAULT_STRIP_H;

	screensaver_set_card_root(cfg->sd_root_path);
	enabled = config_get_bool("screen", "screensaver", false);
	show_date = config_get_bool("screen", "screensaver_show_date", true);
	source = config_get_int("screen", "screensaver_source", SCREENSAVER_SOURCE_ALBUM) == SCREENSAVER_SOURCE_IMAGES
				 ? SCREENSAVER_SOURCE_IMAGES
				 : SCREENSAVER_SOURCE_ALBUM;
	long viz = config_get_int("screen", "screensaver_visualizer", SCREENSAVER_VIZ_OFF);
	viz_style = viz == SCREENSAVER_VIZ_NEON || viz == SCREENSAVER_VIZ_LED ? (screensaver_visualizer_t)viz : SCREENSAVER_VIZ_OFF;
	cover_box_h = screen_h - strip_h;

	saver = lv_obj_create(lv_layer_top());
	lv_obj_set_size(saver, screen_w, screen_h);
	lv_obj_set_pos(saver, 0, 0);
	lv_obj_set_style_bg_color(saver, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(saver, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(saver, 0, 0);
	lv_obj_set_style_radius(saver, 0, 0);
	lv_obj_set_style_pad_all(saver, 0, 0);
	lv_obj_set_scrollable(saver, false);
	lv_obj_set_clickable(saver, true);
	lv_obj_set_hidden(saver, true);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(saver, drag_cb, LV_EVENT_PRESS_LOST, NULL);

	// The artwork: everything above the strip, centre-cropped to fill it.
	cover_box = lv_obj_create(saver);
	lv_obj_set_size(cover_box, screen_w, screen_h - strip_h);
	lv_obj_set_pos(cover_box, 0, 0);
	lv_obj_set_style_bg_color(cover_box, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(cover_box, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(cover_box, 0, 0);
	lv_obj_set_style_radius(cover_box, 0, 0);
	lv_obj_set_style_pad_all(cover_box, 0, 0);
	lv_obj_set_style_clip_corner(cover_box, true, 0);
	lv_obj_set_scrollable(cover_box, false);
	lv_obj_set_event_bubble(cover_box, true);
	lv_obj_set_clickable(cover_box, false);

	// Nothing to show for a track with no artwork: the same note the player
	// puts in the same place, so the screensaver is recognisably the player
	// with the controls taken away rather than a different screen that has
	// gone wrong.
	cover_placeholder = lv_image_create(cover_box);
	lv_image_set_src(cover_placeholder, &icon_music_note);
	lv_obj_set_style_image_recolor(cover_placeholder, theme()->text_secondary, 0);
	lv_obj_set_style_image_recolor_opa(cover_placeholder, LV_OPA_COVER, 0);
	lv_obj_center(cover_placeholder);

	cover_img = lv_image_create(cover_box);
	lv_obj_center(cover_img);
	lv_image_set_inner_align(cover_img, LV_IMAGE_ALIGN_CENTER);

	spectrum = lv_obj_create(saver);
	int spectrum_h = screen_h - DEFAULT_STRIP_H;
	lv_obj_set_size(spectrum, screen_w, spectrum_h);
	lv_obj_set_pos(spectrum, 0, 0);
	spectrum_apply_backdrop();
	lv_obj_set_style_bg_opa(spectrum, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(spectrum, 0, 0);
	lv_obj_set_style_radius(spectrum, 0, 0);
	lv_obj_set_style_pad_all(spectrum, 0, 0);
	lv_obj_set_scrollable(spectrum, false);
	lv_obj_set_clickable(spectrum, false);
	lv_obj_set_event_bubble(spectrum, true);
	lv_obj_set_hidden(spectrum, true);
	int margin = screen_w / 40, rail_h = screen_h / 80;
	if (rail_h < 2) rail_h = 2;
	int rail_y = spectrum_h - screen_h / 40 - rail_h;
	int step = (rail_y - screen_h / 12) / 24;
	if (step < 2) step = 2;
	int cell = (screen_w - 2 * margin) / VISUALIZER_BANDS;
	spectrum_rail = lv_obj_create(spectrum);
	lv_obj_t *rail = spectrum_rail;
	lv_obj_remove_style_all(rail);
	lv_obj_set_pos(rail, margin, rail_y);
	lv_obj_set_size(rail, screen_w - 2 * margin, rail_h);
	lv_obj_add_style(rail, &theme_style_accent_bg, 0);
	lv_obj_set_style_bg_opa(rail, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(rail, 0, 0);
	lv_obj_set_style_radius(rail, 0, 0);
	lv_obj_set_clickable(rail, false);
	for (int b = 0; b < VISUALIZER_BANDS; b++) for (int y = 0; y < 24; y++) {
		lv_obj_t *segment = lv_obj_create(spectrum);
		lv_obj_remove_style_all(segment);
		spectrum_segments[b][y] = segment;
		lv_obj_set_pos(segment, margin + b * cell + 1, rail_y - (y + 1) * step);
		lv_obj_set_size(segment, cell - 2, step - 1);
		lv_obj_add_style(segment, &theme_style_accent_bg, 0);
		lv_obj_set_style_bg_opa(segment, LV_OPA_COVER, 0);
		lv_obj_set_style_border_width(segment, 0, 0);
		lv_obj_set_style_radius(segment, 0, 0);
		lv_obj_set_clickable(segment, false);
		lv_obj_set_hidden(segment, true);
	}
	spectrum_timer = lv_timer_create(spectrum_tick, 50, NULL);
	lv_timer_pause(spectrum_timer);
	power_pause_in_standby(spectrum_timer);
	if (viz_style == SCREENSAVER_VIZ_LED) {
		led_build();
	}

	// The blurred block: the same picture the player draws its controls on.
	info_strip = lv_obj_create(saver);
	lv_obj_set_size(info_strip, screen_w, strip_h);
	lv_obj_align(info_strip, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_bg_opa(info_strip, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(info_strip, 0, 0);
	lv_obj_set_style_radius(info_strip, 0, 0);
	lv_obj_set_style_pad_hor(info_strip, cfg->padding + 6, 0);
	lv_obj_set_style_pad_ver(info_strip, 18, 0);
	lv_obj_set_style_pad_gap(info_strip, 2, 0);
	lv_obj_set_scrollable(info_strip, false);
	lv_obj_set_event_bubble(info_strip, true);
	lv_obj_set_clickable(info_strip, false);
	lv_obj_set_flex_flow(info_strip, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(info_strip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// The blurred backdrop is always the dark treatment, so the text on it is
	// light in both themes.
	title_label = lv_label_create(info_strip);
	lv_obj_set_width(title_label, lv_pct(100));
	lv_obj_set_style_text_font(title_label, &font_ui_28, 0);
	lv_obj_set_style_text_color(title_label, lv_color_white(), 0);
	lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
	scrolltext_apply(title_label);

	artist_label = lv_label_create(info_strip);
	lv_obj_set_width(artist_label, lv_pct(100));
	lv_obj_set_style_text_font(artist_label, &font_ui_22, 0);
	lv_obj_set_style_text_color(artist_label, lv_color_make(200, 200, 200), 0);
	lv_obj_set_style_text_align(artist_label, LV_TEXT_ALIGN_CENTER, 0);
	scrolltext_apply(artist_label);

	date_label = lv_label_create(info_strip);
	lv_obj_set_width(date_label, lv_pct(100));
	lv_obj_set_style_text_font(date_label, &font_ui_22, 0);
	lv_obj_set_style_text_color(date_label, lv_color_white(), 0);
	lv_obj_set_style_text_align(date_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_text(date_label, "");
	lv_obj_set_hidden(date_label, true);

	// The time, in the largest figures the screen has.
	clock_label = clocklabel_create(info_strip, &font_ui_72, 72, &font_ui_32, 32);
	lv_obj_set_style_text_color(clock_label, lv_color_white(), 0);
	lv_obj_set_style_pad_top(clock_label, 2, 0);

	refresh_date();

	// The way out, spelled out: swipe up. A sign, not a button -- tapping it
	// does nothing, since the screensaver is only dismissed by dragging -- so it
	// is not clickable and a finger landing on it talks to the saver underneath,
	// where the drag gesture lives.
	lv_obj_t *chevron_btn = lv_obj_create(saver);
	lv_obj_set_size(chevron_btn, 80, 52);
	lv_obj_align(chevron_btn, LV_ALIGN_BOTTOM_MID, 0, -4);
	lv_obj_set_style_bg_opa(chevron_btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(chevron_btn, 0, 0);
	lv_obj_set_style_shadow_width(chevron_btn, 0, 0);
	lv_obj_set_style_pad_all(chevron_btn, 0, 0);
	lv_obj_set_clickable(chevron_btn, false);
	lv_obj_set_scrollable(chevron_btn, false);

	lv_obj_t *chevron = lv_image_create(chevron_btn);
	lv_image_set_src(chevron, &icon_chevron_up);
	lv_obj_set_style_image_recolor(chevron, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(chevron, LV_OPA_COVER, 0);
	lv_obj_set_style_image_opa(chevron, LV_OPA_70, 0);
	lv_obj_center(chevron);

	// One second, not ten: the clock only needs a minute's resolution, but the
	// same tick is what notices a track change, and a screensaver that shows
	// the previous song for ten seconds is a screensaver that looks broken.
	clock_timer = lv_timer_create(clock_timer_cb, 1000, NULL);
	lv_timer_pause(clock_timer);
	// It is drawn into the framebuffer before the blank so the next wake opens
	// on it -- but with the panel off nothing is scanned out, so ticking it
	// once a second all night buys nothing.
	power_pause_in_standby(clock_timer);
}
