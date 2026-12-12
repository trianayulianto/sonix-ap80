#ifndef THEME_H
#define THEME_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The handful of colours the whole UI is built from. Two presets (dark and
// light) live in theme.c; everything on screen pulls from the active one.
typedef struct {
	lv_color_t screen_bg;	   // page background
	lv_color_t surface;		   // list rows, cards
	lv_color_t surface_pressed; // the same, while a finger is on it
	lv_color_t panel;		   // status bar and the player's control block
	lv_color_t cover_bg;	   // behind the artwork, when a track has none
	lv_color_t text_primary;
	lv_color_t text_secondary;
	lv_color_t accent;		   // the blue used for active things
	bool dark;
} theme_palette_t;

// Shared styles. Widgets add these instead of setting colours themselves,
// which is what makes switching themes a one-liner: update the style, LVGL
// repaints everything using it.
extern lv_style_t theme_style_screen;
extern lv_style_t theme_style_panel;
extern lv_style_t theme_style_card;
extern lv_style_t theme_style_card_pressed;
// What a row of a list or of a settings page wears over its card: nothing
// outside the text look, and there the card taken away (see theme_flat_row()).
extern lv_style_t theme_style_flat;
extern lv_style_t theme_style_flat_pressed;
void theme_flat_row(lv_obj_t *row);
extern lv_style_t theme_style_text;
extern lv_style_t theme_style_text_dim;
extern lv_style_t theme_style_icon;
extern lv_style_t theme_style_switch;
extern lv_style_t theme_style_switch_checked; // image_recolor for monochrome icons

// A plain accent-coloured fill. Anything that has to follow the accent colour
// without the page repainting it adds this instead of setting the colour by
// hand: the sliders' filled part, the pill buttons. A hand-set colour is a
// snapshot -- it keeps whichever accent was live when the page was built, and
// does not follow a later change.
extern lv_style_t theme_style_accent_bg;

// The unfilled part of a slider's track: the secondary text colour at low
// opacity, which reads as a quiet groove on both palettes.
extern lv_style_t theme_style_slider_track;

// Anything that can't be expressed as a style -- an icon recoloured at runtime,
// the blurred artwork behind the controls -- registers a callback here and gets
// called after every switch.
typedef void (*theme_refresh_cb_t)(void);
void theme_register_refresh(theme_refresh_cb_t cb);

// The ring that tells a slider's knob from what is behind it. In the dark
// theme a hairline of black is plenty; in the light one the cards are nearly
// white too, so a white knob needs a real grey outline not to vanish into
// them. Call it when the slider is built and from the page's theme-refresh
// callback -- the colour depends on the theme in force.
void theme_apply_slider_knob(lv_obj_t *slider);

// Builds the shared styles. Call once, before any screen is created.
void theme_init(void);

// Call with the page about to be put on screen. A theme, accent or tint change
// walks only the page the user is looking at; this is what walks a page that
// was hidden when the palette moved, and does nothing when it was not.
void theme_notify_screen_shown(lv_obj_t *screen);

const theme_palette_t *theme(void);
bool theme_is_dark(void);

// Switches between the two presets and repaints the UI.
void theme_toggle(void);

// The accent colour, chosen from a fixed set of presets (Appearance > Accent
// colour). The first THEME_ACCENT_ROW are the circles always on show; the
// rest open under them on request. Applies to both dark and light palettes,
// persists in the config as the preset's index.
#define THEME_ACCENT_ROW 6
#define THEME_ACCENT_COUNT 36
lv_color_t theme_accent_preset(int index);
int theme_get_accent(void);
bool theme_has_custom_accent(void);
void theme_set_accent(int index);
void theme_set_custom_accent_hue(int hue);
void theme_set_custom_accent_saturation(int sat);
void theme_commit_custom_accent(void);
int theme_get_custom_accent_hue(void);
int theme_get_custom_accent_saturation(void);
void theme_get_active_accent_hs(int *out_hue, int *out_sat);
bool theme_has_custom_hue(void);

void theme_set_card_root(const char *sd_root);

// Picks a specific theme rather than flipping; no-op when already active.
void theme_set_dark(bool dark);

// Named theme presets (Settings -> Appearance -> Theme).
#define THEME_PRESET_COUNT 8
const char *theme_preset_name(int index);
// The colours of preset `index` as they are defined, for a picker's preview.
const theme_palette_t *theme_preset_palette(int index);
int theme_get_preset(void);
void theme_set_preset(int index);

// The dynamic tint (Appearance > Dynamic tint): the neutral colours --
// backgrounds, cards, the status bar -- borrow the accent's hue, the way
// Material You colours a system from one seed. Each colour keeps its brightest
// channel, so a tinted surface stays at the level the preset put it at instead
// of drifting towards the accent's own; text and the monochrome icons are left
// alone entirely. Off by default, persists in the config.
bool theme_dynamic_tint(void);
void theme_set_dynamic_tint(bool on);

// Compas skins: .theme files (name, screen, card, list_row, text_primary,
// text_muted) dropped into <resource>/themes. A chosen skin replaces the
// dark/light palette's colours; the accent stays Sonix's unless the skin
// sets accent=0xRRGGBB. -1 is no skin.
int theme_skin_count(void);
const char *theme_skin_name(int index);
// The colours of skin `index` (its accent is Sonix's when the skin brings
// none), for a picker's preview. NULL when there is no such skin.
const theme_palette_t *theme_skin_palette(int index);
int theme_get_skin(void);
// Whether the skin in use brings an accent of its own, which then wins over
// the one chosen on Appearance.
bool theme_skin_owns_accent(void);
void theme_set_skin(int index);
// Menu wallpaper support (480x800 for HiBy R1, rendered at configurable opacity,
// scale, and X/Y pan offset).
// Decode + aspect-fill crop/scale on any thread, then apply on GUI thread.
uint16_t *theme_decode_wallpaper_rgb565(const char *path, int target_w, int target_h,
										int scale_pct, int pan_x, int pan_y,
										int *out_w, int *out_h);
void theme_apply_wallpaper_pixels(uint16_t *pixels, int w, int h, const char *saved_path);
bool theme_set_wallpaper_file(const char *path, int target_w, int target_h);
const char *theme_get_wallpaper_path(void);
const char *theme_get_wallpaper_load_path(void);

int theme_get_wallpaper_opacity(void);
void theme_set_wallpaper_opacity(int pct);
int theme_get_wallpaper_scale(void);
int theme_get_wallpaper_pan_x(void);
int theme_get_wallpaper_pan_y(void);
void theme_set_wallpaper_transform(int scale_pct, int pan_x, int pan_y);

// Menu & card surface customization (persisted in [ui]).
typedef enum {
	THEME_CARD_TRANSLUCENT = 0, // LV_OPA_80 when wallpaper active (default)
	THEME_CARD_SOLID = 1,       // LV_OPA_COVER always (fastest scrolling)
	THEME_CARD_GLASS = 2,       // LV_OPA_50 + crisp border
} theme_card_surface_t;

typedef enum {
	THEME_BORDER_SUBTLE = 0, // preset border in dark mode (default)
	THEME_BORDER_ACCENT = 1, // accent-coloured border
	THEME_BORDER_NONE = 2,   // borderless cards
} theme_border_style_t;

theme_card_surface_t theme_get_card_surface(void);
void theme_set_card_surface(theme_card_surface_t surface);

int theme_get_card_radius(void); // 0, 6, 12 (default), 20

// A change of the look made of several steps -- a whole skin is colours, then
// a font, then an icon pack -- repaints the pages once, when the last
// theme_batch_end() closes it, instead of once per step. theme_batch_touch()
// asks for that repaint from code that has put its own off because a batch
// is open (theme_batch_open()).
void theme_batch_begin(void);
void theme_batch_end(void);
bool theme_batch_open(void);
void theme_batch_touch(void);

// A whole skin's shape (keys "tiles = flat" and "corners = square" in its
// .theme file), honoured while the icon pack of the skin's name is on.
bool theme_skin_dressed(void);
bool theme_flat_tiles(void);
// The text menu of a flat-tile skin: words instead of tiles (see gridpage.c).
// _wanted is the stored choice, theme_text_menu() whether it shows now.
bool theme_text_menu_wanted(void);
bool theme_text_menu(void);
void theme_set_text_menu(bool on);
// The flat-tile skin's own player, the Now Playing page in large words (see
// nowplaying/textplayer.inc); _wanted is the stored choice.
bool theme_mosaic_player_wanted(void);
bool theme_mosaic_player(void);
void theme_set_mosaic_player(bool on);
// A whole skin's own player is on now (the record, the cassette, the words).
bool theme_skin_player(void);
// The Nothing skin's turntable player (see nowplaying/turntable.inc).
// "Not a Thing" for the Nothing skin, its packs and fonts; any other name as it is.
const char *theme_shown_name(const char *name);
bool theme_nothing_dressed(void);
// Which player the Nothing skin shows: the usual one, the record, the cassette.
enum { THEME_NOTHING_BASIC = 0, THEME_NOTHING_RECORD = 1, THEME_NOTHING_CASSETTE = 2 };
int theme_nothing_player(void);
void theme_set_nothing_player(int style);
bool theme_turntable(void); // the record or the cassette is showing
bool theme_cassette_wanted(void);
// The Nothing skin's control centre drawn in dots; _wanted is the stored choice.
bool theme_dot_panel_wanted(void);
bool theme_dot_panel(void);
void theme_set_dot_panel(bool on);

// The Glass skin worn whole, and its two parts: the glass Now Playing page and
// the glass control centre. The *_wanted pair is the stored choice.
bool theme_glass_dressed(void);
bool theme_glass_player_wanted(void);
bool theme_glass_panel_wanted(void);
bool theme_glass_player(void);
bool theme_glass_panel(void);
void theme_set_glass_player(bool on);
// The old switch for the glass card, read once and cleared: the card is now
// the Glass layout under Player style. True when it was on and showing.
bool theme_glass_player_take_old(void);
void theme_set_glass_panel(bool on);

// The Glass skin's third part: the tiled pages as frosted tiles on a soft field
// of colour. The backdrop is one picture of the panel's size, made when first
// asked for; NULL while the glass menu is off or a wallpaper is up instead.
// theme_glass_backdrop_release() gives the memory back once no page shows it.
bool theme_glass_menu_wanted(void);
bool theme_glass_menu(void);
void theme_set_glass_menu(bool on);
const lv_image_dsc_t *theme_glass_backdrop(void);
void theme_glass_backdrop_release(void);
// The icon pack changed: the shape a skin gives may have come or gone.
void theme_look_changed(void);
void theme_set_card_radius(int px);

theme_border_style_t theme_get_border_style(void);
void theme_set_border_style(theme_border_style_t style);

bool theme_get_mono_grid_icons(void);
void theme_set_mono_grid_icons(bool on);

#endif // THEME_H
