#include "settingsrow.h"
#include "src/gui/shell/scrolltext.h"

// LVGL 9.2 made lv_event_t opaque and moved its fields here. This file swaps
// e->user_data around a wrapped callback, which is a write, and there is no
// public setter for it.
#include "lvgl/src/misc/lv_event_private.h"

#include "lvgl/lvgl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

// Matches the floating back button, which the heading sits beside.
#define CORNER_BTN_SIZE 56
// Gap pages leave between two corner buttons: 6 px where they are placed by
// slot, 4 px in the flex shelf medialist uses. The larger value is the one to
// reserve, since underestimating it lets a heading run under a button.
#define CORNER_SLOT_GAP 6

#define ROW_HEIGHT 100

// A toggle card that also carries a slider, at its open height.
#define TOGGLE_SLIDER_OPEN_H 192

// Stepped slider: a thin round track with a small mark on each intermediate
// value. Slightly thicker than Adwaita's own trough: on a 480 px panel held at
// arm's length, 6 px is a hairline with no room for the step marks.
#define SLIDER_TRACK_HEIGHT 14
#define SLIDER_TICK_WIDTH 3
// Marks sit inside the track, so they are shorter than it and centred on it.
#define SLIDER_TICK_HEIGHT 6
// Past this many positions the marks stop helping: on a 400 px track forty
// notches read as a dotted line, not a scale. Finer sliders (Soundfield width,
// 0.00 to 2.00 in steps of 0.05) go without.
#define SLIDER_TICK_MAX_STEPS 16
#define ROW_RADIUS 12 // Adwaita boxed-list corner radius
#define ROW_GAP 8

// Every page heading, row name and card name goes through this file, so the
// tr() calls live here rather than in thirty call sites. A name that is not a
// known key (a user-typed preset, an SSID) comes back from tr() unchanged.
static void fit_title(lv_obj_t *label, int width);
static void head_dress(lv_obj_t *head);

// Every heading built here, so a change of text size can fit them again: the
// step each one settled on was chosen at the old size. Its width is the
// label's own, which is what both callers of fit_title() pass.
#define SETTINGSROW_MAX_TITLES 160
static lv_obj_t *titles[SETTINGSROW_MAX_TITLES];
// With the text menu on (theme_text_menu()), a page's heading is shown large,
// thin, lower-case and faded instead: heads[i] stands in for titles[i]. Made
// when its page is first shown that way (settingsrow_big_heading()).
static lv_obj_t *heads[SETTINGSROW_MAX_TITLES];
// How many corner buttons the page said it keeps beside its heading, or -1
// when it never said: the big heading stops short of those.
static int8_t corner_said[SETTINGSROW_MAX_TITLES];
// Whether the page moves those buttons under the heading in the text look,
// which then has the whole line to itself.
static bool corner_low[SETTINGSROW_MAX_TITLES];
static int corner_pad = 16;
static int title_count;
static int title_top;

static void title_deleted_cb(lv_event_t *e) {
	lv_obj_t *label = lv_event_get_target(e);
	for (int i = 0; i < title_count; i++) {
		if (titles[i] == label) {
			// Its big heading is a child of the same page and goes with it.
			titles[i] = titles[--title_count];
			heads[i] = heads[title_count];
			corner_said[i] = corner_said[title_count];
			corner_low[i] = corner_low[title_count];
			heads[title_count] = NULL;
			return;
		}
	}
}

// The text look's big heading, opened at the panel's own scale: 72 px was
// picked on a 480 px wide screen, a fifth of it and the look's statement;
// on the AP80's 360 px it swallowed the page, so there it settles at 48 px,
// growing to 72 with the width between. From the font in force -- a skin's
// when one is worn whole, the default otherwise. One face at a time: the
// panel does not change size, and a font change re-opens it through
// refit_titles().
static lv_font_t *head_font;
static int head_font_px;

static void refit_titles(void) {
	if (head_font) {
		fonts_preview_close(head_font); // the font in force may be another one
		head_font = NULL;
		head_font_px = 0;
	}
	for (int i = 0; i < title_count; i++) {
		fit_title(titles[i], lv_obj_get_style_width(titles[i], LV_PART_MAIN));
		if (heads[i]) {
			head_dress(heads[i]);
		}
	}
}

static const lv_font_t *big_head_font(lv_obj_t *screen) {
	int w = lv_display_get_horizontal_resolution(lv_obj_get_display(screen));
	int px = 48 + (w - 360) * 24 / 120; // 48 at 360, 72 at 480
	if (px < 48) {
		px = 48;
	}
	if (px > 72) {
		px = 72;
	}
	if (!head_font || head_font_px != px) {
		lv_font_t *f = fonts_preview_open(fonts_get_custom(), px);
		if (!f) {
			return &font_ui_72; // no face at that size: the old statement
		}
		if (head_font) {
			fonts_preview_close(head_font);
		}
		head_font = f;
		head_font_px = px;
	}
	return head_font;
}

const lv_font_t *settingsrow_head_font(void) {
	return head_font ? head_font : &font_ui_72;
}

lv_obj_t *settingsrow_title(lv_obj_t *screen, gui_config_t *cfg, const char *text) {
	lv_obj_t *label = lv_label_create(screen);
	lv_label_set_text(label, tr(text));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, &font_ui_32, 0);
	// Scrolls when even the smallest step of fit_title() leaves it too wide.
	scrolltext_auto(label);

	// Beside the back button, not above it: the two read as one header row.
	int left = cfg->padding + CORNER_BTN_SIZE + 14;
	lv_obj_set_width(label, cfg->screen_width - left - cfg->padding - CORNER_BTN_SIZE - 14);
	// Always one line. LV_LABEL_LONG_DOT wraps first and puts the ellipsis at
	// the end of the last line that fits, so a long album name would grow the
	// header to two lines; pinning the height to one line makes it truncate
	// instead.
	lv_obj_set_height(label, lv_font_get_line_height(&font_ui_32));
	fit_title(label, cfg->screen_width - left - cfg->padding - CORNER_BTN_SIZE - 14);
	lv_obj_align(label, LV_ALIGN_TOP_LEFT, left, cfg->top_bar_height + cfg->padding + 10);

	if (title_count == 0) {
		fonts_register_change(refit_titles);
	}
	title_top = cfg->top_bar_height;
	if (title_count < SETTINGSROW_MAX_TITLES) {
		heads[title_count] = NULL;
		corner_said[title_count] = -1;
		corner_low[title_count] = false;
		corner_pad = cfg->padding;
		titles[title_count++] = label;
		lv_obj_add_event_cb(label, title_deleted_cb, LV_EVENT_DELETE, NULL);
	}

	return label;
}

static void head_lower(char *dst, size_t cap, const char *src) {
	// ASCII and the two-byte Latin ranges the menus use; the rest as it is.
	size_t o = 0;
	const unsigned char *p = (const unsigned char *)src;
	while (*p && o + 3 < cap) {
		if (*p < 0x80) {
			dst[o++] = (char)((*p >= 'A' && *p <= 'Z') ? *p + 32 : *p);
			p++;
		} else if ((*p & 0xE0) == 0xC0 && p[1]) {
			uint32_t c = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
			if (c >= 0xC0 && c <= 0xDE && c != 0xD7) c += 32;
			else if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) c |= 1;
			else if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) c = (c & 1) ? c + 1 : c;
			else if (c >= 0x410 && c <= 0x42F) c += 32;
			else if (c >= 0x400 && c <= 0x40F) c += 80;
			dst[o++] = (char)(0xC0 | (c >> 6));
			dst[o++] = (char)(0x80 | (c & 0x3F));
			p += 2;
		} else {
			dst[o++] = (char)*p++;
		}
	}
	dst[o] = 0;
}

static void head_x_cb(void *obj, int32_t v) { lv_obj_set_style_translate_x(obj, v, 0); }

// The room at the right of a heading that its page's corner buttons stand in.
static int corner_room(int i) {
	int n = corner_low[i] ? 0 : corner_said[i];
	return n > 0 ? corner_pad + n * CORNER_BTN_SIZE + (n - 1) * CORNER_SLOT_GAP - 8 : 0; // up to the glyph of the first
}

int settingsrow_title_corner_room(lv_obj_t *title) {
	for (int i = 0; i < title_count; i++) {
		if (titles[i] == title) {
			return corner_room(i);
		}
	}
	return 0;
}

static void head_place(int i, lv_obj_t *screen);

void settingsrow_title_corner_below(lv_obj_t *title, bool below) {
	for (int i = 0; i < title_count; i++) {
		if (titles[i] == title) {
			if (corner_low[i] != below) {
				corner_low[i] = below;
				if (heads[i]) {
					head_place(i, lv_obj_get_parent(title));
				}
			}
			return;
		}
	}
}

static void head_place_at(lv_obj_t *head, lv_obj_t *title, lv_obj_t *screen, int room) {
	int32_t left = lv_obj_get_x(title) > 0 ? lv_obj_get_x(title) - 8 : 70;
	int32_t sw = lv_obj_get_width(screen) > 0 ? lv_obj_get_width(screen) : 360;
	int32_t hh = lv_font_get_line_height(big_head_font(screen));
	lv_obj_set_size(head, sw - left - room, hh);
	// Visually centred on the row the back chevron stands in. Centring the
	// line box instead let lower-case headings sit low: the box counts the
	// ascender room and the descender room alike, while the eye centres the
	// x-height band -- where "settings" and friends actually live. The row's
	// centre is the corner button's (56 px) under the status bar; a font
	// without metrics falls back to the box centre of the page title.
	int32_t top;
	const lv_font_t *hf = big_head_font(screen);
	lv_font_glyph_dsc_t gx;
	if (lv_font_get_glyph_dsc(hf, &gx, 'x', 0) && gx.box_h) {
		// The x glyph's band: its top sits (line_height - base_line) - box_h -
		// ofs_y under the label's top and its foot is the baseline, so the
		// band's centre is that far under the label's top too.
		top = title_top + corner_pad + 28 - (hf->line_height - hf->base_line) + (gx.box_h + gx.ofs_y) / 2;
	} else {
		int32_t ty = lv_obj_get_y(title);
		int32_t th = lv_obj_get_height(title);
		if (th <= 0) {
			th = lv_font_get_line_height(&font_ui_32);
			ty = title_top + corner_pad + 10;
		}
		top = ty + (th - hh) / 2;
	}
	lv_obj_set_pos(head, left, top);
}

// ---------------------------------------------------------------------------
// The text look's big heading is never cut short for the buttons a page keeps
// in its top right corner. A word that ends before them shares the line with
// them as ever. One that does not keeps the whole line, running off the edge
// of the screen if it must, and the buttons stand a line lower with the page's
// content starting under them.
//
// Done here for every page at once, by what the pages have in common: their
// corner buttons are buttons of the screen aligned to its top right, and their
// content is whatever of the screen starts at settingsrow_content_top(). A
// page that is built otherwise keeps its buttons where they were and the
// heading stops short of them, as before. A list or a tiled page does this
// itself (settingsrow_title_corner_below()).
// ---------------------------------------------------------------------------
#define TOOLS_LINE 44
#define TOOLS_MARK LV_OBJ_FLAG_USER_1 // content this file has lowered

static bool tools_button(lv_obj_t *obj, int content_top) {
	return lv_obj_check_type(obj, &lv_button_class) && lv_obj_get_style_align(obj, 0) == LV_ALIGN_TOP_RIGHT &&
		   lv_obj_get_style_y(obj, 0) < content_top;
}

static bool tools_content(lv_obj_t *obj, int i) {
	if (obj == heads[i] || obj == titles[i] || lv_obj_check_type(obj, &lv_button_class) ||
		lv_obj_check_type(obj, &lv_label_class) || lv_obj_has_flag(obj, LV_OBJ_FLAG_FLOATING)) {
		return false;
	}
	lv_align_t align = lv_obj_get_style_align(obj, 0);
	return align == LV_ALIGN_DEFAULT || align == LV_ALIGN_TOP_LEFT || align == LV_ALIGN_TOP_MID;
}

static void tools_move(lv_obj_t *obj, int by) {
	lv_obj_set_y(obj, lv_obj_get_style_y(obj, 0) + by);
	int32_t h = lv_obj_get_style_height(obj, 0);
	if (!LV_COORD_IS_PCT(h) && h != LV_SIZE_CONTENT && h > 2 * TOOLS_LINE) {
		lv_obj_set_height(obj, h - by);
	}
}

// Puts the buttons and the content of title i's page where the look has them,
// and returns the room the heading must leave at its right: none when the
// buttons went under it.
static int tools_line(int i, lv_obj_t *screen) {
	int content_top = title_top + 2 * corner_pad + CORNER_BTN_SIZE;
	uint32_t count = lv_obj_get_child_count(screen);
	int shown = 0, built = 0;
	bool content = false;
	for (uint32_t c = 0; c < count; c++) {
		lv_obj_t *obj = lv_obj_get_child(screen, (int32_t)c);
		if (tools_button(obj, content_top)) {
			built++;
			shown += lv_obj_is_hidden(obj) ? 0 : 1;
		} else if (tools_content(obj, i)) {
			int32_t y = lv_obj_get_style_y(obj, 0);
			content = content || y == content_top || (lv_obj_has_flag(obj, TOOLS_MARK) && y == content_top + TOOLS_LINE);
		}
	}
	// What is there to see counts, where the page's buttons can be seen from
	// here; what the page said, where they cannot.
	int said = built > 0 ? shown : corner_said[i];
	int room = said > 0 ? corner_pad + said * CORNER_BTN_SIZE + (said - 1) * CORNER_SLOT_GAP - 8 : 0;
	bool lower = false;
	if (theme_text_menu() && heads[i] && shown > 0 && content) {
		lv_point_t size;
		lv_text_get_size(&size, lv_label_get_text(heads[i]), big_head_font(screen), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		int32_t left = lv_obj_get_x(titles[i]) > 0 ? lv_obj_get_x(titles[i]) - 8 : 70;
		int32_t sw = lv_obj_get_width(screen) > 0 ? lv_obj_get_width(screen) : 360;
		lower = left + size.x > sw - room;
	}
	for (uint32_t c = 0; c < count; c++) {
		lv_obj_t *obj = lv_obj_get_child(screen, (int32_t)c);
		if (tools_button(obj, content_top)) {
			lv_obj_set_style_translate_y(obj, lower ? content_top - 11 - lv_obj_get_style_y(obj, 0) : 0, 0);
			lv_obj_set_style_translate_x(obj, lower ? 8 : 0, 0);
		} else if (tools_content(obj, i)) {
			int32_t y = lv_obj_get_style_y(obj, 0);
			bool marked = lv_obj_has_flag(obj, TOOLS_MARK);
			if (marked && y != content_top + TOOLS_LINE) {
				lv_obj_remove_flag(obj, TOOLS_MARK); // its page has placed it anew
				marked = false;
			}
			if (lower && !marked && y == content_top) {
				tools_move(obj, TOOLS_LINE);
				lv_obj_add_flag(obj, TOOLS_MARK);
			} else if (!lower && marked) {
				tools_move(obj, -TOOLS_LINE);
				lv_obj_remove_flag(obj, TOOLS_MARK);
			}
		}
	}
	return lower ? 0 : room;
}

static void head_place(int i, lv_obj_t *screen) {
	head_place_at(heads[i], titles[i], screen, corner_low[i] ? 0 : tools_line(i, screen));
}

static void head_dress(lv_obj_t *head) {
	const theme_palette_t *p = theme();
	lv_obj_set_style_text_font(head, big_head_font(lv_obj_get_parent(head)), 0);
	// A shade of the page behind the words on it; on a light page it takes
	// more of the ink to read as writing and not as a watermark.
	lv_obj_set_style_text_color(head, lv_color_mix(p->text_primary, p->screen_bg, p->dark ? 96 : 136), 0);
}

void settingsrow_big_heading_for(lv_obj_t *head, lv_obj_t *title, lv_obj_t *screen) {
	if (!head || !title || !screen) {
		return;
	}
	head_dress(head);
	head_place_at(head, title, screen, settingsrow_title_corner_room(title));
}

static void head_drop(int i) {
	if (heads[i]) {
		lv_obj_delete(heads[i]);
		heads[i] = NULL;
		lv_obj_remove_flag(titles[i], LV_OBJ_FLAG_HIDDEN);
		if (!corner_low[i]) {
			tools_line(i, lv_obj_get_parent(titles[i])); // the buttons and the content back up
		}
	}
}

// Theme, skin or switch changed: without the text menu every page gets its
// own heading back; with it, the page now shown is redone and the others
// follow as they are shown.
static void heads_refresh(void) {
	bool text = theme_text_menu();
	for (int i = 0; i < title_count; i++) {
		if (!text) {
			head_drop(i);
		}
	}
	if (text) {
		settingsrow_big_heading(lv_screen_active(), 0);
	}
}

void settingsrow_big_heading(lv_obj_t *screen, int dir) {
	static bool hooked;
	if (!hooked) {
		hooked = true;
		theme_register_refresh(heads_refresh);
	}
	for (int i = 0; i < title_count; i++) {
		lv_obj_t *title = titles[i];
		if (!title || lv_obj_get_parent(title) != screen) {
			continue;
		}
		if (!theme_text_menu()) {
			head_drop(i);
			return;
		}
		if (!heads[i]) {
			if (lv_obj_has_flag(title, LV_OBJ_FLAG_HIDDEN)) {
				return; // put away by its page (a tiled page draws its own)
			}
			heads[i] = lv_label_create(screen);
			lv_obj_add_flag(heads[i], LV_OBJ_FLAG_IGNORE_LAYOUT);
			lv_obj_remove_flag(heads[i], LV_OBJ_FLAG_CLICKABLE);
			// A heading longer than the screen is wide travels across it.
			scrolltext_auto(heads[i]);
			lv_obj_move_to_index(heads[i], 0); // behind the page's content
			lv_obj_add_flag(title, LV_OBJ_FLAG_HIDDEN);
		}
		lv_obj_t *head = heads[i];
		char buf[200];
		head_lower(buf, sizeof(buf), lv_label_get_text(title));
		if (strcmp(lv_label_get_text(head), buf) != 0) {
			lv_label_set_text(head, buf);
		}
		head_dress(head);
		head_place(i, screen);
		lv_anim_delete(head, head_x_cb);
		lv_obj_set_style_translate_x(head, 0, 0);
		if (dir != 0) {
			// A little further than the page glides, so it trails the page in.
			lv_anim_t a;
			lv_anim_init(&a);
			lv_anim_set_var(&a, head);
			lv_anim_set_exec_cb(&a, head_x_cb);
			lv_anim_set_values(&a, dir > 0 ? 90 : -90, 0);
			lv_anim_set_duration(&a, 420);
			lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
			lv_anim_start(&a);
		}
		return;
	}
}

lv_obj_t *settingsrow_big_heading_of(lv_obj_t *screen) {
	for (int i = 0; i < title_count; i++) {
		if (titles[i] && lv_obj_get_parent(titles[i]) == screen) {
			return heads[i];
		}
	}
	return NULL;
}

lv_obj_t *settingsrow_title_of(lv_obj_t *screen) {
	for (int i = 0; i < title_count; i++) {
		if (titles[i] && lv_obj_get_parent(titles[i]) == screen) {
			return titles[i];
		}
	}
	return NULL;
}

int settingsrow_content_top(gui_config_t *cfg) {
	return cfg->top_bar_height + cfg->padding + CORNER_BTN_SIZE + cfg->padding;
}

// Every page built by settingsrow_page() reopens scrolled to the top; a long
// page would otherwise stay wherever it was last left.
//
// The reset runs on unload, not on load. On load it would race: many pages
// rebuild their content inside LV_EVENT_SCREEN_LOADED, and LVGL calls callbacks
// in registration order, so this one -- registered inside settingsrow_page() --
// would run before the content exists. On unload the page is already off
// screen, so it scrolls back invisibly.
//
// The sheet player needs no handling: it opens on the top layer without a
// screen change, so the page beneath is never unloaded and keeps its position.
static void page_scroll_top_cb(lv_event_t *e) {
	lv_obj_t *container = (lv_obj_t *)lv_event_get_user_data(e);
	if (container) {
		lv_obj_scroll_to_y(container, 0, LV_ANIM_OFF);
	}
}

lv_obj_t *settingsrow_page(lv_obj_t *screen, gui_config_t *cfg, const char *title) {
	lv_obj_add_style(screen, &theme_style_screen, 0);

	settingsrow_title(screen, cfg, title);

	int top = settingsrow_content_top(cfg);

	lv_obj_t *container = lv_obj_create(screen);
	lv_obj_set_size(container, lv_pct(100), cfg->screen_height - top);
	lv_obj_align(container, LV_ALIGN_TOP_LEFT, 0, top);
	lv_obj_set_style_bg_opa(container, 0, 0);
	lv_obj_set_style_border_width(container, 0, 0);
	lv_obj_set_style_radius(container, 0, 0);
	lv_obj_set_style_pad_hor(container, cfg->padding, 0);
	lv_obj_set_flex_flow(container, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(container, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(container, ROW_GAP, 0);

	// Settings pages do not pull the player sheet in: a stray horizontal drag
	// would drag it over the option being adjusted. The swipe-back gesture must
	// still be able to start on the page body.
	switcher_attach_back_gesture(container);

	lv_obj_add_event_cb(screen, page_scroll_top_cb, LV_EVENT_SCREEN_UNLOADED, container);

	return container;
}

// Steps the heading font down instead of truncating it.
//
// Two corner buttons leave a track list 246 px, which is not enough for a
// heading like "Tous les morceaux" at 32 px. The size steps down until the
// words fit; only a name too long even at the smallest step (an album title out
// of a tag, say) still gets the ellipsis.
static void fit_title(lv_obj_t *label, int width) {
	// Down to 24, because headings such as "Opzioni di visualizzazione" do not
	// fit at 26 either, and an ellipsis in a page title tells the reader
	// nothing.
	static lv_font_t *const STEPS[] = {&font_ui_32, &font_ui_28, &font_ui_26, &font_ui_24};

	// The text must be sized with the ellipsis out of the way: a
	// LV_LABEL_LONG_DOT label does not keep the original string, so once LVGL
	// has shortened it lv_label_get_text() returns the truncated form, which
	// fits, and the step-down would never trigger. Setting the text to NULL is
	// LVGL's own "restore and refresh" and puts the covered characters back;
	// changing the long mode only asks for a refresh that has not happened yet
	// when the text is read on the next line.
	lv_label_set_text(label, NULL);

	const char *text = lv_label_get_text(label);
	if (!text || !text[0] || width <= 0) {
		return;
	}

	for (size_t i = 0; i < sizeof(STEPS) / sizeof(STEPS[0]); i++) {
		lv_point_t size;
		lv_text_get_size(&size, text, STEPS[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= width || i + 1 == sizeof(STEPS) / sizeof(STEPS[0])) {
			lv_obj_set_style_text_font(label, STEPS[i], 0);
			lv_obj_set_height(label, lv_font_get_line_height(STEPS[i]));
			break;
		}
	}
}

// The same treatment as fit_title(), for a row name.
//
// Needed by verbose languages: the German "Auf Werkseinstellungen
// zuruecksetzen" reaches the card's inner edge exactly at 24 px, so any
// slightly longer entry is cut off by the border.
//
// Anything that already fits is left alone: the size drops only when needed,
// like the page title, so rows in other languages are untouched.
static void fit_row_label(lv_obj_t *label, int32_t width) {
	static lv_font_t *const STEPS[] = {&font_ui_24, &font_ui_22, &font_ui_20};
	const size_t count = sizeof(STEPS) / sizeof(STEPS[0]);

	const char *text = lv_label_get_text(label);
	if (!text || !text[0] || width <= 0) {
		return;
	}

	for (size_t i = 0; i < count; i++) {
		lv_point_t size;
		lv_text_get_size(&size, text, STEPS[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= width || i + 1 == count) {
			// Only when it actually changes: setting the same font again
			// retriggers layout, and this runs from a layout event.
			if (lv_obj_get_style_text_font(label, LV_PART_MAIN) != STEPS[i]) {
				lv_obj_set_style_text_font(label, STEPS[i], 0);
			}
			// Still too long at the smallest size (a 360 px panel with a wide
			// font: "Operating system version" ran under its value): the name
			// takes the width it has and breaks into a second line, which the
			// row is tall enough for.
			int32_t want = size.x > width ? width : LV_SIZE_CONTENT;
			if (lv_obj_get_style_width(label, LV_PART_MAIN) != want) {
				lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
				lv_obj_set_width(label, want);
			}
			return;
		}
	}
}

// Space left between the row name and whatever sits to its right.
#define ROW_LABEL_GAP 12

// A row's real width is known only after the column layout has placed it, not
// while it is being built.
static void fit_row(lv_obj_t *row) {
	if (!row || lv_obj_get_child_count(row) == 0) {
		return;
	}

	lv_obj_t *label = lv_obj_get_child(row, 0);
	if (!label || !lv_obj_check_type(label, &lv_label_class)) {
		return;
	}

	int32_t avail = lv_obj_get_content_width(row);

	// The right side holds either the chevron or the value, and neither space
	// belongs to the name. The value counts as much as the chevron: a name like
	// "Version du systeme d'exploitation" at 24 px runs straight into the
	// number beside it.
	lv_obj_t *right = lv_obj_get_child(row, 1);
	if (right && lv_obj_check_type(right, &lv_label_class)) {
		// A long value on a narrow panel (360 px) would run into the name even
		// with the name at its smallest size, so the value steps down too.
		static lv_font_t *const VSTEPS[] = {&font_ui_24, &font_ui_22, &font_ui_20, &font_ui_18, &font_ui_16};
		const size_t vcount = sizeof(VSTEPS) / sizeof(VSTEPS[0]);
		const char *name = lv_label_get_text(label);
		const char *val = lv_label_get_text(right);
		if (name && val && val[0] && avail > 0) {
			lv_point_t ns;
			lv_text_get_size(&ns, name, &font_ui_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
			lv_font_t *pick = VSTEPS[vcount - 1];
			int32_t vw = 0;
			for (size_t i = 0; i < vcount; i++) {
				lv_point_t vs;
				lv_text_get_size(&vs, val, VSTEPS[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
				vw = vs.x;
				if (ns.x + ROW_LABEL_GAP + vs.x <= avail) {
					pick = VSTEPS[i];
					break;
				}
			}
			if (lv_obj_get_style_text_font(right, LV_PART_MAIN) != pick) {
				lv_obj_set_style_text_font(right, pick, 0);
			}
			avail -= vw + ROW_LABEL_GAP;
		} else {
			avail -= lv_obj_get_width(right) + ROW_LABEL_GAP;
		}
	} else if (right) {
		avail -= lv_obj_get_width(right) + ROW_LABEL_GAP;
	}

	fit_row_label(label, avail);
}

static void row_resized_cb(lv_event_t *e) { fit_row(lv_event_get_target(e)); }

// The value can change after the row is built (versions, free card space), and
// changing it changes how much width is left for the name.
static void row_value_resized_cb(lv_event_t *e) { fit_row((lv_obj_t *)lv_event_get_user_data(e)); }

// Reduces the heading width on pages that keep more than one control in the
// top right corner.
//
// settingsrow_title() reserves room for exactly one button, which is not enough
// for the Music page (four) or for a track list (up to three): a long heading
// runs straight under the buttons.
void settingsrow_title_corner_slots(lv_obj_t *title, gui_config_t *cfg, int buttons) {
	if (!title || buttons < 0) {
		return;
	}
	int left = cfg->padding + CORNER_BTN_SIZE + 14;
	// Zero is a real answer and not "leave it alone": a page with no corner
	// buttons gets the whole width, which is the difference between a heading
	// that reads and one that ends in an ellipsis.
	int reserved = buttons > 0 ? buttons * CORNER_BTN_SIZE + (buttons - 1) * CORNER_SLOT_GAP : 0;
	int width = cfg->screen_width - left - cfg->padding - reserved - 14;
	lv_obj_set_width(title, width);
	fit_title(title, width);
	for (int i = 0; i < title_count; i++) {
		if (titles[i] == title) {
			corner_said[i] = (int8_t)(buttons > 100 ? 100 : buttons);
			if (heads[i]) {
				head_place(i, lv_obj_get_parent(title));
			}
			break;
		}
	}
}

// Returns the heading settingsrow_page() created, for pages whose title is not
// fixed text. Found by class rather than by index, so callers do not depend on
// the order in which this file creates children.
lv_obj_t *settingsrow_page_title(lv_obj_t *screen) {
	uint32_t count = lv_obj_get_child_count(screen);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(screen, (int32_t)i);
		if (lv_obj_check_type(child, &lv_label_class)) {
			return child;
		}
	}
	return NULL;
}

// Shared shell for the richer rows: the same card, tall enough for a control
// underneath the name.
// A card's name stops short of the value at its right: a long name (a
// translation) takes a second line instead of running into the value.
static void card_fit_name(lv_obj_t *card) {
	lv_obj_t *name = lv_obj_get_child(card, 0);
	lv_obj_t *value = lv_obj_get_child(card, 1);
	if (!name || !value || !lv_obj_check_type(name, &lv_label_class) || !lv_obj_check_type(value, &lv_label_class)) {
		return;
	}
	int32_t room = lv_obj_get_content_width(card) - lv_obj_get_width(value) - 12;
	if (room < 60) {
		return; // not laid out yet
	}
	lv_point_t size;
	const lv_font_t *font = lv_obj_get_style_text_font(name, 0);
	lv_text_get_size(&size, lv_label_get_text(name), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	int32_t want = size.x > room ? room : LV_SIZE_CONTENT;
	if (lv_obj_get_style_width(name, 0) != want) {
		lv_obj_set_width(name, want);
	}
}

static void card_fit_name_cb(lv_event_t *e) {
	lv_obj_t *target = lv_event_get_target(e);
	lv_obj_t *card = lv_event_get_user_data(e);
	card_fit_name(card ? card : target);
}

static lv_obj_t *make_card(lv_obj_t *parent, const char *name, lv_obj_t **value_out, int height) {
	lv_obj_t *card = lv_obj_create(parent);
	lv_obj_set_width(card, lv_pct(100));
	lv_obj_set_height(card, height);
	lv_obj_add_style(card, &theme_style_card, 0);
	lv_obj_set_style_shadow_width(card, 0, 0);
	theme_flat_row(card);
	lv_obj_set_style_pad_hor(card, 20, 0);
	lv_obj_set_style_pad_ver(card, 14, 0);
	lv_obj_set_scrollable(card, false);
	// As on the plain rows, presses on the card body reach the page container
	// so the swipe-back drag can start on a toggle or slider card too; the
	// control inside keeps its own presses.
	lv_obj_set_event_bubble(card, true);

	lv_obj_t *label = lv_label_create(card);
	lv_label_set_text(label, tr(name));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);
	lv_obj_align(label, LV_ALIGN_TOP_LEFT, 0, 0);

	if (value_out) {
		*value_out = lv_label_create(card);
		lv_obj_add_style(*value_out, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(*value_out, &font_ui_24, 0);
		lv_obj_align(*value_out, LV_ALIGN_TOP_RIGHT, 0, 0);
		lv_obj_add_event_cb(*value_out, card_fit_name_cb, LV_EVENT_SIZE_CHANGED, card);
		lv_obj_add_event_cb(card, card_fit_name_cb, LV_EVENT_SIZE_CHANGED, NULL);
	}

	return card;
}

// Every stepped slider this file has built, so a theme change can repaint
// their knob rings: the ring colour depends on the theme, and these pages are
// built once at startup.
#define SETTINGSROW_MAX_SLIDERS 32
static lv_obj_t *built_sliders[SETTINGSROW_MAX_SLIDERS];
static int built_slider_count;

static void settingsrow_refresh_theme(void) {
	for (int i = 0; i < built_slider_count; i++) {
		theme_apply_slider_knob(built_sliders[i]);
	}
}

// The Adwaita slider shared by every card that carries one: thin round trough,
// accent fill, plain white knob lifted by a shadow.
static lv_obj_t *make_slider(lv_obj_t *card, int steps, lv_event_cb_t cb) {
	lv_obj_t *slider = lv_slider_create(card);
	lv_obj_set_width(slider, lv_pct(100));
	lv_obj_set_height(slider, SLIDER_TRACK_HEIGHT);
	lv_slider_set_range(slider, 0, steps > 1 ? steps - 1 : 1);

	// With a 0..steps-1 range the slider lands on whole steps: the value is an
	// index into a list of choices, not a continuous number.
	lv_slider_set_mode(slider, LV_SLIDER_MODE_NORMAL);

	// The trough must read against the card it sits on: surface_pressed is
	// nearly the card colour itself, so a mid grey derived from the secondary
	// text is used instead, which works in both themes.
	//
	// Shared styles rather than hand-set colours: a colour set here would freeze
	// the accent that was live when the page was built, and these pages are
	// built once at startup.
	lv_obj_add_style(slider, &theme_style_slider_track, LV_PART_MAIN);

	lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
	lv_obj_add_style(slider, &theme_style_accent_bg, LV_PART_INDICATOR);

	lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
	lv_obj_set_style_bg_color(slider, lv_color_white(), LV_PART_KNOB);
	theme_apply_slider_knob(slider);
	if (built_slider_count < SETTINGSROW_MAX_SLIDERS) {
		if (built_slider_count == 0) {
			theme_register_refresh(settingsrow_refresh_theme);
		}
		built_sliders[built_slider_count++] = slider;
	}
	lv_obj_set_style_pad_all(slider, 10, LV_PART_KNOB);
	lv_obj_set_style_shadow_width(slider, 8, LV_PART_KNOB);
	lv_obj_set_style_shadow_opa(slider, LV_OPA_30, LV_PART_KNOB);
	lv_obj_set_style_shadow_color(slider, lv_color_black(), LV_PART_KNOB);
	lv_obj_set_style_shadow_offset_y(slider, 1, LV_PART_KNOB);

	// A slim trough is a hard touch target; let the finger land comfortably around
	// the track without reaching into the toggle switch or neighbouring cards.
	lv_obj_set_ext_click_area(slider, 34);

	if (cb) {
		lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, NULL);
	}
	return slider;
}

// A mark on every value the slider can stop on except the two ends, which the
// track itself already shows. The slider must already be laid out, since the
// marks are positioned from its geometry.
static void make_ticks(lv_obj_t *parent, lv_obj_t *slider, int steps, int y) {
	int track_x = lv_obj_get_x(slider);
	int track_w = lv_obj_get_width(slider);

	if (steps > SLIDER_TICK_MAX_STEPS) {
		return;
	}

	for (int i = 1; i < steps - 1; i++) {
		lv_obj_t *tick = lv_obj_create(parent);
		lv_obj_set_size(tick, SLIDER_TICK_WIDTH, SLIDER_TICK_HEIGHT);
		lv_obj_set_pos(tick, track_x + ((track_w - SLIDER_TICK_WIDTH) * i) / (steps - 1), y);
		lv_obj_set_style_radius(tick, LV_RADIUS_CIRCLE, 0);
		// Inside the track, so they read as notches on the scale rather than a
		// second row of dots below it: a light mark visible on the accent fill
		// and on the grey trough alike.
		lv_obj_set_style_bg_color(tick, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(tick, LV_OPA_60, 0);
		lv_obj_set_style_border_width(tick, 0, 0);
		lv_obj_set_clickable(tick, false);
		lv_obj_set_scrollable(tick, false);
	}
}

lv_obj_t *settingsrow_slider(lv_obj_t *parent, const char *name, int steps, lv_obj_t **value_out,
							 lv_obj_t **slider_out, lv_event_cb_t cb) {
	lv_obj_t *card = make_card(parent, name, value_out, 140);
	lv_obj_set_overflow_visible(card, true);

	lv_obj_t *slider = make_slider(card, steps, cb);
	lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, 0, -18);

	lv_obj_update_layout(card);
	make_ticks(card, slider, steps, lv_obj_get_y(slider) + (SLIDER_TRACK_HEIGHT - SLIDER_TICK_HEIGHT) / 2);
	lv_obj_move_foreground(slider);

	if (slider_out) {
		*slider_out = slider;
	}
	lv_obj_move_foreground(slider);
	return card;
}

// The switch and the gap the name must not reach into. 68 is the switch, 16 is
// the space between the two.
#define TOGGLE_RESERVED (68 + 16)

// How far beyond its 68 x 36 a switch still takes a tap: a fingertip on this
// panel is wider than the switch is tall.
#define SWITCH_TOUCH_MARGIN 24

// A tap, and only a tap, flips the switch. LVGL flips a checkable widget on
// RELEASED, which also arrives at the end of a drag that started on it and that
// no scroll claimed: a swipe-back, or a scroll that latched late. CLICKED is
// the event a drag never produces: LVGL drops it once a scroll has started,
// and the tap guard in main.c drops it once the finger has moved.
static void switch_tap_cb(lv_event_t *e) {
	lv_obj_t *sw = lv_event_get_user_data(e);
	if (!sw || lv_obj_has_state(sw, LV_STATE_DISABLED)) {
		return;
	}
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	if (lv_obj_has_state(sw, LV_STATE_CHECKED)) {
		lv_obj_remove_state(sw, LV_STATE_CHECKED);
	} else {
		lv_obj_add_state(sw, LV_STATE_CHECKED);
	}
	lv_obj_send_event(sw, LV_EVENT_VALUE_CHANGED, NULL);
}

lv_obj_t *settingsrow_switch(lv_obj_t *parent, lv_event_cb_t cb) {
	lv_obj_t *sw = lv_switch_create(parent);
	lv_obj_set_size(sw, 68, 36);
	// Not checkable: the state changes in switch_tap_cb instead of on RELEASED.
	lv_obj_set_checkable(sw, false);
	lv_obj_set_ext_click_area(sw, SWITCH_TOUCH_MARGIN);
	// Shared theme styles rather than colours frozen at creation: a hand-set
	// colour would keep the palette the row was built under, leaving off-toggles
	// white after a switch to the dark theme.
	lv_obj_add_style(sw, &theme_style_switch, LV_PART_MAIN);
	lv_obj_add_style(sw, &theme_style_switch_checked, LV_PART_INDICATOR | LV_STATE_CHECKED);
	lv_obj_add_event_cb(sw, switch_tap_cb, LV_EVENT_CLICKED, sw);
	if (cb) {
		lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
	}
	return sw;
}

lv_obj_t *settingsrow_toggle(lv_obj_t *parent, const char *name, lv_obj_t **switch_out, lv_event_cb_t cb) {
	lv_obj_t *card = make_card(parent, name, NULL, ROW_HEIGHT);

	// The name sits on the row midline like every other option row; pages that
	// add a subtitle move it up themselves.
	lv_obj_t *label = lv_obj_get_child(card, 0);
	lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);

	// And it stops before the switch: a label free to be as wide as its text
	// runs under the switch and off the right edge of the card as soon as a
	// name is a whole sentence. Two lines are the most a row of this height
	// holds, which is enough for every name in every language the player ships.
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_set_style_max_width(label, lv_pct(100), 0);
	lv_obj_set_style_pad_right(label, TOGGLE_RESERVED, 0);

	lv_obj_t *toggle = settingsrow_switch(card, cb);
	lv_obj_align(toggle, LV_ALIGN_RIGHT_MID, 0, 0);

	if (switch_out) {
		*switch_out = toggle;
	}
	return card;
}

// The parts of a toggle+slider card, stored on the card itself so expanding
// and collapsing it is one call rather than six.
typedef struct {
	lv_obj_t *name;
	lv_obj_t *toggle;
	lv_obj_t *value;
	lv_obj_t *slider;
	lv_obj_t *ticks; // step marks in one box, so they hide as a group
	int closed_h;
	int open_h;
} toggle_slider_t;

void settingsrow_toggle_slider_expanded(lv_obj_t *card, bool expanded) {
	toggle_slider_t *ts = card ? lv_obj_get_user_data(card) : NULL;
	if (!ts) {
		return;
	}

	if (expanded) {
		lv_obj_set_hidden(ts->slider, false);
		lv_obj_set_hidden(ts->ticks, false);
		lv_obj_set_hidden(ts->value, false);
		// Name and switch move up to the card's first line to make room for
		// the slider below them.
		lv_obj_align(ts->name, LV_ALIGN_TOP_LEFT, 0, 0);
		lv_obj_align(ts->toggle, LV_ALIGN_TOP_RIGHT, 0, -4);

		// A name that wraps beside the switch would run into the value under
		// it: the card grows by the extra lines and the rest moves down.
		lv_obj_update_layout(ts->name);
		int line_h = lv_font_get_line_height(lv_obj_get_style_text_font(ts->name, LV_PART_MAIN));
		int extra = lv_obj_get_height(ts->name) - line_h;
		if (extra < 0) {
			extra = 0;
		}
		lv_obj_set_height(card, ts->open_h + extra);
		lv_obj_align(ts->value, LV_ALIGN_TOP_LEFT, 0, 42 + extra);
		lv_obj_update_layout(card);
		lv_obj_set_pos(ts->ticks, lv_obj_get_x(ts->slider),
					   lv_obj_get_y(ts->slider) + (SLIDER_TRACK_HEIGHT - SLIDER_TICK_HEIGHT) / 2);
	} else {
		lv_obj_set_height(card, ts->closed_h);
		lv_obj_set_hidden(ts->slider, true);
		lv_obj_set_hidden(ts->ticks, true);
		lv_obj_set_hidden(ts->value, true);
		// Back to an ordinary toggle row.
		lv_obj_align(ts->name, LV_ALIGN_LEFT_MID, 0, 0);
		lv_obj_align(ts->toggle, LV_ALIGN_RIGHT_MID, 0, 0);
	}
}

lv_obj_t *settingsrow_toggle_slider(lv_obj_t *parent, const char *name, int steps, lv_obj_t **switch_out,
									lv_obj_t **value_out, lv_obj_t **slider_out, lv_event_cb_t toggle_cb,
									lv_event_cb_t slider_cb) {
	// Built at its open height so the slider and its marks land in the right
	// places; the caller collapses it afterwards if the switch is off. The
	// value sits under the name rather than beside it, because the switch
	// already owns the top right corner.
	lv_obj_t *card = make_card(parent, name, NULL, TOGGLE_SLIDER_OPEN_H);
	lv_obj_set_overflow_visible(card, true);

	lv_obj_t *name_label = lv_obj_get_child(card, 0);
	lv_obj_align(name_label, LV_ALIGN_TOP_LEFT, 0, 0);
	lv_label_set_long_mode(name_label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(name_label, lv_pct(100));
	lv_obj_set_style_max_width(name_label, lv_pct(100), 0);
	lv_obj_set_style_pad_right(name_label, TOGGLE_RESERVED, 0);

	lv_obj_t *toggle = settingsrow_switch(card, toggle_cb);
	lv_obj_align(toggle, LV_ALIGN_TOP_RIGHT, 0, -4);

	lv_obj_t *value = lv_label_create(card);
	lv_obj_add_style(value, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(value, &font_ui_22, 0);
	lv_obj_align(value, LV_ALIGN_TOP_LEFT, 0, 42);

	lv_obj_t *slider = make_slider(card, steps, slider_cb);
	lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, 0, -16);

	// Step marks as on the plain slider card; without them the control stops
	// reading as a slider with a handful of positions. They go in a
	// transparent box of their own so the card can hide them as a group.
	lv_obj_update_layout(card);

	lv_obj_t *ticks = lv_obj_create(card);
	lv_obj_set_size(ticks, lv_obj_get_width(slider), SLIDER_TICK_HEIGHT);
	// Centred on the track, like settingsrow_slider: parked below the trough
	// instead, the marks would be left floating under the slider on a card that
	// expands and collapses.
	lv_obj_set_pos(ticks, lv_obj_get_x(slider), lv_obj_get_y(slider) + (SLIDER_TRACK_HEIGHT - SLIDER_TICK_HEIGHT) / 2);
	lv_obj_set_style_bg_opa(ticks, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(ticks, 0, 0);
	lv_obj_set_style_pad_all(ticks, 0, 0);
	lv_obj_set_scrollable(ticks, false);
	lv_obj_set_clickable(ticks, false);
	lv_obj_update_layout(ticks);

	for (int i = 1; i < steps - 1 && steps <= SLIDER_TICK_MAX_STEPS; i++) {
		lv_obj_t *tick = lv_obj_create(ticks);
		lv_obj_set_size(tick, SLIDER_TICK_WIDTH, SLIDER_TICK_HEIGHT);
		lv_obj_set_pos(tick, ((lv_obj_get_width(slider) - SLIDER_TICK_WIDTH) * i) / (steps - 1), 0);
		lv_obj_set_style_radius(tick, LV_RADIUS_CIRCLE, 0);
		// Same light mark as the plain slider card: it must show on the accent
		// fill and on the grey trough alike.
		lv_obj_set_style_bg_color(tick, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(tick, LV_OPA_60, 0);
		lv_obj_set_style_border_width(tick, 0, 0);
		lv_obj_set_clickable(tick, false);
		lv_obj_set_scrollable(tick, false);
	}

	toggle_slider_t *ts = malloc(sizeof(*ts));
	if (ts) {
		ts->name = name_label;
		ts->toggle = toggle;
		ts->value = value;
		ts->slider = slider;
		ts->ticks = ticks;
		ts->closed_h = ROW_HEIGHT;
		ts->open_h = TOGGLE_SLIDER_OPEN_H;
		lv_obj_set_user_data(card, ts);
	}

	if (switch_out) {
		*switch_out = toggle;
	}
	if (value_out) {
		*value_out = value;
	}
	if (slider_out) {
		*slider_out = slider;
	}
	lv_obj_move_foreground(slider);
	settingsrow_toggle_slider_expanded(card, true);
	return card;
}

// Row click actions go through this shim so that a swipe-back drag ending on a
// row does not also activate it, the same contract as the library lists.
typedef struct {
	lv_event_cb_t cb;
	void *user_data;
} row_action_t;

static void row_clicked_cb(lv_event_t *e) {
	row_action_t *action = lv_event_get_user_data(e);
	if (!action || !action->cb) {
		return;
	}
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return; // a swipe across the row, not a tap on it
	}
	// Swap in the caller's user data so the wrapped callback sees what it was
	// registered with, then restore it for the next event.
	e->user_data = action->user_data;
	action->cb(e);
	e->user_data = action;
}

// A row's chevron, if it has one: the only image among its children.
static lv_obj_t *row_chevron(lv_obj_t *row) {
	if (!row) {
		return NULL;
	}
	uint32_t count = lv_obj_get_child_count(row);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(row, (int32_t)i);
		if (lv_obj_check_type(child, &lv_image_class)) {
			return child;
		}
	}
	return NULL;
}

void settingsrow_chevron_active(lv_obj_t *row, bool active) {
	lv_obj_t *chev = row_chevron(row);
	if (!chev) {
		return;
	}
	if (active) {
		// Adwaita green, the "this one is on" colour, at full strength so it
		// stands out against the muted grey of every other row.
		lv_obj_set_style_image_recolor(chev, lv_color_make(46, 194, 126), 0);
		lv_obj_set_style_image_recolor_opa(chev, LV_OPA_COVER, 0);
		lv_obj_set_style_image_opa(chev, LV_OPA_COVER, 0);
	} else {
		lv_obj_remove_local_style_prop(chev, LV_STYLE_IMAGE_RECOLOR, 0);
		lv_obj_remove_local_style_prop(chev, LV_STYLE_IMAGE_RECOLOR_OPA, 0);
		lv_obj_set_style_image_opa(chev, LV_OPA_60, 0);
	}
}

lv_obj_t *settingsrow_action(lv_obj_t *parent, const char *name, lv_event_cb_t cb, void *user_data) {
	lv_obj_t *row = settingsrow_add(parent, name, NULL, cb, user_data);
	// An action row opens no page, so its chevron would be misleading.
	lv_obj_t *chev = row_chevron(row);
	if (chev) {
		lv_obj_delete(chev);
	}
	return row;
}

lv_obj_t *settingsrow_heading(lv_obj_t *parent, const char *title) {
	lv_obj_t *heading = lv_label_create(parent);
	lv_label_set_text(heading, tr(title));
	lv_label_set_long_mode(heading, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(heading, lv_pct(100));
	lv_obj_add_style(heading, &theme_style_text_dim, 0);
	// The face of an album's disc headings ("Disc 2"), so a section of a page
	// and a disc of a record read as the same kind of heading.
	lv_obj_set_style_text_font(heading, &font_ui_20_bold, 0);
	lv_obj_set_style_pad_top(heading, 14, 0);
	lv_obj_set_style_pad_hor(heading, 6, 0);
	return heading;
}

lv_obj_t *settingsrow_add(lv_obj_t *parent, const char *name, lv_obj_t **value_out, lv_event_cb_t cb,
						  void *user_data) {
	lv_obj_t *row = lv_btn_create(parent);
	lv_obj_set_width(row, lv_pct(100));
	lv_obj_set_height(row, ROW_HEIGHT);
	lv_obj_add_style(row, &theme_style_card, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	theme_flat_row(row);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, 20, 0);
	// Presses bubble up to the page container, so the swipe-back drag can start
	// on a row and not only in the gaps between rows.
	lv_obj_set_event_bubble(row, true);

	// Rows live for the whole run, so these action records are never freed.
	row_action_t *action = malloc(sizeof(*action));
	if (action) {
		action->cb = cb;
		action->user_data = user_data;
		lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, action);
	}

	lv_obj_t *label = lv_label_create(row);
	lv_label_set_text(label, tr(name));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);
	lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);

	// The name steps down a size if it does not fit; see fit_row_label(). Hooked
	// to the resize event rather than called now, because the row has no width
	// yet at this point -- and to the style event, which is how a change of
	// text size reaches a row whose size stays the same.
	lv_obj_add_event_cb(row, row_resized_cb, LV_EVENT_SIZE_CHANGED, NULL);
	lv_obj_add_event_cb(row, row_resized_cb, LV_EVENT_STYLE_CHANGED, NULL);

	if (value_out) {
		*value_out = lv_label_create(row);
		lv_obj_add_style(*value_out, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(*value_out, &font_ui_24, 0);
		lv_obj_align(*value_out, LV_ALIGN_RIGHT_MID, 0, 0);
		lv_obj_add_event_cb(*value_out, row_value_resized_cb, LV_EVENT_SIZE_CHANGED, row);
	} else {
		// A plain row opens another page, which the chevron announces; rows
		// with a value use their right edge for the value instead.
		lv_obj_t *chev = lv_image_create(row);
		lv_image_set_src(chev, &icon_chevron_right);
		lv_obj_add_style(chev, &theme_style_icon, 0);
		lv_obj_set_style_image_opa(chev, LV_OPA_60, 0);
		lv_obj_align(chev, LV_ALIGN_RIGHT_MID, 0, 0);
	}

	return row;
}

// The name label is the first thing settingsrow_add() puts in a row, and the
// only child a caller could want back.
lv_obj_t *settingsrow_name_label(lv_obj_t *row) { return row ? lv_obj_get_child(row, 0) : NULL; }

// The name's width is whatever the row leaves beside the chevron or value.
static void fit_row_lines(lv_obj_t *row) {
	lv_obj_t *label = lv_obj_get_child(row, 0);
	if (!label || !lv_obj_check_type(label, &lv_label_class)) {
		return;
	}
	int32_t avail = lv_obj_get_content_width(row);
	lv_obj_t *right = lv_obj_get_child(row, 1);
	if (right) {
		avail -= lv_obj_get_width(right) + ROW_LABEL_GAP;
	}
	if (avail > 0 && lv_obj_get_style_width(label, LV_PART_MAIN) != avail) {
		lv_obj_set_width(label, avail);
	}
}

static void row_lines_resized_cb(lv_event_t *e) { fit_row_lines(lv_event_get_target(e)); }

void settingsrow_name_lines(lv_obj_t *row, int lines) {
	lv_obj_t *label = settingsrow_name_label(row);
	if (!label || lines < 1) {
		return;
	}
	// The name keeps its size and wraps instead of stepping down.
	lv_obj_remove_event_cb(row, row_resized_cb);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_height(label, LV_SIZE_CONTENT);
	lv_obj_set_style_max_height(label,
								lines * lv_font_get_line_height(&font_ui_24) +
									(lines - 1) * lv_obj_get_style_text_line_space(label, LV_PART_MAIN),
								0);
	lv_obj_add_event_cb(row, row_lines_resized_cb, LV_EVENT_SIZE_CHANGED, NULL);
	fit_row_lines(row);
}

// ---------------------------------------------------------------------------
// Pill cards
// ---------------------------------------------------------------------------

// A toggle card with its choices on pills underneath, shown only while the
// switch is on. The same shape the audiobook options page uses, and here for
// the same reason: "track or album" means nothing while ReplayGain is off.
lv_obj_t *settingsrow_toggle_pills(lv_obj_t *parent, const char *title, lv_event_cb_t toggle_cb,
								   lv_obj_t **switch_out, lv_obj_t **pills_out) {
	lv_obj_t *card = lv_obj_create(parent);
	lv_obj_set_width(card, lv_pct(100));
	lv_obj_set_height(card, LV_SIZE_CONTENT);
	lv_obj_add_style(card, &theme_style_card, 0);
	theme_flat_row(card);
	lv_obj_set_style_shadow_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 20, 0);
	lv_obj_set_style_pad_row(card, 18, 0);
	lv_obj_set_scrollable(card, false);
	lv_obj_set_event_bubble(card, true);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	lv_obj_t *head = lv_obj_create(card);
	lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(head, 0, 0);
	lv_obj_set_style_border_width(head, 0, 0);
	lv_obj_set_style_pad_all(head, 0, 0);
	lv_obj_set_scrollable(head, false);
	lv_obj_set_event_bubble(head, true);
	lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(head, 12, 0);

	lv_obj_t *name = lv_label_create(head);
	lv_label_set_text(name, tr(title));
	lv_obj_add_style(name, &theme_style_text, 0);
	lv_obj_set_style_text_font(name, &font_ui_24, 0);
	// The name takes what is left after the switch and wraps inside it. Without
	// this a long title -- "Compensazione guadagno DSD" in Italian, longer still
	// in German -- runs straight under the switch.
	lv_label_set_long_mode(name, LV_LABEL_LONG_WRAP);
	lv_obj_set_flex_grow(name, 1);

	lv_obj_t *toggle = settingsrow_switch(head, toggle_cb);

	lv_obj_t *pills = lv_obj_create(card);
	lv_obj_set_size(pills, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(pills, 0, 0);
	lv_obj_set_style_border_width(pills, 0, 0);
	lv_obj_set_style_pad_all(pills, 0, 0);
	lv_obj_set_style_pad_gap(pills, 12, 0);
	lv_obj_set_scrollable(pills, false);
	lv_obj_set_event_bubble(pills, true);
	lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_flex_align(pills, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);

	*switch_out = toggle;
	*pills_out = pills;
	return card;
}

// The same card without the switch, for a choice that is always one of its
// options rather than something that can be off: the player layout is one, and
// so is the repeat mode.
lv_obj_t *settingsrow_pills(lv_obj_t *parent, const char *title, lv_obj_t **pills_out) {
	lv_obj_t *card = lv_obj_create(parent);
	lv_obj_set_width(card, lv_pct(100));
	lv_obj_set_height(card, LV_SIZE_CONTENT);
	lv_obj_add_style(card, &theme_style_card, 0);
	theme_flat_row(card);
	lv_obj_set_style_shadow_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 20, 0);
	lv_obj_set_style_pad_row(card, 18, 0);
	lv_obj_set_scrollable(card, false);
	lv_obj_set_event_bubble(card, true);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	lv_obj_t *name = lv_label_create(card);
	lv_label_set_text(name, tr(title));
	lv_obj_add_style(name, &theme_style_text, 0);
	lv_obj_set_style_text_font(name, &font_ui_24, 0);

	lv_obj_t *pills = lv_obj_create(card);
	lv_obj_set_size(pills, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(pills, 0, 0);
	lv_obj_set_style_border_width(pills, 0, 0);
	lv_obj_set_style_pad_all(pills, 0, 0);
	lv_obj_set_style_pad_gap(pills, 12, 0);
	lv_obj_set_scrollable(pills, false);
	lv_obj_set_event_bubble(pills, true);
	lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_flex_align(pills, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);

	*pills_out = pills;
	return card;
}

static lv_obj_t *pill_make(lv_obj_t *parent, const char *label_text, int value, lv_event_cb_t cb) {
	lv_obj_t *btn = lv_btn_create(parent);
	lv_obj_set_size(btn, LV_SIZE_CONTENT, 56);
	lv_obj_set_style_pad_hor(btn, 18, 0);
	lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0); // Adwaita pill button
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, (void *)(intptr_t)value);

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, label_text);
	lv_obj_set_style_text_font(label, &font_ui_22, 0);
	lv_obj_center(label);

	return btn;
}

lv_obj_t *settingsrow_pill(lv_obj_t *parent, const char *text, int value, lv_event_cb_t cb) {
	return pill_make(parent, tr(text), value, cb);
}

lv_obj_t *settingsrow_pill_text(lv_obj_t *parent, const char *text, int value, lv_event_cb_t cb) {
	return pill_make(parent, text, value, cb);
}

void settingsrow_pill_active(lv_obj_t *pill, bool active) {
	if (!pill) {
		return;
	}
	lv_color_t accent = theme()->accent;
	int luma = ((int)accent.red * 299 + (int)accent.green * 587 + (int)accent.blue * 114) / 1000;
	lv_color_t ink = (luma > 150) ? lv_color_make(20, 20, 20) : lv_color_white();
	lv_obj_set_style_bg_color(pill, active ? accent : theme()->surface_pressed, 0);
	lv_obj_set_style_text_color(lv_obj_get_child(pill, 0), active ? ink : theme()->text_primary, 0);
}

// ---------------------------------------------------------------------------
// The duration wheels
// ---------------------------------------------------------------------------

static void paint_duration_roller(lv_obj_t *roller) {
	if (!roller) {
		return;
	}
	lv_obj_set_style_text_color(roller, theme()->text_secondary, 0);
	lv_obj_set_style_bg_color(roller, theme()->surface_pressed, LV_PART_SELECTED);
	lv_obj_set_style_text_color(roller, theme()->accent, LV_PART_SELECTED);
}

static void fill_wheel_numbers(char *out, size_t size, int last, const char *format) {
	size_t used = 0;
	for (int value = 0; value <= last && used < size; value++) {
		used += (size_t)snprintf(out + used, size - used, format, value);
		if (value != last) {
			used += (size_t)snprintf(out + used, size - used, "\n");
		}
	}
}

static lv_obj_t *make_duration_roller(lv_obj_t *parent, const char *options, int width, lv_event_cb_t change_cb) {
	lv_obj_t *roller = lv_roller_create(parent);
	lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
	lv_obj_set_width(roller, width);

	lv_obj_set_style_bg_opa(roller, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(roller, 0, 0);
	lv_obj_set_style_shadow_width(roller, 0, 0);
	lv_obj_set_style_text_font(roller, &font_ui_24, 0);
	lv_obj_set_style_text_line_space(roller, 14, 0);

	lv_obj_set_style_bg_opa(roller, LV_OPA_COVER, LV_PART_SELECTED);
	lv_obj_set_style_radius(roller, 10, LV_PART_SELECTED);
	lv_obj_set_style_text_font(roller, &font_ui_24_bold, LV_PART_SELECTED);

	paint_duration_roller(roller);
	if (change_cb) {
		lv_obj_add_event_cb(roller, change_cb, LV_EVENT_VALUE_CHANGED, NULL);
	}

	// After the font and the line spacing, never before: the call works the
	// height out there and then from the font in force, so asked first it sizes
	// the box for LVGL's default font and the rows either side come out cut in
	// half. Same trap as the clock's pickers.
	lv_roller_set_visible_row_count(roller, 3);
	return roller;
}

// The unit beside each wheel. "h" and "min" are left as they are, which is what
// the player already does everywhere it prints a length.
static void wheel_unit(lv_obj_t *parent, const char *text) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, text);
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_22, 0);
}

void settingsrow_toggle_duration(lv_obj_t *parent, const char *title, lv_event_cb_t toggle_cb,
								 lv_event_cb_t change_cb, settingsrow_duration_t *out) {
	memset(out, 0, sizeof(*out));
	out->card = settingsrow_toggle_pills(parent, title, toggle_cb, &out->toggle, &out->wheels);

	lv_obj_set_flex_align(out->wheels, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(out->wheels, 10, 0);

	// Static because lv_roller keeps the pointer it is given rather than
	// copying the options, and these two lists are the same for every wheel on
	// every page.
	static char hours_options[24 * 4];
	static char minutes_options[60 * 4];
	if (!hours_options[0]) {
		fill_wheel_numbers(hours_options, sizeof(hours_options), 23, "%d");
		fill_wheel_numbers(minutes_options, sizeof(minutes_options), 59, "%02d");
	}

	out->hours = make_duration_roller(out->wheels, hours_options, 76, change_cb);
	wheel_unit(out->wheels, "h");
	out->minutes = make_duration_roller(out->wheels, minutes_options, 86, change_cb);
	wheel_unit(out->wheels, "min");
}

void settingsrow_duration_expanded(settingsrow_duration_t *d, bool on) {
	if (!d || !d->toggle) {
		return;
	}
	if (on) {
		lv_obj_add_state(d->toggle, LV_STATE_CHECKED);
		lv_obj_set_hidden(d->wheels, false);
	} else {
		lv_obj_remove_state(d->toggle, LV_STATE_CHECKED);
		lv_obj_set_hidden(d->wheels, true);
	}
}

int settingsrow_duration_minutes(const settingsrow_duration_t *d) {
	if (!d || !d->hours || !d->minutes) {
		return 0;
	}
	return (int)lv_roller_get_selected(d->hours) * 60 + (int)lv_roller_get_selected(d->minutes);
}

void settingsrow_duration_set_minutes(settingsrow_duration_t *d, int minutes) {
	if (!d || !d->hours || !d->minutes) {
		return;
	}
	if (minutes < 0) {
		minutes = 0;
	}
	lv_roller_set_selected(d->hours, (uint32_t)(minutes / 60), LV_ANIM_OFF);
	lv_roller_set_selected(d->minutes, (uint32_t)(minutes % 60), LV_ANIM_OFF);
}

void settingsrow_duration_repaint(settingsrow_duration_t *d) {
	if (!d) {
		return;
	}
	paint_duration_roller(d->hours);
	paint_duration_roller(d->minutes);
}
