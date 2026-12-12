#include "theme.h"

#include "lvgl/src/misc/cache/instance/lv_image_cache.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/iconpack.h"
#include "src/system/device/bootlogo.h"
#include "src/system/core/config.h"
#include "src/system/core/respath.h"
#include "src/system/image/stb_image_decl.h"

#include "src/system/core/respath.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>

lv_style_t theme_style_screen;
lv_style_t theme_style_panel;
lv_style_t theme_style_card;
lv_style_t theme_style_card_pressed;
lv_style_t theme_style_flat;
lv_style_t theme_style_flat_pressed;
lv_style_t theme_style_text;
lv_style_t theme_style_text_dim;
lv_style_t theme_style_icon;
lv_style_t theme_style_switch;		   // switch track, off state
lv_style_t theme_style_switch_checked; // switch indicator, on state
lv_style_t theme_style_accent_bg;	   // anything that must follow the accent
lv_style_t theme_style_slider_track;   // a slider's unfilled part

typedef struct {
	const char *name;
	theme_palette_t palette;
	lv_color_t border;
	const char *wallpaper; // relative to SONIX_RESOURCE_DIR "/gui/", or NULL
} theme_preset_t;

// Curated open-source theme palettes + Light mode.
static const theme_preset_t THEME_PRESETS[THEME_PRESET_COUNT] = {
	{
		// Sonix's own dark palette, first so a fresh card looks as it always did.
		.name = "Sonix",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(36, 36, 36),
			.surface = LV_COLOR_MAKE(48, 48, 48),
			.surface_pressed = LV_COLOR_MAKE(64, 64, 64),
			.panel = LV_COLOR_MAKE(30, 30, 30),
			.cover_bg = LV_COLOR_MAKE(30, 30, 30),
			.text_primary = LV_COLOR_MAKE(255, 255, 255),
			.text_secondary = LV_COLOR_MAKE(160, 160, 160),
			.accent = LV_COLOR_MAKE(53, 132, 228),
			.dark = true,
		},
		.border = LV_COLOR_MAKE(80, 80, 80),
		.wallpaper = NULL,
	},
	{
		.name = "CpUnk",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(4, 3, 3),            // #040303
			.surface = LV_COLOR_MAKE(20, 15, 15),           // #140f0f
			.surface_pressed = LV_COLOR_MAKE(46, 28, 28),   // dim red-black wash
			.panel = LV_COLOR_MAKE(10, 8, 8),               // #0a0808
			.cover_bg = LV_COLOR_MAKE(10, 8, 8),            // #0a0808
			.text_primary = LV_COLOR_MAKE(255, 255, 255),   // #ffffff
			.text_secondary = LV_COLOR_MAKE(127, 110, 110), // #7f6e6e
			.accent = LV_COLOR_MAKE(248, 42, 42),           // #F82A2A signal red
			.dark = true,
		},
		.border = LV_COLOR_MAKE(127, 110, 110), // #7f6e6e
		.wallpaper = SONIX_RESOURCE_DIR "/gui/wallpaper-cpunk.png",
	},
	{
		.name = "Miasma",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(34, 34, 34),         // #222222
			.surface = LV_COLOR_MAKE(44, 44, 44),           // #2c2c2c
			.surface_pressed = LV_COLOR_MAKE(58, 60, 48),   // subtle olive wash
			.panel = LV_COLOR_MAKE(25, 25, 25),             // #191919
			.cover_bg = LV_COLOR_MAKE(25, 25, 25),          // #191919
			.text_primary = LV_COLOR_MAKE(194, 194, 176),   // #c2c2b0
			.text_secondary = LV_COLOR_MAKE(120, 120, 108), // muted bone
			.accent = LV_COLOR_MAKE(120, 130, 75),          // #78824b moss olive
			.dark = true,
		},
		.border = LV_COLOR_MAKE(102, 102, 102), // #666666
		.wallpaper = SONIX_RESOURCE_DIR "/gui/wallpaper-miasma.png",
	},
	{
		.name = "Ash",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(18, 18, 18),         // #121212
			.surface = LV_COLOR_MAKE(33, 33, 33),           // #212121
			.surface_pressed = LV_COLOR_MAKE(52, 52, 52),   // #343434
			.panel = LV_COLOR_MAKE(13, 13, 13),             // #0d0d0d
			.cover_bg = LV_COLOR_MAKE(13, 13, 13),          // #0d0d0d
			.text_primary = LV_COLOR_MAKE(224, 224, 224),   // #e0e0e0
			.text_secondary = LV_COLOR_MAKE(154, 154, 154), // #9a9a9a
			.accent = LV_COLOR_MAKE(138, 138, 138),         // #8a8a8a monochrome steel
			.dark = true,
		},
		.border = LV_COLOR_MAKE(90, 90, 90), // #5a5a5a
		.wallpaper = SONIX_RESOURCE_DIR "/gui/wallpaper-ash.png",
	},
	{
		.name = "Matte Black",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(18, 18, 18),         // #121212
			.surface = LV_COLOR_MAKE(30, 30, 30),           // #1e1e1e
			.surface_pressed = LV_COLOR_MAKE(46, 40, 32),   // subtle amber wash
			.panel = LV_COLOR_MAKE(13, 13, 13),             // #0d0d0d
			.cover_bg = LV_COLOR_MAKE(13, 13, 13),          // #0d0d0d
			.text_primary = LV_COLOR_MAKE(210, 210, 210),   // #d2d2d2
			.text_secondary = LV_COLOR_MAKE(122, 122, 122), // #7a7a7a
			.accent = LV_COLOR_MAKE(230, 142, 13),          // #e68e0d amber
			.dark = true,
		},
		.border = LV_COLOR_MAKE(68, 68, 68), // #444444
		.wallpaper = SONIX_RESOURCE_DIR "/gui/wallpaper-matte-black.png",
	},
	{
		.name = "Tokyo Night",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(26, 27, 38),         // #1a1b26
			.surface = LV_COLOR_MAKE(36, 40, 59),           // #24283b
			.surface_pressed = LV_COLOR_MAKE(52, 59, 88),   // #343b58
			.panel = LV_COLOR_MAKE(19, 20, 28),             // #13141c
			.cover_bg = LV_COLOR_MAKE(19, 20, 28),          // #13141c
			.text_primary = LV_COLOR_MAKE(192, 202, 245),   // #c0caf5
			.text_secondary = LV_COLOR_MAKE(115, 122, 162), // #737aa2
			.accent = LV_COLOR_MAKE(122, 162, 247),         // #7aa2f7 blue
			.dark = true,
		},
		.border = LV_COLOR_MAKE(65, 72, 104), // #414868
		.wallpaper = SONIX_RESOURCE_DIR "/gui/wallpaper-tokyo-night.png",
	},
	{
		.name = "Gruvbox",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(40, 40, 40),         // #282828
			.surface = LV_COLOR_MAKE(60, 56, 54),           // #3c3836
			.surface_pressed = LV_COLOR_MAKE(80, 73, 69),   // #504945
			.panel = LV_COLOR_MAKE(30, 30, 30),             // #1e1e1e
			.cover_bg = LV_COLOR_MAKE(30, 30, 30),          // #1e1e1e
			.text_primary = LV_COLOR_MAKE(212, 190, 152),   // #d4be98
			.text_secondary = LV_COLOR_MAKE(146, 131, 116), // #928374
			.accent = LV_COLOR_MAKE(216, 166, 87),          // #d8a657 warm gold
			.dark = true,
		},
		.border = LV_COLOR_MAKE(102, 92, 84), // #665c54
		.wallpaper = SONIX_RESOURCE_DIR "/gui/wallpaper-gruvbox.png",
	},
	{
		.name = "Light",
		.palette = {
			.screen_bg = LV_COLOR_MAKE(236, 237, 240),
			.surface = LV_COLOR_MAKE(255, 255, 255),
			.surface_pressed = LV_COLOR_MAKE(221, 223, 228),
			.panel = LV_COLOR_MAKE(255, 255, 255),
			.cover_bg = LV_COLOR_MAKE(224, 226, 230),
			.text_primary = LV_COLOR_MAKE(50, 50, 50),
			.text_secondary = LV_COLOR_MAKE(115, 115, 115),
			.accent = LV_COLOR_MAKE(53, 132, 228),
			.dark = false,
		},
		.border = LV_COLOR_MAKE(200, 200, 200),
		.wallpaper = NULL,
	},
};

static theme_palette_t palette_dark;
static theme_palette_t palette_light;
static int preset_index = 0;      // active preset (0..THEME_PRESET_COUNT-1)
static int last_dark_preset = 0;  // remembered when toggling Light <-> Dark
static bool custom_accent_override = false;
static int custom_hue = -1; // 0..359 when custom hue/saturation sliders are active, -1 otherwise
static int custom_saturation = 85; // 0..100 saturation for custom accent color
static char sd_wallpaper_dir[448];
static char sd_wallpaper_buf[512];

// Whether the dark preset is the chosen one, kept apart from `active` because
// with the dynamic tint on `active` points at a derived copy rather than at
// either preset.
static bool dark_selected = true;

// The dynamic tint: the neutral colours -- backgrounds, cards, the status bar
// -- borrow the accent's hue, the way Material You colours a system from one
// seed. Off by default, remembered in the config.
static bool dynamic_tint;

// The tinted copy of whichever preset is chosen. Rebuilt on every theme,
// accent or tint change; `active` points here while the tint is on.
static theme_palette_t tinted;

static theme_palette_t *active = &palette_dark;

// CpUnk accent presets from colors.toml: signal red (default), chrome steel,
// yellow, bright red, magenta, industrial silver. Then the extra ones, six to
// a row as they are laid out on Appearance: pinks and purples, blues, greens,
// yellows and oranges, earth tones and neutrals.
static const lv_color_t ACCENT_COLORS[THEME_ACCENT_COUNT] = {
	LV_COLOR_MAKE(248, 42, 42),   // #F82A2A signal red (default)
	LV_COLOR_MAKE(170, 172, 172), // #aaacac chrome steel
	LV_COLOR_MAKE(254, 243, 72),  // #fef348 yellow
	LV_COLOR_MAKE(255, 127, 127), // #ff7f7f bright red / coral
	LV_COLOR_MAKE(247, 110, 120), // #f76e78 magenta
	LV_COLOR_MAKE(209, 210, 209), // #D1D2D1 industrial silver

	LV_COLOR_MAKE(198, 40, 40),   // #C62828 crimson
	LV_COLOR_MAKE(255, 79, 129),  // #FF4F81 rose
	LV_COLOR_MAKE(255, 45, 149),  // #FF2D95 hot pink
	LV_COLOR_MAKE(244, 143, 177), // #F48FB1 pink
	LV_COLOR_MAKE(224, 64, 251),  // #E040FB orchid
	LV_COLOR_MAKE(171, 71, 188),  // #AB47BC plum

	LV_COLOR_MAKE(124, 77, 255),  // #7C4DFF violet
	LV_COLOR_MAKE(179, 157, 219), // #B39DDB lavender
	LV_COLOR_MAKE(92, 107, 192),  // #5C6BC0 indigo
	LV_COLOR_MAKE(61, 90, 254),   // #3D5AFE royal blue
	LV_COLOR_MAKE(33, 150, 243),  // #2196F3 blue
	LV_COLOR_MAKE(79, 195, 247),  // #4FC3F7 sky

	LV_COLOR_MAKE(0, 188, 212),   // #00BCD4 cyan
	LV_COLOR_MAKE(0, 150, 136),   // #009688 teal
	LV_COLOR_MAKE(62, 230, 168),  // #3EE6A8 mint
	LV_COLOR_MAKE(16, 185, 129),  // #10B981 emerald
	LV_COLOR_MAKE(67, 160, 71),   // #43A047 green
	LV_COLOR_MAKE(139, 195, 74),  // #8BC34A light green

	LV_COLOR_MAKE(198, 226, 27),  // #C6E21B lime
	LV_COLOR_MAKE(212, 175, 55),  // #D4AF37 gold
	LV_COLOR_MAKE(255, 193, 7),   // #FFC107 amber
	LV_COLOR_MAKE(255, 152, 0),   // #FF9800 orange
	LV_COLOR_MAKE(255, 171, 118), // #FFAB76 peach
	LV_COLOR_MAKE(255, 87, 34),   // #FF5722 deep orange

	LV_COLOR_MAKE(192, 98, 58),   // #C0623A rust
	LV_COLOR_MAKE(161, 136, 127), // #A1887F brown
	LV_COLOR_MAKE(215, 185, 142), // #D7B98E sand
	LV_COLOR_MAKE(158, 157, 36),  // #9E9D24 olive
	LV_COLOR_MAKE(120, 144, 156), // #78909C slate
	LV_COLOR_MAKE(245, 245, 245), // #F5F5F5 white
};
static int accent_index;

lv_color_t theme_accent_preset(int index) {
	if (index < 0 || index >= THEME_ACCENT_COUNT) {
		index = 0;
	}
	return ACCENT_COLORS[index];
}

int theme_get_accent(void) { return accent_index; }
bool theme_has_custom_accent(void) { return custom_accent_override; }
int theme_get_custom_accent_hue(void) { return custom_hue; }
int theme_get_custom_accent_saturation(void) { return custom_saturation; }
bool theme_has_custom_hue(void) { return custom_accent_override && custom_hue >= 0; }

static void rgb_to_hs(lv_color_t c, int *out_hue, int *out_sat) {
	int r = c.red;
	int g = c.green;
	int b = c.blue;
	int mx = r > g ? r : g;
	if (b > mx) mx = b;
	int mn = r < g ? r : g;
	if (b < mn) mn = b;
	int delta = mx - mn;

	int sat = (mx == 0) ? 0 : (delta * 100 + mx / 2) / mx;
	int hue = 0;
	if (delta > 0) {
		if (mx == r) {
			hue = (60 * (g - b)) / delta;
		} else if (mx == g) {
			hue = 120 + (60 * (b - r)) / delta;
		} else {
			hue = 240 + (60 * (r - g)) / delta;
		}
		hue = ((hue % 360) + 360) % 360;
	}
	if (out_hue) *out_hue = hue;
	if (out_sat) *out_sat = sat;
}

void theme_get_active_accent_hs(int *out_hue, int *out_sat) {
	if (custom_accent_override && custom_hue >= 0) {
		if (out_hue) *out_hue = custom_hue;
		if (out_sat) *out_sat = custom_saturation;
		return;
	}
	rgb_to_hs(active->accent, out_hue, out_sat);
}

static lv_color_t color_from_hs(int hue, int sat, bool dark) {
	int h = ((hue % 360) + 360) % 360;
	if (sat < 0) sat = 0;
	if (sat > 100) sat = 100;
	int sector = h / 60;
	int rem = (h % 60) * 255 / 60;
	// Cap lightness at low saturation so white text on active accent pills
	// remains legible even when saturation is dragged down to 0%.
	int hi = dark ? (155 + (90 * sat) / 100) : (130 + (85 * sat) / 100);
	int lo = hi - (hi * sat) / 100;
	int rise = lo + ((hi - lo) * rem) / 255;
	int fall = hi - ((hi - lo) * rem) / 255;
	switch (sector) {
	case 0: return lv_color_make(hi, rise, lo);
	case 1: return lv_color_make(fall, hi, lo);
	case 2: return lv_color_make(lo, hi, rise);
	case 3: return lv_color_make(lo, fall, hi);
	case 4: return lv_color_make(rise, lo, hi);
	default: return lv_color_make(hi, lo, fall);
	}
}

// Callers asking to be called back after a theme or accent change. The list
// grows on demand and has no fixed limit: a dropped registration shows up only
// as a page that keeps the colours it was built with, which is invisible until
// somebody changes the accent. A failed allocation is logged for the same
// reason.
static theme_refresh_cb_t *refresh_cbs;
static int refresh_cb_count;
static int refresh_cb_capacity;

// How much of the accent's own saturation a neutral borrows. Dark surfaces
// take more before the hue stops reading as a shade and starts reading as a
// colour; the light ones are nearly white, where the same amount would turn
// the page pastel.
#define TINT_STRENGTH_DARK 0.30f
#define TINT_STRENGTH_LIGHT 0.15f

// Gives a neutral the accent's hue while keeping exactly how light it is: the
// brightest channel of the result is the brightest channel of the input. The
// colour is never pulled towards the accent's own brightness, which is what
// would turn a dark background light under a pale accent; the two channels
// below the brightest do come down, so a tinted surface is fractionally darker
// than the plain one, and that is what the two strengths above are set from.
static lv_color_t tint_with(lv_color_t c, lv_color_t accent, float strength) {
	uint8_t amax = accent.red > accent.green ? accent.red : accent.green;
	if (accent.blue > amax) {
		amax = accent.blue;
	}
	uint8_t amin = accent.red < accent.green ? accent.red : accent.green;
	if (accent.blue < amin) {
		amin = accent.blue;
	}
	uint8_t cmax = c.red > c.green ? c.red : c.green;
	if (c.blue > cmax) {
		cmax = c.blue;
	}
	if (amax == amin || cmax == 0) {
		return c; // a grey accent has no hue to lend, and black takes none
	}

	// The accent's shape: 1 on its brightest channel, 0 on its darkest. Applied
	// to the neutral's own brightness it reproduces that hue at the neutral's
	// level, at a fraction of the accent's saturation.
	float span = (float)(amax - amin);
	float sat = span / (float)amax * strength;
	float shape[3] = {
		((float)accent.red - (float)amin) / span,
		((float)accent.green - (float)amin) / span,
		((float)accent.blue - (float)amin) / span,
	};

	uint8_t out[3];
	for (int i = 0; i < 3; i++) {
		out[i] = (uint8_t)((float)cmax * (1.0f - sat * (1.0f - shape[i])) + 0.5f);
	}
	return lv_color_make(out[0], out[1], out[2]);
}

// Points `active` at the chosen preset, or at a tinted copy of it.
// ---- Compas skins ----
#define SKIN_MAX 48
typedef struct {
	char name[64];
	theme_palette_t pal;
	bool has_accent; // the skin's own accent (accent=0xRRGGBB), else Sonix's
	// Shape keys a whole skin may carry (see theme_skin_dressed()):
	bool flat_tiles; // tiles = flat: menu tiles as flat squares in their own colour
	bool square;	 // corners = square: cards and tiles without rounded corners
} skin_t;
static skin_t *skins;
static int skin_count;
static int skin_index = -1;
static theme_palette_t skin_palette;

static uint8_t mix8(uint8_t a, uint8_t b, int pct) { return (uint8_t)((a * (100 - pct) + b * pct) / 100); }

static lv_color_t mix(lv_color_t a, lv_color_t b, int pct) {
	return lv_color_make(mix8(a.red, b.red, pct), mix8(a.green, b.green, pct), mix8(a.blue, b.blue, pct));
}

static lv_color_t hex_color(uint32_t v) { return lv_color_make((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }

static bool parse_skin(const char *path, skin_t *out) {
	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}
	uint32_t c[5];
	bool have[5] = {false};
	static const char *const KEYS[5] = {"screen", "card", "list_row", "text_primary", "text_muted"};
	char line[256];
	out->name[0] = 0;
	out->has_accent = false;
	out->flat_tiles = false;
	out->square = false;
	uint32_t accent = 0;
	while (fgets(line, sizeof(line), f)) {
		char *p = line;
		while (isspace((unsigned char)*p)) {
			p++;
		}
		if (*p == '#' || !*p) {
			continue;
		}
		char *eq = strchr(p, '=');
		if (!eq) {
			continue;
		}
		*eq = 0;
		char *key = p;
		char *val = eq + 1;
		char *end = key + strlen(key);
		while (end > key && isspace((unsigned char)end[-1])) {
			*--end = 0;
		}
		while (isspace((unsigned char)*val)) {
			val++;
		}
		end = val + strlen(val);
		while (end > val && isspace((unsigned char)end[-1])) {
			*--end = 0;
		}
		if (strcmp(key, "name") == 0) {
			snprintf(out->name, sizeof(out->name), "%s", val);
			continue;
		}
		if (strcmp(key, "accent") == 0) {
			accent = (uint32_t)strtoul(val, NULL, 0) & 0xFFFFFF;
			out->has_accent = true;
			continue;
		}
		if (strcmp(key, "tiles") == 0) {
			out->flat_tiles = strcasecmp(val, "flat") == 0;
			continue;
		}
		if (strcmp(key, "corners") == 0) {
			out->square = strcasecmp(val, "square") == 0;
			continue;
		}
		for (int i = 0; i < 5; i++) {
			if (strcmp(key, KEYS[i]) == 0) {
				c[i] = (uint32_t)strtoul(val, NULL, 0) & 0xFFFFFF;
				have[i] = true;
			}
		}
	}
	fclose(f);
	for (int i = 0; i < 5; i++) {
		if (!have[i]) {
			return false;
		}
	}
	if (!out->name[0]) {
		const char *b = strrchr(path, '/');
		snprintf(out->name, sizeof(out->name), "%s", b ? b + 1 : path);
		char *dot = strrchr(out->name, '.');
		if (dot) {
			*dot = 0;
		}
	}
	lv_color_t screen = hex_color(c[0]);
	lv_color_t card = hex_color(c[1]);
	lv_color_t row = hex_color(c[2]);
	lv_color_t text = hex_color(c[3]);
	int lum = (int)(screen.red * 299 + screen.green * 587 + screen.blue * 114) / 1000;
	bool dark = lum < 128;
	out->pal.screen_bg = screen;
	out->pal.surface = row;
	out->pal.surface_pressed = mix(row, text, 12);
	out->pal.panel = card;
	out->pal.cover_bg = card;
	out->pal.text_primary = text;
	out->pal.text_secondary = hex_color(c[4]);
	out->pal.dark = dark;
	out->pal.accent = hex_color(accent);
	return true;
}

static int skin_cmp(const void *a, const void *b) {
	return strcasecmp(((const skin_t *)a)->name, ((const skin_t *)b)->name);
}

static void load_skins(void) {
	const char *dir = SONIX_RESOURCE_DIR "/themes";
	DIR *d = opendir(dir);
	if (!d) {
		return;
	}
	skins = calloc(SKIN_MAX, sizeof(*skins));
	if (!skins) {
		closedir(d);
		return;
	}
	struct dirent *e;
	while ((e = readdir(d)) && skin_count < SKIN_MAX) {
		size_t n = strlen(e->d_name);
		if (n < 7 || strcmp(e->d_name + n - 6, ".theme") != 0) {
			continue;
		}
		char path[512];
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		if (parse_skin(path, &skins[skin_count])) {
			skin_count++;
		}
	}
	closedir(d);
	qsort(skins, (size_t)skin_count, sizeof(*skins), skin_cmp);
	printf("theme: %d Compas skin(s) in %s\n", skin_count, dir);
}

int theme_skin_count(void) { return skin_count; }

const char *theme_skin_name(int index) {
	return (index >= 0 && index < skin_count) ? skins[index].name : "";
}

int theme_get_skin(void) { return skin_index; }

bool theme_skin_owns_accent(void) {
	return skin_index >= 0 && skin_index < skin_count && skins[skin_index].has_accent;
}

const theme_palette_t *theme_skin_palette(int index) {
	static theme_palette_t preview;
	if (index < 0 || index >= skin_count) {
		return NULL;
	}
	preview = skins[index].pal;
	if (!skins[index].has_accent) {
		preview.accent = palette_dark.accent;
	}
	return &preview;
}

static void rebuild_active(void) {
	theme_palette_t *base = dark_selected ? &palette_dark : &palette_light;
	if (skin_index >= 0 && skin_index < skin_count) {
		skin_palette = skins[skin_index].pal;
		if (!skins[skin_index].has_accent) {
			skin_palette.accent = palette_dark.accent;
		}
		base = &skin_palette;
	}

	if (!dynamic_tint) {
		active = base;
		return;
	}

	float strength = base->dark ? TINT_STRENGTH_DARK : TINT_STRENGTH_LIGHT;
	tinted = *base;
	tinted.screen_bg = tint_with(base->screen_bg, base->accent, strength);
	tinted.surface = tint_with(base->surface, base->accent, strength);
	tinted.surface_pressed = tint_with(base->surface_pressed, base->accent, strength);
	tinted.panel = tint_with(base->panel, base->accent, strength);
	tinted.cover_bg = tint_with(base->cover_bg, base->accent, strength);
	// Text keeps the plain colours: the monochrome icons are recoloured with
	// text_primary, and they are meant to come through the tint untouched.
	active = &tinted;
}

// Optional menu wallpaper (480x800 for HiBy R1), pre-blended at configurable
// opacity against screen_bg so LVGL can blit at LV_OPA_COVER with zero
// per-frame alpha math.
static lv_image_dsc_t wallpaper_dsc;
static uint16_t *wallpaper_raw_pixels;
static uint16_t *wallpaper_pixels;
static int wallpaper_w;
static int wallpaper_h;
static bool wallpaper_ready;
static int wallpaper_opacity_pct = 30;
static lv_opa_t wallpaper_opa = (lv_opa_t)((30 * 255 + 50) / 100); // 30% default
static int wallpaper_scale_pct = 100; // 100..250
static int wallpaper_pan_x = 0;       // -100..100
static int wallpaper_pan_y = 0;       // -100..100
static char wallpaper_saved_path[512];

static theme_card_surface_t card_surface = THEME_CARD_TRANSLUCENT;
static int card_radius = 12;
static theme_border_style_t border_style = THEME_BORDER_SUBTLE;
static bool mono_grid_icons = false;

static void apply_palette(void);
static void refresh_tree(lv_obj_t *obj);
static void refresh_all(void);
static unsigned palette_generation;

// Pre-blends wallpaper_raw_pixels with active->screen_bg at wallpaper_opa into
// wallpaper_pixels so LVGL renders the 480x800 backdrop with LV_OPA_COVER.
static void rebuild_wallpaper_blended(void) {
	if (!wallpaper_raw_pixels || wallpaper_w <= 0 || wallpaper_h <= 0 || wallpaper_opa == 0) {
		wallpaper_ready = false;
		return;
	}

	size_t count = (size_t)wallpaper_w * (size_t)wallpaper_h;
	if (!wallpaper_pixels) {
		wallpaper_pixels = malloc(count * sizeof(uint16_t));
		if (!wallpaper_pixels) {
			wallpaper_ready = false;
			return;
		}
	}

	if (wallpaper_opa >= 255) {
		memcpy(wallpaper_pixels, wallpaper_raw_pixels, count * sizeof(uint16_t));
	} else {
		uint32_t a = wallpaper_opa;
		uint32_t inv_a = 255 - a;
		uint32_t bg_r = active->screen_bg.red;
		uint32_t bg_g = active->screen_bg.green;
		uint32_t bg_b = active->screen_bg.blue;

		for (size_t i = 0; i < count; i++) {
			uint16_t px = wallpaper_raw_pixels[i];
			uint32_t r5 = (px >> 11) & 0x1F;
			uint32_t g6 = (px >> 5) & 0x3F;
			uint32_t b5 = px & 0x1F;
			uint32_t fg_r = (r5 << 3) | (r5 >> 2);
			uint32_t fg_g = (g6 << 2) | (g6 >> 4);
			uint32_t fg_b = (b5 << 3) | (b5 >> 2);

			uint32_t sr = fg_r * a + bg_r * inv_a;
			uint32_t sg = fg_g * a + bg_g * inv_a;
			uint32_t sb = fg_b * a + bg_b * inv_a;
			uint32_t r = (sr + 1 + (sr >> 8)) >> 8;
			uint32_t g = (sg + 1 + (sg >> 8)) >> 8;
			uint32_t b = (sb + 1 + (sb >> 8)) >> 8;
			wallpaper_pixels[i] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
		}
	}

	memset(&wallpaper_dsc, 0, sizeof(wallpaper_dsc));
	wallpaper_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
	wallpaper_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
	wallpaper_dsc.header.w = (uint32_t)wallpaper_w;
	wallpaper_dsc.header.h = (uint32_t)wallpaper_h;
	wallpaper_dsc.header.stride = (uint32_t)wallpaper_w * 2;
	wallpaper_dsc.data_size = (uint32_t)(count * sizeof(uint16_t));
	wallpaper_dsc.data = (const uint8_t *)wallpaper_pixels;
	wallpaper_ready = true;
}

// Decodes a PNG/JPEG file and aspect-fill crops/scales it to target_w x target_h
// in RGB565 using scale_pct (100..250) and pan_x/pan_y (-100..100).
// Safe to call on a worker thread.
uint16_t *theme_decode_wallpaper_rgb565(const char *path, int target_w, int target_h,
										int scale_pct, int pan_x, int pan_y,
										int *out_w, int *out_h) {
	if (!path || !path[0] || target_w <= 0 || target_h <= 0) {
		return NULL;
	}
	if (scale_pct < 100) scale_pct = 100;
	if (scale_pct > 250) scale_pct = 250;
	if (pan_x < -100) pan_x = -100;
	if (pan_x > 100) pan_x = 100;
	if (pan_y < -100) pan_y = -100;
	if (pan_y > 100) pan_y = 100;

	FILE *f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size <= 0 || size > 32 * 1024 * 1024) {
		fclose(f);
		return NULL;
	}

	uint8_t *buf = malloc((size_t)size);
	if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
		free(buf);
		fclose(f);
		return NULL;
	}
	fclose(f);

	int sw = 0, sh = 0, channels = 0;
	uint8_t *rgb = stbi_load_from_memory(buf, (int)size, &sw, &sh, &channels, 3);
	free(buf);
	if (!rgb || sw <= 0 || sh <= 0) {
		stbi_image_free(rgb);
		return NULL;
	}

	int dw = target_w;
	int dh = target_h;
	uint16_t *dst = malloc((size_t)dw * (size_t)dh * sizeof(uint16_t));
	if (!dst) {
		stbi_image_free(rgb);
		return NULL;
	}

	if (sw == dw && sh == dh && scale_pct == 100 && pan_x == 0 && pan_y == 0) {
		size_t count = (size_t)dw * (size_t)dh;
		for (size_t i = 0; i < count; i++) {
			const uint8_t *px = rgb + i * 3;
			dst[i] = (uint16_t)(((px[0] & 0xF8) << 8) | ((px[1] & 0xFC) << 3) | (px[2] >> 3));
		}
	} else {
		// Aspect-fill base scale, then apply user zoom (scale_pct) and pan (pan_x, pan_y).
		float scale_x = (float)sw / (float)dw;
		float scale_y = (float)sh / (float)dh;
		float base_scale = scale_x < scale_y ? scale_x : scale_y;
		float scale = base_scale * (100.0f / (float)scale_pct);
		float crop_w = (float)dw * scale;
		float crop_h = (float)dh * scale;
		float slack_x = (float)sw - crop_w;
		float slack_y = (float)sh - crop_h;
		if (slack_x < 0.0f) slack_x = 0.0f;
		if (slack_y < 0.0f) slack_y = 0.0f;

		float off_x = (0.5f - (float)pan_x / 200.0f) * slack_x;
		float off_y = (0.5f - (float)pan_y / 200.0f) * slack_y;
		if (off_x < 0.0f) off_x = 0.0f;
		if (off_x > slack_x) off_x = slack_x;
		if (off_y < 0.0f) off_y = 0.0f;
		if (off_y > slack_y) off_y = slack_y;

		for (int y = 0; y < dh; y++) {
			float sy = off_y + ((float)y + 0.5f) * scale - 0.5f;
			int y0 = (int)sy;
			if (y0 < 0) y0 = 0;
			if (y0 >= sh) y0 = sh - 1;
			int y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
			float fy = sy - (float)y0;
			if (fy < 0.0f) fy = 0.0f;
			if (fy > 1.0f) fy = 1.0f;

			for (int x = 0; x < dw; x++) {
				float sx = off_x + ((float)x + 0.5f) * scale - 0.5f;
				int x0 = (int)sx;
				if (x0 < 0) x0 = 0;
				if (x0 >= sw) x0 = sw - 1;
				int x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
				float fx = sx - (float)x0;
				if (fx < 0.0f) fx = 0.0f;
				if (fx > 1.0f) fx = 1.0f;

				const uint8_t *p00 = rgb + ((size_t)y0 * (size_t)sw + (size_t)x0) * 3;
				const uint8_t *p10 = rgb + ((size_t)y0 * (size_t)sw + (size_t)x1) * 3;
				const uint8_t *p01 = rgb + ((size_t)y1 * (size_t)sw + (size_t)x0) * 3;
				const uint8_t *p11 = rgb + ((size_t)y1 * (size_t)sw + (size_t)x1) * 3;

				float w00 = (1.0f - fx) * (1.0f - fy);
				float w10 = fx * (1.0f - fy);
				float w01 = (1.0f - fx) * fy;
				float w11 = fx * fy;

				uint8_t r = (uint8_t)(p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11 + 0.5f);
				uint8_t g = (uint8_t)(p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11 + 0.5f);
				uint8_t b = (uint8_t)(p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11 + 0.5f);
				dst[(size_t)y * (size_t)dw + (size_t)x] =
					(uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
			}
		}
	}

	stbi_image_free(rgb);
	if (out_w) *out_w = dw;
	if (out_h) *out_h = dh;
	return dst;
}

void theme_apply_wallpaper_pixels(uint16_t *pixels, int w, int h, const char *saved_path) {
	// Detach from style before freeing old pixel buffers.
	lv_style_set_bg_image_src(&theme_style_screen, NULL);
	free(wallpaper_raw_pixels);
	free(wallpaper_pixels);
	wallpaper_raw_pixels = pixels;
	wallpaper_pixels = NULL;
	wallpaper_w = w;
	wallpaper_h = h;

	if (pixels && w > 0 && h > 0) {
		rebuild_wallpaper_blended();
	} else {
		wallpaper_ready = false;
	}

	if (saved_path) {
		snprintf(wallpaper_saved_path, sizeof(wallpaper_saved_path), "%s", saved_path);
		config_set("ui", "wallpaper_path", wallpaper_saved_path);
		config_save();
	}

	apply_palette();
	refresh_all();
}

// The panel the wallpaper is fitted to: 480x800 on the R1, 360x640 on the
// AP80 Pro Max. Before a display exists, the R1's size.
static int theme_panel_w(void) {
	lv_display_t *d = lv_display_get_default();
	return d ? lv_display_get_horizontal_resolution(d) : 480;
}
static int theme_panel_h(void) {
	lv_display_t *d = lv_display_get_default();
	return d ? lv_display_get_vertical_resolution(d) : 800;
}

static const char *preset_slug(int idx) {
	static const char *const SLUGS[THEME_PRESET_COUNT] = {
		"sonix", "cpunk", "miasma", "ash", "matte-black", "tokyo-night", "gruvbox", "light",
	};
	return (idx >= 0 && idx < THEME_PRESET_COUNT) ? SLUGS[idx] : "sonix";
}

static const char *preset_default_wallpaper(void) {
	if (sd_wallpaper_dir[0]) {
		const char *slug = preset_slug(preset_index);
		static const char *const PATS[4] = {"%s/wallpaper-%s.png", "%s/wallpaper-%s.jpg", "%s/%s.png", "%s/%s.jpg"};
		for (int i = 0; i < 4; i++) {
			int n = snprintf(sd_wallpaper_buf, sizeof(sd_wallpaper_buf), PATS[i], sd_wallpaper_dir, slug);
			if (n > 0 && (size_t)n < sizeof(sd_wallpaper_buf) && access(sd_wallpaper_buf, R_OK) == 0) {
				return sd_wallpaper_buf;
			}
		}
	}
	const char *wp = THEME_PRESETS[preset_index].wallpaper;
	return wp ? wp : (SONIX_RESOURCE_DIR "/gui/wallpaper.png");
}

bool theme_set_wallpaper_file(const char *path, int target_w, int target_h) {
	if (target_w <= 0) target_w = 480;
	if (target_h <= 0) target_h = 800;

	if (path && strcmp(path, "none") == 0) {
		theme_apply_wallpaper_pixels(NULL, 0, 0, "none");
		return true;
	}

	const char *load_path = (path && path[0]) ? path : preset_default_wallpaper();
	int w = 0, h = 0;
	uint16_t *px = theme_decode_wallpaper_rgb565(load_path, target_w, target_h,
												 wallpaper_scale_pct, wallpaper_pan_x, wallpaper_pan_y,
												 &w, &h);
	if (!px) {
		return false;
	}
	theme_apply_wallpaper_pixels(px, w, h, (path && path[0]) ? path : "");
	return true;
}

const char *theme_get_wallpaper_path(void) { return wallpaper_saved_path; }

const char *theme_get_wallpaper_load_path(void) {
	if (strcmp(wallpaper_saved_path, "none") == 0) {
		return NULL;
	}
	return wallpaper_saved_path[0] ? wallpaper_saved_path : preset_default_wallpaper();
}

int theme_get_wallpaper_opacity(void) { return wallpaper_opacity_pct; }

void theme_set_wallpaper_opacity(int pct) {
	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	wallpaper_opacity_pct = pct;
	wallpaper_opa = (lv_opa_t)((pct * 255 + 50) / 100);
	config_set_int("ui", "wallpaper_opacity", pct);
	config_save();

	rebuild_wallpaper_blended();
	apply_palette();
	refresh_all();
}

int theme_get_wallpaper_scale(void) { return wallpaper_scale_pct; }
int theme_get_wallpaper_pan_x(void) { return wallpaper_pan_x; }
int theme_get_wallpaper_pan_y(void) { return wallpaper_pan_y; }

void theme_set_wallpaper_transform(int scale_pct, int pan_x, int pan_y) {
	if (scale_pct < 100) scale_pct = 100;
	if (scale_pct > 250) scale_pct = 250;
	if (pan_x < -100) pan_x = -100;
	if (pan_x > 100) pan_x = 100;
	if (pan_y < -100) pan_y = -100;
	if (pan_y > 100) pan_y = 100;

	wallpaper_scale_pct = scale_pct;
	wallpaper_pan_x = pan_x;
	wallpaper_pan_y = pan_y;
	config_set_int("ui", "wallpaper_scale", scale_pct);
	config_set_int("ui", "wallpaper_pan_x", pan_x);
	config_set_int("ui", "wallpaper_pan_y", pan_y);
	config_save();
}

static void wallpaper_load(void) {
	wallpaper_opacity_pct = (int)config_get_int("ui", "wallpaper_opacity", 30);
	const char *opa_env = getenv("SONIX_WALLPAPER_OPA");
	if (opa_env && opa_env[0]) {
		wallpaper_opacity_pct = atoi(opa_env);
	}
	if (wallpaper_opacity_pct < 0) wallpaper_opacity_pct = 0;
	if (wallpaper_opacity_pct > 100) wallpaper_opacity_pct = 100;
	wallpaper_opa = (lv_opa_t)((wallpaper_opacity_pct * 255 + 50) / 100);

	wallpaper_scale_pct = (int)config_get_int("ui", "wallpaper_scale", 100);
	if (wallpaper_scale_pct < 100) wallpaper_scale_pct = 100;
	if (wallpaper_scale_pct > 250) wallpaper_scale_pct = 250;
	wallpaper_pan_x = (int)config_get_int("ui", "wallpaper_pan_x", 0);
	if (wallpaper_pan_x < -100) wallpaper_pan_x = -100;
	if (wallpaper_pan_x > 100) wallpaper_pan_x = 100;
	wallpaper_pan_y = (int)config_get_int("ui", "wallpaper_pan_y", 0);
	if (wallpaper_pan_y < -100) wallpaper_pan_y = -100;
	if (wallpaper_pan_y > 100) wallpaper_pan_y = 100;

	const char *env_path = getenv("SONIX_WALLPAPER");
	const char *cfg_path = config_get("ui", "wallpaper_path", "");
	const char *chosen = (env_path && env_path[0]) ? env_path : cfg_path;

	snprintf(wallpaper_saved_path, sizeof(wallpaper_saved_path), "%s", chosen ? chosen : "");

	if (chosen && strcmp(chosen, "none") == 0) {
		wallpaper_ready = false;
		return;
	}

	const char *load_path = (chosen && chosen[0]) ? chosen : preset_default_wallpaper();
	int w = 0, h = 0;
	uint16_t *px = theme_decode_wallpaper_rgb565(load_path, theme_panel_w(), theme_panel_h(),
												 wallpaper_scale_pct, wallpaper_pan_x, wallpaper_pan_y,
												 &w, &h);
	if (!px && chosen && chosen[0]) {
		// Fall back to preset wallpaper if saved file is missing.
		px = theme_decode_wallpaper_rgb565(preset_default_wallpaper(), theme_panel_w(), theme_panel_h(),
										   wallpaper_scale_pct, wallpaper_pan_x, wallpaper_pan_y,
										   &w, &h);
	}
	if (!px) {
		wallpaper_ready = false;
		return;
	}
	wallpaper_raw_pixels = px;
	wallpaper_w = w;
	wallpaper_h = h;
	rebuild_wallpaper_blended();
}

// Whether the skin now on is worn whole: the icon pack of its name is on (for
// "<name> Light" the pack "<name>" will do, one pack serving both). Only then
// do its shape keys apply, so the same colours with another pack look as
// every other theme does.
bool theme_skin_dressed(void) {
	if (skin_index < 0 || skin_index >= skin_count) {
		return false;
	}
	const char *name = skins[skin_index].name;
	const char *pack = iconpack_current();
	if (!pack[0]) {
		return false;
	}
	if (strcmp(pack, name) == 0) {
		return true;
	}
	size_t n = strlen(pack);
	return strncmp(name, pack, n) == 0 && strcmp(name + n, " Light") == 0;
}

bool theme_flat_tiles(void) { return theme_skin_dressed() && skins[skin_index].flat_tiles; }

// The text menu: instead of flat tiles, the tiled pages as lists of large thin
// words under a giant faded heading. A choice of its own ([ui] text_menu),
// offered for the skins that have flat tiles.
static int text_menu = -1;

bool theme_text_menu_wanted(void) {
	if (text_menu < 0) {
		text_menu = config_get_bool("ui", "text_menu", false) ? 1 : 0;
	}
	return text_menu == 1;
}

bool theme_text_menu(void) { return theme_flat_tiles() && theme_text_menu_wanted(); }

void theme_set_text_menu(bool on) {
	if (theme_text_menu_wanted() == on) {
		return;
	}
	text_menu = on ? 1 : 0;
	config_set_bool("ui", "text_menu", on);
	config_save();
	theme_look_changed();
}

// The flat-tile skin's own player: a choice of its own ([ui] mosaic_player).
// Before it was one it came with the text menu, so that is where it starts.
static int mosaic_player = -1;

bool theme_mosaic_player_wanted(void) {
	if (mosaic_player < 0) {
		mosaic_player = config_get_bool("ui", "mosaic_player", theme_text_menu()) ? 1 : 0;
		// The cover layout and the skin's own player are one choice, the later
		// one winning; a setup with both on keeps the cover layout.
		if (mosaic_player && config_get_int("player", "cover_screen", 0) != 0) {
			mosaic_player = 0;
			config_set_bool("ui", "mosaic_player", false);
		}
	}
	return mosaic_player == 1;
}

bool theme_mosaic_player(void) { return theme_mosaic_player_wanted(); }

void theme_set_mosaic_player(bool on) {
	if (theme_mosaic_player_wanted() == on) {
		return;
	}
	mosaic_player = on ? 1 : 0;
	config_set_bool("ui", "mosaic_player", on);
	config_save();
	theme_look_changed();
}

// The Glass skin: frosted cards over the blurred sleeve. It has no icon pack
// or font of its own, so it is worn whole on the Whole skin switch alone
// ([ui] whole_skin, on until the switch has been touched). Its two parts each
// have a switch on the skin's options page: the Now Playing page ([ui]
// glass_player) and the control centre ([ui] glass_panel), both on at first.
static bool skin_is_glass(void) {
	if (skin_index < 0 || skin_index >= skin_count) {
		return false;
	}
	const char *name = skins[skin_index].name;
	return strcmp(name, "Glass") == 0 || strcmp(name, "Glass Light") == 0;
}

bool theme_glass_dressed(void) { return skin_is_glass() && config_get_int("ui", "whole_skin", 1) != 0; }

static int glass_player = -1;
static int glass_panel = -1;

bool theme_glass_player_wanted(void) {
	if (glass_player < 0) {
		glass_player = config_get_bool("ui", "glass_player", true) ? 1 : 0;
	}
	return glass_player == 1;
}

bool theme_glass_panel_wanted(void) {
	if (glass_panel < 0) {
		glass_panel = config_get_bool("ui", "glass_panel", true) ? 1 : 0;
	}
	return glass_panel == 1;
}

static int glass_menu = -1;

bool theme_glass_menu_wanted(void) {
	if (glass_menu < 0) {
		glass_menu = config_get_bool("ui", "glass_menu", true) ? 1 : 0;
	}
	return glass_menu == 1;
}

bool theme_glass_menu(void) { return theme_glass_dressed() && theme_glass_menu_wanted(); }

void theme_set_glass_menu(bool on) {
	if (theme_glass_menu_wanted() == on) {
		return;
	}
	glass_menu = on ? 1 : 0;
	config_set_bool("ui", "glass_menu", on);
	config_save();
	theme_look_changed();
}

// What the glass menu's tiles lie on: a soft field of colour, drawn here and
// not read from a file. A few wide blots of colour are laid on the skin's
// screen colour on a coarse grid, the grid is stretched over the panel, and
// the result is dithered down to the panel's 16 bits -- without that, so slow
// a gradient shows as bands. One buffer of the panel's size, made when first
// asked for and given back by theme_glass_backdrop_release().
static lv_image_dsc_t glass_backdrop_dsc;
static uint16_t *glass_backdrop_pixels;
static int glass_backdrop_w, glass_backdrop_h;
static bool glass_backdrop_dark;

#define GLASS_CELL 8 // panel pixels per cell of the coarse grid

static bool glass_backdrop_build(int w, int h, bool dark) {
	// Where each blot sits (in thousandths of the panel), how far it reaches
	// (of the panel's height) and its colour.
	static const struct {
		int x, y, reach;
		uint8_t dark[3], light[3];
	} BLOTS[] = {
		{150, 120, 520, {0x1F, 0x4F, 0xD8}, {0x9C, 0xC8, 0xFF}},
		{900, 300, 480, {0x7B, 0x2F, 0xC9}, {0xD6, 0xBC, 0xFF}},
		{250, 720, 500, {0x0E, 0x8F, 0x9A}, {0xA6, 0xEE, 0xDD}},
		{850, 900, 420, {0xC2, 0x3A, 0x78}, {0xFF, 0xC6, 0xD9}},
	};
	const int gw = w / GLASS_CELL + 2, gh = h / GLASS_CELL + 2;
	uint8_t *grid = malloc((size_t)gw * gh * 3);
	uint16_t *pixels = malloc((size_t)w * h * sizeof(uint16_t));
	if (!grid || !pixels) {
		free(grid);
		free(pixels);
		return false;
	}
	const float base[3] = {dark ? 0x0B : 0xEE, dark ? 0x0E : 0xF1, dark ? 0x1A : 0xF8};
	const float strength = dark ? 0.62f : 0.85f;
	for (int gy = 0; gy < gh; gy++) {
		for (int gx = 0; gx < gw; gx++) {
			float px = (float)(gx * GLASS_CELL), py = (float)(gy * GLASS_CELL);
			float c[3] = {base[0], base[1], base[2]};
			for (size_t b = 0; b < sizeof(BLOTS) / sizeof(BLOTS[0]); b++) {
				float dx = px - (float)w * BLOTS[b].x / 1000.0f, dy = py - (float)h * BLOTS[b].y / 1000.0f;
				float reach = (float)h * BLOTS[b].reach / 1000.0f;
				float d = (dx * dx + dy * dy) / (reach * reach);
				// A bell without exp(): 1 at the centre, gone at the reach.
				float t = d >= 1.0f ? 0.0f : (1.0f - d) * (1.0f - d);
				const uint8_t *colour = dark ? BLOTS[b].dark : BLOTS[b].light;
				for (int k = 0; k < 3; k++) {
					c[k] += ((float)colour[k] - c[k]) * t * strength;
				}
			}
			uint8_t *cell = grid + ((size_t)gy * gw + gx) * 3;
			for (int k = 0; k < 3; k++) {
				cell[k] = (uint8_t)(c[k] < 0.0f ? 0.0f : c[k] > 255.0f ? 255.0f : c[k]);
			}
		}
	}
	// 4x4 ordered dither, in sixteenths of a step of the channel.
	static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
	for (int y = 0; y < h; y++) {
		int gy = y / GLASS_CELL, fy = y % GLASS_CELL;
		for (int x = 0; x < w; x++) {
			int gx = x / GLASS_CELL, fx = x % GLASS_CELL;
			const uint8_t *a = grid + ((size_t)gy * gw + gx) * 3, *b = a + 3;
			const uint8_t *c = a + (size_t)gw * 3, *d = c + 3;
			int v[3];
			for (int k = 0; k < 3; k++) {
				int top = a[k] * (GLASS_CELL - fx) + b[k] * fx;
				int bottom = c[k] * (GLASS_CELL - fx) + d[k] * fx;
				// 8.6 fixed point: the cell's two weights are sixty-fourths.
				v[k] = (top * (GLASS_CELL - fy) + bottom * fy);
			}
			int t = BAYER[y & 3][x & 3];
			// Red and blue keep 5 bits (a step is 8), green 6 (a step is 4).
			int r = (v[0] + t * 32) >> 9, g = (v[1] + t * 16) >> 8, bl = (v[2] + t * 32) >> 9;
			r = r > 31 ? 31 : r;
			g = g > 63 ? 63 : g;
			bl = bl > 31 ? 31 : bl;
			pixels[(size_t)y * w + x] = (uint16_t)((r << 11) | (g << 5) | bl);
		}
	}
	free(grid);
	free(glass_backdrop_pixels);
	glass_backdrop_pixels = pixels;
	glass_backdrop_w = w;
	glass_backdrop_h = h;
	glass_backdrop_dark = dark;
	memset(&glass_backdrop_dsc, 0, sizeof(glass_backdrop_dsc));
	glass_backdrop_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
	glass_backdrop_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
	glass_backdrop_dsc.header.w = (uint32_t)w;
	glass_backdrop_dsc.header.h = (uint32_t)h;
	glass_backdrop_dsc.header.stride = (uint32_t)w * 2;
	glass_backdrop_dsc.data_size = (uint32_t)((size_t)w * h * sizeof(uint16_t));
	glass_backdrop_dsc.data = (const uint8_t *)pixels;
	return true;
}

const lv_image_dsc_t *theme_glass_backdrop(void) {
	// A wallpaper of the user's own is already behind every page: the glass
	// lies on that.
	if (!theme_glass_menu() || (active->dark && wallpaper_ready && wallpaper_opa > 0)) {
		return NULL;
	}
	int w = theme_panel_w(), h = theme_panel_h();
	if (glass_backdrop_pixels && glass_backdrop_w == w && glass_backdrop_h == h &&
		glass_backdrop_dark == active->dark) {
		return &glass_backdrop_dsc;
	}
	// The picture a page is showing is about to be drawn over or replaced:
	// nothing may be drawn from the cache of the old one.
	if (glass_backdrop_pixels) {
		lv_image_cache_drop(&glass_backdrop_dsc);
	}
	return glass_backdrop_build(w, h, active->dark) ? &glass_backdrop_dsc : NULL;
}

void theme_glass_backdrop_release(void) {
	if (!glass_backdrop_pixels) {
		return;
	}
	lv_image_cache_drop(&glass_backdrop_dsc);
	free(glass_backdrop_pixels);
	glass_backdrop_pixels = NULL;
}

bool theme_glass_player(void) { return theme_glass_dressed() && theme_glass_player_wanted(); }

bool theme_glass_player_take_old(void) {
	bool was = theme_glass_player();
	if (theme_glass_player_wanted()) {
		glass_player = 0;
		config_set_bool("ui", "glass_player", false);
	}
	return was;
}

bool theme_glass_panel(void) { return theme_glass_dressed() && theme_glass_panel_wanted(); }

void theme_set_glass_player(bool on) {
	if (theme_glass_player_wanted() == on) {
		return;
	}
	glass_player = on ? 1 : 0;
	config_set_bool("ui", "glass_player", on);
	config_save();
	theme_look_changed();
}

void theme_set_glass_panel(bool on) {
	if (theme_glass_panel_wanted() == on) {
		return;
	}
	glass_panel = on ? 1 : 0;
	config_set_bool("ui", "glass_panel", on);
	config_save();
	theme_look_changed();
}

// The Nothing skin's player: one choice of three ([ui] nothing_player),
// offered while the Nothing skin (or Nothing Light) is worn whole. 0 is the
// usual Now Playing in the skin's colours, 1 the record under the sleeve, 2
// the cassette.
static int nothing_player = -1;

// The name a skin, icon pack or font folder is shown under. The Nothing
// skin is called "Not a Thing" wherever it is shown; its files, folders and the
// saved settings keep the old name, so nothing on a card has to move.
const char *theme_shown_name(const char *name) {
	if (!name) {
		return "";
	}
	if (strncmp(name, "Nothing", 7) == 0 && (name[7] == 0 || name[7] == ' ')) {
		static char shown[4][64];
		static int next;
		char *out = shown[next];
		next = (next + 1) % 4;
		snprintf(out, sizeof(shown[0]), "Not a Thing%s", name + 7);
		return out;
	}
	return name;
}

bool theme_nothing_dressed(void) {
	return theme_skin_dressed() && strncmp(skins[skin_index].name, "Nothing", 7) == 0;
}

int theme_nothing_player(void) {
	if (nothing_player < 0) {
		// Before this was one choice it was two switches; carry them over.
		int old = config_get_bool("ui", "nothing_turntable", false)
					  ? (config_get_bool("ui", "nothing_cassette", false) ? THEME_NOTHING_CASSETTE : THEME_NOTHING_RECORD)
					  : THEME_NOTHING_BASIC;
		nothing_player = (int)config_get_int("ui", "nothing_player", old);
		if (nothing_player < THEME_NOTHING_BASIC || nothing_player > THEME_NOTHING_CASSETTE) {
			nothing_player = THEME_NOTHING_BASIC;
		}
		// The cover layout and the skin's own player are one choice now, the
		// later one winning. A setup made before that, with both on, keeps the
		// cover layout, which is what it opened on.
		if (nothing_player != THEME_NOTHING_BASIC && config_get_int("player", "cover_screen", 0) != 0) {
			nothing_player = THEME_NOTHING_BASIC;
			config_set_int("ui", "nothing_player", THEME_NOTHING_BASIC);
		}
	}
	return nothing_player;
}

void theme_set_nothing_player(int style) {
	if (theme_nothing_player() == style) {
		return;
	}
	nothing_player = style;
	config_set_int("ui", "nothing_player", style);
	config_save();
	theme_look_changed();
}

bool theme_turntable(void) {
	return theme_nothing_player() != THEME_NOTHING_BASIC;
}

bool theme_cassette_wanted(void) { return theme_nothing_player() == THEME_NOTHING_CASSETTE; }

bool theme_skin_player(void) { return theme_turntable() || theme_mosaic_player(); }

// The Nothing skin's control centre in dots ([ui] nothing_dot_panel): glyphs
// as dot matrices, the title in the dot face, the brightness bar as a row of
// dots. A switch of its own on the skin's options page.
static int dot_panel = -1;

bool theme_dot_panel_wanted(void) {
	if (dot_panel < 0) {
		dot_panel = config_get_bool("ui", "nothing_dot_panel", false) ? 1 : 0;
	}
	return dot_panel == 1;
}

bool theme_dot_panel(void) { return theme_nothing_dressed() && theme_dot_panel_wanted(); }

void theme_set_dot_panel(bool on) {
	if (theme_dot_panel_wanted() == on) {
		return;
	}
	dot_panel = on ? 1 : 0;
	config_set_bool("ui", "nothing_dot_panel", on);
	config_save();
	theme_look_changed();
}

void theme_flat_row(lv_obj_t *row) {
	if (!row) {
		return;
	}
	lv_obj_add_style(row, &theme_style_flat, 0);
	lv_obj_add_style(row, &theme_style_flat_pressed, LV_STATE_PRESSED);
}

static bool square_look(void) { return theme_skin_dressed() && skins[skin_index].square; }

static int effective_radius(void) { return square_look() ? 0 : card_radius; }

void theme_look_changed(void) {
	apply_palette();
	refresh_all();
}

// Pushes the active palette into the shared styles.
static void apply_palette(void) {
	lv_style_set_bg_color(&theme_style_screen, active->screen_bg);
	if (active->dark && wallpaper_ready && wallpaper_opa > 0) {
		lv_style_set_bg_image_src(&theme_style_screen, &wallpaper_dsc);
		lv_style_set_bg_image_opa(&theme_style_screen, LV_OPA_COVER);
	} else {
		lv_style_set_bg_image_src(&theme_style_screen, NULL);
	}

	lv_opa_t panel_opa = LV_OPA_COVER;
	lv_opa_t card_opa = LV_OPA_COVER;
	if (card_surface == THEME_CARD_GLASS) {
		panel_opa = (active->dark && wallpaper_ready) ? LV_OPA_80 : LV_OPA_COVER;
		card_opa = (active->dark && wallpaper_ready) ? LV_OPA_50 : LV_OPA_90;
	} else if (card_surface == THEME_CARD_TRANSLUCENT && active->dark && wallpaper_ready) {
		panel_opa = LV_OPA_90;
		card_opa = LV_OPA_80;
	}

	lv_style_set_bg_color(&theme_style_panel, active->panel);
	lv_style_set_bg_opa(&theme_style_panel, panel_opa);

	lv_style_set_bg_color(&theme_style_card, active->surface);
	lv_style_set_bg_opa(&theme_style_card, card_opa);
	lv_style_set_radius(&theme_style_card, effective_radius());
	lv_style_set_text_color(&theme_style_card, active->text_primary);

	if (border_style == THEME_BORDER_NONE || square_look()) {
		lv_style_set_border_width(&theme_style_card, 0);
	} else if (border_style == THEME_BORDER_ACCENT) {
		lv_style_set_border_color(&theme_style_card, active->accent);
		lv_style_set_border_width(&theme_style_card, 1);
		lv_style_set_border_opa(&theme_style_card, LV_OPA_70);
	} else if (active->dark || card_surface == THEME_CARD_GLASS) {
		lv_style_set_border_color(&theme_style_card, THEME_PRESETS[preset_index].border);
		lv_style_set_border_width(&theme_style_card, 1);
		lv_style_set_border_opa(&theme_style_card, card_surface == THEME_CARD_GLASS ? LV_OPA_70 : LV_OPA_50);
	} else {
		lv_style_set_border_width(&theme_style_card, 0);
	}

	lv_style_set_bg_color(&theme_style_card_pressed, active->surface_pressed);
	lv_style_set_radius(&theme_style_card_pressed, effective_radius());
	if (border_style == THEME_BORDER_NONE || square_look()) {
		lv_style_set_border_width(&theme_style_card_pressed, 0);
	} else if (border_style == THEME_BORDER_ACCENT) {
		lv_style_set_border_color(&theme_style_card_pressed, active->accent);
		lv_style_set_border_width(&theme_style_card_pressed, 2);
		lv_style_set_border_opa(&theme_style_card_pressed, LV_OPA_COVER);
	} else if (active->dark || card_surface == THEME_CARD_GLASS) {
		lv_style_set_border_color(&theme_style_card_pressed, active->text_primary);
		lv_style_set_border_width(&theme_style_card_pressed, 1);
		lv_style_set_border_opa(&theme_style_card_pressed, LV_OPA_60);
	} else {
		lv_style_set_border_width(&theme_style_card_pressed, 0);
	}

	// The text look's rows: a list of lines on the page, not a stack of cards.
	// Empty outside it, so a row that wears these keeps its card.
	lv_style_reset(&theme_style_flat);
	lv_style_reset(&theme_style_flat_pressed);
	if (theme_text_menu()) {
		lv_style_set_bg_opa(&theme_style_flat, LV_OPA_TRANSP);
		lv_style_set_border_width(&theme_style_flat, 0);
		lv_style_set_radius(&theme_style_flat, 0);
		lv_style_set_bg_color(&theme_style_flat_pressed, active->text_primary);
		lv_style_set_bg_opa(&theme_style_flat_pressed, LV_OPA_20);
		lv_style_set_border_width(&theme_style_flat_pressed, 0);
		lv_style_set_radius(&theme_style_flat_pressed, 0);
	}

	lv_style_set_text_color(&theme_style_text, active->text_primary);
	lv_style_set_text_color(&theme_style_text_dim, active->text_secondary);

	lv_style_set_image_recolor(&theme_style_icon, active->text_primary);

	lv_style_set_bg_color(&theme_style_switch, active->surface_pressed);
	lv_style_set_bg_color(&theme_style_switch_checked, active->accent);

	lv_style_set_bg_color(&theme_style_accent_bg, active->accent);
	lv_style_set_bg_color(&theme_style_slider_track, active->text_secondary);
}

void theme_init(void) {
	// The start screen (splash.c) sets the palette up before gui_init() does.
	static bool done;
	if (done) {
		return;
	}
	done = true;
	lv_style_init(&theme_style_screen);
	lv_style_set_bg_opa(&theme_style_screen, LV_OPA_COVER);

	lv_style_init(&theme_style_panel);
	lv_style_set_bg_opa(&theme_style_panel, LV_OPA_COVER);

	lv_style_init(&theme_style_card);
	lv_style_set_bg_opa(&theme_style_card, LV_OPA_COVER);

	lv_style_init(&theme_style_card_pressed);
	lv_style_set_bg_opa(&theme_style_card_pressed, LV_OPA_COVER);
	// The default theme grows a pressed button by a few pixels; on a list of
	// cards that reads as the row jumping out of the list, so pin it flat.
	lv_style_set_transform_width(&theme_style_card_pressed, 0);
	lv_style_set_transform_height(&theme_style_card_pressed, 0);

	lv_style_init(&theme_style_flat);
	lv_style_init(&theme_style_flat_pressed);

	lv_style_init(&theme_style_text);
	lv_style_init(&theme_style_text_dim);

	lv_style_init(&theme_style_icon);
	lv_style_set_image_recolor_opa(&theme_style_icon, LV_OPA_COVER);

	lv_style_init(&theme_style_switch);
	lv_style_set_bg_opa(&theme_style_switch, LV_OPA_COVER);
	lv_style_init(&theme_style_switch_checked);
	lv_style_set_bg_opa(&theme_style_switch_checked, LV_OPA_COVER);

	lv_style_init(&theme_style_accent_bg);
	lv_style_set_bg_opa(&theme_style_accent_bg, LV_OPA_COVER);
	lv_style_init(&theme_style_slider_track);
	lv_style_set_bg_opa(&theme_style_slider_track, LV_OPA_40);
	lv_style_set_radius(&theme_style_slider_track, LV_RADIUS_CIRCLE);

	// Load saved theme preset (defaults to 0 = CpUnk).
	preset_index = (int)config_get_int("ui", "theme_preset", 0);
	if (preset_index < 0 || preset_index >= THEME_PRESET_COUNT) {
		preset_index = 0;
	}
	palette_light = THEME_PRESETS[THEME_PRESET_COUNT - 1].palette;
	if (THEME_PRESETS[preset_index].palette.dark) {
		last_dark_preset = preset_index;
		palette_dark = THEME_PRESETS[preset_index].palette;
		dark_selected = true;
	} else {
		last_dark_preset = 0;
		palette_dark = THEME_PRESETS[0].palette;
		dark_selected = false;
	}

	// Optional accent override; only applied if the user explicitly picked an accent circle.
	accent_index = (int)config_get_int("ui", "accent", 0);
	if (accent_index < 0 || accent_index >= THEME_ACCENT_COUNT) {
		accent_index = 0;
	}
	custom_accent_override = config_get_bool("ui", "accent_override", false);
	custom_hue = (int)config_get_int("ui", "accent_hue", -1);
	custom_saturation = (int)config_get_int("ui", "accent_saturation", 85);
	if (custom_saturation < 0) custom_saturation = 0;
	if (custom_saturation > 100) custom_saturation = 100;
	if (custom_accent_override) {
		if (custom_hue >= 0 && custom_hue < 360) {
			palette_dark.accent = color_from_hs(custom_hue, custom_saturation, true);
			palette_light.accent = color_from_hs(custom_hue, custom_saturation, false);
		} else {
			palette_dark.accent = ACCENT_COLORS[accent_index];
			palette_light.accent = ACCENT_COLORS[accent_index];
		}
	}

	dynamic_tint = config_get_bool("ui", "dynamic_tint", false);

	load_skins();
	const char *saved_skin = config_get("ui", "compas_skin", "");
	for (int i = 0; saved_skin && saved_skin[0] && i < skin_count; i++) {
		if (strcmp(skins[i].name, saved_skin) == 0) {
			skin_index = i;
		}
	}
	if (skin_index >= 0) {
		dynamic_tint = false;
	}

	int cs = (int)config_get_int("ui", "card_surface", THEME_CARD_TRANSLUCENT);
	if (cs < THEME_CARD_TRANSLUCENT || cs > THEME_CARD_GLASS) cs = THEME_CARD_TRANSLUCENT;
	card_surface = (theme_card_surface_t)cs;

	card_radius = (int)config_get_int("ui", "card_radius", 12);
	if (card_radius != 0 && card_radius != 6 && card_radius != 12 && card_radius != 20) {
		card_radius = 12;
	}

	int bs = (int)config_get_int("ui", "border_style", THEME_BORDER_SUBTLE);
	if (bs < THEME_BORDER_SUBTLE || bs > THEME_BORDER_NONE) bs = THEME_BORDER_SUBTLE;
	border_style = (theme_border_style_t)bs;

	mono_grid_icons = config_get_bool("ui", "mono_grid_icons", false);

	wallpaper_load();
	rebuild_active();
	apply_palette();

	// The marker on the flash may be missing or older than these settings.
	bootlogo_follow(active->dark, accent_index);
}

void theme_apply_slider_knob(lv_obj_t *slider) {
	if (!slider) {
		return;
	}
	bool dark = theme()->dark;
	lv_obj_set_style_border_color(slider, dark ? lv_color_black() : lv_color_make(120, 120, 120), LV_PART_KNOB);
	lv_obj_set_style_border_opa(slider, dark ? LV_OPA_10 : LV_OPA_COVER, LV_PART_KNOB);
	lv_obj_set_style_border_width(slider, dark ? 1 : 2, LV_PART_KNOB);
}

void theme_register_refresh(theme_refresh_cb_t cb) {
	if (!cb) {
		return;
	}

	if (refresh_cb_count == refresh_cb_capacity) {
		int wanted = refresh_cb_capacity ? refresh_cb_capacity * 2 : 16;
		theme_refresh_cb_t *grown = realloc(refresh_cbs, (size_t)wanted * sizeof(*grown));
		if (!grown) {
			// A device that cannot find a few dozen bytes has bigger problems,
			// but a registration must never be lost unnoticed.
			fprintf(stderr, "theme: out of memory for refresh callback number %d\n",
					refresh_cb_count + 1);
			return;
		}
		refresh_cbs = grown;
		refresh_cb_capacity = wanted;
	}

	refresh_cbs[refresh_cb_count++] = cb;
}

const theme_palette_t *theme(void) { return active; }

bool theme_is_dark(void) { return active->dark; }

void theme_set_dark(bool dark) {
	if (skin_index >= 0) {
		dark_selected = !dark; // theme_toggle drops the skin and flips to `dark`
		theme_toggle();
		return;
	}
	if (active->dark == dark) {
		return;
	}
	theme_toggle();
}

// Which palette the pages on screen were last walked for.
//
// lv_obj_report_style_change(NULL) walks every object of every screen and
// refreshes each one against its whole subtree. The pages here are built at
// startup and stay built, so that is the entire interface -- thousands of
// objects -- for a change that moves nothing but colours, and it takes far
// longer than a frame: the finger is still on the switch when it starts.
//
// A colour is read out of the style at draw time, so the page in front of the
// user is the only one that has to be walked at the moment of the change. The
// pages behind it are walked the first time they are shown again, which is
// where a redraw was going to happen anyway.
static unsigned palette_generation = 1;

static struct screen_generation {
	lv_obj_t *screen;
	unsigned generation;
} *screen_gens;
static int screen_gen_count;
static int screen_gen_capacity;

// True when `screen` still carries an older palette than the one in force, and
// records it as walked for this one. A screen this has never seen is taken as
// current: it was built from the styles as they stand.
//
// An allocation that fails costs a walk per page change rather than a page
// with the wrong colours, which is why the failure is silent here.
static bool screen_is_stale(lv_obj_t *screen) {
	for (int i = 0; i < screen_gen_count; i++) {
		if (screen_gens[i].screen != screen) {
			continue;
		}
		if (screen_gens[i].generation == palette_generation) {
			return false;
		}
		screen_gens[i].generation = palette_generation;
		return true;
	}

	if (screen_gen_count == screen_gen_capacity) {
		int wanted = screen_gen_capacity ? screen_gen_capacity * 2 : 32;
		struct screen_generation *grown = realloc(screen_gens, (size_t)wanted * sizeof(*grown));
		if (!grown) {
			return true;
		}
		screen_gens = grown;
		screen_gen_capacity = wanted;
	}

	screen_gens[screen_gen_count].screen = screen;
	screen_gens[screen_gen_count].generation = palette_generation;
	screen_gen_count++;
	return false;
}

// One tree, refreshed against the styles it carries. LV_STYLE_PROP_ANY takes
// the object's own properties and recurses into its children.
static void refresh_tree(lv_obj_t *obj) {
	if (obj) {
		lv_obj_refresh_style(obj, LV_PART_ANY, LV_STYLE_PROP_ANY);
	}
}

void theme_notify_screen_shown(lv_obj_t *screen) {
	if (screen && screen_is_stale(screen)) {
		refresh_tree(screen);
	}
}

// Repaints after a palette change: the page on screen and the three layers the
// status bar, the player sheet and the popups live on, then the callbacks,
// which catch what cannot be expressed as a shared style -- an icon recoloured
// at runtime, the blurred artwork behind the controls. Those run for every
// page, on screen or not, and cost about as much as one frame in total.
static int batch_depth;
static bool batch_dirty;

bool theme_batch_open(void) { return batch_depth > 0; }

void theme_batch_touch(void) {
	if (batch_depth > 0) {
		batch_dirty = true;
	}
}

void theme_batch_begin(void) { batch_depth++; }

static void refresh_all(void) {
	if (batch_depth > 0) {
		batch_dirty = true; // once, when the batch closes
		return;
	}
	palette_generation++;

	lv_obj_t *screen = lv_screen_active();
	screen_is_stale(screen);
	refresh_tree(screen);
	refresh_tree(lv_layer_top());
	refresh_tree(lv_layer_sys());
	refresh_tree(lv_layer_bottom());

	for (int i = 0; i < refresh_cb_count; i++) {
		refresh_cbs[i]();
	}
}

void theme_batch_end(void) {
	if (batch_depth > 0 && --batch_depth == 0 && batch_dirty) {
		batch_dirty = false;
		refresh_all();
	}
}

void theme_set_skin(int index) {
	if (index < -1 || index >= skin_count) {
		index = -1;
	}
	if (index == skin_index) {
		return;
	}
	skin_index = index;
	if (index >= 0 && dynamic_tint) {
		// A skin brings its own colours: the tint would repaint them.
		dynamic_tint = false;
		config_set_bool("ui", "dynamic_tint", false);
	}
	rebuild_active();
	apply_palette();
	config_set("ui", "compas_skin", index >= 0 ? skins[index].name : "");
	config_save();
	bootlogo_follow(active->dark, accent_index);
	refresh_all();
}

const char *theme_preset_name(int index) {
	if (index < 0 || index >= THEME_PRESET_COUNT) {
		index = 0;
	}
	return THEME_PRESETS[index].name;
}

int theme_get_preset(void) { return preset_index; }

const theme_palette_t *theme_preset_palette(int index) {
	if (index < 0 || index >= THEME_PRESET_COUNT) {
		index = 0;
	}
	return &THEME_PRESETS[index].palette;
}

typedef struct {
	unsigned seq;
	char path[512];
	int scale_pct;
	int pan_x;
	int pan_y;
	uint16_t *pixels;
	int w;
	int h;
} preset_wp_job_t;

static unsigned preset_wp_seq;

static void preset_wp_done_cb(void *arg) {
	preset_wp_job_t *job = (preset_wp_job_t *)arg;
	if (job->seq == preset_wp_seq && !wallpaper_saved_path[0] && job->pixels) {
		lv_style_set_bg_image_src(&theme_style_screen, NULL);
		free(wallpaper_raw_pixels);
		free(wallpaper_pixels);
		wallpaper_raw_pixels = job->pixels;
		wallpaper_pixels = NULL;
		wallpaper_w = job->w;
		wallpaper_h = job->h;
		rebuild_wallpaper_blended();
		apply_palette();
		refresh_all();
	} else {
		free(job->pixels);
	}
	free(job);
}

static void *preset_wp_thread(void *arg) {
	preset_wp_job_t *job = (preset_wp_job_t *)arg;
	job->pixels = theme_decode_wallpaper_rgb565(job->path, theme_panel_w(), theme_panel_h(),
												  job->scale_pct, job->pan_x, job->pan_y,
												  &job->w, &job->h);
	if (!gui_post(preset_wp_done_cb, job)) {
		free(job->pixels);
		free(job);
	}
	return NULL;
}

void theme_set_preset(int index) {
	if (index < 0 || index >= THEME_PRESET_COUNT) {
		return;
	}
	preset_index = index;
	// A preset is a palette of its own: it leaves the Compas skin.
	if (skin_index >= 0) {
		skin_index = -1;
		config_set("ui", "compas_skin", "");
	}
	preset_wp_seq++;
	custom_accent_override = false;
	custom_hue = -1;
	custom_saturation = 85;
	if (THEME_PRESETS[index].palette.dark) {
		last_dark_preset = index;
		palette_dark = THEME_PRESETS[index].palette;
		dark_selected = true;
	} else {
		palette_light = THEME_PRESETS[index].palette;
		dark_selected = false;
	}
	rebuild_active();

	// If using the theme-default wallpaper (not a custom file or "none"), swap
	// to this theme's 480x800 wallpaper (from SD .local/wallpapers or flash)
	// asynchronously so the UI responds immediately without blocking on PNG decode.
	bool async_wp_queued = false;
	const char *default_wp = preset_default_wallpaper();
	if (!wallpaper_saved_path[0] && default_wp) {
		preset_wp_job_t *job = calloc(1, sizeof(*job));
		if (job) {
			job->seq = preset_wp_seq;
			snprintf(job->path, sizeof(job->path), "%s", default_wp);
			job->scale_pct = wallpaper_scale_pct;
			job->pan_x = wallpaper_pan_x;
			job->pan_y = wallpaper_pan_y;
			pthread_t th;
			if (pthread_create(&th, NULL, preset_wp_thread, job) == 0) {
				pthread_detach(th);
				async_wp_queued = true;
			} else {
				free(job);
			}
		}
	}
	if (!async_wp_queued && active->dark) {
		rebuild_wallpaper_blended();
	}
	apply_palette();

	config_set_int("ui", "theme_preset", preset_index);
	config_set_bool("ui", "dark_theme", active->dark);
	config_set_bool("ui", "accent_override", false);
	config_set_int("ui", "accent_hue", -1);
	config_set_int("ui", "accent_saturation", 85);
	config_save();

	bootlogo_follow(active->dark, accent_index);
	refresh_all();
}

void theme_toggle(void) {
	int target = dark_selected ? (THEME_PRESET_COUNT - 1) : last_dark_preset;
	theme_set_preset(target);
}

void theme_set_accent(int index) {
	if (index < 0 || index >= THEME_ACCENT_COUNT) {
		index = 0;
	}
	accent_index = index;
	custom_accent_override = true;
	custom_hue = -1;
	palette_dark.accent = ACCENT_COLORS[index];
	palette_light.accent = ACCENT_COLORS[index];
	rebuild_active(); // the tint is drawn from the accent, so it moves with it
	if (dynamic_tint) {
		rebuild_wallpaper_blended();
	}
	apply_palette();

	config_set_int("ui", "accent", index);
	config_set_bool("ui", "accent_override", true);
	config_set_int("ui", "accent_hue", -1);
	config_save();

	bootlogo_follow(active->dark, accent_index);

	refresh_all();
}

static void apply_custom_hs(void) {
	custom_accent_override = true;
	palette_dark.accent = color_from_hs(custom_hue, custom_saturation, true);
	palette_light.accent = color_from_hs(custom_hue, custom_saturation, false);
	rebuild_active();
	apply_palette();
	refresh_all();
}

void theme_set_custom_accent_hue(int hue) {
	hue = ((hue % 360) + 360) % 360;
	if (custom_hue < 0) {
		// Preserve the current accent's saturation when starting from a preset,
		// unless it is near-monochrome (e.g. Ash), where dragging Hue should
		// immediately show colour.
		rgb_to_hs(active->accent, NULL, &custom_saturation);
		if (custom_saturation < 20) {
			custom_saturation = 80;
		}
	}
	custom_hue = hue;
	apply_custom_hs();
}

void theme_set_custom_accent_saturation(int sat) {
	if (sat < 0) sat = 0;
	if (sat > 100) sat = 100;
	if (custom_hue < 0) {
		// Derive starting hue from the active accent so adjusting saturation
		// modifies the current colour instead of jumping to red.
		rgb_to_hs(active->accent, &custom_hue, NULL);
	}
	custom_saturation = sat;
	apply_custom_hs();
}

void theme_commit_custom_accent(void) {
	if (!custom_accent_override || custom_hue < 0) {
		return;
	}
	if (dynamic_tint) {
		rebuild_wallpaper_blended();
		apply_palette();
		refresh_all();
	}
	config_set_bool("ui", "accent_override", true);
	config_set_int("ui", "accent_hue", custom_hue);
	config_set_int("ui", "accent_saturation", custom_saturation);
	config_save();
}

void theme_set_card_root(const char *sd_root) {
	if (sd_root && sd_root[0]) {
		snprintf(sd_wallpaper_dir, sizeof(sd_wallpaper_dir), "%s/.local/wallpapers", sd_root);
	} else {
		sd_wallpaper_dir[0] = '\0';
	}
}

bool theme_dynamic_tint(void) { return dynamic_tint; }

void theme_set_dynamic_tint(bool on) {
	if (dynamic_tint == on) {
		return;
	}
	dynamic_tint = on;
	if (on && skin_index >= 0) {
		// The tint is drawn over Sonix's own palette, not over a skin.
		skin_index = -1;
		config_set("ui", "compas_skin", "");
	}
	rebuild_active();
	rebuild_wallpaper_blended();
	apply_palette();

	config_set_bool("ui", "dynamic_tint", on);
	config_save();

	refresh_all();
}

theme_card_surface_t theme_get_card_surface(void) { return card_surface; }

void theme_set_card_surface(theme_card_surface_t surface) {
	if (surface < THEME_CARD_TRANSLUCENT || surface > THEME_CARD_GLASS) {
		surface = THEME_CARD_TRANSLUCENT;
	}
	if (card_surface == surface) {
		return;
	}
	card_surface = surface;
	config_set_int("ui", "card_surface", (int)surface);
	config_save();
	apply_palette();
	refresh_all();
}

int theme_get_card_radius(void) { return card_radius; }

void theme_set_card_radius(int px) {
	if (px != 0 && px != 6 && px != 12 && px != 20) {
		px = 12;
	}
	if (card_radius == px) {
		return;
	}
	card_radius = px;
	config_set_int("ui", "card_radius", px);
	config_save();
	apply_palette();
	refresh_all();
}

theme_border_style_t theme_get_border_style(void) { return border_style; }

void theme_set_border_style(theme_border_style_t style) {
	if (style < THEME_BORDER_SUBTLE || style > THEME_BORDER_NONE) {
		style = THEME_BORDER_SUBTLE;
	}
	if (border_style == style) {
		return;
	}
	border_style = style;
	config_set_int("ui", "border_style", (int)style);
	config_save();
	apply_palette();
	refresh_all();
}

bool theme_get_mono_grid_icons(void) { return mono_grid_icons; }

void theme_set_mono_grid_icons(bool on) {
	if (mono_grid_icons == on) {
		return;
	}
	mono_grid_icons = on;
	config_set_bool("ui", "mono_grid_icons", on);
	config_save();
	refresh_all();
}
