#include "playerstylepage.h"

#include <stdint.h>
#include <string.h>

#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/core/config.h"

lv_obj_t *playerstylepage_screen;

// Not a layout of its own: the cover screen lying over the player.
#define LAYOUT_COVER (-1)
// A whole skin's own players, offered only while that skin is worn.
#define LAYOUT_TURNTABLE (-2)
#define LAYOUT_CASSETTE (-3)
#define LAYOUT_MOSAIC (-4)

// The upstream three first, in their own order, then the ones added since.
static const struct {
	const char *label;
	int layout;
} LAYOUTS[] = {
	{"musicsettings_layout_standard", PLAYER_LAYOUT_STANDARD},
	{"musicsettings_layout_alternative", PLAYER_LAYOUT_ALTERNATIVE},
	{"musicsettings_layout_studio", PLAYER_LAYOUT_STUDIO},
	{"Square", PLAYER_LAYOUT_COMPACT},
	{"Carousel", PLAYER_LAYOUT_CAROUSEL},
	// The players the skins brought, grouped under the skin they came with.
	{"musicsettings_layout_turntable", LAYOUT_TURNTABLE},
	{"musicsettings_layout_cassette", LAYOUT_CASSETTE},
	{"musicsettings_layout_mosaic", LAYOUT_MOSAIC},
	{"musicsettings_layout_pod", PLAYER_LAYOUT_POD},
	// The cover over the whole screen, the player under it a swipe away.
	{"musicsettings_layout_cover", LAYOUT_COVER},
};
#define LAYOUT_COUNT ((int)(sizeof(LAYOUTS) / sizeof(LAYOUTS[0])))
static lv_obj_t *layout_pill[LAYOUT_COUNT];
static lv_obj_t *backdrop_pill[3];
static lv_obj_t *radius_pill[4];
static lv_obj_t *vu_pill[4];
static lv_obj_t *border_pill[3];
static lv_obj_t *dtap_pill[4];
static lv_obj_t *cover_accent_toggle;
static lv_obj_t *format_toggle;
static lv_obj_t *queue_pos_toggle;
static lv_obj_t *hide_back_toggle;

static const int RADIUS_VALUES[4] = {0, 8, 14, 24};

// Which of the pills is what Now Playing shows: one, always.
static int layout_now(void) {
	if (theme_turntable()) {
		return theme_cassette_wanted() ? LAYOUT_CASSETTE : LAYOUT_TURNTABLE;
	}
	if (theme_mosaic_player()) {
		return LAYOUT_MOSAIC;
	}
	if (player_cover_screen_get() != PLAYER_COVER_SCREEN_OFF) {
		return LAYOUT_COVER;
	}
	return (int)player_layout_get();
}

// The skin's own players only while that skin is worn.
static bool layout_offered(int layout) {
	(void)layout;
	return true; // every player goes with every theme
}

static void refresh_pills(void) {
	int now = layout_now();
	for (int i = 0; i < LAYOUT_COUNT; i++) {
		if (!layout_pill[i]) {
			continue;
		}
		lv_obj_set_hidden(layout_pill[i], !layout_offered(LAYOUTS[i].layout));
		settingsrow_pill_active(layout_pill[i], now == LAYOUTS[i].layout);
	}

	player_backdrop_mode_t bm = player_backdrop_mode_get();
	for (int i = 0; i < 3; i++) {
		settingsrow_pill_active(backdrop_pill[i], (int)bm == i);
	}

	int rad = player_art_radius_get();
	for (int i = 0; i < 4; i++) {
		settingsrow_pill_active(radius_pill[i], rad == RADIUS_VALUES[i]);
	}

	int vu = player_vu_mode();
	for (int i = 0; i < 4; i++) {
		if (vu_pill[i]) {
			settingsrow_pill_active(vu_pill[i], vu == i);
		}
	}

	player_art_border_t ab = player_art_border_get();
	for (int i = 0; i < 3; i++) {
		settingsrow_pill_active(border_pill[i], (int)ab == i);
	}


	player_double_tap_action_t dt = player_double_tap_get();
	for (int i = 0; i < 4; i++) {
		settingsrow_pill_active(dtap_pill[i], (int)dt == i);
	}
}

// One choice for what Now Playing shows: a layout, the cover, or the skin's
// own player. Picking one puts every other away.
static void layout_apply(int which) {
	bool skin = which == LAYOUT_TURNTABLE || which == LAYOUT_CASSETTE || which == LAYOUT_MOSAIC;
	theme_set_nothing_player(which == LAYOUT_TURNTABLE   ? THEME_NOTHING_RECORD
							 : which == LAYOUT_CASSETTE ? THEME_NOTHING_CASSETTE
														: THEME_NOTHING_BASIC);
	theme_set_mosaic_player(which == LAYOUT_MOSAIC);
	player_cover_screen_set(which == LAYOUT_COVER ? PLAYER_COVER_SCREEN_FILL : PLAYER_COVER_SCREEN_OFF);
	if (which >= 0) {
		player_layout_set((player_layout_t)which);
	} else if (skin) {
		// Under the skin's player, and what comes back with another skin.
		player_layout_set(PLAYER_LAYOUT_STANDARD);
	}
	refresh_pills();
}

// What was picked here by hand is kept ([screen] player_choice), so that it
// comes back when Whole skin is switched off again.
static void layout_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) return;
	int which = (int)(intptr_t)lv_event_get_user_data(e);
	layout_apply(which);
	config_set_int("screen", "player_choice", which);
	config_save();
}

void playerstylepage_follow_skin(const char *skin) {
	int which = PLAYER_LAYOUT_STANDARD;
	if (skin && strncmp(skin, "Nothing", 7) == 0) {
		which = LAYOUT_TURNTABLE;
	} else if (skin && strncmp(skin, "Mosaic", 6) == 0) {
		which = LAYOUT_MOSAIC;
	} else if (skin && strncmp(skin, "Glass", 5) == 0) {
		which = PLAYER_LAYOUT_POD;
	}
	layout_apply(which);
}

void playerstylepage_own_choice(void) {
	int which = config_get_int("screen", "player_choice", -100);
	if (which == -100) {
		return; // nothing picked by hand yet: what is on stays
	}
	layout_apply(which);
}

static void page_shown_cb(lv_event_t *e) {
	(void)e;
	refresh_pills(); // the skin may have changed since
}

static void backdrop_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) return;
	player_backdrop_mode_set((player_backdrop_mode_t)(intptr_t)lv_event_get_user_data(e));
	refresh_pills();
}

static void radius_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) return;
	int idx = (int)(intptr_t)lv_event_get_user_data(e);
	if (idx >= 0 && idx < 4) {
		player_art_radius_set(RADIUS_VALUES[idx]);
	}
	refresh_pills();
}

static void border_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) return;
	player_art_border_set((player_art_border_t)(intptr_t)lv_event_get_user_data(e));
	refresh_pills();
}

static void vu_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) return;
	player_vu_mode_set((int)(intptr_t)lv_event_get_user_data(e));
	refresh_pills();
}

static void dtap_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) return;
	player_double_tap_set((player_double_tap_action_t)(intptr_t)lv_event_get_user_data(e));
	refresh_pills();
}

static void cover_accent_cb(lv_event_t *e) {
	(void)e;
	player_cover_accent_set(lv_obj_has_state(cover_accent_toggle, LV_STATE_CHECKED));
}

static void format_cb(lv_event_t *e) {
	(void)e;
	player_show_format_set(lv_obj_has_state(format_toggle, LV_STATE_CHECKED));
}

static void hide_back_cb(lv_event_t *e) {
	(void)e;
	back_btn_invisible_in_player_set(lv_obj_has_state(hide_back_toggle, LV_STATE_CHECKED));
}

static void queue_pos_cb(lv_event_t *e) {
	(void)e;
	player_show_queue_pos_set(lv_obj_has_state(queue_pos_toggle, LV_STATE_CHECKED));
}

// Every choice of this page as it is on a player that has never been set up,
// which for the ones the original Sonix has is what it starts with too.
void playerstylepage_reset_defaults(void) {
	player_layout_set(PLAYER_LAYOUT_STANDARD);
	player_cover_screen_set(PLAYER_COVER_SCREEN_OFF);
	theme_set_nothing_player(THEME_NOTHING_BASIC);
	theme_set_mosaic_player(false);
	player_backdrop_mode_set(PLAYER_BACKDROP_BLUR);
	player_art_radius_set(14);
	player_art_border_set(PLAYER_ART_BORDER_NONE);
	player_cover_accent_set(false);
	player_show_format_set(true);
	player_show_queue_pos_set(true);
	player_double_tap_set(PLAYER_DOUBLE_TAP_NEXT);
	back_btn_invisible_in_player_set(false);
	player_vu_mode_set(0);
	if (!cover_accent_toggle) {
		return;
	}
	lv_obj_remove_state(cover_accent_toggle, LV_STATE_CHECKED);
	lv_obj_add_state(format_toggle, LV_STATE_CHECKED);
	lv_obj_add_state(queue_pos_toggle, LV_STATE_CHECKED);
	lv_obj_remove_state(hide_back_toggle, LV_STATE_CHECKED);
	refresh_pills();
}

static void reset_action(void *user) {
	(void)user;
	playerstylepage_reset_defaults();
}

static void reset_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) return;
	confirm_show("playerstyle_reset_confirm", "playerstyle_reset_note", "reset", reset_action, NULL);
}

// A group heading on its own row of the wrapping pill box: a thin line above
// (except for the first group) and a small caption naming the group.
static lv_obj_t *layout_group(lv_obj_t *pills, const char *key, bool line_above) {
	const theme_palette_t *p = theme();
	lv_obj_t *box = lv_obj_create(pills);
	lv_obj_remove_style_all(box);
	lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(box, 10, 0);
	lv_obj_set_flag(box, LV_OBJ_FLAG_FLEX_IN_NEW_TRACK, true);
	lv_obj_set_flag(box, LV_OBJ_FLAG_SCROLLABLE, false);
	if (line_above) {
		lv_obj_t *line = lv_obj_create(box);
		lv_obj_remove_style_all(line);
		lv_obj_set_size(line, LV_PCT(100), 1);
		lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(line, lv_color_mix(p->text_primary, p->surface, p->dark ? 70 : 90), 0);
	}
	lv_obj_t *cap = lv_label_create(box);
	lv_label_set_text(cap, tr(key));
	lv_obj_set_width(cap, LV_PCT(100));
	lv_obj_set_style_text_font(cap, &font_ui_18, 0);
	lv_obj_set_style_text_color(cap, p->text_secondary, 0);
	return box;
}

void playerstylepage_init(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(playerstylepage_screen, cfg, "Player style");

	lv_obj_t *layout_pills;
	settingsrow_pills(container, "musicsettings_player_layout", &layout_pills);
	for (int i = 0; i < LAYOUT_COUNT; i++) {
		if (i == 0) {
			layout_group(layout_pills, "playerstyle_group_any", false);
		} else if (LAYOUTS[i].layout == LAYOUT_TURNTABLE) {
			layout_group(layout_pills, "playerstyle_group_nothing", true);
		} else if (LAYOUTS[i].layout == LAYOUT_MOSAIC) {
			layout_group(layout_pills, "playerstyle_group_mosaic", true);
		} else if (LAYOUTS[i].layout == PLAYER_LAYOUT_POD) {
			layout_group(layout_pills, "playerstyle_group_glass", true);
		} else if (LAYOUTS[i].layout == LAYOUT_COVER) {
			layout_group(layout_pills, "playerstyle_group_cover", true);
		}
		layout_pill[i] = settingsrow_pill(layout_pills, LAYOUTS[i].label, LAYOUTS[i].layout, layout_cb);
	}
	lv_obj_add_event_cb(playerstylepage_screen, page_shown_cb, LV_EVENT_SCREEN_LOAD_START, NULL);


	lv_obj_t *backdrop_pills;
	settingsrow_pills(container, "Player backdrop", &backdrop_pills);
	backdrop_pill[0] = settingsrow_pill(backdrop_pills, "Blurred art", PLAYER_BACKDROP_BLUR, backdrop_cb);
	backdrop_pill[1] = settingsrow_pill(backdrop_pills, "Theme solid", PLAYER_BACKDROP_THEME, backdrop_cb);
	backdrop_pill[2] = settingsrow_pill(backdrop_pills, "Pitch black", PLAYER_BACKDROP_BLACK, backdrop_cb);

	lv_obj_t *radius_pills;
	settingsrow_pills(container, "Artwork corners", &radius_pills);
	radius_pill[0] = settingsrow_pill(radius_pills, "Sharp", 0, radius_cb);
	radius_pill[1] = settingsrow_pill(radius_pills, "8px", 1, radius_cb);
	radius_pill[2] = settingsrow_pill(radius_pills, "14px", 2, radius_cb);
	radius_pill[3] = settingsrow_pill(radius_pills, "24px", 3, radius_cb);

	lv_obj_t *border_pills;
	settingsrow_pills(container, "Artwork border", &border_pills);
	border_pill[0] = settingsrow_pill(border_pills, "Off", PLAYER_ART_BORDER_NONE, border_cb);
	border_pill[1] = settingsrow_pill(border_pills, "Theme", PLAYER_ART_BORDER_THEME, border_cb);
	border_pill[2] = settingsrow_pill(border_pills, "Accent", PLAYER_ART_BORDER_ACCENT, border_cb);

	settingsrow_toggle(container, "musicsettings_cover_accent", &cover_accent_toggle, cover_accent_cb);
	if (player_cover_accent()) {
		lv_obj_add_state(cover_accent_toggle, LV_STATE_CHECKED);
	}

	settingsrow_toggle(container, "Show format badge", &format_toggle, format_cb);
	if (player_show_format_get()) {
		lv_obj_add_state(format_toggle, LV_STATE_CHECKED);
	}

	settingsrow_toggle(container, "Show queue position", &queue_pos_toggle, queue_pos_cb);
	if (player_show_queue_pos_get()) {
		lv_obj_add_state(queue_pos_toggle, LV_STATE_CHECKED);
	}

	settingsrow_toggle(container, "playerstyle_hide_back", &hide_back_toggle, hide_back_cb);
	if (back_btn_invisible_in_player()) {
		lv_obj_add_state(hide_back_toggle, LV_STATE_CHECKED);
	}

	// The level meter over the sleeve: one choice, off or one of its shapes.
	lv_obj_t *vu_pills;
	settingsrow_pills(container, "playerstyle_vu_meter", &vu_pills);
	vu_pill[0] = settingsrow_pill(vu_pills, "playerstyle_vu_off", 0, vu_cb);
	vu_pill[1] = settingsrow_pill(vu_pills, "playerstyle_vu_bars", 1, vu_cb);
	vu_pill[2] = settingsrow_pill(vu_pills, "playerstyle_vu_dials", 2, vu_cb);
	vu_pill[3] = settingsrow_pill(vu_pills, "playerstyle_vu_spectrum", 3, vu_cb);

	lv_obj_t *dtap_pills;
	settingsrow_pills(container, "Cover double-tap", &dtap_pills);
	dtap_pill[0] = settingsrow_pill(dtap_pills, "Next", PLAYER_DOUBLE_TAP_NEXT, dtap_cb);
	dtap_pill[1] = settingsrow_pill(dtap_pills, "Play/Pause", PLAYER_DOUBLE_TAP_PLAY_PAUSE, dtap_cb);
	dtap_pill[2] = settingsrow_pill(dtap_pills, "Fav", PLAYER_DOUBLE_TAP_FAVOURITE, dtap_cb);
	dtap_pill[3] = settingsrow_pill(dtap_pills, "Off", PLAYER_DOUBLE_TAP_OFF, dtap_cb);

	settingsrow_action(container, "sound_reset_defaults", reset_cb, NULL);

	refresh_pills();
	theme_register_refresh(refresh_pills);
}
