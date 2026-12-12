// The Nothing skin's turntable player. Part of player.c (included from it).
//
// With the Nothing skin worn whole and its "Turntable player" switch on
// ([ui] nothing_turntable, theme_turntable()), the player is a black page: the
// sleeve in a thin white frame, an outlined record that peeks out from under
// it and turns while the music plays, the title in dot letters and the artist
// in red under it, a red bar with its two clocks, and one row of buttons with
// play/pause as a grey pill in the middle.
//
// Like the text look's page (textplayer.inc) it is one more face of the same
// player: drawn over the usual one inside the sheet, told what to show from
// the places the usual one is told, pressing the usual one's buttons. Laid out
// and drawn here, with the skin's own icons and fonts; no picture of anyone
// else's.
//
// What it costs on the AP80: the record is a circle border and the hub
// another; only the groove mark turns, a line drawn in the record's draw
// event. Its angle comes from where the song is (33 1/3 turns a minute), so it
// moves on the player's own progress tick (60 ms) and stops with the music,
// and every step repaints only the box around the mark's old and new places.

#define NTP_RPM_DEG_PER_S 200.0 // 33 1/3 turns a minute

enum { NG_BACK, NG_MORE, NG_SHUFFLE, NG_PREV, NG_PLAY, NG_PAUSE, NG_NEXT, NG_REPEAT, NG_REPEAT1, NG_NOTE, NG_LYRICS, NG_AA, NG_FIND, NG_COUNT };

static const struct {
	const char *file, *instead;
	int px;
} NTP_GLYPHS[NG_COUNT] = {
	[NG_BACK] = {"arrow-left", "chevron-left", 26},
	[NG_MORE] = {"ellipsis-vertical", NULL, 26},
	[NG_SHUFFLE] = {"shuffle", NULL, 26},
	[NG_PREV] = {"skip-back", NULL, 26},
	[NG_PLAY] = {"play", NULL, 26},
	[NG_PAUSE] = {"pause", NULL, 26},
	[NG_NEXT] = {"skip-forward", NULL, 26},
	[NG_REPEAT] = {"repeat", NULL, 26},
	[NG_REPEAT1] = {"repeat-1", "repeat", 26},
	[NG_NOTE] = {"music-note", NULL, 64},
	[NG_LYRICS] = {"microphone", NULL, 26},
	[NG_AA] = {"text-size", NULL, 26},
	[NG_FIND] = {"search", NULL, 26},
};

static lv_obj_t *ntp_root;
static lv_obj_t *ntp_album, *ntp_title, *ntp_artist, *ntp_elapsed, *ntp_total;
static lv_obj_t *ntp_art_box, *ntp_art, *ntp_art_note;
static lv_obj_t *ntp_disc, *ntp_hub;
static lv_obj_t *ntp_mark_on; // what the turning mark is drawn on (the record)
static lv_obj_t *ntp_track, *ntp_fill, *ntp_knob, *ntp_seek;
static lv_obj_t *ntp_shuffle, *ntp_repeat, *ntp_pill, *ntp_dot[2];
static lv_image_dsc_t *ntp_glyphs[NG_COUNT];
static lv_font_t *ntp_f_title, *ntp_f_small, *ntp_f_top;
static cover_image_t ntp_art_pic;
static bool ntp_seeking;
static bool ntp_hid_chevron;
static int ntp_scale = 360;
static int ntp_bar_w;
static int ntp_knob_d;
// The cassette instead of the record ([ui] nothing_cassette): a tape shell
// with the sleeve as its label, two reels turning in its window and the tape
// moving from the left one to the right one as the song goes on.
static bool ntp_cassette;
static lv_obj_t *ntp_shell, *ntp_reel[2], *ntp_pack[2];
static int ntp_pack_r[2] = {-1, -1};
static int ntp_pack_min, ntp_pack_max;
static int ntp_angle = -1; // the groove mark's angle in degrees, as drawn
static int ntp_r_in, ntp_r_out;
// The words in place of the sleeve: a microphone in the top row swaps them in
// and out, Aa beside them opens the player's own lyrics menu (size, timing).
static bool ntp_words;
static lv_obj_t *ntp_lyr_btn, *ntp_lyr_dot, *ntp_lyr, *ntp_aa;
static int ntp_lyr_line = -3; // the line drawn; -3 = nothing drawn yet
static unsigned ntp_lyr_gen;
// The words' faces, opened at the size the lyrics menu sets: the line being
// sung in dot letters, the others and untimed text in the skin's regular face.
enum { NTP_LYR_BIG, NTP_LYR_SMALL, NTP_LYR_FLAT, NTP_LYR_KINDS };
static lv_font_t *ntp_f_lyr[NTP_LYR_KINDS][LYRICS_SIZES];
static bool ntp_words_pending; // the mic asked for words that are still on their way
static lv_obj_t *ntp_find;
static lv_obj_t *ntp_lyr_strip; // black under find and Aa, hiding the record there
static void ntp_lyrics_follow(double seconds);
static void ntp_words_cb(lv_event_t *e);
static void ntp_aa_cb(lv_event_t *e);
static void ntp_words_set(bool on);
static void ntp_words_tap_cb(lv_event_t *e);
static void ntp_lyr_draw(int line);
static bool ntp_tap_ok(void);
static lv_font_t *ntp_font(const char *face, bool bold, int px);

static bool ntp_czech(void) {
	const char *l = lang_current();
	return l && strncmp(l, "\xC4\x8C" "e", 3) == 0; // "Čeština"
}

static int N(int v) { return v * ntp_scale / 360; }

// The artist's red: the skin's accent lifted a little towards white, so that
// the small letters read on black.
static lv_color_t ntp_red_soft(void) {
	return theme()->dark ? lv_color_mix(lv_color_white(), theme()->accent, 60) : theme()->accent;
}

// The page's ink and paper: white on black in Not a Thing, black on off-white
// in Not a Thing Light. ntp_shade(p) is p percent of the way from paper to ink.
static lv_color_t ntp_ink(void) { return theme()->text_primary; }
static lv_color_t ntp_paper(void) { return theme()->screen_bg; }
static lv_color_t ntp_shade(int percent) { return lv_color_mix(ntp_ink(), ntp_paper(), (uint8_t)(percent * 255 / 100)); }

// --- The record ----------------------------------------------------------------

// The mark's two ends at `deg` (0 = straight down, turning clockwise), in the
// record's own coordinates.
static void ntp_mark_ends(int deg, int *x1, int *y1, int *x2, int *y2) {
	int c = lv_obj_get_width(ntp_mark_on) / 2;
	int32_t s = lv_trigo_sin((int16_t)(deg + 90)); // 0 deg points down
	int32_t k = lv_trigo_cos((int16_t)(deg + 90));
	*x1 = c + (int)((k * ntp_r_in) >> LV_TRIGO_SHIFT);
	*y1 = c + (int)((s * ntp_r_in) >> LV_TRIGO_SHIFT);
	*x2 = c + (int)((k * ntp_r_out) >> LV_TRIGO_SHIFT);
	*y2 = c + (int)((s * ntp_r_out) >> LV_TRIGO_SHIFT);
}

static void ntp_mark_box(int deg, lv_area_t *out) {
	int x1, y1, x2, y2;
	ntp_mark_ends(deg, &x1, &y1, &x2, &y2);
	lv_area_t d;
	lv_obj_get_coords(ntp_mark_on, &d);
	int pad = N(3);
	out->x1 = d.x1 + LV_MIN(x1, x2) - pad;
	out->x2 = d.x1 + LV_MAX(x1, x2) + pad;
	out->y1 = d.y1 + LV_MIN(y1, y2) - pad;
	out->y2 = d.y1 + LV_MAX(y1, y2) + pad;
}

static void ntp_disc_draw_cb(lv_event_t *e) {
	if (ntp_angle < 0) {
		return;
	}
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t d;
	lv_obj_get_coords(ntp_mark_on, &d);
	int x1, y1, x2, y2;
	ntp_mark_ends(ntp_angle, &x1, &y1, &x2, &y2);
	lv_draw_line_dsc_t dsc;
	lv_draw_line_dsc_init(&dsc);
	dsc.p1.x = d.x1 + x1;
	dsc.p1.y = d.y1 + y1;
	dsc.p2.x = d.x1 + x2;
	dsc.p2.y = d.y1 + y2;
	dsc.width = N(2);
	dsc.color = ntp_ink();
	dsc.opa = LV_OPA_COVER;
	lv_draw_line(layer, &dsc);
}

// Turns the record to where `seconds` into the song puts it. Repaints only the
// mark's old and new boxes, and nothing at all when it would land on the same
// degree.
static void ntp_spin_to(double seconds) {
	if (ntp_cassette) {
		if (!ntp_reel[0]) {
			return;
		}
		// Three spokes look the same every 120 degrees: a slower turn.
		double turned = seconds * 90.0;
		int deg = (int)(turned - 360.0 * (double)(long)(turned / 360.0));
		if (deg < 0) {
			deg += 360;
		}
		if (deg != ntp_angle) {
			ntp_angle = deg;
			lv_obj_invalidate(ntp_reel[0]);
			lv_obj_invalidate(ntp_reel[1]);
		}
		return;
	}
	if (!ntp_mark_on) {
		return;
	}
	double turned = seconds * NTP_RPM_DEG_PER_S;
	int deg = (int)(turned - 360.0 * (double)(long)(turned / 360.0));
	if (deg < 0) {
		deg += 360;
	}
	if (deg == ntp_angle) {
		return;
	}
	lv_area_t box;
	if (ntp_angle >= 0) {
		ntp_mark_box(ntp_angle, &box);
		lv_obj_invalidate_area(ntp_mark_on, &box);
	}
	ntp_angle = deg;
	ntp_mark_box(ntp_angle, &box);
	lv_obj_invalidate_area(ntp_mark_on, &box);
}

// A reel's hub: three spokes from near the middle to the ring, turned to
// the shared angle (counter-clockwise, as a tape plays).
static void ntp_reel_draw_cb(lv_event_t *e) {
	if (ntp_angle < 0) {
		return;
	}
	lv_obj_t *reel = lv_event_get_current_target(e);
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t a;
	lv_obj_get_coords(reel, &a);
	int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
	int r1 = N(3), r2 = lv_obj_get_width(reel) / 2 - N(2);
	for (int k = 0; k < 3; k++) {
		int16_t deg = (int16_t)(360 - ntp_angle + k * 120);
		int32_t sn = lv_trigo_sin(deg), cs = lv_trigo_cos(deg);
		lv_draw_line_dsc_t dsc;
		lv_draw_line_dsc_init(&dsc);
		dsc.p1.x = cx + ((cs * r1) >> LV_TRIGO_SHIFT);
		dsc.p1.y = cy + ((sn * r1) >> LV_TRIGO_SHIFT);
		dsc.p2.x = cx + ((cs * r2) >> LV_TRIGO_SHIFT);
		dsc.p2.y = cy + ((sn * r2) >> LV_TRIGO_SHIFT);
		dsc.width = N(2);
		dsc.color = lv_color_white();
		dsc.round_end = 1;
		lv_draw_line(layer, &dsc);
	}
}

// The tape wound on each reel, `p` (0..1000) of the way through the song: the
// left one empties into the right one, by area, as a real one does.
static void ntp_tape(int p) {
	if (!ntp_pack[0]) {
		return;
	}
	p = LV_CLAMP(0, p, 1000);
	int lo = ntp_pack_min * ntp_pack_min, hi = ntp_pack_max * ntp_pack_max;
	for (int i = 0; i < 2; i++) {
		int share = i == 0 ? 1000 - p : p;
		int r = (int)lv_sqrt32((uint32_t)(lo + (int64_t)(hi - lo) * share / 1000));
		if (r == ntp_pack_r[i]) {
			continue;
		}
		ntp_pack_r[i] = r;
		lv_obj_t *reel = ntp_reel[i];
		int cx = lv_obj_get_x(reel) + lv_obj_get_width(reel) / 2;
		int cy = lv_obj_get_y(reel) + lv_obj_get_height(reel) / 2;
		lv_obj_set_size(ntp_pack[i], 2 * r, 2 * r);
		lv_obj_set_pos(ntp_pack[i], cx - r, cy - r);
	}
}

// The shell's lower edge: the raised strip with the tape's opening.
static void ntp_shell_draw_cb(lv_event_t *e) {
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t a;
	lv_obj_get_coords(ntp_shell, &a);
	int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
	int x0 = a.x1, y0 = a.y1;
	int pts[4][2] = {{w * 22 / 100, h - 1}, {w * 27 / 100, h - N(34)}, {w * 73 / 100, h - N(34)}, {w * 78 / 100, h - 1}};
	for (int i = 0; i < 3; i++) {
		lv_draw_line_dsc_t dsc;
		lv_draw_line_dsc_init(&dsc);
		dsc.p1.x = x0 + pts[i][0];
		dsc.p1.y = y0 + pts[i][1];
		dsc.p2.x = x0 + pts[i + 1][0];
		dsc.p2.y = y0 + pts[i + 1][1];
		dsc.width = N(2);
		dsc.color = ntp_ink();
		dsc.round_start = dsc.round_end = 1;
		lv_draw_line(layer, &dsc);
	}
}

static lv_obj_t *ntp_ring(lv_obj_t *parent, int cx, int cy, int d, int stroke, lv_color_t fill, bool filled) {
	lv_obj_t *o = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_size(o, d, d);
	lv_obj_set_pos(o, cx - d / 2, cy - d / 2);
	lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
	if (stroke > 0) {
		lv_obj_set_style_border_width(o, stroke, 0);
		lv_obj_set_style_border_color(o, ntp_ink(), 0);
	}
	if (filled) {
		lv_obj_set_style_bg_color(o, fill, 0);
		lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
	}
	lv_obj_set_clickable(o, false);
	lv_obj_set_scrollable(o, false);
	return o;
}

static void ntp_play_cb(lv_event_t *e);

// Builds the cassette between `top` and `bottom`; gives back its lower edge.
static int ntp_build_cassette(int sw, int top, int bottom) {
	int w = sw - 2 * N(16), h = w * 63 / 100;
	int y = top + (bottom - top - h) / 2;
	ntp_shell = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_shell);
	lv_obj_set_pos(ntp_shell, N(16), y);
	lv_obj_set_size(ntp_shell, w, h);
	lv_obj_set_style_radius(ntp_shell, N(12), 0);
	lv_obj_set_style_border_width(ntp_shell, N(2), 0);
	lv_obj_set_style_border_color(ntp_shell, ntp_ink(), 0);
	lv_obj_set_scrollable(ntp_shell, false);
	lv_obj_set_clickable(ntp_shell, false);
	lv_obj_add_event_cb(ntp_shell, ntp_shell_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
	// Four screws, two holes in the strip.
	int sc = N(12);
	ntp_ring(ntp_shell, sc, sc, N(7), N(2), ntp_paper(), false);
	ntp_ring(ntp_shell, w - sc, sc, N(7), N(2), ntp_paper(), false);
	ntp_ring(ntp_shell, sc, h - sc, N(7), N(2), ntp_paper(), false);
	ntp_ring(ntp_shell, w - sc, h - sc, N(7), N(2), ntp_paper(), false);
	ntp_ring(ntp_shell, w * 36 / 100, h - N(17), N(10), N(2), ntp_paper(), false);
	ntp_ring(ntp_shell, w * 64 / 100, h - N(17), N(10), N(2), ntp_paper(), false);

	// The label: the sleeve, cut to the label's shape. A tap plays or pauses.
	int lx = N(24), ly = N(14), lw = w - 2 * lx, lh = h - ly - N(46);
	ntp_art_box = lv_obj_create(ntp_shell);
	lv_obj_remove_style_all(ntp_art_box);
	lv_obj_set_pos(ntp_art_box, lx, ly);
	lv_obj_set_size(ntp_art_box, lw, lh);
	lv_obj_set_style_radius(ntp_art_box, N(6), 0);
	lv_obj_set_style_clip_corner(ntp_art_box, true, 0);
	lv_obj_set_style_bg_color(ntp_art_box, ntp_shade(10), 0);
	lv_obj_set_style_bg_opa(ntp_art_box, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(ntp_art_box, false);
	lv_obj_set_clickable(ntp_art_box, true);
	lv_obj_add_event_cb(ntp_art_box, ntp_play_cb, LV_EVENT_CLICKED, NULL);
	player_sheet_attach_drag(ntp_art_box, false);

	// The window over the label, with the two reels and the tape on them.
	int ww = lw * 62 / 100, wh = lh * 46 / 100;
	lv_obj_t *win = lv_obj_create(ntp_shell);
	lv_obj_remove_style_all(win);
	lv_obj_set_size(win, ww, wh);
	lv_obj_set_pos(win, (w - ww) / 2, ly + lh * 52 / 100 - wh / 2);
	lv_obj_set_style_radius(win, wh / 2, 0);
	lv_obj_set_style_clip_corner(win, true, 0);
	lv_obj_set_style_bg_color(win, ntp_paper(), 0);
	lv_obj_set_style_bg_opa(win, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(win, N(2), 0);
	lv_obj_set_style_border_color(win, ntp_ink(), 0);
	lv_obj_set_scrollable(win, false);
	lv_obj_set_clickable(win, false);
	int reel_d = wh * 44 / 100;
	ntp_pack_min = reel_d / 2 + N(1);
	ntp_pack_max = wh / 2 - N(5);
	for (int i = 0; i < 2; i++) {
		int cx = i == 0 ? wh / 2 + N(4) : ww - wh / 2 - N(4);
		ntp_pack[i] = ntp_ring(win, cx, wh / 2, 2 * ntp_pack_min, 0, ntp_shade(35), true);
		ntp_reel[i] = ntp_ring(win, cx, wh / 2, reel_d, 0, theme()->accent, true); // red hubs, as the record's label
		lv_obj_add_event_cb(ntp_reel[i], ntp_reel_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
	}
	ntp_pack_r[0] = ntp_pack_r[1] = -1;
	return y + h;
}

// --- What it says --------------------------------------------------------------

static lv_obj_t *ntp_label(int y, const lv_font_t *font, lv_color_t color) {
	lv_obj_t *l = lv_label_create(ntp_root);
	lv_obj_set_pos(l, N(24), y);
	lv_obj_set_size(l, ntp_scale - 2 * N(24), lv_font_get_line_height(font));
	lv_label_set_long_mode(l, LV_LABEL_LONG_DOT); // one line, cut with dots: never runs into the next
	lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, color, 0);
	lv_obj_set_clickable(l, false);
	lv_label_set_text(l, "");
	return l;
}

static void ntp_set_text(lv_obj_t *l, const char *text) {
	if (l && strcmp(lv_label_get_text(l), text ? text : "") != 0) {
		if (l == ntp_title || l == ntp_artist) {
			scrolltext_set(l, text ? text : ""); // a long name runs past, as everywhere
		} else {
			lv_label_set_text(l, text ? text : "");
		}
	}
}

static void ntp_sync_texts(void) {
	if (!ntp_root || !song_title_label || !song_artist_label) {
		return;
	}
	device_state_t state;
	device_state_get(&state);
	char top[300];
	const char *album = state.live ? "" : state.metadata.album;
	if (album[0]) {
		snprintf(top, sizeof(top), "%s %s", ntp_czech() ? "Hraje" : "Playing", album);
	} else {
		top[0] = 0;
	}
	ntp_set_text(ntp_album, top);
	ntp_set_text(ntp_title, lv_label_get_text(song_title_label));
	ntp_set_text(ntp_artist, lv_label_get_text(song_artist_label));
}

// --- Buttons -------------------------------------------------------------------

// The buttons' signs, drawn as dot matrices to go with the dot letters: each
// '#' one round dot. Drawn here, dot by dot; no picture files.
static const char *const NTP_DOTS[NG_COUNT][8] = {
	[NG_BACK] = {"...#...", "..#....", ".#.....", "#######", ".#.....", "..#....", "...#...", NULL},
	[NG_MORE] = {"#", ".", "#", ".", "#", NULL},
	[NG_SHUFFLE] = {".......#.", "##...####", "..#.#..#.", "...#.....", "..#.#..#.", "##...####", ".......#.", NULL},
	[NG_PREV] = {"#....#", "#...##", "#..###", "#.####", "#..###", "#...##", "#....#", NULL},
	[NG_PLAY] = {"#......", "###....", "#####..", "#######", "#####..", "###....", "#......", NULL},
	[NG_PAUSE] = {"##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", NULL},
	[NG_NEXT] = {"#....#", "##...#", "###..#", "####.#", "###..#", "##...#", "#....#", NULL},
	[NG_REPEAT] = {"......#..", ".#######.", "#.....#..", "#.......#", "..#.....#", ".#######.", "..#......", NULL},
	[NG_REPEAT1] = {"......#..", ".#######.", "#.....#..", "#...#...#", "..#.....#", ".#######.", "..#......", NULL},
	[NG_LYRICS] = {"..###..", ".#####.", ".#####.", "#.###.#", "#.....#", ".#####.", "...#...", NULL},
	[NG_FIND] = {"..###..", ".#...#.", "#.....#", "#.....#", ".#...#.", "..####.", "......#", NULL},
	[NG_AA] = {".##......", "#..#.....", "#..#..##.", "####....#", "#..#..###", "#..#.#..#", "#..#..###", NULL},
};

static void ntp_dots_draw_cb(lv_event_t *e) {
	lv_obj_t *btn = lv_event_get_current_target(e);
	int glyph = (int)(intptr_t)lv_obj_get_user_data(btn) - 1;
	if (glyph < 0 || glyph >= NG_COUNT || !NTP_DOTS[glyph][0]) {
		return;
	}
	const char *const *rows = NTP_DOTS[glyph];
	int nrows = 0, ncols = 0;
	while (nrows < 8 && rows[nrows]) {
		ncols = LV_MAX(ncols, (int)strlen(rows[nrows]));
		nrows++;
	}
	int pitch = N(4), dot = N(3);
	lv_area_t a;
	lv_obj_get_coords(btn, &a);
	int x0 = (a.x1 + a.x2 + 1) / 2 - (ncols * pitch - (pitch - dot)) / 2;
	int y0 = (a.y1 + a.y2 + 1) / 2 - (nrows * pitch - (pitch - dot)) / 2;
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_rect_dsc_t dsc;
	lv_draw_rect_dsc_init(&dsc);
	dsc.bg_color = ntp_ink();
	dsc.bg_opa = LV_OPA_COVER;
	dsc.radius = LV_RADIUS_CIRCLE;
	for (int r = 0; r < nrows; r++) {
		for (int c = 0; rows[r][c]; c++) {
			if (rows[r][c] != '#') {
				continue;
			}
			lv_area_t d = {x0 + c * pitch, y0 + r * pitch, x0 + c * pitch + dot - 1, y0 + r * pitch + dot - 1};
			lv_draw_rect(layer, &dsc, &d);
		}
	}
}

static void ntp_glyph_set(lv_obj_t *btn, int glyph, lv_color_t color) {
	(void)color;
	if (!btn || glyph < 0) {
		return;
	}
	void *want = (void *)(intptr_t)(glyph + 1);
	if (lv_obj_get_user_data(btn) != want) {
		lv_obj_set_user_data(btn, want);
		lv_obj_invalidate(btn);
	}
}

static void ntp_sync_buttons(void) {
	if (!ntp_root) {
		return;
	}
	playback_mode_t mode = playlist_get_mode();
	bool shuffle = mode == PLAYBACK_MODE_SHUFFLE || mode == PLAYBACK_MODE_SHUFFLE_REPEAT;
	bool repeat = mode == PLAYBACK_MODE_REPEAT_ALL || mode == PLAYBACK_MODE_REPEAT_ONE ||
				  mode == PLAYBACK_MODE_SHUFFLE_REPEAT;
	// White glyphs; a red dot under the one that is on.
	ntp_glyph_set(ntp_shuffle, NG_SHUFFLE, lv_color_white());
	ntp_glyph_set(ntp_repeat, mode == PLAYBACK_MODE_REPEAT_ONE ? NG_REPEAT1 : NG_REPEAT, lv_color_white());
	lv_obj_set_hidden(ntp_dot[0], !shuffle);
	lv_obj_set_hidden(ntp_dot[1], !repeat);
}

static void ntp_status(audio_status_t status) {
	if (!ntp_root) {
		return;
	}
	bool playing = status == AUDIO_STATUS_PLAYING || live_mode;
	ntp_glyph_set(ntp_pill, playing ? NG_PAUSE : NG_PLAY, lv_color_white());
}

// --- The bar -------------------------------------------------------------------

static void ntp_bar_set(int value) {
	if (!ntp_fill) {
		return;
	}
	int w = (int)((int64_t)ntp_bar_w * LV_CLAMP(0, value, 1000) / 1000);
	if (w == lv_obj_get_width(ntp_fill)) {
		return;
	}
	lv_obj_set_width(ntp_fill, w);
	lv_obj_set_x(ntp_knob, lv_obj_get_x(ntp_track) + w - ntp_knob_d / 2);
}

static void ntp_time(double shown, double length) {
	if (!ntp_root) {
		return;
	}
	ntp_spin_to(shown + view_start);
	if (ntp_seeking) {
		return;
	}
	char text[40];
	formatDoubleSeconds(shown < 0 ? 0 : shown, text, sizeof(text));
	ntp_set_text(ntp_elapsed, text);
	if (length > 0) {
		formatDoubleSeconds(length, text, sizeof(text));
	} else {
		text[0] = 0;
	}
	ntp_set_text(ntp_total, text);
	ntp_bar_set(length > 0 ? (int)(shown * 1000.0 / length) : 0);
	ntp_tape(length > 0 ? (int)(shown * 1000.0 / length) : 0);
}

static void ntp_smooth(double seconds) {
	if (!ntp_root) {
		return;
	}
	ntp_lyrics_follow(seconds);
	ntp_spin_to(seconds);
	if (ntp_seeking || view_length <= 0.1) {
		return;
	}
	ntp_bar_set((int)((seconds - view_start) * 1000.0 / view_length));
}

static void ntp_seek_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	lv_indev_t *indev = lv_indev_active();
	if (!indev || view_length <= 0.1 || live_mode) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	lv_area_t box;
	lv_obj_get_coords(ntp_track, &box);
	int value = (int)((int64_t)(p.x - box.x1) * 1000 / LV_MAX(ntp_bar_w, 1));
	value = LV_CLAMP(0, value, 1000);
	if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
		ntp_seeking = true;
		ntp_bar_set(value);
		char text[40];
		formatDoubleSeconds(view_length * value / 1000.0, text, sizeof(text));
		ntp_set_text(ntp_elapsed, text);
	} else if (code == LV_EVENT_RELEASED) {
		ntp_seeking = false;
		device_state_seek(view_seconds(value));
	} else if (code == LV_EVENT_PRESS_LOST) {
		ntp_seeking = false;
	}
}

// --- The sleeve ----------------------------------------------------------------

static void ntp_cover_drop(void) {
	if (!ntp_root) {
		return;
	}
	lv_image_set_src(ntp_art, NULL);
	lv_obj_set_hidden(ntp_art, true);
	lv_obj_set_hidden(ntp_art_note, false);
	cover_free(&ntp_art_pic);
}

static void ntp_cover_sync(void) {
	if (!ntp_root) {
		return;
	}
	if (current_cover.pixels && !ntp_art_pic.pixels) {
		int size = lv_obj_get_content_width(ntp_art_box);
		if (cover_scaled_copy(&current_cover, size, &ntp_art_pic)) {
			ntp_art_pic.dsc.data = ntp_art_pic.pixels;
			lv_image_set_src(ntp_art, &ntp_art_pic.dsc);
			lv_obj_center(ntp_art);
			lv_obj_set_hidden(ntp_art, false);
			lv_obj_set_hidden(ntp_art_note, true);
		}
	}
}

// --- Taps ----------------------------------------------------------------------

static bool ntp_tap_ok(void) { return !player_sheet_drag_active(); }

static void ntp_back_cb(lv_event_t *e) {
	(void)e;
	if (ntp_tap_ok()) {
		player_sheet_close(true);
	}
}

static void ntp_more_cb(lv_event_t *e) {
	if (ntp_tap_ok()) {
		more_btn_event_cb(e);
	}
}

static void ntp_play_cb(lv_event_t *e) {
	if (ntp_tap_ok()) {
		play_btn_event_cb(e);
	}
}

static void ntp_prev_cb(lv_event_t *e) {
	(void)e;
	if (ntp_tap_ok()) {
		player_screen_prev();
	}
}

static void ntp_next_cb(lv_event_t *e) {
	(void)e;
	if (ntp_tap_ok()) {
		player_screen_next();
	}
}

// Shuffle and repeat are two buttons here and one six-way switch in the
// player: each moves between the modes that differ only in its own half.
static void ntp_shuffle_cb(lv_event_t *e) {
	(void)e;
	if (!ntp_tap_ok()) {
		return;
	}
	playback_mode_t next;
	switch (playlist_get_mode()) {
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
	playlist_set_mode(next);
	update_repeat_button();
}

static void ntp_repeat_cb(lv_event_t *e) {
	(void)e;
	if (!ntp_tap_ok()) {
		return;
	}
	playback_mode_t next;
	switch (playlist_get_mode()) {
	case PLAYBACK_MODE_NORMAL:
	case PLAYBACK_MODE_STOP_AFTER:
		next = PLAYBACK_MODE_REPEAT_ALL;
		break;
	case PLAYBACK_MODE_REPEAT_ALL:
		next = PLAYBACK_MODE_REPEAT_ONE;
		break;
	case PLAYBACK_MODE_SHUFFLE:
		next = PLAYBACK_MODE_SHUFFLE_REPEAT;
		break;
	case PLAYBACK_MODE_SHUFFLE_REPEAT:
		next = PLAYBACK_MODE_SHUFFLE;
		break;
	default:
		next = PLAYBACK_MODE_NORMAL;
		break;
	}
	playlist_set_mode(next);
	update_repeat_button();
}

// --- The words -----------------------------------------------------------------

static bool ntp_words_showing(void) { return ntp_root && ntp_words; }

// The popover of the player's lyrics menu hangs from Aa while the words are up.
static lv_obj_t *ntp_lyrics_anchor(void) { return ntp_words_showing() && ntp_aa ? ntp_aa : NULL; }

// One of the words' faces at the size the lyrics menu sets (Larger/Smaller,
// [lyrics] text_size): the same four steps as the text look's words page.
static const lv_font_t *ntp_lyr_font(int kind) {
	static const int px[NTP_LYR_KINDS][LYRICS_SIZES] = {{26, 32, 38, 44}, {16, 18, 22, 26}, {18, 20, 24, 28}};
	lyrics_font(); // reads the stored size
	int i = LV_CLAMP(0, lyrics_text_size, LYRICS_SIZES - 1);
	if (!ntp_f_lyr[kind][i]) {
		ntp_f_lyr[kind][i] = ntp_font("Nothing", kind == NTP_LYR_BIG, N(px[kind][i]));
	}
	if (ntp_f_lyr[kind][i]) {
		return ntp_f_lyr[kind][i];
	}
	return kind == NTP_LYR_BIG ? lyrics_font() : &font_ui_18;
}

// A tap on a timed line plays from where it is sung; anywhere else on the
// words brings the sleeve back.
static void ntp_line_tap_cb(lv_event_t *e) {
	lv_obj_t *l = lv_event_get_current_target(e);
	int line = (int)(intptr_t)lv_obj_get_user_data(l) - 1;
	lv_indev_t *indev = lv_indev_active();
	if (!ntp_tap_ok() || (indev && lv_indev_get_scroll_obj(indev)) || line < 0) {
		return;
	}
	if (lyrics_seek_to_line(line)) {
		ntp_lyr_draw(line); // at once, paused too: the tick may not run
	}
}

static lv_obj_t *ntp_lyr_row(const char *text, const lv_font_t *font, int y, int max_rows, lv_color_t color, int *h_out) {
	int w = lv_obj_get_content_width(ntp_lyr);
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
	int line = lv_font_get_line_height(font);
	int h = LV_CLAMP(line, size.y, line * max_rows);
	lv_obj_t *l = lv_label_create(ntp_lyr);
	lv_obj_set_pos(l, 0, y);
	lv_obj_set_size(l, w, h);
	lv_label_set_long_mode(l, max_rows > 1 ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, color, 0);
	lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_clickable(l, false);
	lv_label_set_text(l, text);
	*h_out = h;
	return l;
}

// Makes a drawn timed line a tap target for `index`.
static void ntp_lyr_tappable(lv_obj_t *l, int index) {
	lv_obj_set_user_data(l, (void *)(intptr_t)(index + 1));
	lv_obj_set_clickable(l, true);
	lv_obj_add_event_cb(l, ntp_line_tap_cb, LV_EVENT_CLICKED, NULL);
}

// Timed words: the line before small and faint, the one being sung large in
// dot letters, the ones after small and grey for as far as there is room.
// Untimed: the whole text, to be scrolled with a finger.
static void ntp_lyr_draw(int line) {
	lv_obj_clean(ntp_lyr);
	lv_obj_scroll_to_y(ntp_lyr, 0, LV_ANIM_OFF);
	ntp_lyr_line = line;
	ntp_lyr_gen = lyrics_generation;
	const lv_font_t *small = ntp_lyr_font(NTP_LYR_SMALL);
	lv_color_t grey = ntp_shade(60), faint = ntp_shade(35);
	int room = lv_obj_get_content_height(ntp_lyr), h = 0, y = 0;
	if (!lyrics_loaded || lyrics_cur.count == 0) {
		lv_obj_set_scrollable(ntp_lyr, false);
		lv_obj_t *l = ntp_lyr_row(lyrics_loaded ? tr("lyrics_none") : "...", small, 0, 2, grey, &h);
		lv_obj_set_y(l, (room - h) / 2);
		return;
	}
	if (!lyrics_cur.synced) {
		// Untimed: the whole text, to be read at the finger's pace.
		const lv_font_t *flat = ntp_lyr_font(NTP_LYR_FLAT);
		for (int i = 0; i < lyrics_cur.count; i++) {
			const char *t = lyrics_cur.lines[i].text;
			ntp_lyr_row(t[0] ? t : " ", flat, y, 12, ntp_ink(), &h);
			y += h + N(4);
		}
		lv_obj_set_scrollable(ntp_lyr, true);
		return;
	}
	lv_obj_set_scrollable(ntp_lyr, false);
	int small_h = lv_font_get_line_height(small);
	const lv_font_t *big = ntp_lyr_font(NTP_LYR_BIG);
	int big_rows = LV_CLAMP(1, (room - 2 * small_h) / lv_font_get_line_height(big), 4);
	y = room / 8;
	int before = line - 1;
	while (before >= 0 && !lyrics_cur.lines[before].text[0]) {
		before--;
	}
	if (before >= 0) {
		ntp_lyr_tappable(ntp_lyr_row(lyrics_cur.lines[before].text, small, y, 1, faint, &h), before);
	}
	y += small_h + N(10);
	const char *now = line >= 0 ? lyrics_cur.lines[line].text : "";
	// The line being sung is no tap target: a tap on it, as on untimed words,
	// brings the sleeve back (the same as the text look's page).
	ntp_lyr_row(now[0] ? now : "...", big, y, big_rows, ntp_ink(), &h);
	y += h + N(12);
	for (int i = line + 1; i < lyrics_cur.count && y + small_h <= room; i++) {
		if (!lyrics_cur.lines[i].text[0]) {
			continue;
		}
		ntp_lyr_tappable(ntp_lyr_row(lyrics_cur.lines[i].text, small, y, 1, grey, &h), i);
		y += h + N(6);
	}
}

static int ntp_lyr_line_now(double seconds) {
	if (!lyrics_loaded || !lyrics_cur.synced || lyrics_cur.count == 0) {
		return -1;
	}
	return lyrics_line_at(&lyrics_cur, (int32_t)(seconds * 1000.0) + lyrics_offset_ms);
}

// New words (another track, the download arrived, another size): drawn again.
static void ntp_lyrics_changed(void) {
	if (ntp_root && ntp_words_pending && lyrics_loaded) {
		// The words asked for from the mic have come (or none did).
		ntp_words_pending = false;
		if (lyrics_cur.count > 0 && !ntp_words) {
			ntp_words_set(true); // draws them
			return;
		}
	}
	if (!ntp_words_showing()) {
		ntp_lyr_line = -3;
		return;
	}
	device_state_t state;
	device_state_get(&state);
	ntp_lyr_draw(ntp_lyr_line_now(state.progress_current_secs));
}

static void ntp_lyrics_follow(double seconds) {
	if (!ntp_words_showing() || lyrics_jump_pending(seconds)) {
		return; // after a tap on a line, until the player reports the new place
	}
	if (ntp_lyr_gen != lyrics_generation || ntp_lyr_line == -3) {
		ntp_lyrics_changed();
		return;
	}
	if (!lyrics_loaded || !lyrics_cur.synced || lyrics_cur.count == 0) {
		return;
	}
	int line = ntp_lyr_line_now(seconds);
	// A pause between verses keeps the last words up.
	if (line >= 0 && !lyrics_cur.lines[line].text[0] && ntp_lyr_line >= 0 && ntp_lyr_line < line) {
		return;
	}
	if (line != ntp_lyr_line) {
		ntp_lyr_draw(line);
	}
}

static void ntp_words_set(bool on) {
	if (!ntp_root || on == ntp_words) {
		return;
	}
	ntp_words = on;
	lv_obj_set_hidden(ntp_lyr, !on);
	lv_obj_set_hidden(ntp_aa, !on);
	lv_obj_set_hidden(ntp_lyr_strip, !on);
	lv_obj_set_hidden(ntp_find, !on || !lyrics_available());
	lv_obj_set_hidden(ntp_lyr_dot, !on);
	if (on) {
		lv_obj_move_foreground(ntp_lyr);
		lv_obj_move_foreground(ntp_lyr_strip);
		lv_obj_move_foreground(ntp_aa);
		lv_obj_move_foreground(ntp_find);
		ntp_lyr_line = -3;
		ntp_lyrics_changed();
	} else {
		lv_obj_clean(ntp_lyr);
	}
	lyrics_screen_hold_update();
}

// The mic: words in or out. With none for the track, the same offer to look
// for some as everywhere else; they come in by themselves when found.
static void ntp_words_cb(lv_event_t *e) {
	(void)e;
	if (!ntp_tap_ok()) {
		return;
	}
	if (ntp_words) {
		ntp_words_set(false);
	} else if (lyrics_loaded && lyrics_cur.count > 0) {
		ntp_words_set(true);
	} else if (lyrics_available()) {
		lyrics_offer_download();
	} else {
		toast_plain(tr("lyrics_none"));
	}
}

// Taps on the words page outside a line: the sleeve comes back.
static void ntp_words_tap_cb(lv_event_t *e) {
	(void)e;
	lv_indev_t *indev = lv_indev_active();
	if (ntp_tap_ok() && !(indev && lv_indev_get_scroll_obj(indev))) {
		ntp_words_set(false);
	}
}

// Words for this track were downloaded or chosen: show them when they arrive.
static void ntp_words_wanted(void) {
	if (!ntp_root) {
		return;
	}
	ntp_words_pending = true;
	if (lyrics_loaded) {
		ntp_lyrics_changed();
	}
}

static void ntp_find_cb(lv_event_t *e) {
	(void)e;
	if (ntp_tap_ok()) {
		lyrics_search_start(); // other words for the same file
	}
}

static void ntp_aa_cb(lv_event_t *e) {
	(void)e;
	if (ntp_tap_ok()) {
		lyrics_opts_menu();
	}
}

// --- Building and taking down --------------------------------------------------

static lv_obj_t *ntp_button(int cx, int cy, int w, int h, int glyph, lv_event_cb_t cb) {
	lv_obj_t *b = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(b);
	lv_obj_set_size(b, w, h);
	lv_obj_set_pos(b, cx - w / 2, cy - h / 2);
	lv_obj_set_scrollable(b, false);
	lv_obj_set_clickable(b, true);
	lv_obj_set_ext_click_area(b, N(6));
	lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(b, ntp_ink(), LV_STATE_PRESSED);
	lv_obj_set_style_bg_opa(b, LV_OPA_20, LV_STATE_PRESSED);
	lv_obj_add_event_cb(b, ntp_dots_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
	ntp_glyph_set(b, glyph, lv_color_white());
	if (cb) {
		lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
	}
	return b;
}

static void ntp_chevron(bool hide) {
	if (hide != ntp_hid_chevron) {
		ntp_hid_chevron = hide;
		back_btn_force_hidden(hide);
	}
}

static void ntp_closed(void) {
	ntp_seeking = false;
	ntp_chevron(false);
}

static void ntp_destroy(void) {
	if (!ntp_root) {
		return;
	}
	lv_obj_delete(ntp_root);
	ntp_root = NULL;
	ntp_album = ntp_title = ntp_artist = ntp_elapsed = ntp_total = NULL;
	ntp_art_box = ntp_art = ntp_art_note = ntp_disc = ntp_hub = ntp_mark_on = NULL;
	ntp_shell = ntp_reel[0] = ntp_reel[1] = ntp_pack[0] = ntp_pack[1] = NULL;
	ntp_track = ntp_fill = ntp_knob = ntp_seek = NULL;
	ntp_shuffle = ntp_repeat = ntp_pill = ntp_dot[0] = ntp_dot[1] = NULL;
	ntp_lyr_btn = ntp_lyr_dot = ntp_lyr = ntp_aa = ntp_find = ntp_lyr_strip = NULL;
	ntp_words = false;
	ntp_words_pending = false;
	ntp_lyr_line = -3;
	for (int k = 0; k < NTP_LYR_KINDS; k++) {
		for (int i = 0; i < LYRICS_SIZES; i++) {
			fonts_preview_close(ntp_f_lyr[k][i]);
			ntp_f_lyr[k][i] = NULL;
		}
	}
	lyrics_screen_hold_update();
	for (int i = 0; i < NG_COUNT; i++) {
		iconpack_preview_free(ntp_glyphs[i]);
		ntp_glyphs[i] = NULL;
	}
	cover_free(&ntp_art_pic);
	fonts_preview_close(ntp_f_title);
	fonts_preview_close(ntp_f_small);
	fonts_preview_close(ntp_f_top);
	ntp_f_title = ntp_f_small = ntp_f_top = NULL;
	ntp_seeking = false;
	ntp_angle = -1;
	ntp_chevron(false);
	lv_obj_set_hidden(cover_panel, false);
	lv_obj_set_hidden(player_menu, false);
}

static void ntp_strip(lv_obj_t *obj) {
	lv_obj_add_event_cb(obj, panel_edge_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(obj, panel_edge_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(obj, panel_edge_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(obj, panel_edge_drag_cb, LV_EVENT_PRESS_LOST, NULL);
}

static lv_font_t *ntp_font(const char *face, bool bold, int px) {
	lv_font_t *f = bold ? fonts_preview_open_bold(face, px) : fonts_preview_open(face, px);
	if (!f) {
		const char *mine = fonts_get_custom();
		f = bold ? fonts_preview_open_bold(mine, px) : fonts_preview_open(mine, px);
	}
	return f;
}

static void ntp_build(void) {
	int sw = (int)lv_obj_get_width(player_screen), sh = (int)lv_obj_get_height(player_screen);
	ntp_scale = sw;
	// Laid out for 360 x 640; a shorter panel draws it all a little higher up.
	int dy = sh < 640 ? (640 - sh) / 2 : 0;
	const char *pack = iconpack_current();
	for (int i = 0; i < NG_COUNT; i++) {
		ntp_glyphs[i] = iconpack_preview(pack, NTP_GLYPHS[i].file, false, N(NTP_GLYPHS[i].px));
		if (!ntp_glyphs[i] && NTP_GLYPHS[i].instead) {
			ntp_glyphs[i] = iconpack_preview(pack, NTP_GLYPHS[i].instead, false, N(NTP_GLYPHS[i].px));
		}
		if (!ntp_glyphs[i]) {
			ntp_glyphs[i] = iconpack_preview("", NTP_GLYPHS[i].instead ? NTP_GLYPHS[i].instead : NTP_GLYPHS[i].file,
											 false, N(NTP_GLYPHS[i].px));
		}
	}
	// The dot letters are the skin's bold face (Doto), the small print its
	// regular one (Space Grotesk).
	ntp_f_title = ntp_font("Nothing", true, N(30));
	ntp_f_small = ntp_font("Nothing", false, N(17));
	ntp_f_top = ntp_font("Nothing", false, N(15));
	const lv_font_t *f_title = ntp_f_title ? ntp_f_title : &font_ui_32;
	const lv_font_t *f_small = ntp_f_small ? ntp_f_small : &font_ui_18;
	const lv_font_t *f_top = ntp_f_top ? ntp_f_top : &font_ui_16;

	ntp_root = lv_obj_create(player_screen);
	lv_obj_remove_style_all(ntp_root);
	lv_obj_set_pos(ntp_root, 0, 0);
	lv_obj_set_size(ntp_root, sw, sh);
	lv_obj_set_style_bg_color(ntp_root, ntp_paper(), 0);
	lv_obj_set_style_bg_opa(ntp_root, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(ntp_root, false);
	player_sheet_attach_drag(ntp_root, false);

	// The pull that opens the control centre, where the status bar would be.
	lv_obj_t *edge = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(edge);
	lv_obj_set_pos(edge, 0, 0);
	lv_obj_set_size(edge, sw, bar_height > 0 ? bar_height : N(28));
	lv_obj_set_scrollable(edge, false);
	lv_obj_set_clickable(edge, true);
	ntp_strip(edge);

	// The top row: back, what is playing, more.
	int top_y = (bar_always && bar_height > 0 ? bar_height : 0) + N(34) - dy / 2;
	lv_obj_t *back = ntp_button(N(30), top_y, N(44), N(44), NG_BACK, ntp_back_cb);
	(void)back;
	ntp_button(sw - N(30), top_y, N(44), N(44), NG_MORE, ntp_more_cb);
	ntp_lyr_btn = ntp_button(sw - N(74), top_y, N(44), N(44), NG_LYRICS, ntp_words_cb);
	ntp_album = ntp_label(top_y - lv_font_get_line_height(f_top) / 2, f_top, ntp_ink());
	lv_obj_set_x(ntp_album, N(100));
	lv_obj_set_width(ntp_album, sw - 2 * N(100));

	int title_y;
	ntp_cassette = theme_cassette_wanted();
	if (ntp_cassette) {
		title_y = N(412) - dy;
		ntp_build_cassette(sw, top_y + N(24), title_y - N(20));
	} else {
	// The record first, so that the sleeve covers its top half: an outline
	// peeking out under it, with a mark that turns.
	int art = N(228), art_x = (sw - art) / 2, art_y = N(70) - dy;
	int disc_d = N(196);
	int disc_cy = art_y + art - N(6);
	ntp_disc = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_disc);
	lv_obj_set_size(ntp_disc, disc_d, disc_d);
	lv_obj_set_pos(ntp_disc, (sw - disc_d) / 2, disc_cy - disc_d / 2);
	lv_obj_set_style_radius(ntp_disc, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(ntp_disc, N(2), 0);
	lv_obj_set_style_border_color(ntp_disc, ntp_ink(), 0);
	lv_obj_set_scrollable(ntp_disc, false);
	lv_obj_set_clickable(ntp_disc, false);
	lv_obj_add_event_cb(ntp_disc, ntp_disc_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
	ntp_mark_on = ntp_disc;
	ntp_r_in = N(46);
	ntp_r_out = N(82);
	int hub_d = N(46);
	ntp_hub = lv_obj_create(ntp_disc);
	lv_obj_remove_style_all(ntp_hub);
	lv_obj_set_size(ntp_hub, hub_d, hub_d);
	lv_obj_center(ntp_hub);
	lv_obj_set_style_radius(ntp_hub, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(ntp_hub, N(2), 0);
	lv_obj_set_style_border_color(ntp_hub, ntp_ink(), 0);
	lv_obj_set_clickable(ntp_hub, false);

	// The sleeve in its thin white frame. A tap on it plays or pauses.
	ntp_art_box = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_art_box);
	lv_obj_set_pos(ntp_art_box, art_x, art_y);
	lv_obj_set_size(ntp_art_box, art, art);
	lv_obj_set_style_bg_color(ntp_art_box, ntp_paper(), 0);
	lv_obj_set_style_bg_opa(ntp_art_box, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(ntp_art_box, N(2), 0);
	lv_obj_set_style_border_color(ntp_art_box, ntp_ink(), 0);
	lv_obj_set_style_radius(ntp_art_box, N(4), 0);
	lv_obj_set_style_clip_corner(ntp_art_box, false, 0);
	lv_obj_set_style_pad_all(ntp_art_box, N(2), 0);
	lv_obj_set_scrollable(ntp_art_box, false);
	lv_obj_set_clickable(ntp_art_box, true);
	lv_obj_add_event_cb(ntp_art_box, ntp_play_cb, LV_EVENT_CLICKED, NULL);
	player_sheet_attach_drag(ntp_art_box, false);
	title_y = disc_cy + disc_d / 2 + N(22);
	}
	ntp_art = lv_image_create(ntp_art_box);
	lv_obj_set_clickable(ntp_art, false);
	lv_obj_set_hidden(ntp_art, true);
	ntp_art_note = lv_image_create(ntp_art_box);
	lv_obj_set_clickable(ntp_art_note, false);
	if (ntp_glyphs[NG_NOTE]) {
		lv_image_set_src(ntp_art_note, ntp_glyphs[NG_NOTE]);
	}
	lv_obj_set_style_image_recolor(ntp_art_note, ntp_ink(), 0);
	lv_obj_set_style_image_recolor_opa(ntp_art_note, LV_OPA_COVER, 0);
	lv_obj_set_style_image_opa(ntp_art_note, LV_OPA_60, 0);
	lv_obj_center(ntp_art_note);

	// The words' place: over the sleeve and the record (or the cassette), from
	// under the top row to above the title. Hidden until the microphone is on.
	int lyr_y = top_y + N(30), lyr_h = title_y - N(14) - lyr_y;
	ntp_lyr = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_lyr);
	lv_obj_set_pos(ntp_lyr, N(6), lyr_y);
	// Wide enough to hide the cassette's sides; find and Aa get a strip of
	// their own under it, so no words run under them.
	lv_obj_set_size(ntp_lyr, sw - N(12), lyr_h - N(44));
	lv_obj_set_style_pad_hor(ntp_lyr, N(14), 0);
	lv_obj_set_style_bg_color(ntp_lyr, ntp_paper(), 0);
	lv_obj_set_style_bg_opa(ntp_lyr, LV_OPA_COVER, 0);
	lv_obj_set_scrollbar_mode(ntp_lyr, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_scroll_dir(ntp_lyr, LV_DIR_VER);
	lv_obj_set_scrollable(ntp_lyr, false);
	lv_obj_set_clickable(ntp_lyr, true);
	lv_obj_add_event_cb(ntp_lyr, ntp_words_tap_cb, LV_EVENT_CLICKED, NULL); // a tap brings the sleeve back
	player_sheet_attach_drag(ntp_lyr, false);
	lv_obj_set_hidden(ntp_lyr, true);
	ntp_lyr_strip = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_lyr_strip);
	lv_obj_set_pos(ntp_lyr_strip, N(6), lyr_y + lyr_h - N(44));
	lv_obj_set_size(ntp_lyr_strip, sw - N(12), N(44));
	lv_obj_set_style_bg_color(ntp_lyr_strip, ntp_paper(), 0);
	lv_obj_set_style_bg_opa(ntp_lyr_strip, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(ntp_lyr_strip, false);
	lv_obj_add_event_cb(ntp_lyr_strip, ntp_words_tap_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_hidden(ntp_lyr_strip, true);
	ntp_aa = ntp_button(sw - N(30), lyr_y + lyr_h - N(22), N(44), N(44), NG_AA, ntp_aa_cb);
	lv_obj_set_hidden(ntp_aa, true);
	ntp_find = ntp_button(sw - N(74), lyr_y + lyr_h - N(22), N(44), N(44), NG_FIND, ntp_find_cb);
	lv_obj_set_hidden(ntp_find, true);

	// Title and artist, centred under the record.
	ntp_title = ntp_label(title_y, f_title, ntp_ink());
	int artist_y = title_y + lv_font_get_line_height(f_title) + N(4);
	ntp_artist = ntp_label(artist_y, f_small, ntp_red_soft());
	scrolltext_apply(ntp_title);
	scrolltext_apply(ntp_artist);

	// The bar: red as far as the song has come, grey after, a white knob.
	int bar_y = artist_y + lv_font_get_line_height(f_small) + N(22);
	int bar_x = N(24), bar_h = N(4);
	ntp_bar_w = sw - 2 * bar_x;
	ntp_track = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_track);
	lv_obj_set_pos(ntp_track, bar_x, bar_y);
	lv_obj_set_size(ntp_track, ntp_bar_w, bar_h);
	lv_obj_set_style_bg_color(ntp_track, ntp_shade(29), 0);
	lv_obj_set_style_bg_opa(ntp_track, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(ntp_track, bar_h / 2, 0);
	lv_obj_set_clickable(ntp_track, false);
	lv_obj_set_scrollable(ntp_track, false);
	ntp_fill = lv_obj_create(ntp_track);
	lv_obj_remove_style_all(ntp_fill);
	lv_obj_set_pos(ntp_fill, 0, 0);
	lv_obj_set_size(ntp_fill, 0, bar_h);
	lv_obj_set_style_bg_color(ntp_fill, theme()->accent, 0);
	lv_obj_set_style_bg_opa(ntp_fill, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(ntp_fill, bar_h / 2, 0);
	lv_obj_set_clickable(ntp_fill, false);
	ntp_knob_d = N(16);
	ntp_knob = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_knob);
	lv_obj_set_size(ntp_knob, ntp_knob_d, ntp_knob_d);
	lv_obj_set_pos(ntp_knob, bar_x - ntp_knob_d / 2, bar_y + bar_h / 2 - ntp_knob_d / 2);
	lv_obj_set_style_radius(ntp_knob, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(ntp_knob, ntp_ink(), 0);
	lv_obj_set_style_bg_opa(ntp_knob, LV_OPA_COVER, 0);
	lv_obj_set_clickable(ntp_knob, false);
	ntp_seek = lv_obj_create(ntp_root);
	lv_obj_remove_style_all(ntp_seek);
	lv_obj_set_pos(ntp_seek, bar_x - N(10), bar_y - N(16));
	lv_obj_set_size(ntp_seek, ntp_bar_w + N(20), N(36));
	lv_obj_set_scrollable(ntp_seek, false);
	lv_obj_set_clickable(ntp_seek, true);
	lv_obj_add_event_cb(ntp_seek, ntp_seek_cb, LV_EVENT_ALL, NULL);

	int time_y = bar_y + N(14);
	ntp_elapsed = ntp_label(time_y, f_top, ntp_shade(74));
	lv_obj_set_x(ntp_elapsed, bar_x);
	lv_obj_set_width(ntp_elapsed, ntp_bar_w / 2);
	lv_obj_set_style_text_align(ntp_elapsed, LV_TEXT_ALIGN_LEFT, 0);
	ntp_total = ntp_label(time_y, f_top, ntp_shade(74));
	lv_obj_set_x(ntp_total, bar_x + ntp_bar_w / 2);
	lv_obj_set_width(ntp_total, ntp_bar_w - ntp_bar_w / 2);
	lv_obj_set_style_text_align(ntp_total, LV_TEXT_ALIGN_RIGHT, 0);

	// On a book with chapters: the chapter between the two times, with the
	// page's own dotted steps either side.
	lv_obj_t *chapters = player_chapter_bar_add(ntp_root, f_top, ntp_bar_w * 58 / 100);
	if (chapters) {
		lv_obj_set_align(chapters, LV_ALIGN_TOP_MID);
		lv_obj_set_y(chapters, time_y + lv_font_get_line_height(f_top) / 2 - lv_obj_get_height(chapters) / 2);
		player_chapter_bar_color(chapters, ntp_shade(74));
		for (int i = 0; i < 2; i++) {
			lv_obj_t *step = lv_obj_get_child(chapters, i ? -1 : 0);
			lv_obj_clean(step); // the usual icon; the dots are drawn instead
			lv_obj_set_style_radius(step, LV_RADIUS_CIRCLE, 0);
			lv_obj_set_style_bg_color(step, ntp_ink(), LV_STATE_PRESSED);
			lv_obj_set_style_bg_opa(step, LV_OPA_20, LV_STATE_PRESSED);
			lv_obj_add_event_cb(step, ntp_dots_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
			ntp_glyph_set(step, i ? NG_NEXT : NG_PREV, ntp_ink());
		}
	}

	// One row of buttons; play and pause in a grey pill in the middle.
	int row_y = LV_MIN(time_y + lv_font_get_line_height(f_top) + N(46), sh - N(44));
	int step = N(64), cx = sw / 2, b = N(48);
	ntp_shuffle = ntp_button(cx - 2 * step, row_y, b, b, NG_SHUFFLE, ntp_shuffle_cb);
	ntp_button(cx - step, row_y, b, b, NG_PREV, ntp_prev_cb);
	ntp_pill = ntp_button(cx, row_y, N(72), N(40), NG_PAUSE, ntp_play_cb);
	lv_obj_set_style_radius(ntp_pill, N(20), 0);
	lv_obj_set_style_bg_color(ntp_pill, ntp_shade(theme()->dark ? 24 : 12), 0);
	lv_obj_set_style_bg_opa(ntp_pill, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(ntp_pill, ntp_shade(theme()->dark ? 35 : 22), LV_STATE_PRESSED);
	ntp_button(cx + step, row_y, b, b, NG_NEXT, ntp_next_cb);
	ntp_repeat = ntp_button(cx + 2 * step, row_y, b, b, NG_REPEAT, ntp_repeat_cb);
	for (int i = 0; i < 2; i++) {
		ntp_dot[i] = ntp_ring(ntp_root, cx + (i ? 2 : -2) * step, row_y + N(20), N(5), 0, theme()->accent, true);
		lv_obj_set_hidden(ntp_dot[i], true);
	}
	ntp_lyr_dot = ntp_ring(ntp_root, sw - N(74), top_y + N(18), N(5), 0, theme()->accent, true);
	lv_obj_set_hidden(ntp_lyr_dot, true);

	// The usual player waits under this one without being drawn.
	lv_obj_set_hidden(cover_panel, true);
	lv_obj_set_hidden(player_menu, true);
	lv_obj_move_foreground(ntp_root);
}

static void ntp_fonts_changed(void) {
	if (ntp_root) {
		ntp_destroy();
		ntp_ensure();
	}
}

// Puts the page up or takes it down as the switch and the skin change, and
// brings what it shows in step with the player under it.
static void ntp_ensure(void) {
	static bool hooked;
	if (!player_menu || !cover_panel) {
		return;
	}
	if (!theme_turntable()) {
		ntp_destroy();
		return;
	}
	if (!hooked) {
		hooked = true;
		fonts_register_change(ntp_fonts_changed);
	}
	static uint32_t built_paper;
	uint32_t paper = lv_color_to_u32(ntp_paper()) ^ (lv_color_to_u32(ntp_ink()) << 1);
	if (ntp_root && (ntp_cassette != theme_cassette_wanted() || built_paper != paper)) {
		ntp_destroy(); // record and cassette swapped, or light and dark: built again below
	}
	built_paper = paper;
	if (!ntp_root) {
		ntp_build();
	}
	lv_obj_set_style_bg_color(ntp_fill, theme()->accent, 0);
	lv_obj_set_style_text_color(ntp_artist, ntp_red_soft(), 0);
	for (int i = 0; i < 2; i++) {
		lv_obj_set_style_bg_color(ntp_dot[i], theme()->accent, 0);
	}
	lv_obj_set_style_bg_color(ntp_lyr_dot, theme()->accent, 0);
	ntp_cover_sync();
	ntp_sync_texts();
	ntp_sync_buttons();
	device_state_t state;
	device_state_get(&state);
	ntp_status(state.status);
	ntp_time(state.progress_current_secs - view_start, view_length);
	ntp_chevron(sheet_open);
}
