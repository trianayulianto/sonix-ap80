#include "appearance.h"

#include <stdint.h>
#include <stdio.h>

#include "lvgl/lvgl.h"
#include "src/gui/shell/splash.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/bootlogopage.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/settings/menustylepage.h"
#include "src/gui/settings/playerstylepage.h"
#include "src/gui/settings/wallpaperpage.h"
#include "src/gui/shell/corners.h"
#include "src/gui/shell/iconpack.h"
#include "src/gui/shell/motion.h"
#include "src/gui/shell/icons.h"
#include "src/gui/settings/lookpicker.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/toast.h"
#include <string.h>
#include "src/gui/shell/theme.h"
#include "src/gui/shell/topbar.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"

lv_obj_t *appearance_screen;

static lv_obj_t *btn_accent[THEME_ACCENT_COUNT]; // the coloured circles
static lv_obj_t *accent_more_grid;               // the extra circles, hidden until opened
static lv_obj_t *accent_more_label;
static lv_obj_t *accent_more_icon;
static lv_obj_t *accent_card_obj;  // the whole accent card, faded under a skin with its own accent
static lv_obj_t *accent_skin_note; // says why
static lv_obj_t *tint_toggle;
static lv_obj_t *hue_slider;
static lv_obj_t *hue_val_label;
static lv_obj_t *sat_slider;
static lv_obj_t *sat_val_label;
static lv_obj_t *text_size_pill[2]; // normal / large
// The accent's hue spread over the backgrounds and cards. theme_set_dynamic_tint
// repaints the interface itself, including this page.
static bool appearance_czech(void) {
	const char *l = lang_current();
	return l && strncmp(l, "\xC4\x8C" "e", 3) == 0; // "Čeština"
}

static void sync_tint_toggle(void) {
	if (!tint_toggle) return;
	if (theme_dynamic_tint()) {
		lv_obj_add_state(tint_toggle, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(tint_toggle, LV_STATE_CHECKED);
	}
}

static void refresh_nothing_toggle(void); // the Nothing preset's switch, below
static void refresh_text_toggle(void);

// Settings -> Appearance -> Theme: one row for the whole palette. A tap opens
// the list of Sonix's own dark and light, the colour themes and the skins on
// the card, each painted in its own colours.
static lv_obj_t *theme_value;

static void refresh_theme_row(void) {
	if (theme_value) {
		lv_label_set_text(theme_value, lookpicker_theme_name());
	}
}

static void dynamic_tint_cb(lv_event_t *e) {
	(void)e;
	bool on = lv_obj_has_state(tint_toggle, LV_STATE_CHECKED);
	bool had_skin = theme_get_skin() >= 0;
	theme_set_dynamic_tint(on); // switches a Compas skin off
	if (on && had_skin) toast_success(appearance_czech() ? "Skin vypnut" : "Skin turned off");
	refresh_theme_row();
	refresh_nothing_toggle();
}

// Settings -> Appearance -> Font: a tap steps through the built-in font and
// every font in resource/fonts/custom, applied at once.
static lv_obj_t *font_value;

static void refresh_font_row(void) {
	if (!font_value) return;
	const char *cur = fonts_get_custom();
	lv_label_set_text(font_value, cur[0] ? theme_shown_name(cur) : "MiSans");
}

static void font_picked(void) {
	refresh_font_row();
	refresh_nothing_toggle();
}

// A tap opens the list of fonts, each drawn in its own face.
static void font_next_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	lookpicker_fonts(appearance_czech() ? "P\xC3\xADsmo" : "Font", font_picked);
}

// Settings -> Appearance -> Icons: a tap steps through the built-in icons and
// every pack in resource/icons.
static lv_obj_t *iconpack_value;

static void refresh_iconpack_row(void) {
	if (!iconpack_value) return;
	const char *cur = iconpack_current();
	lv_label_set_text(iconpack_value, cur[0] ? theme_shown_name(cur) : "Sonix");
}

static void iconpack_picked(void) {
	refresh_iconpack_row();
	refresh_nothing_toggle();
}

// A tap opens the list of packs, each shown as a strip of its icons.
static void iconpack_next_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	lookpicker_icons(appearance_czech() ? "Ikony" : "Icons", iconpack_picked);
}

static void refresh_text_size_pills(void) {
	int active = fonts_large_text() ? FONTS_TEXT_LARGE : FONTS_TEXT_NORMAL;
	for (int i = 0; i < 2; i++) {
		settingsrow_pill_active(text_size_pill[i], i == active);
	}
}

// Applied at once, on every page: see fonts_set_large_text().
static void text_size_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	int size = (int)(intptr_t)lv_event_get_user_data(e);
	if (!fonts_set_large_text(size == FONTS_TEXT_LARGE)) {
		return;
	}
	config_set_int("ui", "text_size", size);
	config_save();
	refresh_text_size_pills();
}

// Whole skin: one switch that makes the theme row dress the whole player, not
// only its colours. While it is on, every theme picked brings its own font and
// icons with it: the two Nothing skins the dot-matrix font and the Nothing icon
// pack of the same name, any other skin an icon pack or a font of its own name
// when the card has one, and Sonix's own themes the built-in font and icons,
// which is the original Sonix look. Off, a theme only changes the colours and
// the font and icons stay as they were chosen below.
#define NOTHING_SKIN "Nothing"
#define NOTHING_SKIN_LIGHT "Nothing Light"
#define NOTHING_FONT "Nothing Dot"
// Glass brings the icon pack of its name and no font: the rest of its whole
// look is the glass menu, Now Playing page and control centre.
#define GLASS_SKIN "Glass"
#define GLASS_SKIN_LIGHT "Glass Light"

static bool skin_name_is_glass(const char *skin) {
	return strcmp(skin, GLASS_SKIN) == 0 || strcmp(skin, GLASS_SKIN_LIGHT) == 0;
}

static lv_obj_t *whole_toggle;

// Until the switch has been touched it reads as on for a player that already
// wears the complete Nothing look (the old "Nothing preset" switch).
static bool whole_skin_on(void) {
	int idx = theme_get_skin();
	const char *skin = idx >= 0 ? theme_skin_name(idx) : "";
	bool nothing = strcmp(skin, NOTHING_SKIN) == 0 || strcmp(skin, NOTHING_SKIN_LIGHT) == 0;
	bool dressed = nothing && strcmp(fonts_get_custom(), NOTHING_FONT) == 0 && strcmp(iconpack_current(), skin) == 0;
	return config_get_int("ui", "whole_skin", dressed || skin_name_is_glass(skin) ? 1 : 0) != 0;
}

static bool have_iconpack(const char *name) {
	int n = iconpack_count();
	for (int i = 0; i < n; i++) {
		if (strcmp(iconpack_name(i), name) == 0) return true;
	}
	return false;
}

static bool have_font(const char *name) {
	int n = fonts_custom_count();
	for (int i = 0; i < n; i++) {
		if (strcmp(fonts_custom_name(i), name) == 0) return true;
	}
	return false;
}

static bool have_skin(const char *name) {
	int n = theme_skin_count();
	for (int i = 0; i < n; i++) {
		if (strcmp(theme_skin_name(i), name) == 0) return true;
	}
	return false;
}

// The pack or font a skin brings: one of its own name or, for "<name> Light",
// the one named "<name>" (one pack and font serve both, as for Mosaic).
// Empty when there is none.
static void skin_asset(const char *skin, bool (*have)(const char *), char *out, size_t cap) {
	out[0] = '\0';
	if (have(skin)) {
		snprintf(out, cap, "%s", skin);
		return;
	}
	size_t n = strlen(skin);
	const char *suffix = " Light";
	size_t k = strlen(suffix);
	if (n > k && strcmp(skin + n - k, suffix) == 0) {
		char base[64];
		snprintf(base, sizeof(base), "%.*s", (int)(n - k), skin);
		if (have(base)) {
			snprintf(out, cap, "%s", base);
		}
	}
}

// Whether the theme now on has a whole look to give, more than its colours:
// Sonix's own dark and light (the built-in font and icons), the Nothing skins,
// and any skin the card holds an icon pack or a font of the same name for. The
// colour themes and the other skins are colours only.
// For the theme list (lookpicker.c): which of the skins on the card have a
// whole look, flags[i] for skin i. The pack and font folders are read once
// here, not once per skin.
void appearance_skins_whole_look(bool *flags, int n) {
	static char packs[ICONPACK_MAX][64];
	static char fonts[FONTS_CUSTOM_MAX][64];
	int np = iconpack_count(), nf = fonts_custom_count();
	if (np > ICONPACK_MAX) np = ICONPACK_MAX;
	if (nf > FONTS_CUSTOM_MAX) nf = FONTS_CUSTOM_MAX;
	for (int i = 0; i < np; i++) snprintf(packs[i], sizeof(packs[i]), "%s", iconpack_name(i));
	for (int i = 0; i < nf; i++) snprintf(fonts[i], sizeof(fonts[i]), "%s", fonts_custom_name(i));
	bool nothing_font = false;
	for (int i = 0; i < nf; i++) nothing_font |= strcmp(fonts[i], NOTHING_FONT) == 0;
	for (int s = 0; s < n && s < theme_skin_count(); s++) {
		const char *skin = theme_skin_name(s);
		char base[64];
		snprintf(base, sizeof(base), "%s", skin);
		size_t len = strlen(base), k = strlen(" Light");
		if (len > k && strcmp(base + len - k, " Light") == 0) base[len - k] = '\0';
		bool on = (strcmp(skin, NOTHING_SKIN) == 0 || strcmp(skin, NOTHING_SKIN_LIGHT) == 0) && nothing_font;
		on = on || skin_name_is_glass(skin);
		for (int i = 0; i < np && !on; i++) on = strcmp(packs[i], skin) == 0 || strcmp(packs[i], base) == 0;
		for (int i = 0; i < nf && !on; i++) on = strcmp(fonts[i], skin) == 0 || strcmp(fonts[i], base) == 0;
		flags[s] = on;
	}
}

static bool theme_has_whole_look(void) {
	int idx = theme_get_skin();
	if (idx < 0) {
		int preset = theme_get_preset();
		return preset == 0 || strcmp(theme_preset_name(preset), "Light") == 0;
	}
	char skin[64];
	snprintf(skin, sizeof(skin), "%s", theme_skin_name(idx));
	bool nothing = strcmp(skin, NOTHING_SKIN) == 0 || strcmp(skin, NOTHING_SKIN_LIGHT) == 0;
	char pack[64], font[64];
	skin_asset(skin, have_iconpack, pack, sizeof(pack));
	skin_asset(skin, have_font, font, sizeof(font));
	return pack[0] || font[0] || (nothing && have_font(NOTHING_FONT)) || skin_name_is_glass(skin);
}

// The font and the icons that belong to the theme now on. Copies of the names:
// the lists are rescanned on the way. A theme that is colours only brings
// nothing, and only takes off what a whole skin had put on (the dot-matrix
// font, an icon pack or a font named after a skin): a font or a pack chosen by
// hand stays.
static void apply_whole_skin(void) {
	char skin[64] = "", font[64] = "", pack[64] = "";
	int idx = theme_get_skin();
	if (!theme_has_whole_look()) {
		snprintf(font, sizeof(font), "%s", fonts_get_custom());
		snprintf(pack, sizeof(pack), "%s", iconpack_current());
		if (strcmp(font, NOTHING_FONT) == 0 || have_skin(font)) font[0] = '\0';
		if (have_skin(pack)) pack[0] = '\0';
	} else if (idx >= 0) {
		snprintf(skin, sizeof(skin), "%s", theme_skin_name(idx));
		bool nothing = strcmp(skin, NOTHING_SKIN) == 0 || strcmp(skin, NOTHING_SKIN_LIGHT) == 0;
		skin_asset(skin, have_iconpack, pack, sizeof(pack));
		playerstylepage_follow_skin(skin);
		if (nothing && have_font(NOTHING_FONT)) {
			snprintf(font, sizeof(font), "%s", NOTHING_FONT);
		} else {
			skin_asset(skin, have_font, font, sizeof(font));
		}
	}
	if (strcmp(fonts_get_custom(), font) != 0) {
		fonts_custom_count();
		fonts_set_custom(font);
	}
	if (strcmp(iconpack_current(), pack) != 0) {
		iconpack_count();
		iconpack_set(pack);
	}
}

static void refresh_font_row(void);
static void refresh_iconpack_row(void);

// On only where the theme has a whole look. On a theme that is colours only
// the switch reads off and dimmed, whatever is stored; dimmed and not
// LV_STATE_DISABLED, so that a tap can still say why.
static void refresh_nothing_toggle(void) {
	if (!whole_toggle) return;
	bool has = theme_has_whole_look();
	if (has && whole_skin_on()) {
		lv_obj_add_state(whole_toggle, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(whole_toggle, LV_STATE_CHECKED);
	}
	lv_obj_set_style_opa(whole_toggle, has ? LV_OPA_COVER : LV_OPA_40, 0);
	refresh_text_toggle();
}

// What a whole skin can do beyond colours, font and icons: one switch each,
// right under "Whole skin", and only there while the skin now on has it. A skin
// with a feature of its own adds a line to SKIN_EXTRAS; nothing else changes.
typedef struct {
	const char *name_cz, *name_en;
	const char *note_cz, *note_en;
	bool (*offered)(void);	// the skin now on has it (and Whole skin is on)
	bool (*get)(void);		// the stored choice
	void (*set)(bool on);
} skin_extra_t;

static bool glass_extras_wanted(void) { return theme_glass_menu_wanted() || theme_glass_panel_wanted(); }

static void glass_extras_set(bool on) {
	theme_set_glass_menu(on);
	theme_set_glass_panel(on);
}

static const skin_extra_t SKIN_EXTRAS[] = {
	// Mosaic: its pages as large words and plain lines instead of tiles and cards.
	{"Textov\xC3\xBD vzhled", "Text look", "Slova m\xC3\xADsto dla\xC5\xBE" "dic, \xC5\x99\xC3\xA1" "dky bez karet.",
	 "Words instead of tiles, lines without cards.", theme_flat_tiles, theme_text_menu_wanted, theme_set_text_menu},
	// Not a Thing: the control centre (swipe down from the top) in dots.
	{"Te\xC4\x8Dkov\xC3\xA9 ovl\xC3\xA1" "dac\xC3\xAD centrum", "Dotted control centre",
	 "Ikony, n\xC3\xA1zev a jas z te\xC4\x8D" "ek.", "Icons, title and brightness made of dots.",
	 theme_nothing_dressed, theme_dot_panel_wanted, theme_set_dot_panel},
	// Glass: the tiled pages as frosted tiles on a soft field of colour, and the
	// control centre (swipe down from the top) in frosted cards; one switch.
	{"Sklen\xC4\x9Bn\xC3\xA9 menu a ovl\xC3\xA1" "dac\xC3\xAD centrum", "Glass menu and control centre",
	 "Pr\xC5\xAFhledn\xC3\xA9 dla\xC5\xBE" "dice a sklen\xC4\x9Bn\xC3\xA9 ovl\xC3\xA1" "dac\xC3\xAD centrum.",
	 "Frosted tiles and a frosted control centre.", theme_glass_dressed, glass_extras_wanted, glass_extras_set},
};
#define SKIN_EXTRA_COUNT ((int)(sizeof(SKIN_EXTRAS) / sizeof(SKIN_EXTRAS[0])))

static lv_obj_t *extra_card[SKIN_EXTRA_COUNT];
static lv_obj_t *extra_toggle[SKIN_EXTRA_COUNT];
static lv_obj_t *extra_note[SKIN_EXTRA_COUNT];


static void refresh_text_toggle(void) {
	for (int i = 0; i < SKIN_EXTRA_COUNT; i++) {
		if (!extra_toggle[i]) continue;
		bool has = SKIN_EXTRAS[i].offered() && whole_skin_on();
		if (has && SKIN_EXTRAS[i].get()) {
			lv_obj_add_state(extra_toggle[i], LV_STATE_CHECKED);
		} else {
			lv_obj_remove_state(extra_toggle[i], LV_STATE_CHECKED);
		}
		lv_obj_set_hidden(extra_card[i], !has);
		if (extra_note[i]) lv_obj_set_hidden(extra_note[i], !has);
	}
}

static void skin_extra_cb(lv_event_t *e) {
	lv_obj_t *toggle = lv_event_get_target(e);
	for (int i = 0; i < SKIN_EXTRA_COUNT; i++) {
		if (extra_toggle[i] != toggle) continue;
		if (!SKIN_EXTRAS[i].offered()) {
			lv_obj_remove_state(toggle, LV_STATE_CHECKED);
			return;
		}
		SKIN_EXTRAS[i].set(lv_obj_has_state(toggle, LV_STATE_CHECKED));
		return;
	}
}

static void whole_toggle_cb(lv_event_t *e) {
	(void)e;
	if (!theme_has_whole_look()) {
		// Nothing to switch here: the stored choice stays for the themes that
		// do have a whole look.
		lv_obj_remove_state(whole_toggle, LV_STATE_CHECKED);
		toast_plain(appearance_czech() ? "Tento motiv m\xC3\xA1 jen barvy" : "This theme has colours only");
		return;
	}
	bool on = lv_obj_has_state(whole_toggle, LV_STATE_CHECKED);
	config_set_int("ui", "whole_skin", on ? 1 : 0);
	config_save();
	if (on) {
		theme_batch_begin();
		apply_whole_skin();
		theme_batch_end();
		toast_success(appearance_czech() ? "Cel\xC3\xBD skin: barvy, p\xC3\xADsmo a ikony" : "Whole skin: colours, font and icons");
	} else {
		playerstylepage_own_choice();
	}
	// Switched off, nothing above repaints, so the glass pages of the Glass
	// skins are put on and taken off here.
	int idx = theme_get_skin();
	if (idx >= 0 && skin_name_is_glass(theme_skin_name(idx))) {
		theme_look_changed();
	}
	refresh_font_row();
	refresh_iconpack_row();
	refresh_text_toggle();
}


static lv_obj_t *motion_toggle;

static void motion_toggle_cb(lv_event_t *e) {
	(void)e;
	motion_set_enabled(lv_obj_has_state(motion_toggle, LV_STATE_CHECKED));
	player_motion_refresh();
}

static lv_obj_t *splash_value;
static lv_obj_t *splash_toggle;

// The one shown when they do not take turns, in splash.c's order.
static void refresh_splash_row(void) {
	static const char *const cs[] = {"Dlaždice", "Deska", "Minimal", "SonixOS"};
	static const char *const en[] = {"Tile", "Record", "Minimal", "SonixOS"};
	int s = (int)config_get_int("ui", "splash_style", 0);
	if (s < 0 || s >= SPLASH_STYLES) {
		s = 0;
	}
	bool random = config_get_bool("ui", "splash_random", true);
	if (random) {
		lv_label_set_text(splash_value, appearance_czech() ? "Náhodně" : "Random");
	} else {
		lv_label_set_text(splash_value, (appearance_czech() ? cs : en)[s]);
	}
	if (random) {
		lv_obj_add_state(splash_toggle, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(splash_toggle, LV_STATE_CHECKED);
	}
}

static void splash_toggle_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("ui", "splash_random", lv_obj_has_state(splash_toggle, LV_STATE_CHECKED));
	config_save();
	refresh_splash_row();
}

// A tap picks the next one and makes it the only one.
static void splash_next_cb(lv_event_t *e) {
	(void)e;
	int s = (int)config_get_int("ui", "splash_style", 0);
	if (!config_get_bool("ui", "splash_random", true)) {
		s = (s + 1) % SPLASH_STYLES;
	}
	config_set_int("ui", "splash_style", s);
	config_set_bool("ui", "splash_random", false);
	config_save();
	refresh_splash_row();
}

// The active circle wears a ring in the text colour; the rest sit flat.
static void refresh_accent_buttons(void) {
	bool has_override = theme_has_custom_accent();
	bool has_hue = theme_has_custom_hue();
	int active_accent = theme_get_accent();
	bool owned = theme_skin_owns_accent();
	for (int i = 0; i < THEME_ACCENT_COUNT; i++) {
		if (!btn_accent[i]) {
			continue;
		}
		lv_obj_set_style_bg_color(btn_accent[i], theme_accent_preset(i), 0);
		if (has_override && !has_hue && !owned && i == active_accent) {
			lv_obj_set_style_border_width(btn_accent[i], 3, 0);
			lv_obj_set_style_border_color(btn_accent[i], theme()->text_primary, 0);
			lv_obj_set_style_border_opa(btn_accent[i], LV_OPA_COVER, 0);
		} else {
			lv_obj_set_style_border_width(btn_accent[i], 0, 0);
		}
	}

	// A skin with an accent of its own ignores this choice: the card fades and
	// its circles and sliders stop taking taps.
	if (accent_card_obj) {
		lv_obj_set_style_opa(accent_card_obj, owned ? LV_OPA_50 : LV_OPA_COVER, 0);
	}
	lv_obj_t *const sliders[] = {hue_slider, sat_slider};
	for (int i = 0; i < THEME_ACCENT_COUNT + 2; i++) {
		lv_obj_t *o = i < THEME_ACCENT_COUNT ? btn_accent[i] : sliders[i - THEME_ACCENT_COUNT];
		if (!o) {
			continue;
		}
		if (owned) {
			lv_obj_add_state(o, LV_STATE_DISABLED);
		} else {
			lv_obj_remove_state(o, LV_STATE_DISABLED);
		}
	}
	if (accent_skin_note) {
		lv_obj_set_hidden(accent_skin_note, !owned);
	}

	int h = 0, s = 85;
	theme_get_active_accent_hs(&h, &s);
	char buf[16];

	if (hue_slider) {
		lv_slider_set_value(hue_slider, h, LV_ANIM_OFF);
		theme_apply_slider_knob(hue_slider);
	}
	if (hue_val_label) {
		snprintf(buf, sizeof(buf), "%d\xC2\xB0", h);
		lv_label_set_text(hue_val_label, buf);
	}
	if (sat_slider) {
		lv_slider_set_value(sat_slider, s, LV_ANIM_OFF);
		theme_apply_slider_knob(sat_slider);
	}
	if (sat_val_label) {
		snprintf(buf, sizeof(buf), "%d%%", s);
		lv_label_set_text(sat_val_label, buf);
	}
}

static void accent_pick_cb(lv_event_t *e) {
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	theme_set_accent(index);
	refresh_accent_buttons();
}

static lv_obj_t *make_accent_circle(lv_obj_t *parent, int index) {
	lv_obj_t *btn = lv_btn_create(parent);
	lv_obj_set_size(btn, 40, 40);
	lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_bg_color(btn, theme_accent_preset(index), 0);
	lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
	lv_obj_add_event_cb(btn, accent_pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);
	return btn;
}

// The extra circles open and close under the first row; the button under
// them says which way it goes.
static void accent_more_show(bool open) {
	if (!accent_more_grid) {
		return;
	}
	lv_obj_set_hidden(accent_more_grid, !open);
	lv_label_set_text(accent_more_label, tr(open ? "appearance_fewer_colours" : "appearance_more_colours"));
	lv_image_set_src(accent_more_icon, open ? &icon_chevron_up : &icon_chevron_down);
}

static void accent_more_cb(lv_event_t *e) {
	(void)e;
	accent_more_show(lv_obj_is_hidden(accent_more_grid));
}

static void make_accent_more(lv_obj_t *card) {
	accent_more_grid = lv_obj_create(card);
	lv_obj_set_size(accent_more_grid, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(accent_more_grid, 0, 0);
	lv_obj_set_style_border_width(accent_more_grid, 0, 0);
	lv_obj_set_style_pad_all(accent_more_grid, 0, 0);
	lv_obj_set_style_pad_row(accent_more_grid, 14, 0);
	lv_obj_set_event_bubble(accent_more_grid, true);
	lv_obj_set_scrollable(accent_more_grid, false);
	lv_obj_set_flex_flow(accent_more_grid, LV_FLEX_FLOW_COLUMN);
	// Rows of the same width as the first one, so the circles line up under it.
	lv_obj_t *row = NULL;
	for (int i = THEME_ACCENT_ROW; i < THEME_ACCENT_COUNT; i++) {
		if ((i - THEME_ACCENT_ROW) % THEME_ACCENT_ROW == 0) {
			row = lv_obj_create(accent_more_grid);
			lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
			lv_obj_set_style_bg_opa(row, 0, 0);
			lv_obj_set_style_border_width(row, 0, 0);
			lv_obj_set_style_pad_all(row, 0, 0);
			lv_obj_set_scrollable(row, false);
			lv_obj_set_event_bubble(row, true);
			lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
			lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		}
		btn_accent[i] = make_accent_circle(row, i);
	}

	lv_obj_t *btn = lv_btn_create(card);
	lv_obj_set_size(btn, lv_pct(100), 48);
	lv_obj_set_style_radius(btn, 24, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_add_style(btn, &theme_style_card_pressed, 0);
	lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(btn, 8, 0);
	lv_obj_add_event_cb(btn, accent_more_cb, LV_EVENT_CLICKED, NULL);
	accent_more_label = lv_label_create(btn);
	lv_obj_add_style(accent_more_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(accent_more_label, &font_ui_20, 0);
	accent_more_icon = lv_image_create(btn);
	lv_obj_add_style(accent_more_icon, &theme_style_icon, 0);

	// Open from the start when the colour in use is one of the extra ones.
	accent_more_show(theme_has_custom_accent() && !theme_has_custom_hue() &&
					 theme_get_accent() >= THEME_ACCENT_ROW);
}

static void hue_slider_cb(lv_event_t *e) {
	(void)e;
	if (!hue_slider) {
		return;
	}
	theme_set_custom_accent_hue((int)lv_slider_get_value(hue_slider));
}

static void sat_slider_cb(lv_event_t *e) {
	(void)e;
	if (!sat_slider) {
		return;
	}
	theme_set_custom_accent_saturation((int)lv_slider_get_value(sat_slider));
}

static void hs_slider_released_cb(lv_event_t *e) {
	(void)e;
	theme_commit_custom_accent();
}

static lv_obj_t *make_hs_slider(lv_obj_t *card, const char *title, int min_v, int max_v,
								lv_obj_t **val_label_out, lv_event_cb_t change_cb) {
	lv_obj_t *hdr = lv_obj_create(card);
	lv_obj_set_size(hdr, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(hdr, 0, 0);
	lv_obj_set_style_border_width(hdr, 0, 0);
	lv_obj_set_style_pad_all(hdr, 0, 0);
	lv_obj_set_scrollable(hdr, false);
	lv_obj_set_clickable(hdr, false);
	lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	lv_obj_t *lbl = lv_label_create(hdr);
	lv_label_set_text(lbl, title);
	lv_obj_add_style(lbl, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(lbl, &font_ui_20, 0);

	lv_obj_t *val = lv_label_create(hdr);
	lv_label_set_text(val, "");
	lv_obj_add_style(val, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(val, &font_ui_20, 0);
	if (val_label_out) {
		*val_label_out = val;
	}

	// Dedicated 56 px touch wrapper so LVGL's parent bounding box never clips
	// the slider's extended touch target. 20 px horizontal padding keeps the
	// 34 px knob + shadow unclipped at 0% and 100%, and event bubbling preserves
	// swipe-back/scroll gestures around the slider.
	lv_obj_t *wrap = lv_obj_create(card);
	lv_obj_set_size(wrap, lv_pct(100), 56);
	lv_obj_set_style_bg_opa(wrap, 0, 0);
	lv_obj_set_style_border_width(wrap, 0, 0);
	lv_obj_set_style_pad_ver(wrap, 0, 0);
	lv_obj_set_style_pad_hor(wrap, 20, 0);
	lv_obj_set_scrollable(wrap, false);
	lv_obj_set_event_bubble(wrap, true);

	lv_obj_t *s = lv_slider_create(wrap);
	lv_obj_set_width(s, lv_pct(100));
	lv_obj_set_height(s, 14);
	lv_obj_center(s);
	lv_slider_set_range(s, min_v, max_v);
	lv_obj_add_style(s, &theme_style_slider_track, LV_PART_MAIN);
	lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
	lv_obj_add_style(s, &theme_style_accent_bg, LV_PART_INDICATOR);
	lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
	lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
	theme_apply_slider_knob(s);
	lv_obj_set_style_pad_all(s, 10, LV_PART_KNOB);
	lv_obj_set_style_shadow_width(s, 8, LV_PART_KNOB);
	lv_obj_set_style_shadow_opa(s, LV_OPA_30, LV_PART_KNOB);
	lv_obj_set_style_shadow_color(s, lv_color_black(), LV_PART_KNOB);
	lv_obj_set_style_shadow_offset_y(s, 1, LV_PART_KNOB);
	lv_obj_set_ext_click_area(s, 28);
	lv_obj_add_event_cb(s, change_cb, LV_EVENT_VALUE_CHANGED, NULL);
	lv_obj_add_event_cb(s, hs_slider_released_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(s, hs_slider_released_cb, LV_EVENT_PRESS_LOST, NULL);
	return s;
}

// The page's own widgets after the palette moved, whoever moved it.
static void refresh_theme_widgets(void) {
	refresh_theme_row();
	sync_tint_toggle();
	refresh_nothing_toggle();
}

static void theme_picked(void) {
	if (whole_skin_on()) {
		apply_whole_skin();
		// Every theme stepped to brings its player along, a plain one the
		// standard player.
		int idx = theme_get_skin();
		playerstylepage_follow_skin(idx >= 0 && theme_has_whole_look() ? theme_skin_name(idx) : "");
		refresh_font_row();
		refresh_iconpack_row();
	}
	refresh_theme_widgets();
	refresh_iconpack_row();
	refresh_accent_buttons();
}

// The arrows either side of the theme's name: the one before or after, in the
// list's order.
static void theme_step_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	bool had_tint = theme_dynamic_tint();
	theme_batch_begin(); // colours, font and icons: one repaint for the three
	lookpicker_theme_step((int)(intptr_t)lv_event_get_user_data(e));
	theme_picked();
	theme_batch_end();
	if (had_tint && !theme_dynamic_tint()) {
		toast_success(appearance_czech() ? "Dynamický odstín vypnut" : "Dynamic tint turned off");
	}
}

static lv_obj_t *make_step_button(lv_obj_t *parent, const lv_image_dsc_t *icon, int dir) {
	lv_obj_t *btn = lv_btn_create(parent);
	lv_obj_set_size(btn, 64, 64);
	lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_add_style(btn, &theme_style_card_pressed, 0); // a shade off the card it sits on
	lv_obj_add_event_cb(btn, theme_step_cb, LV_EVENT_CLICKED, (void *)(intptr_t)dir);
	lv_obj_t *img = lv_image_create(btn);
	lv_image_set_src(img, icon);
	lv_obj_add_style(img, &theme_style_icon, 0);
	lv_obj_center(img);
	return btn;
}

static void theme_open_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	lookpicker_themes(tr("appearance_theme"), theme_picked);
}

// A card with a name on top and a row of choices under it.
static lv_obj_t *make_choice_card(lv_obj_t *container, const char *title, int gap, lv_flex_flow_t flow,
								  lv_flex_align_t main_align, lv_obj_t **card_out) {
	lv_obj_t *card = lv_obj_create(container);
	lv_obj_set_width(card, lv_pct(100));
	lv_obj_set_height(card, LV_SIZE_CONTENT);
	lv_obj_add_style(card, &theme_style_card, 0);
	theme_flat_row(card);
	lv_obj_set_style_radius(card, 12, 0);
	lv_obj_set_style_border_width(card, 0, 0);
	lv_obj_set_style_shadow_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 20, 0);
	lv_obj_set_style_pad_gap(card, 18, 0);
	lv_obj_set_scrollable(card, false);
	lv_obj_set_event_bubble(card, true);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	lv_obj_t *name = lv_label_create(card);
	lv_label_set_text(name, tr(title));
	lv_obj_add_style(name, &theme_style_text, 0);
	lv_obj_set_style_text_font(name, &font_ui_24, 0);

	lv_obj_t *row = lv_obj_create(card);
	lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(row, 0, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_pad_all(row, 0, 0);
	lv_obj_set_style_pad_gap(row, gap, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_flex_flow(row, flow);
	lv_obj_set_flex_align(row, main_align, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
	if (card_out) {
		*card_out = card;
	}
	return row;
}

static lv_obj_t *add_note(lv_obj_t *container, const char *text) {
	lv_obj_t *note = lv_label_create(container);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(note, lv_pct(100));
	lv_obj_add_style(note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(note, &font_ui_22, 0);
	lv_label_set_text(note, text);
	return note;
}

static void refresh_splash_row(void);
static void refresh_accent_buttons(void);
static void refresh_theme_widgets(void);

// The look of a player that has never been set up: Sonix's dark theme with its
// own accent, font, icons and wallpaper, the skins' extras as they start, and
// the two style pages as they start. Only what the Appearance pages hold is
// written; every other setting, and every account, is left alone.
static void reset_look_action(void *user) {
	(void)user;
	theme_batch_begin();
	theme_set_dynamic_tint(false);
	theme_set_accent(0);
	theme_set_preset(0); // out of a skin, and off an accent chosen by hand
	config_set("ui", "whole_skin", ""); // not chosen yet, as on a new player

	bool wallpaper_moved = theme_get_wallpaper_path()[0] || theme_get_wallpaper_scale() != 100 ||
						   theme_get_wallpaper_pan_x() != 0 || theme_get_wallpaper_pan_y() != 0;
	theme_set_wallpaper_transform(100, 0, 0);
	theme_set_wallpaper_opacity(30);
	if (wallpaper_moved && !theme_set_wallpaper_file("", lv_display_get_horizontal_resolution(NULL),
													 lv_display_get_vertical_resolution(NULL))) {
		// No picture comes with the theme: none is shown, and the choice is
		// forgotten all the same.
		theme_apply_wallpaper_pixels(NULL, 0, 0, "");
	}

	if (fonts_get_custom()[0]) {
		fonts_custom_count();
		fonts_set_custom("");
	}
	if (iconpack_current()[0]) {
		iconpack_count();
		iconpack_set("");
	}
	fonts_set_large_text(false);
	config_set_int("ui", "text_size", FONTS_TEXT_NORMAL);

	theme_set_text_menu(false);
	theme_set_dot_panel(false);
	theme_set_nothing_player(THEME_NOTHING_BASIC);
	theme_set_glass_menu(true);
	theme_set_glass_panel(true);

	menustylepage_reset_defaults();
	playerstylepage_reset_defaults();

	motion_set_enabled(true);
	player_motion_refresh();
	config_set_int("ui", "splash_style", 0);
	config_set_bool("ui", "splash_random", true);
	config_save();
	theme_batch_end();

	lv_obj_add_state(motion_toggle, LV_STATE_CHECKED);
	refresh_theme_widgets();
	refresh_font_row();
	refresh_iconpack_row();
	refresh_text_size_pills();
	refresh_accent_buttons();
	refresh_splash_row();
	toast_success(tr("appearance_reset_done"));
}

static void reset_look_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	confirm_show("appearance_reset_confirm", "appearance_reset_note", "reset", reset_look_action, NULL);
}

// Four groups, each under its heading, in the order one sets a look up: the
// theme and its colours, the letters and pictures, how the player and the menus
// are built, and last the wallpaper and what shows while the player starts.
void appearance_init(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(appearance_screen, cfg, "appearance");
	bool cz = appearance_czech();

	// ---- Theme and colours -------------------------------------------------
	settingsrow_heading(container, cz ? "Motiv a barvy" : "Theme and colours");

	// One row for the whole palette: Sonix dark and light, the colour themes
	// (from SonixOS HUE) and the Compas skins from <resource>/themes.
	// The name between two arrows that step through them, and the whole list
	// behind a row of its own so that the page stays short.
	lv_obj_t *theme_row = make_choice_card(container, "appearance_theme", 10, LV_FLEX_FLOW_ROW,
										   LV_FLEX_ALIGN_SPACE_BETWEEN, NULL);
	lv_obj_set_flex_align(theme_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	make_step_button(theme_row, &icon_chevron_left, -1);
	theme_value = lv_label_create(theme_row);
	lv_obj_set_flex_grow(theme_value, 1);
	lv_label_set_long_mode(theme_value, LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_align(theme_value, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(theme_value, &theme_style_text, 0);
	lv_obj_set_style_text_font(theme_value, &font_ui_24, 0);
	make_step_button(theme_row, &icon_chevron_right, 1);
	refresh_theme_row();
	settingsrow_add(container, cz ? "Výběr motivu" : "Theme selector", NULL, theme_open_cb, NULL);

	// One switch for the whole look: with it on, a theme brings its font and
	// icons along (Nothing its own, Sonix the built-in ones).
	settingsrow_toggle(container, cz ? "Cel\xC3\xBD skin" : "Whole skin", &whole_toggle, whole_toggle_cb);
	refresh_nothing_toggle();
	add_note(container, cz ? "Motiv zm\xC4\x9Bn\xC3\xAD i p\xC3\xADsmo a ikony, ne jen barvy."
						   : "A theme also changes the font and icons, not just the colours.");
	// What the skin now on brings beyond that: one switch, shown only for it.
	for (int i = 0; i < SKIN_EXTRA_COUNT; i++) {
		extra_card[i] = settingsrow_toggle(container, cz ? SKIN_EXTRAS[i].name_cz : SKIN_EXTRAS[i].name_en, &extra_toggle[i], skin_extra_cb);
		const char *note = cz ? SKIN_EXTRAS[i].note_cz : SKIN_EXTRAS[i].note_en;
		extra_note[i] = note && note[0] ? add_note(container, note) : NULL;
	}
	refresh_text_toggle();

	// The accent colour, as a row of coloured circles with more of them a tap
	// away, and any colour at all under them: hue and saturation (from
	// SonixOS HUE).
	lv_obj_t *accent_card;
	lv_obj_t *accent_row = make_choice_card(container, "appearance_accent_colour", 14, LV_FLEX_FLOW_ROW,
											LV_FLEX_ALIGN_SPACE_BETWEEN, &accent_card);
	for (int i = 0; i < THEME_ACCENT_ROW; i++) {
		btn_accent[i] = make_accent_circle(accent_row, i);
	}
	make_accent_more(accent_card);
	accent_card_obj = accent_card;
	hue_slider = make_hs_slider(accent_card, cz ? "Vlastní odstín" : "Custom hue", 0, 359, &hue_val_label,
								hue_slider_cb);
	sat_slider = make_hs_slider(accent_card, cz ? "Vlastní sytost" : "Custom saturation", 0, 100, &sat_val_label,
								sat_slider_cb);

	accent_skin_note = add_note(container, tr("appearance_accent_skin_owns"));
	refresh_accent_buttons();

	// Straight under the accent, because it is what the tint is made from: the
	// same hue carried across the backgrounds, the cards and the status bar.
	settingsrow_toggle(container, "appearance_dynamic_tint", &tint_toggle, dynamic_tint_cb);
	sync_tint_toggle();
	char tint_text[400];
	snprintf(tint_text, sizeof(tint_text), "%s %s", tr("appearance_dynamic_tint_note"),
			 cz ? "Nejde spolu se skinem." : "Not together with a skin.");
	add_note(container, tint_text);

	// ---- Font and icons ----------------------------------------------------
	settingsrow_heading(container, cz ? "Písmo a ikony" : "Font and icons");
	settingsrow_add(container, cz ? "P\xC3\xADsmo" : "Font", &font_value, font_next_cb, NULL);
	refresh_font_row();
	settingsrow_add(container, cz ? "Ikony" : "Icons", &iconpack_value, iconpack_next_cb, NULL);
	refresh_iconpack_row();
	// How big the small text on every page is: the secondary lines, notes,
	// clocks and counters. See fonts.c for which sizes grow and by how much.
	lv_obj_t *text_size_pills;
	settingsrow_pills(container, "appearance_text_size", &text_size_pills);
	text_size_pill[FONTS_TEXT_NORMAL] =
		settingsrow_pill(text_size_pills, "appearance_text_normal", FONTS_TEXT_NORMAL, text_size_cb);
	text_size_pill[FONTS_TEXT_LARGE] =
		settingsrow_pill(text_size_pills, "appearance_text_large", FONTS_TEXT_LARGE, text_size_cb);

	// ---- Interface ---------------------------------------------------------
	// How the player and the menus are built. The status bar's settings (where
	// the clock sits, the battery number, the bar over the artwork) and the
	// rounded corners live on the second page and nowhere else.
	settingsrow_heading(container, cz ? "Rozhraní" : "Interface");
	settingsrow_add(container, "Player style", NULL, switch_screen_cb, playerstylepage_screen);
	settingsrow_add(container, "Menu & bar style", NULL, switch_screen_cb, menustylepage_screen);
	add_note(container, cz ? "Karty, stavový řádek, poloha hodin, procenta baterie a zaoblené rohy."
						   : "Cards, the status bar, clock position, battery percentage and rounded corners.");
	settingsrow_toggle(container, cz ? "Plynul\xC3\xA9 animace" : "Smooth animations", &motion_toggle,
					   motion_toggle_cb);
	if (motion_enabled()) {
		lv_obj_add_state(motion_toggle, LV_STATE_CHECKED);
	}
	add_note(container, cz ? "Plynul\xC3\xA9 p\xC5\x99" "echody str\xC3\xA1nek a pohyb obalu."
						   : "Smooth page transitions and cover motion.");

	// ---- Wallpaper and start -----------------------------------------------
	settingsrow_heading(container, cz ? "Tapeta a spuštění" : "Wallpaper and start");
	settingsrow_add(container, "Menu wallpaper", NULL, switch_screen_cb, wallpaperpage_screen);
	// The start screen: one of the three, or a different one each start.
	settingsrow_add(container, cz ? "Úvodní obrazovka" : "Start screen", &splash_value, splash_next_cb, NULL);
	settingsrow_toggle(container, cz ? "Střídat úvodní obrazovky" : "Rotate start screens", &splash_toggle,
					   splash_toggle_cb);
	refresh_splash_row();
	// The picture shown while the player boots, which follows the theme and
	// the accent unless one of the user's own is chosen.
	settingsrow_add(container, "bootlogo", NULL, switch_screen_cb, bootlogopage_screen);

	// Last, the way back from any of the above.
	settingsrow_action(container, "sound_reset_defaults", reset_look_cb, NULL);

	refresh_accent_buttons();
	refresh_text_size_pills();
	theme_register_refresh(refresh_theme_widgets);
	theme_register_refresh(refresh_text_size_pills);
	theme_register_refresh(refresh_accent_buttons);

	// Worn whole, a skin with a player of its own starts with it; with Whole
	// skin off the player picked by hand stays.
	int idx = theme_get_skin();
	if (idx >= 0 && whole_skin_on() && theme_has_whole_look()) {
		const char *skin = theme_skin_name(idx);
		if (strncmp(skin, "Nothing", 7) == 0 || strncmp(skin, "Mosaic", 6) == 0 || skin_name_is_glass(skin)) {
			playerstylepage_follow_skin(skin);
		}
	}
}
