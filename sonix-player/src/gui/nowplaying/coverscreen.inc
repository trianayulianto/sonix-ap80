// ---------------------------------------------------------------------------
// The cover screen (Player style > Cover screen): Now Playing opens on the
// track's artwork over the whole screen, and a swipe up pulls the usual player
// out from under it. It lies over whichever player the skin and the layout
// bring, so it works the same in all of them.
//
// One look: the sleeve cropped to the shape of the screen, edge to edge. A
// swipe up brings a pill of playback controls over the bottom of the cover, a
// swipe down puts it away. Picked as a player layout, it is the whole of Now
// Playing: the player under it shows only for a track with no artwork.
// (A setting saved as the older "whole cover" look counts as this one.)
// The pictures are made for the screen on a worker thread from the same file
// the player's own cover came from, when that cover lands; the same sleeve on
// the next track of an album is not made again. Included by player.c.
// ---------------------------------------------------------------------------

#define CVS_PULL_PX 56	   // a press carried this far up (and twice more up than sideways)
#define CVS_SHADE_H 300	   // the darkening behind the title, from the bottom edge
#define CVS_TEXT_BOTTOM 46 // the artist line's bottom, above the handle
#define CVS_PILL_H 72	   // the controls pill
#define CVS_PILL_BOTTOM 36 // its gap to the bottom edge
#define CVS_PILL_IDLE_MS 6000 // it goes away by itself after this long untouched
#define CVS_PILL_HINT_MS 2500 // how long it stays up when the cover opens

static lv_obj_t *cvs_root;
static lv_obj_t *cvs_bg;
static lv_obj_t *cvs_art;
static lv_obj_t *cvs_shade;
static lv_obj_t *cvs_title;
static lv_obj_t *cvs_chapters; // the chapter line of a book
static lv_obj_t *cvs_artist;
static lv_obj_t *cvs_handle;
static lv_obj_t *cvs_state; // pause mark beside the title while paused
static cover_image_t cvs_bg_pic, cvs_art_pic;
static bool cvs_have;	  // pictures for the track playing are in place
static bool cvs_up;		  // the cover is over the player
static bool cvs_dragged;  // this press became the pull up: no tap follows
static bool cvs_dismissed; // pushed away since Now Playing last opened
static bool cvs_words;		   // the words are up over the cover
static bool cvs_words_pending; // asked for (downloaded, chosen): up when they arrive
static lv_obj_t *cvs_lyr, *cvs_lyr_col, *cvs_lyr_note, *cvs_lyr_aa, *cvs_lyr_find, *cvs_pill_words;
#define CVS_LYR_ROWS 12
static int cvs_lyr_line = -2, cvs_lyr_gen = -1, cvs_lyr_size = -1;
static int cvs_lyr_idx[CVS_LYR_ROWS], cvs_lyr_top[CVS_LYR_ROWS], cvs_lyr_n;
static lv_point_t cvs_from;
static unsigned cvs_generation;
static int cvs_built_mode; // the look the pictures in place were made for
static char cvs_path[512]; // the file they were made from
static uint32_t cvs_key;   // the sleeve they were made from, see cvs_cover_key()
// The pictures shown before the ones in place, kept so that going back to
// them -- a book and the music beside it, a track without a sleeve between
// two with -- is a swap rather than another decode of the sleeve.
static cover_image_t cvs_spare_bg, cvs_spare_art;
static int cvs_spare_mode = -1;
static bool cvs_quick; // the picture in place is the player's sleeve, stretched, until the real one is made
static uint32_t cvs_spare_key;
static lv_timer_t *cvs_top_timer;
static lv_obj_t *cvs_pill;
static lv_obj_t *cvs_pill_play; // the play / pause glyph in it
static lv_obj_t *cvs_pill_shuffle, *cvs_pill_repeat; // the playback mode glyphs
static bool cvs_pill_up;
static lv_timer_t *cvs_pill_timer;
static void cvs_show(void);
static void cvs_place(void);
static void cvs_pill_hide(void);
static const void *cvs_glyph(const lv_image_dsc_t *icon);
static void cvs_pill_build(void);
static void cvs_words_set(bool on);

// The player brings its own parts forward now and then (a badge, the pause
// veil); while the cover is up it has to stay above all of them.
static void cvs_keep_on_top(lv_timer_t *t) {
	(void)t;
	if (!cvs_up || !cvs_root) {
		lv_timer_pause(cvs_top_timer);
		return;
	}
	lv_obj_t *parent = lv_obj_get_parent(cvs_root);
	if (lv_obj_get_index(cvs_root) != (int32_t)lv_obj_get_child_count(parent) - 1) {
		lv_obj_move_foreground(cvs_root);
	}
}

static player_cover_screen_t cvs_mode(void) {
	long v = config_get_int("player", "cover_screen", PLAYER_COVER_SCREEN_OFF);
	if (v < PLAYER_COVER_SCREEN_OFF || v > PLAYER_COVER_SCREEN_FILL) {
		v = PLAYER_COVER_SCREEN_OFF;
	}
	if (v == PLAYER_COVER_SCREEN_WHOLE) {
		v = PLAYER_COVER_SCREEN_FILL;
	}
	return (player_cover_screen_t)v;
}

player_cover_screen_t player_cover_screen_get(void) { return cvs_mode(); }

typedef struct {
	unsigned generation;
	int mode;
	int w, h;
	char path[512];
	uint32_t key;
	cover_image_t src; // the player's own cover, should the file give nothing
	cover_image_t art, bg;
} cvs_job_t;

static void cvs_unset_images(void) {
	if (cvs_bg) {
		lv_image_set_src(cvs_bg, NULL);
	}
	if (cvs_art) {
		lv_image_set_src(cvs_art, NULL);
	}
}

static void cvs_free_pics(void) {
	cvs_unset_images();
	cover_free(&cvs_bg_pic);
	cover_free(&cvs_art_pic);
	cover_free(&cvs_spare_bg);
	cover_free(&cvs_spare_art);
	cvs_spare_mode = -1;
	cvs_quick = false;
	cvs_have = false;
}

// The pictures in place become the spare, and the spare before them goes.
static void cvs_stash_pics(void) {
	cvs_unset_images();
	if (cvs_quick) {
		// A stand-in is not worth keeping.
		cover_free(&cvs_bg_pic);
		cover_free(&cvs_art_pic);
		cvs_quick = false;
		cvs_have = false;
		return;
	}
	if (!cvs_bg_pic.pixels && !cvs_art_pic.pixels) {
		return; // nothing worth keeping: the spare stays
	}
	cover_free(&cvs_spare_bg);
	cover_free(&cvs_spare_art);
	cvs_spare_bg = cvs_bg_pic;
	cvs_spare_art = cvs_art_pic;
	cvs_spare_mode = cvs_built_mode;
	cvs_spare_key = cvs_key;
	memset(&cvs_bg_pic, 0, sizeof(cvs_bg_pic));
	memset(&cvs_art_pic, 0, sizeof(cvs_art_pic));
	cvs_have = false;
}

// Which sleeve the player has decoded, by its pixels: the tracks of one album
// share it, so moving between them is not a new picture, whatever the file.
static uint32_t cvs_cover_key(void) {
	const uint8_t *px = current_cover.pixels;
	uint32_t size = current_cover.dsc.data_size;
	uint32_t h = 2166136261u ^ size ^ ((uint32_t)current_cover.dsc.header.w << 16) ^ current_cover.dsc.header.h;
	for (uint32_t i = 0; px && i < size; i++) {
		h = (h ^ px[i]) * 16777619u;
	}
	return h;
}

static void cvs_put_in_place(void) {
	cvs_bg_pic.dsc.data = cvs_bg_pic.pixels; // struct moved, buffer didn't
	cvs_art_pic.dsc.data = cvs_art_pic.pixels;
	// A stand-in is the small sleeve, blown up to fill the screen; a made
	// picture is the screen's own size.
	if (cvs_bg_pic.pixels) {
		lv_image_set_src(cvs_bg, &cvs_bg_pic.dsc);
	}
	// COVER works out a zoom and leaves it behind: going back to CENTER has
	// to put the zoom back by hand.
	lv_image_set_inner_align(cvs_bg, cvs_quick ? LV_IMAGE_ALIGN_COVER : LV_IMAGE_ALIGN_CENTER);
	if (!cvs_quick) {
		lv_image_set_scale(cvs_bg, LV_SCALE_NONE);
	}
	if (cvs_art_pic.pixels) {
		lv_image_set_src(cvs_art, &cvs_art_pic.dsc);
	}
	cvs_have = true;
	cvs_place();
	// Now Playing already open and the cover not pushed away yet (it opened
	// before the picture was ready): it comes up now.
	if (sheet_open && !cvs_dismissed && !cvs_up) {
		cvs_show();
	}
}

static void cvs_hide_now(void) {
	if (!cvs_root) {
		return;
	}
	lv_anim_delete(cvs_root, NULL);
	lv_obj_set_style_translate_y(cvs_root, 0, 0);
	lv_obj_set_hidden(cvs_root, true);
	cvs_up = false;
	cvs_words_set(false);
	cvs_pill_hide();
	if (cvs_top_timer) {
		lv_timer_pause(cvs_top_timer);
	}
}

static void cvs_place(void) {
	int w = (int)lv_obj_get_width(player_screen), h = (int)lv_obj_get_height(player_screen);
	bool whole = cvs_built_mode == PLAYER_COVER_SCREEN_WHOLE && cvs_art_pic.pixels;
	lv_obj_set_hidden(cvs_art, !whole);
	if (whole) {
		// The sleeve in the upper part, its middle a little above the
		// screen's, so the title has the room under it.
		int size = w;
		lv_obj_set_size(cvs_art, size, size);
		lv_obj_set_pos(cvs_art, 0, LV_MAX(0, (h - CVS_SHADE_H + 60 - size) / 2));
	}
}

static void cvs_arrived(void *user) {
	cvs_job_t *job = user;
	if (job->generation != cvs_generation || !cvs_root || (!job->bg.pixels && !job->art.pixels)) {
		cover_free(&job->art);
		cover_free(&job->bg);
		free(job);
		return;
	}
	cvs_stash_pics();
	cvs_bg_pic = job->bg;
	cvs_art_pic = job->art;
	cvs_quick = false;
	cvs_built_mode = job->mode;
	cvs_key = job->key;
	snprintf(cvs_path, sizeof(cvs_path), "%s", job->path);
	free(job);
	cvs_put_in_place();
}

static void *cvs_worker(void *arg) {
	cvs_job_t *job = arg;
	thread_be_low_priority("cover screen");
	bool ok = false;
	if (job->mode == PLAYER_COVER_SCREEN_FILL) {
		ok = job->path[0] && cover_load_for_file(job->path, job->w, job->h, COVER_FIT_COVER, &job->bg);
		if (!ok) {
			job->mode = PLAYER_COVER_SCREEN_WHOLE; // nothing to crop: the player's own sleeve, whole
		}
	}
	if (job->mode == PLAYER_COVER_SCREEN_WHOLE) {
		ok = job->path[0] && cover_load_for_file(job->path, job->w, job->w, COVER_FIT_CONTAIN, &job->art);
		if (!ok && job->src.pixels) {
			job->art = job->src;
			memset(&job->src, 0, sizeof(job->src));
			ok = true;
		}
		if (ok) {
			job->art.dsc.data = job->art.pixels;
			cover_blur_fill(&job->art, job->w, job->h, &job->bg);
		}
	}
	cover_free(&job->src);
	if (!gui_post(cvs_arrived, job)) {
		cover_free(&job->art);
		cover_free(&job->bg);
		free(job);
	}
	return NULL;
}

// The player's sleeve has landed for `path` (NULL: the track has none).
static void cvs_cover_landed(const char *path) {
	player_cover_screen_t mode = cvs_mode();
	if (mode == PLAYER_COVER_SCREEN_OFF || !cvs_root) {
		return;
	}
	if (!path || !path[0] || !current_cover.pixels) {
		cvs_generation++;
		cvs_stash_pics();
		cvs_path[0] = '\0';
		if (cvs_up) {
			cvs_hide_now(); // nothing to show: the player itself
		}
		return;
	}
	uint32_t key = cvs_cover_key();
	if (cvs_have && (cvs_bg_pic.pixels || cvs_art_pic.pixels) && (int)mode == cvs_built_mode && key == cvs_key) {
		snprintf(cvs_path, sizeof(cvs_path), "%s", path);
		return;
	}
	if ((int)mode == cvs_spare_mode && key == cvs_spare_key && (cvs_spare_bg.pixels || cvs_spare_art.pixels)) {
		// Back to the pictures shown before these: swapped in at once, and
		// whatever is still being made for another track is dropped.
		cvs_generation++;
		cover_image_t bg = cvs_spare_bg, art = cvs_spare_art;
		memset(&cvs_spare_bg, 0, sizeof(cvs_spare_bg));
		memset(&cvs_spare_art, 0, sizeof(cvs_spare_art));
		cvs_spare_mode = -1;
		cvs_stash_pics();
		cvs_bg_pic = bg;
		cvs_art_pic = art;
		cvs_built_mode = (int)mode;
		cvs_key = key;
		snprintf(cvs_path, sizeof(cvs_path), "%s", path);
		printf("cover screen: earlier pictures back for %s\n", path);
		cvs_put_in_place();
		return;
	}
	cvs_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	// Until the picture is made, the player's sleeve stretched over the
	// screen: the cover layout straight away, never the player under it or the
	// last track's picture.
	if (!cvs_quick || key != cvs_key) {
		cover_image_t quick = current_cover;
		quick.pixels = malloc(current_cover.dsc.data_size);
		if (quick.pixels) {
			memcpy(quick.pixels, current_cover.pixels, current_cover.dsc.data_size);
			cvs_stash_pics();
			cvs_bg_pic = quick;
			cvs_quick = true;
			cvs_built_mode = (int)mode;
			cvs_key = key;
			cvs_put_in_place();
		}
	}
	job->generation = ++cvs_generation;
	job->key = key;
	job->mode = (int)mode;
	job->w = (int)lv_obj_get_width(player_screen);
	job->h = (int)lv_obj_get_height(player_screen);
	snprintf(job->path, sizeof(job->path), "%s", path);
	size_t size = current_cover.dsc.data_size;
	job->src = current_cover;
	job->src.pixels = malloc(size);
	if (job->src.pixels) {
		memcpy(job->src.pixels, current_cover.pixels, size);
		job->src.dsc.data = job->src.pixels;
	} else {
		memset(&job->src, 0, sizeof(job->src));
	}
	pthread_t thread;
	if (pthread_create(&thread, NULL, cvs_worker, job) == 0) {
		pthread_detach(thread);
	} else {
		cover_free(&job->src);
		free(job);
	}
}

// One line, cut with dots: a name that holds a line break (several artists,
// tags written that way) or is longer than the screen would otherwise wrap,
// and the second line lands on the first. Control characters become spaces,
// as on the player's own scrolling labels.
static void cvs_set_line(lv_obj_t *label, const char *text) {
	char buf[512];
	size_t n = 0;
	for (; text && text[n] && n < sizeof(buf) - 1; n++) {
		buf[n] = (unsigned char)text[n] < 0x20 ? ' ' : text[n];
	}
	buf[n] = '\0';
	lv_obj_set_height(label, lv_font_get_line_height(lv_obj_get_style_text_font(label, 0)));
	scrolltext_set(label, buf);
}

// The artist, the title and the chapter line stacked up from the bottom edge.
// Each is placed against the screen, not against the line under it: a line
// placed next to another takes that line's position as it is right then,
// lift for the pill included, and stays there when the lift goes.
static void cvs_lyr_draw(int line);
static int cvs_lyr_line_now(void);

static void cvs_place_texts(void) {
	if (!cvs_artist || !cvs_title) {
		return;
	}
	const int32_t pad = 22;
	int32_t artist_h = lv_font_get_line_height(lv_obj_get_style_text_font(cvs_artist, 0));
	int32_t title_h = lv_font_get_line_height(lv_obj_get_style_text_font(cvs_title, 0));
	int32_t y = CVS_TEXT_BOTTOM;
	lv_obj_align(cvs_artist, LV_ALIGN_BOTTOM_LEFT, pad, -y);
	y += artist_h + 2;
	lv_obj_align(cvs_title, LV_ALIGN_BOTTOM_LEFT, pad, -y);
	y += title_h + 2;
	if (cvs_chapters) {
		lv_obj_align(cvs_chapters, LV_ALIGN_BOTTOM_LEFT, pad - 6, -y);
		if (audiobook_mode && audiobook_has_chapters) {
			lv_obj_update_layout(cvs_chapters);
			y += lv_obj_get_height(cvs_chapters) + 2;
		}
	}
	// The words end above these lines where the pill has lifted them, so
	// neither the lines nor the pill ever sit over the words.
	if (cvs_lyr) {
		int32_t room = lv_obj_get_height(player_screen) - y - (CVS_PILL_H + 14) - 10;
		if (room != lv_obj_get_height(cvs_lyr)) {
			lv_obj_set_height(cvs_lyr, room);
			if (cvs_words) {
				cvs_lyr_draw(cvs_lyr_line_now());
			}
		}
	}
}

// The same sleeve stays on screen, but the words under it may have changed.
static void cvs_sync_texts(void) {
	if (!cvs_root || !song_title_label || !song_artist_label) {
		return;
	}
	cvs_set_line(cvs_title, lv_label_get_text(song_title_label));
	cvs_set_line(cvs_artist, lv_label_get_text(song_artist_label));
	// The heights follow the skin's font; the title sits on the artist line.
	cvs_place_texts();
}

static void cvs_status(audio_status_t status) {
	if (cvs_state) {
		lv_obj_set_hidden(cvs_state, status == AUDIO_STATUS_PLAYING || cvs_pill_up);
	}
	if (cvs_pill_play) {
		lv_image_set_src(cvs_pill_play, cvs_glyph(status == AUDIO_STATUS_PLAYING ? &icon_pause : &icon_play));
	}
}

// The title, the artist and the pause mark move up to make room for the pill.
static void cvs_texts_lift(int32_t by) {
	lv_obj_set_style_translate_y(cvs_title, -by, 0);
	if (cvs_chapters) {
		lv_obj_set_style_translate_y(cvs_chapters, -by, 0);
	}
	lv_obj_set_style_translate_y(cvs_artist, -by, 0);
	lv_obj_set_style_translate_y(cvs_state, -by, 0);
}

// In from below the edge and back down out of it, fading as it goes.
static void cvs_pill_fade_cb(void *obj, int32_t v) {
	lv_obj_set_style_opa(obj, (lv_opa_t)v, 0);
	lv_obj_set_style_translate_y(obj, (255 - v) * (CVS_PILL_H + CVS_PILL_BOTTOM) / 255, 0);
	cvs_texts_lift((CVS_PILL_H + 14) * v / 255);
}

static void cvs_pill_faded_cb(lv_anim_t *a) {
	(void)a;
	if (!cvs_pill_up) {
		lv_obj_set_hidden(cvs_pill, true);
	}
}

static void cvs_pill_fade(bool in) {
	lv_anim_delete(cvs_pill, cvs_pill_fade_cb);
	if (!motion_enabled()) {
		cvs_pill_fade_cb(cvs_pill, in ? 255 : 0);
		lv_obj_set_hidden(cvs_pill, !in);
		return;
	}
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, cvs_pill);
	lv_anim_set_exec_cb(&a, cvs_pill_fade_cb);
	lv_anim_set_values(&a, lv_obj_get_style_opa(cvs_pill, 0), in ? 255 : 0);
	lv_anim_set_duration(&a, in ? 220 : 420);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, cvs_pill_faded_cb);
	lv_anim_start(&a);
}

static void cvs_pill_hide(void) {
	if (!cvs_pill || !cvs_pill_up) {
		return;
	}
	cvs_pill_up = false;
	if (cvs_pill_timer) {
		lv_timer_pause(cvs_pill_timer);
		lv_timer_set_period(cvs_pill_timer, CVS_PILL_IDLE_MS);
	}
	if (cvs_up) {
		cvs_pill_fade(false);
	} else {
		lv_anim_delete(cvs_pill, cvs_pill_fade_cb);
		cvs_pill_fade_cb(cvs_pill, 0);
		lv_obj_set_hidden(cvs_pill, true);
	}
	cvs_status(audio_get_status());
}

static void cvs_pill_show(void) {
	if (!cvs_pill || cvs_pill_up) {
		return;
	}
	cvs_pill_build(); // the skin may have changed since
	cvs_mode_paint();
	// Books and podcasts play in order; their pill has no mode buttons.
	bool music = player_kind() == PLAYER_KIND_MUSIC;
	lv_obj_set_hidden(lv_obj_get_parent(cvs_pill_shuffle), !music);
	lv_obj_set_hidden(lv_obj_get_parent(cvs_pill_repeat), !music);
	cvs_pill_up = true;
	lv_obj_set_hidden(cvs_pill, false);
	cvs_pill_fade(true);
	cvs_status(audio_get_status());
	lv_timer_reset(cvs_pill_timer);
	lv_timer_resume(cvs_pill_timer);
}

static void cvs_pill_idle_cb(lv_timer_t *t) {
	(void)t;
	cvs_pill_hide();
}

static void cvs_words_toggle(void);

enum { CVS_PILL_SHUFFLE = 3, CVS_PILL_REPEAT = 4 }; // the mode buttons' ids
enum { CVS_PILL_PLAIN, CVS_PILL_DOTS, CVS_PILL_METRO, CVS_PILL_GLASS }; // the pill's looks, see cvs_pill_look

static int cvs_pill_built = -1; // the look the pill was made in

static const void *cvs_glyph(const lv_image_dsc_t *icon) {
	return cvs_pill_built == CVS_PILL_DOTS ? dotglyph_get(icon) : (const void *)icon;
}

// Shows the playback mode on the shuffle and repeat buttons: the glyph full
// when the mode is on (in the accent on a plain card), faded when it is off.
static void cvs_mode_paint(void) {
	if (!cvs_pill_shuffle || !cvs_pill_repeat) {
		return;
	}
	playback_mode_t m = playlist_get_mode();
	bool shuf = m == PLAYBACK_MODE_SHUFFLE || m == PLAYBACK_MODE_SHUFFLE_REPEAT;
	bool rep = m == PLAYBACK_MODE_REPEAT_ALL || m == PLAYBACK_MODE_REPEAT_ONE || m == PLAYBACK_MODE_SHUFFLE_REPEAT;
	lv_image_set_src(cvs_pill_shuffle, cvs_glyph(&icon_shuffle));
	lv_image_set_src(cvs_pill_repeat, cvs_glyph(m == PLAYBACK_MODE_REPEAT_ONE ? &icon_repeat_one
												: rep						  ? &icon_repeat_all
																			  : &icon_repeat_off));
	lv_obj_t *glyphs[2] = {cvs_pill_shuffle, cvs_pill_repeat};
	bool on[2] = {shuf, rep};
	for (int i = 0; i < 2; i++) {
		lv_obj_set_style_image_opa(glyphs[i], on[i] ? LV_OPA_COVER : LV_OPA_50, 0);
		if (cvs_pill_built == CVS_PILL_PLAIN) {
			lv_obj_remove_style(glyphs[i], &theme_style_icon, 0);
			lv_obj_remove_local_style_prop(glyphs[i], LV_STYLE_IMAGE_RECOLOR, 0);
			if (on[i]) {
				lv_obj_set_style_image_recolor(glyphs[i], chrome_accent(), 0);
				lv_obj_set_style_image_recolor_opa(glyphs[i], LV_OPA_COVER, 0);
			} else {
				lv_obj_add_style(glyphs[i], &theme_style_icon, 0);
			}
		}
	}
}

// The same steps as the mode buttons of the other players: shuffle turns
// shuffling on or off and keeps a whole-queue repeat; repeat goes whole
// queue, this track, off (this track plays in order).
static void cvs_mode_step(bool shuffle) {
	if (player_kind() != PLAYER_KIND_MUSIC) {
		return;
	}
	playback_mode_t m = playlist_get_mode();
	playback_mode_t next;
	if (shuffle) {
		switch (m) {
		case PLAYBACK_MODE_SHUFFLE:
			next = PLAYBACK_MODE_NORMAL;
			break;
		case PLAYBACK_MODE_SHUFFLE_REPEAT:
			next = PLAYBACK_MODE_REPEAT_ALL;
			break;
		case PLAYBACK_MODE_REPEAT_ALL:
		case PLAYBACK_MODE_REPEAT_ONE:
			next = PLAYBACK_MODE_SHUFFLE_REPEAT;
			break;
		default:
			next = PLAYBACK_MODE_SHUFFLE;
			break;
		}
	} else {
		switch (m) {
		case PLAYBACK_MODE_REPEAT_ALL:
		case PLAYBACK_MODE_SHUFFLE_REPEAT:
			next = PLAYBACK_MODE_REPEAT_ONE;
			break;
		case PLAYBACK_MODE_REPEAT_ONE:
			next = PLAYBACK_MODE_NORMAL;
			break;
		case PLAYBACK_MODE_SHUFFLE:
			next = PLAYBACK_MODE_SHUFFLE_REPEAT;
			break;
		default:
			next = PLAYBACK_MODE_REPEAT_ALL;
			break;
		}
	}
	playlist_set_mode(next);
	player_mode_changed();
	cvs_mode_paint();
}

static void cvs_pill_btn_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	int which = (int)(intptr_t)lv_event_get_user_data(e);
	if (which == CVS_PILL_SHUFFLE || which == CVS_PILL_REPEAT) {
		cvs_mode_step(which == CVS_PILL_SHUFFLE);
	} else if (which == 2) {
		cvs_words_toggle();
	} else if (which < 0) {
		// A book with chapters steps by chapter, as the side keys do; the
		// rest of the time, by track.
		audiobook_mode && audiobook_has_chapters ? player_key_prev_chapter() : player_screen_prev();
	} else if (which > 0) {
		audiobook_mode && audiobook_has_chapters ? player_key_next_chapter() : player_screen_next();
	} else {
		play_btn_event_cb(e);
	}
	cvs_status(audio_get_status());
	lv_timer_reset(cvs_pill_timer);
}

// The pill takes the design of the skin worn whole, not only its colours:
//   Not a Thing -- a black capsule with a thin white rim, the glyphs in dots,
//                  play / pause a white disc;
//   Mosaic      -- no capsule at all: the Metro media buttons, glyphs in thin
//                  outlined circles straight on the cover;
//   Glass       -- a frosted capsule, white rim and white glyphs;
//   any other   -- a card of the skin in use, play / pause on its accent.

static int cvs_pill_look(void) {
	if (theme_nothing_dressed()) {
		return CVS_PILL_DOTS;
	}
	if (theme_glass_dressed()) {
		return CVS_PILL_GLASS;
	}
	if (theme_flat_tiles()) {
		return CVS_PILL_METRO;
	}
	return CVS_PILL_PLAIN;
}

static lv_obj_t *cvs_pill_button(const lv_image_dsc_t *icon, int which, int look) {
	bool play = which == 0;
	// Six buttons share the pill: the ones round play are narrower than it.
	int side = look == CVS_PILL_METRO ? 44 : 48;
	lv_obj_t *btn = lv_obj_create(cvs_pill);
	lv_obj_remove_style_all(btn);
	lv_obj_set_scrollable(btn, false);
	lv_obj_add_event_cb(btn, cvs_pill_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)which);
	lv_color_t glyph = lv_color_white();
	switch (look) {
	case CVS_PILL_DOTS:
		lv_obj_set_size(btn, play ? 56 : side, 56);
		lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(btn, play ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
		lv_obj_set_style_bg_opa(btn, play ? LV_OPA_70 : LV_OPA_20, LV_STATE_PRESSED);
		glyph = play ? lv_color_black() : lv_color_white();
		break;
	case CVS_PILL_METRO:
		lv_obj_set_size(btn, play ? 56 : side, play ? 56 : side);
		lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_border_color(btn, lv_color_white(), 0);
		lv_obj_set_style_border_width(btn, 2, 0);
		lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
		lv_obj_set_style_bg_opa(btn, LV_OPA_40, LV_STATE_PRESSED);
		break;
	case CVS_PILL_GLASS:
		lv_obj_set_size(btn, play ? 56 : side, 56);
		lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(btn, play ? LV_OPA_30 : LV_OPA_TRANSP, 0);
		lv_obj_set_style_bg_opa(btn, LV_OPA_40, LV_STATE_PRESSED);
		if (play) {
			lv_obj_set_style_border_color(btn, lv_color_white(), 0);
			lv_obj_set_style_border_opa(btn, LV_OPA_50, 0);
			lv_obj_set_style_border_width(btn, 1, 0);
		}
		break;
	default:
		lv_obj_set_size(btn, play ? 56 : side, 56);
		lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
		lv_obj_add_style(btn, &theme_style_card_pressed, LV_STATE_PRESSED);
		if (play) {
			lv_obj_add_style(btn, &theme_style_accent_bg, 0);
			lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
		}
		break;
	}
	lv_obj_t *img = lv_image_create(btn);
	lv_image_set_src(img, cvs_glyph(icon));
	if (look == CVS_PILL_PLAIN && !play) {
		lv_obj_add_style(img, &theme_style_icon, 0);
	} else {
		lv_obj_set_style_image_recolor(img, glyph, 0);
	}
	lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
	lv_obj_set_clickable(img, false);
	lv_obj_center(img);
	return img;
}

// Makes the pill again in the look of the skin now worn; nothing when it is
// already in that look.
static void cvs_pill_build(void) {
	int look = cvs_pill_look();
	if (cvs_pill && look == cvs_pill_built) {
		return;
	}
	if (cvs_pill) {
		lv_anim_delete(cvs_pill, NULL);
		lv_obj_delete(cvs_pill);
	}
	cvs_pill_built = look;
	int w = (int)lv_obj_get_width(player_screen);
	cvs_pill = lv_obj_create(cvs_root);
	lv_obj_remove_style_all(cvs_pill);
	lv_obj_set_size(cvs_pill, LV_MIN(w - 24, 340), CVS_PILL_H);
	lv_obj_align(cvs_pill, LV_ALIGN_BOTTOM_MID, 0, -CVS_PILL_BOTTOM);
	lv_obj_set_style_pad_hor(cvs_pill, 12, 0);
	switch (look) {
	case CVS_PILL_DOTS:
		lv_obj_set_style_radius(cvs_pill, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_bg_color(cvs_pill, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(cvs_pill, LV_OPA_COVER, 0);
		lv_obj_set_style_border_color(cvs_pill, lv_color_white(), 0);
		lv_obj_set_style_border_opa(cvs_pill, LV_OPA_70, 0);
		lv_obj_set_style_border_width(cvs_pill, 1, 0);
		break;
	case CVS_PILL_METRO:
		break; // the buttons alone, on the cover
	case CVS_PILL_GLASS:
		lv_obj_set_style_radius(cvs_pill, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_bg_color(cvs_pill, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(cvs_pill, LV_OPA_20, 0);
		lv_obj_set_style_border_color(cvs_pill, lv_color_white(), 0);
		lv_obj_set_style_border_opa(cvs_pill, LV_OPA_40, 0);
		lv_obj_set_style_border_width(cvs_pill, 1, 0);
		lv_obj_set_style_shadow_color(cvs_pill, lv_color_black(), 0);
		lv_obj_set_style_shadow_opa(cvs_pill, LV_OPA_30, 0);
		lv_obj_set_style_shadow_width(cvs_pill, 24, 0);
		break;
	default:
		// A card of the skin in use (its colours, border and corners).
		lv_obj_add_style(cvs_pill, &theme_style_card, 0);
		lv_obj_set_style_pad_ver(cvs_pill, 0, 0);
		break;
	}
	lv_obj_set_flex_flow(cvs_pill, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(cvs_pill, look == CVS_PILL_METRO ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_SPACE_EVENLY,
						  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	if (look == CVS_PILL_METRO) {
		lv_obj_set_style_pad_column(cvs_pill, 6, 0);
	}
	lv_obj_set_scrollable(cvs_pill, false);
	cvs_pill_shuffle = cvs_pill_button(&icon_shuffle, CVS_PILL_SHUFFLE, look);
	cvs_pill_button(&icon_skip_back, -1, look);
	cvs_pill_play = cvs_pill_button(&icon_play, 0, look);
	cvs_pill_button(&icon_skip_forward, 1, look);
	cvs_pill_repeat = cvs_pill_button(&icon_repeat_off, CVS_PILL_REPEAT, look);
	cvs_mode_paint();
	// The words, over the cover itself: in and out.
	cvs_pill_words = cvs_pill_button(&icon_files_text, 2, look);
	lv_obj_set_style_image_opa(cvs_pill_words, cvs_words ? LV_OPA_COVER : LV_OPA_70, 0);
	lv_obj_set_style_opa(cvs_pill, cvs_pill_up ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
	lv_obj_set_hidden(cvs_pill, !cvs_pill_up);
}

// Each time the cover opens the pill comes up by itself for a moment and
// then slides down out of sight, so it is clear where to swipe it back from.
static void cvs_hint(void) {
	if (!cvs_pill || !cvs_pill_timer) {
		return;
	}
	cvs_pill_show();
	lv_timer_set_period(cvs_pill_timer, CVS_PILL_HINT_MS);
	lv_timer_reset(cvs_pill_timer);
	lv_timer_resume(cvs_pill_timer);
}

// Puts the cover over the player, as Now Playing opens.
static void cvs_show(void) {
	if (!cvs_root || cvs_mode() == PLAYER_COVER_SCREEN_OFF || !cvs_have) {
		return;
	}
	cvs_sync_texts();
	cvs_status(audio_get_status());
	lv_anim_delete(cvs_root, NULL);
	lv_obj_set_style_translate_y(cvs_root, 0, 0);
	lv_obj_set_hidden(cvs_root, false);
	lv_obj_move_foreground(cvs_root);
	cvs_up = true;
	lv_timer_resume(cvs_top_timer);
	cvs_hint();
}

#define CVS_DOUBLE_TAP_MS 400 // the second tap of a double tap comes within this
static uint32_t cvs_tap_at; // when the last lone tap was, 0 for none

static void cvs_press_cb(lv_event_t *e) {
	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_point_t at;
	lv_indev_get_point(indev, &at);
	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) {
		cvs_from = at;
		cvs_dragged = false;
		return;
	}
	if (code == LV_EVENT_CLICKED) {
		// Two quick taps are play / pause; one tap alone does nothing, so a
		// touch while holding the player never stops the music. The pill
		// comes up with a swipe. A drag of any kind is not a tap.
		if (!cvs_dragged && !player_sheet_drag_active() && !switcher_back_drag_active()) {
			uint32_t now = lv_tick_get();
			if (cvs_tap_at && lv_tick_diff(now, cvs_tap_at) <= CVS_DOUBLE_TAP_MS) {
				cvs_tap_at = 0; // a third tap starts a new pair
				play_btn_event_cb(e);
				cvs_status(audio_get_status());
				if (cvs_pill_up) {
					lv_timer_reset(cvs_pill_timer);
				}
			} else {
				cvs_tap_at = now ? now : 1;
			}
		}
		return;
	}
	if (player_sheet_drag_active() || !cvs_up || lv_indev_get_scroll_obj(indev)) {
		return; // a drag that is moving the words is theirs
	}
	int dx = at.x - cvs_from.x, dy = cvs_from.y - at.y; // dy: upwards
	if (LV_ABS(dx) > 12 || LV_ABS(dy) > 12) {
		cvs_dragged = true; // moved: not a tap, whatever it turns into
	}
	// Down, with the pill out: the pill goes away.
	if (cvs_pill_up && -dy >= CVS_PULL_PX && -dy >= 2 * LV_ABS(dx)) {
		lv_indev_wait_release(indev);
		cvs_pill_hide();
		return;
	}
	if (dy <= 0 || dy < 2 * LV_ABS(dx)) {
		return;
	}
	if (dy < CVS_PULL_PX) {
		return;
	}
	lv_indev_wait_release(indev);
	if (cvs_pill_up) {
		lv_timer_reset(cvs_pill_timer);
	} else {
		cvs_pill_show();
	}
}

// The player sheet opened from closed.
static void cvs_on_open(void) {
	cvs_dismissed = false;
	cvs_words_set(false);
	if (cvs_mode() == PLAYER_COVER_SCREEN_OFF || !cvs_root) {
		cvs_hide_now();
		return;
	}
	bool pending = cover_request_outstanding || cover_id_state != COVER_ID_IDLE;
	if (pending && strcmp(cvs_path, cover_shown_path) != 0) {
		cvs_stash_pics(); // another track's picture: kept aside, not shown
	}
	bool pics = cvs_bg_pic.pixels || cvs_art_pic.pixels;
	if (!pics) {
		if (!pending) {
			cvs_hide_now(); // the track has no sleeve: the player itself
			return;
		}
		// The sleeve is still on its way: the cover layout opens dark with the
		// names rather than on the player under it, and the picture comes in
		// when it lands. A track that turns out to have none gives the player
		// back then.
		cvs_have = true;
	}
	cvs_show();
}

void player_cover_screen_set(player_cover_screen_t mode) {
	if (mode < PLAYER_COVER_SCREEN_OFF || mode > PLAYER_COVER_SCREEN_FILL) {
		mode = PLAYER_COVER_SCREEN_OFF;
	}
	config_set_int("player", "cover_screen", (int)mode);
	config_save();
	cvs_generation++;
	cvs_hide_now();
	cvs_free_pics();
	cvs_path[0] = '\0';
	if (mode != PLAYER_COVER_SCREEN_OFF && cover_shown_path[0] && current_cover.pixels) {
		cvs_cover_landed(cover_shown_path);
	}
}

// ---------------------------------------------------------------------------
// The words over the cover
//
// The same functions as every other words page (see lyrics in player.c):
// timed words follow the music, every line sized by the Aa setting, Aa and
// find at the top, the download offer for a track without words, a tap on a
// timed line plays from there; a tap on the line being sung, or the pill's
// button, puts them away. All of it on the cover: the layout is never left.
// ---------------------------------------------------------------------------

static lv_obj_t *cvs_lyrics_anchor(void) { return cvs_words ? cvs_lyr_aa : NULL; }
static bool cvs_words_showing(void) { return cvs_words; }

static lv_obj_t *cvs_lyr_row(const char *text, const lv_font_t *font, int y, int max_rows, lv_opa_t opa, int *h_out) {
	int w = lv_obj_get_width(cvs_lyr_col);
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
	int line = lv_font_get_line_height(font);
	int h = LV_CLAMP(line, size.y, line * max_rows);
	lv_obj_t *l = lv_label_create(cvs_lyr_col);
	lv_obj_set_pos(l, 0, y);
	lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
	lv_obj_set_size(l, w, h);
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, lv_color_white(), 0);
	lv_obj_set_style_text_opa(l, opa, 0);
	lv_obj_set_clickable(l, false);
	lv_label_set_text(l, text);
	*h_out = h;
	return l;
}

// The column for `line` being sung: the line before small, it large, the
// ones after small for as far as there is room. Untimed words: all of them,
// to be scrolled through.
static void cvs_lyr_draw(int line) {
	lv_obj_clean(cvs_lyr_col);
	lv_obj_scroll_to_y(cvs_lyr, 0, LV_ANIM_OFF);
	cvs_lyr_n = 0;
	cvs_lyr_line = line;
	cvs_lyr_gen = lyrics_generation;
	lyrics_font(); // reads the stored size
	int size = LV_CLAMP(0, lyrics_text_size, LYRICS_SIZES - 1);
	cvs_lyr_size = size;

	bool words = lyrics_loaded && lyrics_cur.count > 0;
	lv_obj_set_hidden(cvs_lyr_note, words);
	if (!words) {
		lv_label_set_text(cvs_lyr_note, lyrics_loaded ? tr("lyrics_none") : "");
		return;
	}
	static const lv_font_t *const SMALL[LYRICS_SIZES] = {&font_ui_16, &font_ui_18, &font_ui_22, &font_ui_26};
	static const lv_font_t *const WHOLE[LYRICS_SIZES] = {&font_ui_18, &font_ui_20, &font_ui_24, &font_ui_28};
	static const lv_font_t *const BIG[LYRICS_SIZES] = {&font_ui_24, &font_ui_28, &font_ui_32, &font_ui_32};
	int room = lv_obj_get_height(cvs_lyr);
	int h = 0, y = 0;

	if (!lyrics_cur.synced) {
		for (int i = 0; i < lyrics_cur.count; i++) {
			const char *t = lyrics_cur.lines[i].text;
			cvs_lyr_row(t[0] ? t : " ", WHOLE[size], y, 12, LV_OPA_90, &h);
			y += h + 2;
		}
		lv_obj_set_height(cvs_lyr_col, y + 40);
		lv_obj_set_scrollable(cvs_lyr, true);
		return;
	}
	lv_obj_set_scrollable(cvs_lyr, false);
	lv_obj_set_height(cvs_lyr_col, room);

	int before = line - 1;
	while (before >= 0 && !lyrics_cur.lines[before].text[0]) {
		before--;
	}
	const lv_font_t *small = SMALL[size];
	if (before >= 0) {
		cvs_lyr_row(lyrics_cur.lines[before].text, small, 0, 2, LV_OPA_50, &h);
		cvs_lyr_idx[cvs_lyr_n] = before;
		cvs_lyr_top[cvs_lyr_n++] = 0;
	}
	y = lv_font_get_line_height(small) * 2 + 8;
	const char *now = line >= 0 ? lyrics_cur.lines[line].text : "";
	cvs_lyr_row(now[0] ? now : "\xe2\x99\xaa", BIG[size], y, 3, LV_OPA_COVER, &h);
	if (line >= 0) {
		cvs_lyr_idx[cvs_lyr_n] = line;
		cvs_lyr_top[cvs_lyr_n++] = y;
	}
	y += h + 10;
	for (int i = line + 1; i < lyrics_cur.count && cvs_lyr_n < CVS_LYR_ROWS && y < room; i++) {
		if (!lyrics_cur.lines[i].text[0]) {
			continue;
		}
		cvs_lyr_row(lyrics_cur.lines[i].text, small, y, 2, LV_OPA_70, &h);
		cvs_lyr_idx[cvs_lyr_n] = i;
		cvs_lyr_top[cvs_lyr_n++] = y;
		y += h + 6;
	}
}

static int cvs_lyr_line_now(void) {
	if (!lyrics_loaded || !lyrics_cur.synced) {
		return -1;
	}
	device_state_t state;
	device_state_get(&state);
	int32_t ms = (int32_t)(state.progress_current_secs * 1000.0);
	return lyrics_line_at(&lyrics_cur, ms + lyrics_offset_ms);
}

// The words were read, changed size or were replaced.
static void cvs_lyrics_changed(void) {
	if (!cvs_lyr) {
		return;
	}
	if (cvs_words_pending && lyrics_loaded && lyrics_cur.count > 0 && cvs_up) {
		cvs_words_pending = false;
		cvs_words_set(true);
		return;
	}
	if (cvs_words) {
		cvs_lyr_draw(cvs_lyr_line_now());
	}
}

static void cvs_lyrics_follow(double seconds) {
	if (!cvs_words || !lyrics_loaded || !lyrics_cur.synced || lyrics_cur.count == 0) {
		return;
	}
	int32_t ms = (int32_t)(seconds * 1000.0);
	int line = lyrics_line_at(&lyrics_cur, ms + lyrics_offset_ms);
	if (line != cvs_lyr_line || cvs_lyr_gen != lyrics_generation) {
		cvs_lyr_draw(line);
	}
}

static void cvs_words_set(bool on) {
	if (!cvs_lyr || on == cvs_words) {
		return;
	}
	cvs_words = on;
	lv_obj_set_hidden(cvs_lyr, !on);
	if (cvs_pill_words) {
		lv_obj_set_style_image_opa(cvs_pill_words, on ? LV_OPA_COVER : LV_OPA_70, 0);
	}
	if (on) {
		cvs_lyr_draw(cvs_lyr_line_now());
	} else {
		lv_obj_clean(cvs_lyr_col);
		cvs_lyr_n = 0;
	}
	lyrics_screen_hold_update();
}

// Words for this track were downloaded or chosen: up when they arrive.
static void cvs_words_wanted(void) {
	cvs_words_pending = true;
	cvs_lyrics_changed();
}

static void cvs_words_toggle(void) {
	if (cvs_words) {
		cvs_words_set(false);
		return;
	}
	if (lyrics_loaded && lyrics_cur.count > 0) {
		cvs_words_set(true);
	} else if (!lyrics_loaded) {
		// Still being read: up, and filled in when they arrive.
		device_state_t state;
		device_state_get(&state);
		lyrics_request(&state);
		cvs_words_pending = true;
	} else if (lyrics_available()) {
		lyrics_offer_download();
	} else {
		toast_plain(tr("lyrics_none"));
	}
}

// A tap on a timed line other than the one being sung plays from there; any
// other tap puts the words away.
static void cvs_lyr_tap_cb(lv_event_t *e) {
	(void)e;
	lv_indev_t *indev = lv_indev_active();
	if (player_sheet_drag_active() || !indev || lv_indev_get_scroll_obj(indev) || cvs_dragged) {
		return;
	}
	if (lyrics_loaded && lyrics_cur.synced) {
		lv_point_t p;
		lv_indev_get_point(indev, &p);
		lv_area_t col;
		lv_obj_get_coords(cvs_lyr_col, &col);
		int y = p.y - col.y1;
		for (int i = cvs_lyr_n - 1; i >= 0; i--) {
			if (y >= cvs_lyr_top[i]) {
				if (cvs_lyr_idx[i] != cvs_lyr_line && lyrics_seek_to_line(cvs_lyr_idx[i])) {
					cvs_lyr_draw(cvs_lyr_idx[i]);
					return;
				}
				break;
			}
		}
	}
	if (!lyrics_cur.synced) {
		return; // untimed words: taps are for reading; the pill's button puts them away
	}
	cvs_words_set(false);
}

static void cvs_lyr_aa_cb(lv_event_t *e) {
	(void)e;
	if (!player_sheet_drag_active()) {
		lyrics_opts_menu();
	}
}

static void cvs_lyr_find_cb(lv_event_t *e) {
	(void)e;
	if (!player_sheet_drag_active()) {
		lyrics_search_start();
	}
}

static lv_obj_t *cvs_lyr_tool(const lv_image_dsc_t *icon, int x, lv_event_cb_t cb) {
	lv_obj_t *b = lv_obj_create(cvs_lyr);
	lv_obj_remove_style_all(b);
	lv_obj_set_floating(b, true); // stays put while untimed words scroll
	lv_obj_set_size(b, 44, 44);
	lv_obj_set_pos(b, x, 18);
	lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(b, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(b, LV_OPA_40, 0);
	lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
	lv_obj_set_style_border_color(b, lv_color_white(), 0);
	lv_obj_set_style_border_opa(b, LV_OPA_50, 0);
	lv_obj_set_style_border_width(b, 1, 0);
	lv_obj_set_ext_click_area(b, 6);
	lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *img = lv_image_create(b);
	lv_image_set_src(img, icon);
	lv_obj_set_style_image_recolor(img, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
	lv_obj_center(img);
	return b;
}

// The layer: a veil over the whole cover, so white words read on any
// picture, under the names and the pill.
static void cvs_lyr_build(int w, int h) {
	cvs_lyr = lv_obj_create(cvs_root);
	lv_obj_remove_style_all(cvs_lyr);
	lv_obj_set_pos(cvs_lyr, 0, 0);
	lv_obj_set_size(cvs_lyr, w, h - 150);
	lv_obj_set_style_pad_top(cvs_lyr, 84, 0);
	lv_obj_set_style_pad_hor(cvs_lyr, 22, 0);
	lv_obj_set_style_bg_color(cvs_lyr, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(cvs_lyr, LV_OPA_70, 0);
	lv_obj_set_scrollbar_mode(cvs_lyr, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_scroll_dir(cvs_lyr, LV_DIR_VER);
	lv_obj_set_scrollable(cvs_lyr, false);
	lv_obj_set_clickable(cvs_lyr, true);
	lv_obj_add_event_cb(cvs_lyr, cvs_press_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(cvs_lyr, cvs_press_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(cvs_lyr, cvs_lyr_tap_cb, LV_EVENT_CLICKED, NULL);
	player_sheet_attach_drag(cvs_lyr, false);
	cvs_lyr_col = lv_obj_create(cvs_lyr);
	lv_obj_remove_style_all(cvs_lyr_col);
	lv_obj_set_pos(cvs_lyr_col, 0, 0);
	lv_obj_set_size(cvs_lyr_col, w - 44, h - 150 - 84);
	lv_obj_set_scrollable(cvs_lyr_col, false);
	lv_obj_set_clickable(cvs_lyr_col, false);
	cvs_lyr_note = lv_label_create(cvs_lyr);
	lv_obj_set_style_text_font(cvs_lyr_note, &font_ui_24, 0);
	lv_obj_set_style_text_color(cvs_lyr_note, lv_color_white(), 0);
	lv_obj_set_style_text_opa(cvs_lyr_note, LV_OPA_70, 0);
	lv_obj_set_clickable(cvs_lyr_note, false);
	lv_obj_set_pos(cvs_lyr_note, 0, 24);
	lv_label_set_text(cvs_lyr_note, "");
	// Above the words, at the top right: their size and timing, other words.
	cvs_lyr_aa = cvs_lyr_tool(&icon_ebook_font, w - 22 - 44 - 44 - 12 - 22, cvs_lyr_aa_cb);
	cvs_lyr_find = cvs_lyr_tool(&icon_lyrics_search, w - 22 - 44 - 22, cvs_lyr_find_cb);
	lv_obj_set_y(cvs_lyr_aa, 18 - 84);
	lv_obj_set_y(cvs_lyr_find, 18 - 84);
	lv_obj_set_hidden(cvs_lyr, true);
}

static void cvs_init(void) {
	int w = (int)lv_obj_get_width(player_screen), h = (int)lv_obj_get_height(player_screen);
	cvs_root = lv_obj_create(player_screen);
	lv_obj_remove_style_all(cvs_root);
	lv_obj_set_size(cvs_root, w, h);
	lv_obj_set_pos(cvs_root, 0, 0);
	lv_obj_set_style_bg_color(cvs_root, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(cvs_root, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(cvs_root, false);
	lv_obj_set_clickable(cvs_root, true);
	lv_obj_add_event_cb(cvs_root, cvs_press_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(cvs_root, cvs_press_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(cvs_root, cvs_press_cb, LV_EVENT_CLICKED, NULL);
	// A drag to the right still pushes Now Playing away, as on the player.
	player_sheet_attach_drag(cvs_root, false);

	cvs_bg = lv_image_create(cvs_root);
	lv_obj_set_pos(cvs_bg, 0, 0);
	lv_obj_set_size(cvs_bg, w, h);
	lv_image_set_inner_align(cvs_bg, LV_IMAGE_ALIGN_CENTER);
	lv_obj_set_clickable(cvs_bg, false);

	cvs_art = lv_image_create(cvs_root);
	// A small sleeve (never blown up by the decode) is stretched to the width.
	lv_image_set_inner_align(cvs_art, LV_IMAGE_ALIGN_CONTAIN);
	lv_obj_set_clickable(cvs_art, false);
	lv_obj_set_hidden(cvs_art, true);

	cvs_shade = lv_obj_create(cvs_root);
	lv_obj_remove_style_all(cvs_shade);
	lv_obj_set_size(cvs_shade, w, CVS_SHADE_H);
	lv_obj_align(cvs_shade, LV_ALIGN_BOTTOM_LEFT, 0, 0);
	lv_obj_set_style_bg_opa(cvs_shade, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(cvs_shade, lv_color_black(), 0);
	lv_obj_set_style_bg_grad_color(cvs_shade, lv_color_black(), 0);
	lv_obj_set_style_bg_grad_dir(cvs_shade, LV_GRAD_DIR_VER, 0);
	// Dark enough under the words to read white on a white sleeve too: the
	// fade is done about half way down, above the title even when the pill
	// lifts it, and stays there to the edge.
	lv_obj_set_style_bg_main_opa(cvs_shade, LV_OPA_TRANSP, 0);
	lv_obj_set_style_bg_grad_opa(cvs_shade, LV_OPA_80, 0);
	lv_obj_set_style_bg_main_stop(cvs_shade, 0, 0);
	lv_obj_set_style_bg_grad_stop(cvs_shade, 130, 0);
	lv_obj_set_clickable(cvs_shade, false);

	cvs_lyr_build(w, h);

	int pad = 22;
	cvs_artist = lv_label_create(cvs_root);
	lv_obj_set_width(cvs_artist, w - 2 * pad);
	lv_obj_set_style_text_font(cvs_artist, &font_ui_20, 0);
	scrolltext_apply(cvs_artist); // one line; a long name runs past rather than being cut
	lv_obj_set_style_text_color(cvs_artist, lv_color_white(), 0);
	lv_obj_set_style_text_opa(cvs_artist, LV_OPA_80, 0);
	lv_obj_align(cvs_artist, LV_ALIGN_BOTTOM_LEFT, pad, -CVS_TEXT_BOTTOM);
	lv_label_set_text(cvs_artist, "");

	cvs_title = lv_label_create(cvs_root);
	lv_obj_set_width(cvs_title, w - 2 * pad - 34);
	lv_obj_set_style_text_font(cvs_title, &font_ui_28, 0);
	scrolltext_apply(cvs_title);
	lv_obj_set_style_text_color(cvs_title, lv_color_white(), 0);
	lv_label_set_text(cvs_title, "");

	// A book with chapters: which one, with a step either side (the pill's
	// arrows step by chapter too); a tap on it opens the list. Above the title.
	cvs_chapters = player_chapter_bar_add(cvs_root, &font_ui_18, w - 2 * pad);
	if (cvs_chapters) {
		player_chapter_bar_color(cvs_chapters, lv_color_white());
		lv_obj_set_align(cvs_chapters, LV_ALIGN_TOP_LEFT);
		lv_obj_set_flex_align(cvs_chapters, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		lv_obj_t *line = lv_obj_get_child(cvs_chapters, 1);
		lv_obj_set_flex_grow(line, 0);
		lv_obj_set_width(line, LV_SIZE_CONTENT);
		lv_obj_set_style_max_width(line, w - 2 * pad - 80, 0);
		lv_obj_set_style_pad_hor(line, 6, 0);
		lv_obj_set_style_text_opa(line, LV_OPA_90, 0);
	}
	cvs_place_texts();

	cvs_state = lv_image_create(cvs_root);
	lv_image_set_src(cvs_state, &icon_pause_status);
	lv_obj_set_style_image_recolor(cvs_state, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(cvs_state, LV_OPA_COVER, 0);
	lv_obj_align(cvs_state, LV_ALIGN_BOTTOM_RIGHT, -pad, -CVS_TEXT_BOTTOM - 6);
	lv_obj_set_clickable(cvs_state, false);
	lv_obj_set_hidden(cvs_state, true);

	// The handle: says a swipe up brings the controls.
	cvs_handle = lv_obj_create(cvs_root);
	lv_obj_remove_style_all(cvs_handle);
	lv_obj_set_size(cvs_handle, 44, 5);
	lv_obj_set_style_radius(cvs_handle, 3, 0);
	lv_obj_set_style_bg_color(cvs_handle, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(cvs_handle, LV_OPA_60, 0);
	lv_obj_align(cvs_handle, LV_ALIGN_BOTTOM_MID, 0, -18);
	lv_obj_set_clickable(cvs_handle, false);

	// The controls pill, brought up by a swipe up.
	cvs_pill_build();
	cvs_pill_timer = lv_timer_create(cvs_pill_idle_cb, CVS_PILL_IDLE_MS, NULL);
	lv_timer_pause(cvs_pill_timer);

	lv_obj_set_hidden(cvs_root, true);
	cvs_built_mode = PLAYER_COVER_SCREEN_OFF;
	cvs_top_timer = lv_timer_create(cvs_keep_on_top, 200, NULL);
	lv_timer_pause(cvs_top_timer);
}
