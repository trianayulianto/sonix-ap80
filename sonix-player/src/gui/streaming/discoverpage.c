#include "discoverpage.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/streaming/qobuzart.h"
#include "src/gui/streaming/ytmpage.h"
#include "src/system/core/lang.h"
#include "src/system/discover/discover.h"
#include "src/system/playback/device_state.h"

#define POLL_MS 150
#define CARD_RADIUS 14
#define PLAY_SIZE 64
#define TEXT_PAD 16

typedef struct {
	lv_obj_t *card;
	lv_obj_t *image;
	lv_obj_t *title;
	lv_obj_t *artist;
	lv_obj_t *listeners;
	lv_obj_t *similar;
	cover_image_t cover;
	bool has_cover;
	char requested[512]; // the URL asked for, "" when none
	bool waiting;
} card_t;

static lv_obj_t *screen;
static lv_obj_t *body; // the scrolling column the cards are in
static lv_obj_t *status_label;
static lv_obj_t *refresh_row;
static lv_obj_t *source_pill[2];
static card_t cards[DISCOVER_MAX];
static discover_rec_t shown[DISCOVER_MAX];
static int shown_count;
static unsigned seen_serial;
static bool like_playing;
static int art_size;
static lv_timer_t *poll_timer;

// The token claiming the shared art slots: only its address matters.
static const char art_owner;

lv_obj_t *discoverpage_screen(void) { return screen; }

// ---------------------------------------------------------------------------
// text
// ---------------------------------------------------------------------------

// 96336 as "96 336": a thin space every three digits reads in every language.
static void group_digits(long n, char *out, size_t size) {
	char digits[24];
	snprintf(digits, sizeof(digits), "%ld", n < 0 ? 0 : n);
	size_t len = strlen(digits), w = 0;
	for (size_t i = 0; i < len && w + 4 < size; i++) {
		if (i > 0 && (len - i) % 3 == 0) {
			out[w++] = (char)0xE2; // U+2009 thin space
			out[w++] = (char)0x80;
			out[w++] = (char)0x89;
		}
		out[w++] = digits[i];
	}
	out[w] = '\0';
}

// "A, B and C".
static void join_names(const discover_rec_t *r, char *out, size_t size) {
	out[0] = '\0';
	size_t used = 0;
	for (int i = 0; i < r->similar_count; i++) {
		const char *sep = "";
		if (i > 0) {
			sep = i == r->similar_count - 1 ? tr("discover_and") : ", ";
		}
		int wrote = i > 0 && i == r->similar_count - 1
						? snprintf(out + used, size - used, " %s %s", sep, r->similar_to[i])
						: snprintf(out + used, size - used, "%s%s", sep, r->similar_to[i]);
		if (wrote < 0 || (size_t)wrote >= size - used) {
			break;
		}
		used += (size_t)wrote;
	}
}

// ---------------------------------------------------------------------------
// covers
// ---------------------------------------------------------------------------

static void card_clear_cover(int i) {
	card_t *c = &cards[i];
	if (c->waiting) {
		qobuzart_release(&art_owner, i);
		c->waiting = false;
	}
	if (c->has_cover) {
		lv_image_set_src(c->image, NULL);
		cover_free(&c->cover);
		c->has_cover = false;
	}
	c->requested[0] = '\0';
}

static void request_covers(void) {
	for (int i = 0; i < shown_count; i++) {
		card_t *c = &cards[i];
		const char *url = shown[i].image;
		if (url[0] && strcmp(c->requested, url) != 0) {
			card_clear_cover(i);
			snprintf(c->requested, sizeof(c->requested), "%s", url);
			qobuzart_request(&art_owner, i, url, art_size);
			c->waiting = true;
		}
	}
}

static void collect_covers(void) {
	for (int i = 0; i < DISCOVER_MAX; i++) {
		card_t *c = &cards[i];
		if (!c->waiting) {
			continue;
		}
		cover_image_t image;
		bool finished = false;
		if (qobuzart_take(&art_owner, i, &image, &finished)) {
			cover_free(&c->cover);
			c->cover = image;
			c->has_cover = true;
			c->waiting = false;
			lv_image_set_src(c->image, &c->cover.dsc);
		} else if (finished) {
			c->waiting = false;
		}
	}
}

// ---------------------------------------------------------------------------
// the cards
// ---------------------------------------------------------------------------

static void fill_card(int i, const discover_rec_t *r) {
	card_t *c = &cards[i];
	char text[320];
	if (r->track[0] && r->duration > 0) {
		snprintf(text, sizeof(text), "%s (%d:%02d)", r->track, r->duration / 60, r->duration % 60);
	} else {
		snprintf(text, sizeof(text), "%s", r->track[0] ? r->track : r->artist);
	}
	lv_label_set_text(c->title, text);
	lv_label_set_text(c->artist, r->artist);
	lv_obj_set_hidden(c->artist, !r->track[0]); // the title is the artist then
	if (r->listeners > 0) {
		char number[40];
		group_digits(r->listeners, number, sizeof(number));
		lv_label_set_text_fmt(c->listeners, tr("discover_fans"), number);
		lv_obj_set_hidden(c->listeners, false);
	} else {
		lv_obj_set_hidden(c->listeners, true);
	}
	if (r->similar_count > 0) {
		char names[400];
		join_names(r, names, sizeof(names));
		lv_label_set_text_fmt(c->similar, tr("discover_similar_to"), names);
		lv_obj_set_hidden(c->similar, false);
	} else {
		lv_obj_set_hidden(c->similar, true);
	}
	lv_obj_set_hidden(c->card, false);
}

static void show_status(const char *text) {
	lv_label_set_text(status_label, text ? text : "");
	lv_obj_set_hidden(status_label, !text || !text[0]);
}

static void paint_pills(void) {
	for (int i = 0; i < 2; i++) {
		settingsrow_pill_active(source_pill[i], (i == 1) == like_playing);
	}
}

static void refresh(void) {
	discover_state_t state;
	char why[160], seed[128];
	static discover_rec_t now[DISCOVER_MAX];
	int n = discover_get(now, DISCOVER_MAX, &state, why, sizeof(why), seed, sizeof(seed));

	for (int i = 0; i < DISCOVER_MAX; i++) {
		if (i < n) {
			if (i >= shown_count || memcmp(&shown[i], &now[i], sizeof(now[i])) != 0) {
				shown[i] = now[i];
				fill_card(i, &now[i]);
			}
		} else {
			if (!lv_obj_is_hidden(cards[i].card)) {
				lv_obj_set_hidden(cards[i].card, true);
			}
			card_clear_cover(i);
			memset(&shown[i], 0, sizeof(shown[i]));
		}
	}
	shown_count = n;
	request_covers();

	char text[256] = "";
	switch (state) {
	case DISCOVER_LOADING:
		if (seed[0]) {
			snprintf(text, sizeof(text), tr("discover_loading_like"), seed);
		} else {
			snprintf(text, sizeof(text), "%s", tr("discover_loading"));
		}
		break;
	case DISCOVER_NO_HISTORY:
		snprintf(text, sizeof(text), "%s", tr("discover_no_history"));
		break;
	case DISCOVER_FAILED:
		if (strcmp(why, "Wi-Fi") == 0) {
			snprintf(text, sizeof(text), "%s", tr("discover_no_wifi"));
		} else {
			snprintf(text, sizeof(text), tr("discover_failed"), why);
		}
		break;
	case DISCOVER_READY:
		if (n == 0) {
			snprintf(text, sizeof(text), "%s", tr("discover_none"));
		} else if (seed[0]) {
			snprintf(text, sizeof(text), tr("discover_like_artist"), seed);
		}
		break;
	default:
		break;
	}
	show_status(text);
	lv_obj_set_hidden(refresh_row, state == DISCOVER_LOADING);
}

static void poll_cb(lv_timer_t *t) {
	(void)t;
	if (lv_screen_active() != screen) {
		return;
	}
	unsigned s = discover_serial();
	if (s != seen_serial) {
		seen_serial = s;
		refresh();
	}
	collect_covers();
}

// ---------------------------------------------------------------------------
// actions
// ---------------------------------------------------------------------------

static void card_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (i < 0 || i >= shown_count) {
		return;
	}
	// The track straight from YouTube Music, which needs no sign-in to search
	// and play; what it would play after it follows as the queue.
	const discover_rec_t *r = &shown[i];
	char query[400];
	snprintf(query, sizeof(query), "%s %s", r->artist, r->track);
	if (ytmpage_play_search(query)) {
		toast_plain("discover_starting");
	}
}

static bool playing_artist(char *out, size_t size) {
	device_state_t st;
	device_state_get(&st);
	out[0] = '\0';
	if (st.live || !st.current_file[0]) {
		return false;
	}
	snprintf(out, size, "%.127s", st.metadata.artist);
	return out[0] != '\0';
}

static void load(bool force) {
	// A new list starts at its top: the one before may have been longer, and
	// the old scroll position would then show nothing at all.
	lv_obj_scroll_to_y(body, 0, LV_ANIM_OFF);
	if (like_playing) {
		char artist[128];
		if (!playing_artist(artist, sizeof(artist))) {
			for (int i = 0; i < DISCOVER_MAX; i++) {
				lv_obj_set_hidden(cards[i].card, true);
				card_clear_cover(i);
			}
			shown_count = 0;
			show_status(tr("discover_nothing_playing"));
			lv_obj_set_hidden(refresh_row, true);
			return;
		}
		discover_request(artist, force);
	} else {
		discover_request(NULL, force);
	}
	seen_serial = discover_serial() - 1;
	poll_cb(NULL);
}

static void source_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	bool want = (int)(intptr_t)lv_event_get_user_data(e) == 1;
	if (want == like_playing) {
		return;
	}
	like_playing = want;
	paint_pills();
	load(false);
}

static void refresh_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	load(true);
}

void discoverpage_open(bool from_playing) {
	if (!screen) {
		return;
	}
	like_playing = from_playing;
	paint_pills();
	switch_screen(screen);
	load(false);
}

// ---------------------------------------------------------------------------
// building
// ---------------------------------------------------------------------------

static lv_obj_t *overlay_label(lv_obj_t *parent, const lv_font_t *font, lv_opa_t opa) {
	lv_obj_t *l = lv_label_create(parent);
	lv_obj_set_width(l, lv_pct(100));
	lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
	lv_obj_set_height(l, lv_font_get_line_height(font));
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, lv_color_white(), 0);
	lv_obj_set_style_text_opa(l, opa, 0);
	return l;
}

// Clear at the top of the shade, dark at the bottom of the cover.
static lv_grad_dsc_t shade_grad;

static void build_card(int i, lv_obj_t *parent, int width) {
	card_t *c = &cards[i];
	c->card = lv_obj_create(parent);
	lv_obj_remove_style_all(c->card);
	lv_obj_add_style(c->card, &theme_style_card, 0);
	lv_obj_add_style(c->card, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_size(c->card, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_radius(c->card, CARD_RADIUS, 0);
	lv_obj_set_style_clip_corner(c->card, true, 0);
	lv_obj_set_style_pad_all(c->card, 0, 0);
	lv_obj_set_style_border_width(c->card, 0, 0);
	lv_obj_set_style_shadow_width(c->card, 0, 0);
	lv_obj_set_flex_flow(c->card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(c->card, false);
	lv_obj_set_clickable(c->card, true);
	lv_obj_set_event_bubble(c->card, true);
	lv_obj_add_event_cb(c->card, card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

	// The cover, square, with the words over its lower part.
	lv_obj_t *art = lv_obj_create(c->card);
	lv_obj_remove_style_all(art);
	lv_obj_set_size(art, width, width);
	lv_obj_set_style_bg_opa(art, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(art, theme()->cover_bg, 0);
	lv_obj_set_clickable(art, false);
	lv_obj_set_scrollable(art, false);
	lv_obj_set_event_bubble(art, true);

	c->image = lv_image_create(art);
	lv_obj_set_size(c->image, width, width);
	lv_obj_align(c->image, LV_ALIGN_CENTER, 0, 0);
	lv_image_set_inner_align(c->image, LV_IMAGE_ALIGN_STRETCH);
	lv_obj_set_clickable(c->image, false);

	// Dark from the middle down, so white words read over any cover.
	lv_obj_t *shade = lv_obj_create(art);
	lv_obj_remove_style_all(shade);
	lv_obj_set_size(shade, width, width / 2 + 40);
	lv_obj_align(shade, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_bg_opa(shade, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_grad(shade, &shade_grad, 0);
	lv_obj_set_clickable(shade, false);

	lv_obj_t *play = lv_obj_create(art);
	lv_obj_remove_style_all(play);
	lv_obj_set_size(play, PLAY_SIZE, PLAY_SIZE);
	lv_obj_align(play, LV_ALIGN_TOP_LEFT, TEXT_PAD, TEXT_PAD);
	lv_obj_set_style_radius(play, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(play, LV_OPA_80, 0);
	lv_obj_set_style_bg_color(play, lv_color_hex(0xE6E6E6), 0);
	lv_obj_set_clickable(play, false);
	lv_obj_t *glyph = lv_image_create(play);
	lv_image_set_src(glyph, &icon_play);
	lv_obj_set_style_image_recolor(glyph, lv_color_hex(0x202020), 0);
	lv_obj_set_style_image_recolor_opa(glyph, LV_OPA_COVER, 0);
	lv_obj_center(glyph);

	lv_obj_t *words = lv_obj_create(art);
	lv_obj_remove_style_all(words);
	lv_obj_set_size(words, width - 2 * TEXT_PAD, LV_SIZE_CONTENT);
	lv_obj_align(words, LV_ALIGN_BOTTOM_LEFT, TEXT_PAD, -TEXT_PAD);
	lv_obj_set_flex_flow(words, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(words, 2, 0);
	lv_obj_set_clickable(words, false);
	c->title = overlay_label(words, &font_ui_28, LV_OPA_COVER);
	c->artist = overlay_label(words, &font_ui_22, LV_OPA_COVER);
	c->listeners = overlay_label(words, &font_ui_20, LV_OPA_80);

	c->similar = lv_label_create(c->card);
	lv_obj_set_width(c->similar, lv_pct(100));
	lv_label_set_long_mode(c->similar, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(c->similar, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(c->similar, &font_ui_20, 0);
	lv_obj_set_style_pad_all(c->similar, TEXT_PAD, 0);

	lv_obj_set_hidden(c->card, true);
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	seen_serial = discover_serial() - 1;
	poll_cb(NULL);
}

void discoverpage_init(gui_config_t *cfg) {
	screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(screen, cfg, "discover");
	body = container;
	lv_obj_set_style_pad_bottom(container, 24, 0);

	// The two sources side by side above the cards, without a card of their
	// own: the page is about the pictures.
	lv_obj_t *pills = lv_obj_create(container);
	lv_obj_remove_style_all(pills);
	lv_obj_set_size(pills, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_pad_column(pills, 8, 0);
	lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_row(pills, 8, 0);
	lv_obj_set_scrollable(pills, false);
	lv_obj_set_event_bubble(pills, true);
	source_pill[0] = settingsrow_pill(pills, "discover_for_you", 0, source_cb);
	source_pill[1] = settingsrow_pill(pills, "discover_like_playing", 1, source_cb);
	paint_pills();

	status_label = lv_label_create(container);
	lv_obj_set_width(status_label, lv_pct(100));
	lv_label_set_long_mode(status_label, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(status_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(status_label, &font_ui_22, 0);
	lv_obj_set_hidden(status_label, true);

	static const lv_color_t shade_colors[2] = {LV_COLOR_MAKE(0, 0, 0), LV_COLOR_MAKE(0, 0, 0)};
	static const lv_opa_t shade_opas[2] = {LV_OPA_TRANSP, LV_OPA_80};
	lv_grad_init_stops(&shade_grad, shade_colors, shade_opas, NULL, 2);
	lv_grad_vertical_init(&shade_grad);

	int width = (int)cfg->screen_width - 2 * cfg->padding;
	art_size = width;
	for (int i = 0; i < DISCOVER_MAX; i++) {
		build_card(i, container, width);
	}

	refresh_row = settingsrow_action(container, "discover_refresh", refresh_cb, NULL);

	lv_obj_add_event_cb(screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	poll_timer = lv_timer_create(poll_cb, POLL_MS, NULL);
}
