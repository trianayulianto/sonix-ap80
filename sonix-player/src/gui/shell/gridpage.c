#include "gridpage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/monotile.h"
#include "src/gui/shell/motion.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/usb.h"

#define GRID_GAP 14
#define MAX_GRIDS 16

static lv_obj_t *tracked_grids[MAX_GRIDS];
static int tracked_grid_count;

// A tile's picture in its own colours or, with Monochrome menu icons on, in
// the text colour -- as far as that picture can be (see monotile.h): a glyph is
// tinted, a drawing on a plate is drawn without the plate, and shaded artwork
// keeps its colours rather than turning into a blob.
//
// The picture the tile was given is kept on the image as its user data, since
// what the image shows may be the plate-less copy.
static void apply_tile_icon_mode(lv_obj_t *icon) {
	if (!icon) {
		return;
	}
	const lv_image_dsc_t *own = lv_obj_get_user_data(icon);
	if (!own) {
		own = lv_image_get_src(icon);
	}
	const void *show = own;
	bool tint = false;
	// Flat tiles are their own plates: nothing to take off or tint.
	// On glass a tile's picture is always in the text colour: a pane of glass
	// is told apart by its drawing, not by a colour of its own.
	if ((theme_get_mono_grid_icons() || theme_glass_menu()) && !theme_flat_tiles()) {
		switch (monotile_kind(own)) {
		case MONOTILE_GLYPH:
			tint = true;
			break;
		case MONOTILE_PLATE:
			show = monotile_mask(own);
			tint = show != NULL;
			if (!show) {
				show = own;
			}
			break;
		default:
			break;
		}
	}
	if (lv_image_get_src(icon) != show) {
		lv_image_set_src(icon, show);
	}
	if (tint) {
		lv_obj_set_style_image_recolor(icon, theme()->text_primary, 0);
		lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
	} else {
		lv_obj_set_style_image_recolor_opa(icon, LV_OPA_TRANSP, 0);
	}
}

static void refresh_grid_icons(void);
static void refresh_grid_icons_now(void);
static void shape_tile(lv_obj_t *tile);
static void shape_grid(lv_obj_t *grid);
// The two children add_tile() puts on every tile, in the order it makes them.
#define TILE_ICON_CHILD 0
#define TILE_LABEL_CHILD 1
// The text menu's two lines, made by add_tile() and hidden outside it.
#define TILE_WORD_CHILD 2
#define TILE_SUB_CHILD 3

static void text_tile_words(lv_obj_t *tile);

// The tiles' pixels have changed under them (another icon pack): every tile
// goes back to its own picture before the plate-less copies are thrown away,
// and is then drawn again from the new pixels.
void gridpage_icons_changed(void) {
	for (int g = 0; g < tracked_grid_count; g++) {
		lv_obj_t *grid = tracked_grids[g];
		uint32_t cnt = grid ? lv_obj_get_child_count(grid) : 0;
		for (uint32_t i = 0; i < cnt; i++) {
			lv_obj_t *tile = lv_obj_get_child(grid, (int32_t)i);
			lv_obj_t *icon = tile && lv_obj_get_child_count(tile) > 0 ? lv_obj_get_child(tile, 0) : NULL;
			const lv_image_dsc_t *own = icon ? lv_obj_get_user_data(icon) : NULL;
			if (own && lv_image_get_src(icon) != own) {
				lv_image_set_src(icon, own);
			}
		}
	}
	monotile_reset();
	refresh_grid_icons();
}

static void text_fonts_retire(void);

static void refresh_grid_icons(void) {
	// A skin that brings colours, a font and icons asks three times in a
	// row: the tiles of every page are shaped once, when it has all arrived.
	if (theme_batch_open()) {
		theme_batch_touch();
		return;
	}
	refresh_grid_icons_now();
	text_fonts_retire(); // nothing is drawn with the faces of before any more
}

// The glass menu's field of colour behind a tiled page, put up or taken away
// with the look. The page's own style gives it the theme's plain background
// (or the wallpaper) otherwise.
static void shape_backdrop(lv_obj_t *grid) {
	lv_obj_t *screen = lv_obj_get_parent(grid);
	const lv_image_dsc_t *backdrop = theme_glass_backdrop();
	if (backdrop) {
		lv_obj_set_style_bg_image_src(screen, backdrop, 0);
	} else {
		lv_obj_remove_local_style_prop(screen, LV_STYLE_BG_IMAGE_SRC, 0);
	}
}

static void refresh_grid_icons_now(void) {
	for (int g = 0; g < tracked_grid_count; g++) {
		if (tracked_grids[g]) {
			shape_backdrop(tracked_grids[g]);
		}
	}
	if (!theme_glass_backdrop()) {
		theme_glass_backdrop_release(); // no page shows it any more
	}
	for (int g = 0; g < tracked_grid_count; g++) {
		lv_obj_t *grid = tracked_grids[g];
		if (!grid) {
			continue;
		}
		uint32_t cnt = lv_obj_get_child_count(grid);
		shape_grid(grid);
		for (uint32_t i = 0; i < cnt; i++) {
			lv_obj_t *tile = lv_obj_get_child(grid, (int32_t)i);
			if (tile && lv_obj_get_child_count(tile) > 1) {
				shape_tile(tile);
				apply_tile_icon_mode(lv_obj_get_child(tile, 0));
			}
		}
	}
	if (!theme_text_menu()) {
		return;
	}
	// A line's small print names the tiles of the page behind it, which may
	// have been shaped after the line was: once more, now that all are.
	for (int g = 0; g < tracked_grid_count; g++) {
		lv_obj_t *grid = tracked_grids[g];
		uint32_t cnt = grid ? lv_obj_get_child_count(grid) : 0;
		for (uint32_t i = 0; i < cnt; i++) {
			lv_obj_t *tile = lv_obj_get_child(grid, (int32_t)i);
			if (tile && lv_obj_get_child_count(tile) > TILE_SUB_CHILD) {
				text_tile_words(tile);
			}
		}
	}
}


// Set from the moment a tile is picked up until the release that puts it down
// has unwound: that release is followed by a CLICKED like any other.
static bool carry_click_guard;

static bool not_a_tap(void) {
	return carry_click_guard || player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active() ||
	       gridpage_pull_active();
}

static void unavailable_cb(lv_event_t *e) {
	if (not_a_tap()) {
		return; // this was a swipe across the tile, not a tap on it
	}

	const char *label = lv_event_get_user_data(e);
	char message[160];

	// tr() on the way in as well: what is stored on the tile is the tag, and
	// the message has to name the tile the way the tile does.
	lv_snprintf(message, sizeof(message), tr("grid_not_yet_available"), tr(label));
	gui_notify_popup(message);
}

static void action_cb(lv_event_t *e) {
	if (not_a_tap()) {
		return; // a swipe, not a tap
	}

	void (*action)(void) = (void (*)(void))lv_event_get_user_data(e);
	action();
}

static void target_cb(lv_event_t *e) {
	if (not_a_tap()) {
		return;
	}
	switch_screen((lv_obj_t *)lv_event_get_user_data(e));
}

// ---------------------------------------------------------------------------
// Arranging the tiles by hand
//
// A tile held for a moment is picked up: a copy of it follows the finger on
// the top layer, and the tile itself stays in the grid, faded, as the place
// the copy would land. That place moves through the grid as the copy is
// carried over the other tiles, so they make room as they would on a phone's
// home screen, and letting go leaves things exactly as they look.
//
// From the pick-up to the release the press belongs to the carry alone: the
// grid is told the press was lost, so the player sheet, the swipe back and the
// album carousel let go of it, and the tile stops passing its events up.
// ---------------------------------------------------------------------------

typedef struct {
	lv_obj_t *grid;
	const char *key;
	grid_moved_cb_t moved;
} arrange_t;

static arrange_t arranges[MAX_GRIDS];
static int arrange_count;

static lv_obj_t *carry_tile;
static lv_obj_t *carry_ghost;
static lv_point_t carry_offset;
static bool carry_grid_scrolled;
static grid_moved_cb_t carry_moved;
static const char *carry_moved_label;
static int carry_moved_position;

// How close to the top or bottom of a grid that scrolls the finger has to be
// before the grid moves under it, and how far each time the event comes round.
#define CARRY_EDGE_PX 60
#define CARRY_EDGE_STEP 14

// How long the finger has to rest on a tile before it is picked up, and how
// far it may wander in that time and still count as resting. Half a second is
// what a phone's home screen asks for.
#define CARRY_HOLD_MS 500
#define CARRY_HOLD_SLOP 12
// How far the copy rises when it is picked up.
#define CARRY_LIFT_PX 6

static lv_obj_t *hold_tile;
static lv_point_t hold_from;
static uint32_t hold_since;

bool gridpage_carry_active(void) { return carry_tile != NULL; }

static arrange_t *arrange_for(lv_obj_t *grid) {
	for (int i = 0; i < arrange_count; i++) {
		if (arranges[i].grid == grid) {
			return &arranges[i];
		}
	}
	return NULL;
}

// The tag add_tile() leaves on every tile.
static const char *tile_tag(lv_obj_t *tile) {
	const char *tag = lv_obj_get_user_data(tile);
	return tag ? tag : "";
}

static void order_save(lv_obj_t *grid, const char *key) {
	char text[256] = "";
	size_t used = 0;
	uint32_t count = lv_obj_get_child_count(grid);
	for (uint32_t i = 0; i < count; i++) {
		int wrote = snprintf(text + used, sizeof(text) - used, "%s%s", i ? "," : "",
							 tile_tag(lv_obj_get_child(grid, (int32_t)i)));
		if (wrote < 0 || (size_t)wrote >= sizeof(text) - used) {
			return; // never half a list
		}
		used += (size_t)wrote;
	}
	config_set("tiles", key, text);
	config_save();
}

// Puts the tiles in the saved order. A name the grid does not have is passed
// over, and a tile the list does not name keeps its place after the named ones.
static void order_apply(lv_obj_t *grid, const char *key) {
	const char *at = config_get("tiles", key, "");
	int place = 0;
	while (*at) {
		const char *end = strchr(at, ',');
		size_t len = end ? (size_t)(end - at) : strlen(at);
		uint32_t count = lv_obj_get_child_count(grid);
		for (uint32_t i = (uint32_t)place; i < count; i++) {
			lv_obj_t *tile = lv_obj_get_child(grid, (int32_t)i);
			const char *tag = tile_tag(tile);
			if (strlen(tag) == len && strncmp(tag, at, len) == 0) {
				lv_obj_move_to_index(tile, place++);
				break;
			}
		}
		if (!end) {
			break;
		}
		at = end + 1;
	}
}

static void carry_guard_clear_cb(void *unused) {
	(void)unused;
	carry_click_guard = false;
}

static void carry_moved_cb(void *unused) {
	(void)unused;
	if (carry_moved) {
		carry_moved(carry_moved_label, carry_moved_position);
	}
	carry_moved = NULL;
}

// The copy that follows the finger: the tile's picture and caption on a card
// of its size, with the accent round it.
static lv_obj_t *make_ghost(lv_obj_t *tile) {
	lv_obj_t *src_icon = lv_obj_get_child(tile, TILE_ICON_CHILD);
	lv_obj_t *src_label = lv_obj_get_child(tile, TILE_LABEL_CHILD);

	lv_obj_t *ghost = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(ghost);
	lv_obj_add_style(ghost, &theme_style_card, 0);
	lv_obj_set_size(ghost, lv_obj_get_width(tile), lv_obj_get_height(tile));
	lv_obj_set_style_bg_opa(ghost, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(ghost, 3, 0);
	lv_obj_set_style_border_color(ghost, theme()->accent, 0);
	lv_obj_set_style_border_opa(ghost, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_all(ghost, 8, 0);
	lv_obj_set_style_pad_gap(ghost, 8, 0);
	lv_obj_set_flex_flow(ghost, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(ghost, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_scrollable(ghost, false);
	lv_obj_set_clickable(ghost, false);

	lv_obj_t *icon = lv_image_create(ghost);
	lv_obj_set_user_data(icon, lv_obj_get_user_data(src_icon));
	lv_image_set_src(icon, lv_image_get_src(src_icon));
	lv_obj_set_size(icon, lv_obj_get_width(src_icon), lv_obj_get_height(src_icon));
	lv_image_set_inner_align(icon, LV_IMAGE_ALIGN_CONTAIN);
	apply_tile_icon_mode(icon);

	lv_obj_t *label = lv_label_create(ghost);
	lv_label_set_text(label, lv_label_get_text(src_label));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, lv_obj_get_style_text_font(src_label, 0), 0);
	lv_obj_set_width(label, lv_pct(100));
	lv_label_set_long_mode(label, lv_label_get_long_mode(src_label));
	lv_obj_set_height(label, lv_obj_get_height(src_label));
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);

	if (theme_flat_tiles()) {
		// The flat square as it is, with the accent round it.
		lv_obj_set_style_bg_color(ghost, lv_obj_get_style_bg_color(tile, 0), 0);
		lv_obj_set_style_radius(ghost, 0, 0);
		lv_obj_set_style_pad_all(ghost, 0, 0);
		lv_obj_remove_style(label, &theme_style_text, 0);
		lv_obj_set_style_text_color(label, lv_color_white(), 0);
		lv_obj_add_flag(label, LV_OBJ_FLAG_FLOATING);
		lv_obj_set_size(label, lv_obj_get_width(src_label), lv_obj_get_height(src_label));
		lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, 0);
		lv_obj_align(label, LV_ALIGN_BOTTOM_LEFT, 10, -6);
	}

	return ghost;
}

static void carry_end(bool dropped) {
	lv_obj_t *tile = carry_tile;
	if (!tile) {
		return;
	}
	carry_tile = NULL;
	lv_obj_t *grid = lv_obj_get_parent(tile);

	if (carry_ghost) {
		lv_obj_delete(carry_ghost);
		carry_ghost = NULL;
	}
	lv_obj_remove_local_style_prop(tile, LV_STYLE_OPA, 0);
	lv_obj_set_event_bubble(tile, true);
	if (carry_grid_scrolled) {
		lv_obj_set_scrollable(grid, true);
	}
	// The CLICKED of this same press comes after the release.
	lv_async_call(carry_guard_clear_cb, NULL);

	// Kept even when the press was lost rather than released: the tiles
	// already stand in the new order, and the saved one has to say the same.
	(void)dropped;
	arrange_t *arrange = arrange_for(grid);
	if (!arrange) {
		return;
	}
	if (arrange->key) {
		order_save(grid, arrange->key);
	}
	if (arrange->moved) {
		carry_moved = arrange->moved;
		carry_moved_label = tile_tag(tile);
		carry_moved_position = (int)lv_obj_get_index(tile);
		lv_async_call(carry_moved_cb, NULL);
	}
}

// The grid follows the finger when a carried tile reaches either end of it.
static void carry_edge_scroll(lv_obj_t *grid, lv_point_t point) {
	lv_area_t view;
	lv_obj_get_coords(grid, &view);
	int step = 0;
	if (point.y < view.y1 + CARRY_EDGE_PX) {
		step = -CARRY_EDGE_STEP;
	} else if (point.y > view.y2 - CARRY_EDGE_PX) {
		step = CARRY_EDGE_STEP;
	}
	if (step == 0) {
		return;
	}
	int scroll = lv_obj_get_scroll_y(grid);
	int limit = scroll + lv_obj_get_scroll_bottom(grid);
	int wanted = scroll + step;
	wanted = wanted < 0 ? 0 : (wanted > limit ? limit : wanted);
	if (wanted != scroll) {
		lv_obj_scroll_to_y(grid, wanted, LV_ANIM_OFF);
	}
}

static void carry_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	lv_obj_t *tile = lv_event_get_current_target(e);
	lv_obj_t *grid = lv_obj_get_parent(tile);

	lv_indev_t *indev = lv_indev_active();
	lv_point_t point = {0, 0};
	if (indev) {
		lv_indev_get_point(indev, &point);
	}

	if (code == LV_EVENT_PRESSED) {
		hold_tile = tile;
		hold_from = point;
		hold_since = lv_tick_get();
		return;
	}

	// A press becomes a carry only when the finger has rested on the tile:
	// CARRY_HOLD_MS without leaving the spot it came down on. Any travel
	// before that makes it an ordinary press for good -- a swipe, a scroll or
	// a slow drag across the page never picks a tile up.
	if (code == LV_EVENT_PRESSING && !carry_tile && hold_tile == tile) {
		if (LV_ABS(point.x - hold_from.x) > CARRY_HOLD_SLOP || LV_ABS(point.y - hold_from.y) > CARRY_HOLD_SLOP) {
			hold_tile = NULL;
			return;
		}
		if (lv_tick_elaps(hold_since) < CARRY_HOLD_MS) {
			return;
		}
		hold_tile = NULL;
		if (!indev || lv_indev_get_scroll_obj(indev) || lv_obj_get_child_count(grid) < 2) {
			return;
		}
		if (player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active()) {
			return; // the press is already somebody's swipe
		}

		// Everything on the grid that was following this press lets go of it.
		lv_obj_send_event(grid, LV_EVENT_PRESS_LOST, indev);
		lv_obj_set_event_bubble(tile, false);
		carry_grid_scrolled = lv_obj_is_scrollable(grid);
		if (carry_grid_scrolled) {
			lv_obj_set_scrollable(grid, false);
		}

		lv_area_t area;
		lv_obj_get_coords(tile, &area);
		carry_offset.x = point.x - area.x1;
		carry_offset.y = point.y - area.y1;

		carry_tile = tile;
		carry_click_guard = true;
		carry_ghost = make_ghost(tile);
		// Lifted a little, so picking it up can be seen before it is moved.
		lv_obj_set_pos(carry_ghost, area.x1, area.y1 - CARRY_LIFT_PX);
		carry_offset.y += CARRY_LIFT_PX;
		lv_obj_set_style_opa(tile, LV_OPA_30, 0);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		hold_tile = NULL;
	}

	if (carry_tile != tile) {
		return;
	}

	if (code == LV_EVENT_PRESSING) {
		int x = point.x - carry_offset.x;
		int y = point.y - carry_offset.y;
		lv_obj_set_pos(carry_ghost, x, y);

		if (carry_grid_scrolled) {
			carry_edge_scroll(grid, point);
		}

		// The place under the middle of the copy becomes the tile's place.
		lv_point_t middle = {x + lv_obj_get_width(tile) / 2, y + lv_obj_get_height(tile) / 2};
		uint32_t count = lv_obj_get_child_count(grid);
		for (uint32_t i = 0; i < count; i++) {
			lv_obj_t *other = lv_obj_get_child(grid, (int32_t)i);
			if (other == tile) {
				continue;
			}
			lv_area_t area;
			lv_obj_get_coords(other, &area);
			if (middle.x >= area.x1 && middle.x <= area.x2 && middle.y >= area.y1 && middle.y <= area.y2) {
				lv_obj_move_to_index(tile, (int32_t)i);
				lv_obj_update_layout(grid);
				break;
			}
		}
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		carry_end(code == LV_EVENT_RELEASED);
	}
}

static void attach_carry(lv_obj_t *tile) {
	lv_obj_add_event_cb(tile, carry_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(tile, carry_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(tile, carry_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(tile, carry_cb, LV_EVENT_PRESS_LOST, NULL);
}

void gridpage_set_arrangeable(lv_obj_t *grid, const char *key, grid_moved_cb_t moved) {
	if (!grid || arrange_for(grid) || arrange_count >= MAX_GRIDS) {
		return;
	}
	arranges[arrange_count].grid = grid;
	arranges[arrange_count].key = key;
	arranges[arrange_count].moved = moved;
	arrange_count++;

	uint32_t count = lv_obj_get_child_count(grid);
	for (uint32_t i = 0; i < count; i++) {
		attach_carry(lv_obj_get_child(grid, (int32_t)i));
	}
	if (key) {
		order_apply(grid, key);
	}
}

void gridpage_set_tile(lv_obj_t *grid, int index, const lv_image_dsc_t *icon, const char *label) {
	if (!grid || index < 0 || index >= (int)lv_obj_get_child_count(grid)) {
		return;
	}
	lv_obj_t *tile = lv_obj_get_child(grid, index);
	if (!tile) {
		return;
	}
	if (icon) {
		lv_obj_t *image = lv_obj_get_child(tile, TILE_ICON_CHILD);
		lv_obj_set_user_data(image, (void *)icon);
		lv_image_set_src(image, icon);
		apply_tile_icon_mode(image);
	}
	if (label) {
		lv_label_set_text(lv_obj_get_child(tile, TILE_LABEL_CHILD), tr(label));
		if (theme_text_menu()) {
			text_tile_words(tile);
		}
	}
}

// The colour of a flat tile: its picture's corner, which for a pack made for
// flat tiles is the plate (see ap80/tools/mosaic_pack.py), so the picture and
// the rest of the cell read as one square. Artwork with a see-through corner
// sits on the accent.
static lv_color_t plate_colour(const lv_image_dsc_t *img) {
	if (img && img->data && img->header.cf == LV_COLOR_FORMAT_ARGB8888 && img->header.w > 4 && img->header.h > 4) {
		const uint8_t *p = img->data + 2 * img->header.stride + 2 * 4; // B G R A
		if (p[3] >= 200) {
			return lv_color_make(p[2], p[1], p[0]);
		}
	}
	return theme()->accent;
}

// Pressed flat tile: a touch smaller, eased, the way a tile gives under a
// finger. Not darker: the picture would keep its colour and show its edge.

// The props shape_tile() sets in flat mode, taken off again for a card.
static const lv_style_prop_t flat_props[] = {
	LV_STYLE_BG_COLOR,	 LV_STYLE_BG_OPA,		   LV_STYLE_RADIUS,			LV_STYLE_BORDER_WIDTH,
	LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y, LV_STYLE_TRANSFORM_PIVOT_X, LV_STYLE_TRANSFORM_PIVOT_Y,
	LV_STYLE_TRANSITION,
};

// ---------------------------------------------------------------------------
// The text menu
//
// A flat-tile skin can show its tiled pages as text instead (Appearance >
// "Text menu"): every tile becomes a line of large thin lower-case type with,
// in small capitals under it, what the page behind it holds; the page's name
// stands behind the list as a giant faded heading. Pages arrive word by word
// and leave by letting every word but the tapped one go.
//
// All of it is our own drawing with what LVGL moves cheaply: positions and
// text opacity, no layers.
// ---------------------------------------------------------------------------

#define TEXT_WORD_PX 46
#define TEXT_HEAD_PX 132
#define TEXT_LEFT 22

// One end of a word's flight between its line and a heading (see fly_start()).
typedef struct {
	int32_t x, y;	// top left of the line, on the screen
	int32_t scale; // of the heading's face, 256 at full size
	int32_t opa;
} fly_end_t;

typedef struct {
	lv_obj_t *grid;
	lv_obj_t *head;	 // the giant heading, on the grid's screen
	int pad;		 // the grid's own padding, for the way back to tiles
	int top;		 // where the grid starts on its page as tiles
	bool scrolls;	 // whether it scrolled as tiles
	bool is_text;
	// The word of this page that grew into a heading, for the way back: where
	// that heading stood, in which face, how faint (see fly_end_t).
	lv_obj_t *back_tile;
	fly_end_t back_from;
	const lv_font_t *back_font;
} text_grid_t;

static text_grid_t text_grids[MAX_GRIDS];
static int text_grid_count;
static lv_font_t *text_word_font, *text_head_font;
static char text_font_name[64];
static bool text_font_hooked;

static text_grid_t *text_info(lv_obj_t *grid) {
	for (int i = 0; i < text_grid_count; i++) {
		if (text_grids[i].grid == grid) {
			return &text_grids[i];
		}
	}
	return NULL;
}

// Lower or upper case of UTF-8 text, for the scripts the menus are written in
// (Latin with its accents, Cyrillic, Greek left alone).
static void text_case(char *dst, size_t cap, const char *src, bool upper) {
	size_t o = 0;
	const unsigned char *p = (const unsigned char *)src;
	while (*p && o + 4 < cap) {
		uint32_t c;
		int n;
		if (*p < 0x80) {
			c = *p;
			n = 1;
		} else if ((*p & 0xE0) == 0xC0 && p[1]) {
			c = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
			n = 2;
		} else {
			// Three bytes and more: copied as they are.
			n = (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 1;
			for (int i = 0; i < n && p[i]; i++) {
				dst[o++] = (char)p[i];
			}
			p += n;
			continue;
		}
		p += n;
		if (upper) {
			if (c >= 'a' && c <= 'z') c -= 32;
			else if (c >= 0xE0 && c <= 0xFE && c != 0xF7) c -= 32;
			else if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) c &= ~1u;
			else if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) c = (c & 1) ? c : c - 1;
			else if (c >= 0x430 && c <= 0x44F) c -= 32;
			else if (c >= 0x450 && c <= 0x45F) c -= 80;
		} else {
			if (c >= 'A' && c <= 'Z') c += 32;
			else if (c >= 0xC0 && c <= 0xDE && c != 0xD7) c += 32;
			else if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) c |= 1;
			else if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) c = (c & 1) ? c + 1 : c;
			else if (c >= 0x410 && c <= 0x42F) c += 32;
			else if (c >= 0x400 && c <= 0x40F) c += 80;
		}
		if (c < 0x80) {
			dst[o++] = (char)c;
		} else {
			dst[o++] = (char)(0xC0 | (c >> 6));
			dst[o++] = (char)(0x80 | (c & 0x3F));
		}
	}
	dst[o] = 0;
}

void gridpage_text_case(char *dst, size_t cap, const char *src, bool upper) { text_case(dst, cap, src, upper); }

static void text_fonts_drop(void) {
	// Whoever still draws with them is restyled first (text_fonts_changed).
	fonts_preview_close(text_word_font);
	fonts_preview_close(text_head_font);
	text_word_font = text_head_font = NULL;
}

static void refresh_grid_icons(void);
static void fly_land(void);

static lv_font_t *text_retired[8];
static int text_retired_count;

static void text_fonts_changed(void) {
	if (!text_word_font && !text_head_font) {
		return;
	}
	// The faces of before are closed once every text grid has taken the new
	// ones, which may be later than here (refresh_grid_icons()).
	if (text_retired_count + 2 <= (int)(sizeof(text_retired) / sizeof(text_retired[0]))) {
		text_retired[text_retired_count++] = text_word_font;
		text_retired[text_retired_count++] = text_head_font;
	} // else left open: a few kilobytes, never a face closed under a label
	text_word_font = text_head_font = NULL;
	fly_land();	      // a word in flight is drawn with the old face
	refresh_grid_icons(); // every text grid takes the new faces
}

static void text_fonts_retire(void) {
	for (int i = 0; i < text_retired_count; i++) {
		fonts_preview_close(text_retired[i]);
	}
	text_retired_count = 0;
}

// The two faces of the text menu, in the interface's own font at sizes it does
// not otherwise keep. Opened on first use.
static void text_fonts(void) {
	const char *name = fonts_get_custom();
	if (text_word_font && strcmp(name, text_font_name) != 0) {
		text_fonts_drop();
	}
	if (!text_word_font) {
		snprintf(text_font_name, sizeof(text_font_name), "%s", name);
		text_word_font = fonts_preview_open(name, TEXT_WORD_PX);
	}
	if (!text_font_hooked) {
		text_font_hooked = true;
		fonts_register_change(text_fonts_changed);
	}
}

// What the page behind a tile holds, as a line of capitals: the names of its
// own tiles, when it is a tiled page.
// A tile's caption, whole. As a tile it may have been cut short with dots,
// which LVGL writes into the text itself and takes back only at the label's
// next refresh -- never, for a caption that is hidden. Setting the label's
// own text takes them back at once.
static const char *caption_whole(lv_obj_t *label) {
	lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
	lv_label_set_text(label, NULL);
	return lv_label_get_text(label);
}

static void text_subtitle(lv_obj_t *tile, char *out, size_t cap) {
	out[0] = 0;
	lv_obj_t *word = lv_obj_get_child(tile, TILE_WORD_CHILD);
	lv_obj_t **target = word ? lv_obj_get_user_data(word) : NULL;
	if (!target || !*target) {
		return;
	}
	for (int g = 0; g < tracked_grid_count; g++) {
		lv_obj_t *grid = tracked_grids[g];
		if (!grid || lv_obj_get_parent(grid) != *target) {
			continue;
		}
		uint32_t n = lv_obj_get_child_count(grid);
		size_t o = 0;
		for (uint32_t i = 0; i < n && i < 6; i++) {
			lv_obj_t *t = lv_obj_get_child(grid, (int32_t)i);
			lv_obj_t *l = t ? lv_obj_get_child(t, TILE_LABEL_CHILD) : NULL;
			if (!l) {
				continue;
			}
			char up[96];
			text_case(up, sizeof(up), caption_whole(l), true);
			int w = snprintf(out + o, cap - o, "%s%s", o ? "  " : "", up);
			if (w < 0 || (size_t)w >= cap - o) {
				break;
			}
			o += (size_t)w;
		}
		return;
	}
}

static void text_tile_words(lv_obj_t *tile) {
	lv_obj_t *label = lv_obj_get_child(tile, TILE_LABEL_CHILD);
	lv_obj_t *word = lv_obj_get_child(tile, TILE_WORD_CHILD);
	lv_obj_t *sub = lv_obj_get_child(tile, TILE_SUB_CHILD);
	if (!label || !word || !sub) {
		return;
	}
	char buf[160];
	text_case(buf, sizeof(buf), caption_whole(label), false);
	if (strcmp(lv_label_get_text(word), buf) != 0) {
		lv_label_set_text(word, buf);
	}
	text_subtitle(tile, buf, sizeof(buf));
	if (strcmp(lv_label_get_text(sub), buf) != 0) {
		lv_label_set_text(sub, buf);
	}
	if (buf[0]) {
		lv_obj_remove_flag(sub, LV_OBJ_FLAG_HIDDEN);
	} else {
		lv_obj_add_flag(sub, LV_OBJ_FLAG_HIDDEN);
	}
}

static void text_x_cb(void *obj, int32_t v) { lv_obj_set_style_translate_x(obj, v, 0); }
static void text_y_cb(void *obj, int32_t v) { lv_obj_set_style_translate_y(obj, v, 0); }
static void text_opa_cb(void *obj, int32_t v) { lv_obj_set_style_text_opa(obj, (lv_opa_t)v, 0); }

// A subtitle that is fading in on its own takes the tile's opacity back when
// it is done.
static void text_sub_done_cb(lv_anim_t *a) { lv_obj_remove_local_style_prop(a->var, LV_STYLE_TEXT_OPA, 0); }

static void text_rest(lv_obj_t *obj) {
	lv_anim_delete(obj, text_x_cb);
	lv_anim_delete(obj, text_y_cb);
	lv_anim_delete(obj, text_opa_cb);
	lv_obj_set_style_translate_x(obj, 0, 0);
	lv_obj_set_style_translate_y(obj, 0, 0);
	lv_obj_set_style_text_opa(obj, LV_OPA_COVER, 0);
}

static void text_anim(lv_obj_t *obj, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t delay, uint32_t ms,
					  lv_anim_path_cb_t path) {
	lv_anim_delete(obj, cb);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, obj);
	lv_anim_set_exec_cb(&a, cb);
	lv_anim_set_values(&a, from, to);
	lv_anim_set_delay(&a, delay);
	lv_anim_set_duration(&a, ms ? ms : 1);
	lv_anim_set_path_cb(&a, path);
	lv_anim_set_early_apply(&a, false);
	lv_anim_start(&a);
}

// --- A word on its way to being a heading, and back ---------------------------
//
// The word that was touched grows into the heading of the page it opens, and
// shrinks back into its line on the way back. One label on the top layer, in
// the heading's own face, drawn smaller until it lands; what it stands for (the
// heading, or the word) is put away until then.
//
// The one place the text look scales anything: a single label for a third of a
// second, which is as much of a layer as this processor is asked for.
static lv_obj_t *fly;
static lv_obj_t *fly_stands_for;
static bool fly_for_hidden; // put away with the hidden flag (a heading) or by its opacity (a word)
static fly_end_t fly_a, fly_b;

static void fly_cb(void *var, int32_t v) {
	lv_obj_t *obj = var;
	int32_t s = fly_a.scale + (fly_b.scale - fly_a.scale) * v / 1024;
	lv_obj_set_style_translate_x(obj, fly_a.x + (fly_b.x - fly_a.x) * v / 1024, 0);
	lv_obj_set_style_translate_y(obj, fly_a.y + (fly_b.y - fly_a.y) * v / 1024, 0);
	lv_obj_set_style_transform_scale(obj, s, 0);
	lv_obj_set_style_text_opa(obj, (lv_opa_t)(fly_a.opa + (fly_b.opa - fly_a.opa) * v / 1024), 0);
}

static void fly_land(void) {
	if (fly_stands_for && lv_obj_is_valid(fly_stands_for)) {
		if (fly_for_hidden) {
			lv_obj_remove_flag(fly_stands_for, LV_OBJ_FLAG_HIDDEN);
		} else {
			lv_obj_remove_local_style_prop(fly_stands_for, LV_STYLE_TEXT_OPA, 0);
		}
	}
	fly_stands_for = NULL;
	if (fly) {
		lv_anim_delete(fly, fly_cb);
		lv_obj_delete(fly);
		fly = NULL;
	}
}

static void fly_done_cb(lv_anim_t *a) {
	(void)a;
	fly_land();
}

static void fly_start(const char *text, const lv_font_t *font, lv_color_t color, fly_end_t from, fly_end_t to,
					  uint32_t ms, lv_obj_t *stands_for, bool by_hiding) {
	fly_land();
	fly = lv_label_create(lv_layer_top());
	lv_obj_remove_flag(fly, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_pos(fly, 0, 0);
	lv_obj_set_style_text_font(fly, font, 0);
	lv_obj_set_style_text_color(fly, color, 0);
	lv_obj_set_style_transform_pivot_x(fly, 0, 0);
	lv_obj_set_style_transform_pivot_y(fly, 0, 0);
	lv_label_set_text(fly, text);
	lv_obj_move_to_index(fly, 0); // under the status bar and the chevron
	fly_a = from;
	fly_b = to;
	fly_stands_for = stands_for;
	fly_for_hidden = by_hiding;
	if (stands_for) {
		if (by_hiding) {
			lv_obj_add_flag(stands_for, LV_OBJ_FLAG_HIDDEN);
		} else {
			lv_obj_set_style_text_opa(stands_for, LV_OPA_TRANSP, 0);
		}
	}
	fly_cb(fly, 0);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, fly);
	lv_anim_set_exec_cb(&a, fly_cb);
	lv_anim_set_values(&a, 0, 1024);
	lv_anim_set_duration(&a, ms);
	lv_anim_set_path_cb(&a, motion_path_quad_out);
	lv_anim_set_completed_cb(&a, fly_done_cb);
	lv_anim_start(&a);
}

// The word that has just been touched, until the page it opens has asked for
// it (or has turned out not to be a page at all).
static struct {
	bool waiting;
	char text[160];
	int32_t x, y;
	text_grid_t *from;
	lv_obj_t *tile;
} text_touched;

// The heading a word of this page grew into, for the way back: where it stood,
// in which face and how faint.
#define TEXT_GROW_MS 435
#define TEXT_SHRINK_MS 300

static void text_fly_to(lv_obj_t *head, int opa) {
	if (!text_touched.waiting) {
		return;
	}
	text_touched.waiting = false;
	if (!head || lv_obj_has_flag(head, LV_OBJ_FLAG_HIDDEN) || !text_word_font) {
		return;
	}
	const lv_font_t *font = lv_obj_get_style_text_font(head, 0);
	lv_obj_update_layout(lv_obj_get_screen(head));
	lv_area_t at;
	lv_obj_get_coords(head, &at);
	int32_t small = 256 * lv_font_get_line_height(text_word_font) / LV_MAX(lv_font_get_line_height(font), 1);
	fly_end_t from = {text_touched.x, text_touched.y, LV_MIN(small, 256), 255};
	fly_end_t to = {at.x1, at.y1, 256, opa};
	text_grid_t *t = text_touched.from;
	if (t) {
		t->back_tile = text_touched.tile;
		t->back_from = to;
		t->back_font = font;
	}
	fly_start(lv_label_get_text(head), font, theme()->text_primary, from, to, TEXT_GROW_MS, head, true);
}

void gridpage_text_fly_to(lv_obj_t *head, int opa) { text_fly_to(head, opa); }

// Everything of a text page back where it rests, whatever was moving.
static void text_settle(text_grid_t *t) {
	if (t->head) {
		text_rest(t->head);
	}
	uint32_t n = lv_obj_get_child_count(t->grid);
	for (uint32_t i = 0; i < n; i++) {
		lv_obj_t *tile = lv_obj_get_child(t->grid, (int32_t)i);
		text_rest(tile);
		lv_obj_t *sub = lv_obj_get_child(tile, TILE_SUB_CHILD);
		if (sub) {
			lv_anim_delete(sub, text_opa_cb);
			lv_obj_remove_local_style_prop(sub, LV_STYLE_TEXT_OPA, 0);
		}
	}
}

static void text_unloaded_cb(lv_event_t *e) {
	text_grid_t *t = text_info(lv_event_get_user_data(e));
	if (t && t->is_text) {
		text_settle(t);
	}
}

static text_grid_t *text_grid_on(lv_obj_t *screen) {
	for (int i = 0; i < text_grid_count; i++) {
		if (text_grids[i].is_text && lv_obj_get_parent(text_grids[i].grid) == screen &&
			!lv_obj_has_flag(text_grids[i].grid, LV_OBJ_FLAG_HIDDEN)) {
			return &text_grids[i];
		}
	}
	return NULL;
}

// The words of a page arriving one after another from the right, the way the
// first page does: a fifth of a second each, a frame apart.
static void text_arrive_in_turn(text_grid_t *t) {
	uint32_t n = lv_obj_get_child_count(t->grid);
	if (t->head) {
		lv_obj_set_style_text_opa(t->head, LV_OPA_TRANSP, 0);
		text_anim(t->head, text_opa_cb, 0, 255, 0, 220, motion_path_decel);
	}
	for (uint32_t i = 0; i < n; i++) {
		lv_obj_t *tile = lv_obj_get_child(t->grid, (int32_t)i);
		lv_obj_set_style_translate_x(tile, 36, 0);
		lv_obj_set_style_text_opa(tile, LV_OPA_TRANSP, 0);
		text_anim(tile, text_x_cb, 36, 0, i * 20, 220, motion_path_decel);
		text_anim(tile, text_opa_cb, 0, 255, i * 20, 220, motion_path_decel);
	}
}

bool gridpage_text_reveal(lv_obj_t *screen) {
	text_grid_t *t = theme_text_menu() ? text_grid_on(screen) : NULL;
	if (!t) {
		return false;
	}
	text_settle(t);
	if (motion_enabled()) {
		text_arrive_in_turn(t);
	}
	return true;
}

bool gridpage_text_enter(lv_obj_t *screen, int dir) {
	if (!theme_text_menu()) {
		text_touched.waiting = false;
		return false;
	}
	text_grid_t *t = text_grid_on(screen);
	if (!t) {
		return false;
	}
	shape_grid(t->grid); // the page's heading exists by now
	uint32_t n = lv_obj_get_child_count(t->grid);
	for (uint32_t i = 0; i < n; i++) {
		text_tile_words(lv_obj_get_child(t->grid, (int32_t)i)); // and so do the pages behind
	}
	text_settle(t);
	if (dir == 0 || !motion_enabled()) {
		text_touched.waiting = false;
		return true;
	}
	if (dir > 0) {
		// A step in. The heading is the word that was touched, grown; without
		// one it simply shows a moment after the page. The lines come in as
		// one, a little from the right and a little closed up, already nearly
		// there when they first show.
		lv_obj_scroll_to_y(t->grid, 0, LV_ANIM_OFF);
		bool grown = text_touched.waiting && t->head;
		if (grown) {
			text_fly_to(t->head, 56);
		} else if (t->head) {
			lv_obj_set_style_text_opa(t->head, LV_OPA_TRANSP, 0);
			text_anim(t->head, text_opa_cb, 0, 255, 138, 135, motion_path_quad_out);
		}
		text_touched.waiting = false;
		uint32_t ms = grown ? 385 : 418;
		for (uint32_t i = 0; i < n; i++) {
			lv_obj_t *tile = lv_obj_get_child(t->grid, (int32_t)i);
			int32_t closed = -(lv_obj_get_y(tile) * 21 / 100);
			lv_obj_set_style_translate_x(tile, 31, 0);
			lv_obj_set_style_translate_y(tile, closed, 0);
			lv_obj_set_style_text_opa(tile, LV_OPA_TRANSP, 0);
			text_anim(tile, text_x_cb, 31, 0, 0, ms, motion_path_pow_out);
			text_anim(tile, text_y_cb, closed, 0, 0, ms, motion_path_pow_out);
			if (grown) {
				text_anim(tile, text_opa_cb, 153, 255, 17, 132, lv_anim_path_linear);
			} else {
				text_anim(tile, text_opa_cb, 0, 255, 24, 284, motion_path_smooth);
			}
		}
		return true;
	}
	// A step back. The heading that was this page's word shrinks into its line
	// again; the other words are there the moment it lands, and what stands
	// under each of them follows.
	text_touched.waiting = false;
	lv_obj_t *tile = t->back_tile;
	bool known = false;
	for (uint32_t i = 0; i < n && tile; i++) {
		known = known || lv_obj_get_child(t->grid, (int32_t)i) == tile;
	}
	lv_obj_t *word = known ? lv_obj_get_child(tile, TILE_WORD_CHILD) : NULL;
	bool face_ok = t->back_font == &font_ui_72 || (text_head_font && t->back_font == text_head_font);
	t->back_tile = NULL;
	if (!word || !face_ok || !text_word_font) {
		text_arrive_in_turn(t);
		return true;
	}
	lv_obj_update_layout(screen);
	lv_area_t at;
	lv_obj_get_coords(word, &at);
	int32_t small = 256 * lv_font_get_line_height(text_word_font) / LV_MAX(lv_font_get_line_height(t->back_font), 1);
	fly_end_t to = {at.x1, at.y1, LV_MIN(small, 256), 255};
	fly_start(lv_label_get_text(word), t->back_font, theme()->text_primary, t->back_from, to, TEXT_SHRINK_MS, word,
			  false);
	if (t->head) {
		lv_obj_set_style_text_opa(t->head, LV_OPA_TRANSP, 0);
		text_anim(t->head, text_opa_cb, 0, 255, 138, 135, motion_path_quad_out);
	}
	for (uint32_t i = 0; i < n; i++) {
		lv_obj_t *other = lv_obj_get_child(t->grid, (int32_t)i);
		lv_obj_set_style_text_opa(other, LV_OPA_TRANSP, 0);
		text_anim(other, text_opa_cb, 0, 255, TEXT_SHRINK_MS - 17, 50, lv_anim_path_linear);
		lv_obj_t *sub = lv_obj_get_child(other, TILE_SUB_CHILD);
		if (sub && !lv_obj_has_flag(sub, LV_OBJ_FLAG_HIDDEN)) {
			lv_obj_set_style_text_opa(sub, LV_OPA_TRANSP, 0);
			lv_anim_t a;
			lv_anim_init(&a);
			lv_anim_set_var(&a, sub);
			lv_anim_set_exec_cb(&a, text_opa_cb);
			lv_anim_set_values(&a, 0, 255);
			lv_anim_set_delay(&a, 326);
			lv_anim_set_duration(&a, 220);
			lv_anim_set_path_cb(&a, motion_path_quad_out);
			lv_anim_set_completed_cb(&a, text_sub_done_cb);
			lv_anim_start(&a);
		}
	}
	return true;
}

// A tap in the text menu: the other words go first, then the tap is passed on
// to what the tile does. `text_replay` marks that second, real click.
static lv_timer_t *text_leave_timer;
static lv_obj_t *text_leave_tile;
static bool text_replay;

static void text_leave_cb(lv_timer_t *timer) {
	(void)timer;
	text_leave_timer = NULL; // one shot
	lv_obj_t *tile = text_leave_tile;
	text_leave_tile = NULL;
	if (!tile || !lv_obj_is_valid(tile)) {
		text_touched.waiting = false;
		return;
	}
	lv_obj_t *grid = lv_obj_get_parent(tile);
	lv_obj_t *screen = lv_obj_get_parent(grid);
	text_replay = true;
	lv_obj_send_event(tile, LV_EVENT_CLICKED, NULL);
	text_replay = false;
	text_touched.waiting = false; // a page that wanted the word has taken it
	// A tile that did not leave the page (a toast, a dialog): the words return.
	text_grid_t *t = text_info(grid);
	if (t && lv_obj_is_valid(grid) && lv_screen_active() == screen) {
		text_settle(t);
	}
}

static bool not_a_tap(void);

static void text_click_cb(lv_event_t *e) {
	if (text_replay || !theme_text_menu() || !motion_enabled()) {
		return; // straight on to the tile's own callback
	}
	lv_obj_t *tile = lv_event_get_current_target(e);
	lv_event_stop_processing(e);
	if (not_a_tap() || text_leave_timer) {
		return;
	}
	lv_obj_t *grid = lv_obj_get_parent(tile);
	text_grid_t *t = text_info(grid);
	// On the first page the other words are simply gone; on a page with a
	// heading they and the heading thin out first.
	uint32_t leave = t && t->head ? 133 : 0;
	uint32_t n = lv_obj_get_child_count(grid);
	for (uint32_t i = 0; i < n; i++) {
		lv_obj_t *other = lv_obj_get_child(grid, (int32_t)i);
		if (other == tile) {
			continue;
		}
		if (leave) {
			text_anim(other, text_opa_cb, 255, 0, 0, leave, lv_anim_path_linear);
		} else {
			lv_obj_set_style_text_opa(other, LV_OPA_TRANSP, 0);
		}
	}
	if (t && t->head) {
		text_anim(t->head, text_opa_cb, 255, 0, 0, 83, lv_anim_path_linear);
	}
	lv_obj_t *sub = lv_obj_get_child(tile, TILE_SUB_CHILD);
	if (sub) {
		lv_obj_set_style_text_opa(sub, LV_OPA_TRANSP, 0);
	}
	lv_obj_t *word = lv_obj_get_child(tile, TILE_WORD_CHILD);
	text_touched.waiting = false;
	if (word) {
		lv_area_t at;
		lv_obj_get_coords(word, &at);
		snprintf(text_touched.text, sizeof(text_touched.text), "%s", lv_label_get_text(word));
		text_touched.x = at.x1;
		text_touched.y = at.y1;
		text_touched.from = t;
		text_touched.tile = tile;
		text_touched.waiting = true;
	}
	text_leave_tile = tile;
	text_leave_timer = lv_timer_create(text_leave_cb, leave ? leave : 34, NULL);
	lv_timer_set_repeat_count(text_leave_timer, 1);
}

// The corner buttons of a tiled page -- whatever its page stood at the right of
// the heading's line -- a line lower in the text look, where the heading has
// that line to itself and is whole; `low` false puts them back. Returns how
// many the page has.
#define TEXT_TOOLS_LINE 44
static int text_tools(lv_obj_t *screen, lv_obj_t *grid, int top, bool low) {
	int n = 0;
	uint32_t count = lv_obj_get_child_count(screen);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(screen, (int32_t)i);
		if (child == grid || !lv_obj_check_type(child, &lv_button_class) ||
			lv_obj_get_style_align(child, 0) != LV_ALIGN_TOP_RIGHT || lv_obj_is_hidden(child)) {
			continue;
		}
		lv_obj_set_style_translate_y(child, low ? top - 11 - lv_obj_get_style_y(child, 0) : 0, 0);
		lv_obj_set_style_translate_x(child, low ? 8 : 0, 0);
		n++;
	}
	return n;
}

static void text_grid_place(lv_obj_t *grid, int top) {
	lv_obj_set_y(grid, top);
	lv_obj_set_height(grid, lv_display_get_vertical_resolution(lv_obj_get_display(grid)) - top);
}

// The grid as a whole, as text or as tiles: its padding, its scrolling, and
// the giant heading on its page with the page's usual heading put away.
static void shape_grid(lv_obj_t *grid) {
	text_grid_t *t = text_info(grid);
	if (!t) {
		return;
	}
	bool text = theme_text_menu();
	lv_obj_t *screen = lv_obj_get_parent(grid);
	lv_obj_t *title = settingsrow_title_of(screen);
	if (!text) {
		if (!t->is_text) {
			return;
		}
		t->is_text = false;
		text_settle(t);
		lv_obj_set_style_pad_all(grid, t->pad, 0);
		lv_obj_set_style_pad_gap(grid, GRID_GAP, 0);
		lv_obj_set_scrollable(grid, t->scrolls);
		if (t->head) {
			lv_obj_delete(t->head);
			t->head = NULL;
		}
		if (title) {
			lv_obj_remove_flag(title, LV_OBJ_FLAG_HIDDEN);
			text_tools(screen, grid, t->top, false);
			text_grid_place(grid, t->top);
			settingsrow_title_corner_below(title, false);
		}
		return;
	}
	text_fonts();
	if (!t->is_text) {
		t->is_text = true;
		t->scrolls = lv_obj_is_scrollable(grid);
	}
	lv_obj_set_style_pad_all(grid, t->pad, 0);
	lv_obj_set_style_pad_left(grid, TEXT_LEFT, 0);
	lv_obj_set_style_pad_top(grid, title ? 6 : 14, 0);
	lv_obj_set_style_pad_gap(grid, 0, 0);
	lv_obj_set_scrollable(grid, true);
	lv_obj_set_scroll_dir(grid, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_OFF);
	// Words on their way in stand off the page for a moment: no scrollbar
	// of the page itself for that.
	lv_obj_set_scrollbar_mode(screen, LV_SCROLLBAR_MODE_OFF);
	if (title) {
		lv_obj_add_flag(title, LV_OBJ_FLAG_HIDDEN);
		if (!t->head) {
			t->head = lv_label_create(screen);
			lv_obj_add_flag(t->head, LV_OBJ_FLAG_IGNORE_LAYOUT);
			lv_obj_remove_flag(t->head, LV_OBJ_FLAG_CLICKABLE);
			scrolltext_auto(t->head); // longer than the screen is wide: it travels
			lv_obj_move_to_index(t->head, 0); // behind the list
		}
		char buf[160];
		text_case(buf, sizeof(buf), lv_label_get_text(title), false);
		if (strcmp(lv_label_get_text(t->head), buf) != 0) {
			lv_label_set_text(t->head, buf); // only when new: a text set starts its travel over
		}
		// The heading every other page of the look has: the same face, in the
		// same place and whole, over the words' window so that none of them
		// scrolls across it. The page's corner buttons give it the line and
		// take one of their own under it, which the words then start below.
		bool tools = text_tools(screen, grid, t->top, true) > 0;
		text_grid_place(grid, t->top + (tools ? TEXT_TOOLS_LINE : 0));
		settingsrow_title_corner_below(title, true);
		settingsrow_big_heading_for(t->head, title, screen);
	}
}

// Lays a tile out as a card (picture over a centred caption, in the theme's
// card style) or, while a skin with "tiles = flat" is worn whole, as a flat
// square in the picture's own colour with the caption in its lower left
// corner. Called on every theme or pack change, so it undoes either way.
static void shape_tile(lv_obj_t *tile) {
	lv_obj_t *icon = lv_obj_get_child(tile, TILE_ICON_CHILD);
	lv_obj_t *label = lv_obj_get_child(tile, TILE_LABEL_CHILD);
	if (!icon || !label) {
		return;
	}
	// The cell the tile has as a tile, kept on its caption (see add_tile()):
	// as a line of the text menu it is as wide as the page.
	intptr_t cell = (intptr_t)lv_obj_get_user_data(label);
	int width = (int)(cell >> 16), height = (int)(cell & 0xFFFF);
	bool flat = theme_flat_tiles();
	bool text = theme_text_menu();
	lv_obj_t *word = lv_obj_get_child(tile, TILE_WORD_CHILD);
	lv_obj_t *sub = lv_obj_get_child(tile, TILE_SUB_CHILD);
	lv_style_selector_t pressed = LV_STATE_PRESSED;
	if (word && sub) {
		if (!text) {
			// Hidden, the word is still measured at every restyle: it must
			// not keep a face of the text menu, which is closed when the
			// interface's font changes.
			lv_obj_remove_local_style_prop(word, LV_STYLE_TEXT_FONT, 0);
		}
		lv_obj_set_flag(word, LV_OBJ_FLAG_HIDDEN, !text);
		lv_obj_set_flag(sub, LV_OBJ_FLAG_HIDDEN, !text);
		lv_obj_set_flag(icon, LV_OBJ_FLAG_HIDDEN, text);
		lv_obj_set_flag(label, LV_OBJ_FLAG_HIDDEN, text);
	}
	lv_obj_remove_local_style_prop(tile, LV_STYLE_TEXT_COLOR, pressed);
	lv_obj_remove_local_style_prop(tile, LV_STYLE_TRANSLATE_X, pressed);
	if (text && word && sub) {
		for (size_t i = 0; i < sizeof(flat_props) / sizeof(flat_props[0]); i++) {
			lv_obj_remove_local_style_prop(tile, flat_props[i], 0);
			lv_obj_remove_local_style_prop(tile, flat_props[i], pressed);
		}
		lv_obj_remove_style(tile, &theme_style_card, 0);
		lv_obj_remove_style(tile, &theme_style_card_pressed, LV_STATE_PRESSED);
		const theme_palette_t *p = theme();
		lv_obj_set_size(tile, lv_pct(100), LV_SIZE_CONTENT);
		lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, 0);
		lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, pressed);
		lv_obj_set_style_border_width(tile, 0, 0);
		lv_obj_set_style_border_width(tile, 0, pressed);
		// A tile that has been a card gave up its own "no shadow" for the
		// card's: without either, the button's default one would frame the line.
		lv_obj_set_style_shadow_width(tile, 0, 0);
		lv_obj_set_style_radius(tile, 0, 0);
		lv_obj_set_style_pad_all(tile, 0, 0);
		lv_obj_set_style_pad_bottom(tile, 0, 0);
		lv_obj_set_style_pad_gap(tile, 0, 0);
		lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
		// The word under the finger takes the accent.
		lv_obj_set_style_text_color(tile, p->text_primary, 0);
		lv_obj_set_style_text_color(tile, p->accent, pressed);

		text_fonts();
		const lv_font_t *font = text_word_font ? text_word_font : &font_ui_32;
		lv_obj_set_style_text_font(word, font, 0);
		// A word or a line under it that is longer than the page is wide
		// travels, as every other long text of the look does.
		scrolltext_auto(word);
		lv_obj_set_size(word, lv_pct(100), lv_font_get_line_height(font));
		// The small line sits close under the word, in the room the face
		// leaves under its baseline.
		lv_obj_set_style_translate_y(sub, -lv_font_get_line_height(font) / 7, 0);
		lv_obj_set_style_text_font(sub, &font_ui_14, 0);
		lv_obj_set_style_text_color(sub, p->text_secondary, 0);
		lv_obj_set_style_text_letter_space(sub, 1, 0);
		scrolltext_auto(sub);
		lv_obj_set_size(sub, lv_pct(100), lv_font_get_line_height(&font_ui_14));
		lv_obj_set_style_pad_left(sub, 4, 0);
		// The caption is where the word comes from: hidden, it must not go
		// on being cut to a tile's width, dots and all.
		lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
		text_tile_words(tile);
		return;
	}
	lv_obj_set_size(tile, width, height);
	lv_obj_set_style_pad_gap(tile, 8, 0);
	lv_obj_remove_local_style_prop(tile, LV_STYLE_PAD_BOTTOM, 0);
	lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	text_rest(tile);
	for (size_t i = 0; i < sizeof(flat_props) / sizeof(flat_props[0]); i++) {
		lv_obj_remove_local_style_prop(tile, flat_props[i], 0);
		lv_obj_remove_local_style_prop(tile, flat_props[i], pressed);
	}
	lv_obj_remove_style(tile, &theme_style_card, 0);
	lv_obj_remove_style(tile, &theme_style_card_pressed, LV_STATE_PRESSED);

	if (flat) {
		const lv_image_dsc_t *own = lv_obj_get_user_data(icon);
		lv_color_t plate = plate_colour(own ? own : lv_image_get_src(icon));
		lv_obj_set_style_bg_color(tile, plate, 0);
		lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
		lv_obj_set_style_radius(tile, 0, 0);
		lv_obj_set_style_border_width(tile, 0, 0);
		lv_obj_set_style_pad_all(tile, 0, 0);
		lv_obj_set_style_text_color(tile, lv_color_white(), 0);
		lv_obj_set_style_transform_pivot_x(tile, width / 2, 0);
		lv_obj_set_style_transform_pivot_y(tile, height / 2, 0);
		// No eased transition on the press: every frame of an eased scale
		// draws the whole tile into a layer of its own and scales it, which
		// on the AP80 is a run of slow frames at the very moment the finger
		// lands. Instant, the tile is drawn scaled twice: down and up.
		lv_obj_set_style_bg_color(tile, plate, pressed);
		lv_obj_set_style_transform_scale_x(tile, 236, pressed);
		lv_obj_set_style_transform_scale_y(tile, 236, pressed);

		// The picture as large as the cell lets it be: its plate meets the
		// tile's own colour, so the square has no visible edge.
		int side = width < height ? width : height;
		lv_obj_set_size(icon, side, side);
		lv_image_set_inner_align(icon, LV_IMAGE_ALIGN_CONTAIN);

		const lv_font_t *font = &font_ui_20;
		lv_obj_add_flag(label, LV_OBJ_FLAG_FLOATING);
		lv_obj_remove_style(label, &theme_style_text, 0);
		lv_obj_set_style_text_color(label, lv_color_white(), 0);
		lv_obj_set_style_text_font(label, font, 0);
		lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, 0);
		lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
		lv_obj_set_size(label, width - 2 * 10, lv_font_get_line_height(font));
		lv_obj_align(label, LV_ALIGN_BOTTOM_LEFT, 10, -6);
		return;
	}

	lv_obj_add_style(tile, &theme_style_card, 0);
	lv_obj_add_style(tile, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_pad_all(tile, 8, 0);
	lv_obj_remove_local_style_prop(tile, LV_STYLE_TEXT_COLOR, 0);
	lv_obj_remove_local_style_prop(tile, LV_STYLE_BORDER_COLOR, 0);
	lv_obj_remove_local_style_prop(tile, LV_STYLE_BORDER_OPA, 0);
	lv_obj_remove_local_style_prop(tile, LV_STYLE_SHADOW_WIDTH, 0);
	if (theme_glass_menu()) {
		// A pane of frosted glass: a wash of white the field of colour shows
		// through, a bright hairline for its edge, and more of the wash under
		// the finger. On a light skin the pane is milkier, or it would not
		// stand out from a pale field at all.
		bool dark = theme()->dark;
		lv_obj_set_style_bg_color(tile, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(tile, dark ? 30 : 120, 0);
		lv_obj_set_style_bg_color(tile, lv_color_white(), pressed);
		lv_obj_set_style_bg_opa(tile, dark ? 64 : 190, pressed);
		lv_obj_set_style_radius(tile, 26, 0);
		lv_obj_set_style_border_width(tile, 1, 0);
		lv_obj_set_style_border_color(tile, lv_color_white(), 0);
		lv_obj_set_style_border_opa(tile, dark ? 70 : 200, 0);
		lv_obj_set_style_shadow_width(tile, 0, 0);
	}

	// A narrow panel (AP80 Pro Max, 360 px) leaves tiles too small for the
	// artwork plus a wrapped caption: shrink the artwork into what is left
	// under a one-line caption.
	bool narrow = width < 200;
	const lv_font_t *font = narrow ? &font_ui_20_bold : &font_ui_24_bold;
	if (narrow) {
		int line_h = lv_font_get_line_height(font);
		int avail = height - 2 * 8 - 8 - line_h;
		if (avail > width - 2 * 8) {
			avail = width - 2 * 8;
		}
		if (avail < 24) {
			avail = 24;
		}
		lv_obj_set_size(icon, avail, avail);
		lv_image_set_inner_align(icon, LV_IMAGE_ALIGN_CONTAIN);
	} else {
		lv_obj_set_size(icon, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	}

	// The caption wraps rather than running out of the tile: a translated label
	// such as "Album-Interpreten" does not fit on one line. Centred, because a
	// tile is read as a block under its picture.
	lv_obj_remove_flag(label, LV_OBJ_FLAG_FLOATING);
	lv_obj_remove_local_style_prop(label, LV_STYLE_TEXT_COLOR, 0);
	lv_obj_remove_local_style_prop(label, LV_STYLE_ALIGN, 0);
	lv_obj_remove_local_style_prop(label, LV_STYLE_X, 0);
	lv_obj_remove_local_style_prop(label, LV_STYLE_Y, 0);
	lv_obj_remove_style(label, &theme_style_text, 0);
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_width(label, lv_pct(100));
	if (narrow) {
		lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
		lv_obj_set_height(label, lv_font_get_line_height(font));
	} else {
		lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
		lv_obj_set_height(label, LV_SIZE_CONTENT);
	}
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
}

static void add_tile(lv_obj_t *grid, const grid_entry_t *entry, int width, int height) {
	lv_obj_t *tile = lv_btn_create(grid);
	// The tile's name, for a grid whose order is kept (see order_save()).
	lv_obj_set_user_data(tile, (void *)entry->label);
	lv_obj_set_size(tile, width, height);
	lv_obj_set_style_shadow_width(tile, 0, 0);

	// Presses bubble up to the grid so a swipe can start on a tile: the whole
	// page has to be draggable, not just the gaps between the tiles.
	lv_obj_set_event_bubble(tile, true);

	lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(tile, 8, 0);
	lv_obj_set_scrollable(tile, false);

	// The tile artwork keeps its own colours unless Monochrome Grid Icons is on.
	lv_obj_t *icon = lv_image_create(tile);
	lv_obj_set_user_data(icon, (void *)entry->icon);
	lv_image_set_src(icon, entry->icon);
	lv_obj_t *label = lv_label_create(tile);
	lv_label_set_text(label, tr(entry->label));
	lv_obj_add_style(label, &theme_style_text, 0);
	// The cell, for shape_tile(): a line of the text menu has another size.
	lv_obj_set_user_data(label, (void *)(((intptr_t)width << 16) | (intptr_t)(height & 0xFFFF)));
	// The two lines of the text menu (hidden while the page shows tiles). The
	// word remembers where the tile leads, for the line under it.
	lv_obj_t *word = lv_label_create(tile);
	lv_label_set_text(word, "");
	lv_obj_set_user_data(word, (void *)entry->target);
	lv_obj_t *sub = lv_label_create(tile);
	lv_label_set_text(sub, "");
	shape_tile(tile);
	apply_tile_icon_mode(icon);
	// Ahead of what the tile does: in the text menu the page leaves first.
	lv_obj_add_event_cb(tile, text_click_cb, LV_EVENT_CLICKED, NULL);

	if (arrange_for(grid)) {
		attach_carry(tile);
	}

	if (entry->target) {
		lv_obj_add_event_cb(tile, target_cb, LV_EVENT_CLICKED, *entry->target);
	} else if (entry->action) {
		lv_obj_add_event_cb(tile, action_cb, LV_EVENT_CLICKED, (void *)entry->action);
	} else {
		lv_obj_add_event_cb(tile, unavailable_cb, LV_EVENT_CLICKED, (void *)entry->label);
		lv_obj_set_style_opa(icon, LV_OPA_40, 0);
		lv_obj_add_style(label, &theme_style_text_dim, 0);
	}
}

void gridpage_set_entries(lv_obj_t *grid, gui_config_t *cfg, const grid_entry_t *entries, int count, int columns,
						  int rows, bool clear_corner_buttons) {
	if (!grid) {
		return;
	}
	if (carry_tile && lv_obj_get_parent(carry_tile) == grid) {
		// The tiles are about to go, the carried one with them.
		if (carry_ghost) {
			lv_obj_delete(carry_ghost);
			carry_ghost = NULL;
		}
		if (carry_grid_scrolled) {
			lv_obj_set_scrollable(grid, true);
		}
		carry_tile = NULL;
		lv_async_call(carry_guard_clear_cb, NULL);
	}
	lv_obj_clean(grid);

	int top = clear_corner_buttons ? settingsrow_content_top(cfg) : cfg->top_bar_height;
	int usable_w = cfg->screen_width - (2 * cfg->padding);
	int usable_h = (cfg->screen_height - top) - (2 * cfg->padding);

	int tile_w = (usable_w - (columns - 1) * GRID_GAP) / columns;
	int tile_h = (usable_h - (rows - 1) * GRID_GAP) / rows;

	text_grid_t *t = text_info(grid);
	if (t) {
		t->pad = cfg->padding;
		t->top = top;
	}
	for (int i = 0; i < count; i++) {
		add_tile(grid, &entries[i], tile_w, tile_h);
	}
	shape_grid(grid);
}

lv_obj_t *gridpage_build(lv_obj_t *screen, gui_config_t *cfg, const grid_entry_t *entries, int count, int columns,
						 int rows, bool clear_corner_buttons) {
	lv_obj_add_style(screen, &theme_style_screen, 0);

	int top = clear_corner_buttons ? settingsrow_content_top(cfg) : cfg->top_bar_height;

	lv_obj_t *grid = lv_obj_create(screen);
	lv_obj_set_size(grid, lv_pct(100), cfg->screen_height - top);
	lv_obj_align(grid, LV_ALIGN_TOP_LEFT, 0, top);
	lv_obj_set_style_bg_opa(grid, 0, 0);
	lv_obj_set_style_border_width(grid, 0, 0);
	lv_obj_set_style_radius(grid, 0, 0);
	lv_obj_set_style_pad_all(grid, cfg->padding, 0);
	lv_obj_set_style_pad_gap(grid, GRID_GAP, 0);
	lv_obj_set_scrollable(grid, false);

	lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
	// START on the main axis, not CENTER: the tile size is computed for a full
	// `columns` x `rows` grid, so a page with fewer entries reads as that grid
	// with empty places. Centring would drift an odd tile into the middle of
	// its row, giving that page a shape no other one has.
	lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);

	if (tracked_grid_count == 0) {
		theme_register_refresh(refresh_grid_icons);
	}
	if (tracked_grid_count < MAX_GRIDS) {
		tracked_grids[tracked_grid_count++] = grid;
	}
	if (text_grid_count < MAX_GRIDS) {
		text_grids[text_grid_count] = (text_grid_t){.grid = grid, .pad = cfg->padding, .top = top};
		text_grid_count++;
		lv_obj_add_event_cb(screen, text_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, grid);
	}

	shape_backdrop(grid);
	gridpage_set_entries(grid, cfg, entries, count, columns, rows, clear_corner_buttons);

	// The player can be pulled in from any tiled page.
	player_sheet_attach_drag(grid, true);
	// Presses die here (the tiles bubble only one level up), so the grid must
	// carry the swipe-back drag itself, like the lists do.
	switcher_attach_back_gesture(grid);

	// Handed back for the same reason: a caller that wants a gesture of its own
	// on the page has to put it on this object, because nothing below it
	// bubbles any further.
	return grid;
}

void gridpage_set_scrolling(lv_obj_t *grid) {
	if (!grid) {
		return;
	}
	lv_obj_set_scrollable(grid, true);
	lv_obj_set_scroll_dir(grid, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_ACTIVE);
	// The text menu remembers whether the page scrolled before it took over,
	// and may have looked before this call: it has to know it does now.
	text_grid_t *tg = text_info(grid);
	if (tg) {
		tg->scrolls = true;
	}
	// No give past either end, so the page does not bounce under a pull from
	// the bottom edge, which belongs to the album carousel
	// (coverflow_attach_edge).
	lv_obj_set_scroll_elastic(grid, false);
}

// How long the scrollbar stays up when a page that scrolls is shown: long
// enough to be seen, short enough not to sit over the tiles.
#define SCROLL_HINT_MS 1500

static lv_timer_t *scroll_hint_timer;
static lv_obj_t *scroll_hint_grid;

static void scroll_hint_end_cb(lv_timer_t *timer) {
	(void)timer;
	scroll_hint_timer = NULL; // a repeat count of one deletes the timer after this call
	if (scroll_hint_grid) {
		lv_obj_set_scrollbar_mode(scroll_hint_grid, LV_SCROLLBAR_MODE_ACTIVE);
		scroll_hint_grid = NULL;
	}
}

void gridpage_hint_scroll(lv_obj_t *grid) {
	if (!grid || !lv_obj_is_scrollable(grid)) {
		return;
	}
	// The page's real size: on its first showing nothing has laid it out yet.
	lv_obj_update_layout(grid);
	if (lv_obj_get_scroll_top(grid) + lv_obj_get_scroll_bottom(grid) <= 0) {
		return; // everything fits, nothing to hint at
	}
	if (scroll_hint_timer) {
		lv_timer_delete(scroll_hint_timer);
		scroll_hint_timer = NULL;
		if (scroll_hint_grid && scroll_hint_grid != grid) {
			lv_obj_set_scrollbar_mode(scroll_hint_grid, LV_SCROLLBAR_MODE_ACTIVE);
		}
	}
	scroll_hint_grid = grid;
	lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_ON);
	scroll_hint_timer = lv_timer_create(scroll_hint_end_cb, SCROLL_HINT_MS, NULL);
	lv_timer_set_repeat_count(scroll_hint_timer, 1);
}

// What the empty panel was built with, so it can go back to saying "scan"
// after it has said "no card", and the check that waits for the card.
typedef struct {
	const lv_image_dsc_t *icon;
	const char *text;
	lv_timer_t *card_timer;
	void (*card_back)(void);
} empty_panel_t;

// How often a panel saying "no card" looks for the card again.
#define CARD_CHECK_MS 1000

lv_obj_t *gridpage_empty_panel(lv_obj_t *screen, gui_config_t *cfg, const lv_image_dsc_t *icon, const char *text,
							   lv_event_cb_t scan_cb) {
	int top = settingsrow_content_top(cfg);

	lv_obj_t *panel = lv_obj_create(screen);
	lv_obj_remove_style_all(panel);
	lv_obj_set_size(panel, lv_pct(100), cfg->screen_height - top);
	lv_obj_align(panel, LV_ALIGN_TOP_LEFT, 0, top);
	lv_obj_set_style_pad_hor(panel, cfg->padding * 2, 0);
	lv_obj_set_style_pad_bottom(panel, cfg->padding * 2, 0);
	lv_obj_set_style_pad_row(panel, 22, 0);
	lv_obj_set_scrollable(panel, false);
	lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_hidden(panel, true);

	lv_obj_t *picture = lv_image_create(panel);
	lv_image_set_src(picture, icon);
	lv_obj_add_style(picture, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(picture, LV_OPA_COVER, 0);

	lv_obj_t *label = lv_label_create(panel);
	lv_label_set_text(label, tr(text));
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);

	lv_obj_t *button = lv_btn_create(panel);
	lv_obj_set_size(button, 240, 68);
	lv_obj_add_style(button, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_bg_color(button, theme()->accent, 0);
	lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(button, 0, 0);
	lv_obj_add_event_cb(button, scan_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *button_label = lv_label_create(button);
	lv_label_set_text(button_label, tr("scan"));
	lv_obj_set_style_text_font(button_label, &font_ui_24, 0);
	lv_obj_set_style_text_color(button_label, lv_color_white(), 0);
	lv_obj_center(button_label);

	empty_panel_t *state = calloc(1, sizeof(*state));
	if (state) {
		state->icon = icon;
		state->text = text;
	}
	lv_obj_set_user_data(panel, state);

	return panel;
}

// The panel's picture, line and button, in the order gridpage_empty_panel()
// creates them.
static void empty_panel_say(lv_obj_t *panel, const lv_image_dsc_t *icon, const char *text, bool button) {
	lv_image_set_src(lv_obj_get_child(panel, 0), icon);
	lv_label_set_text(lv_obj_get_child(panel, 1), tr(text));
	lv_obj_set_hidden(lv_obj_get_child(panel, 2), !button);
}

static void stop_card_check(empty_panel_t *state) {
	if (state && state->card_timer) {
		lv_timer_pause(state->card_timer);
	}
}

static void card_check_cb(lv_timer_t *timer) {
	lv_obj_t *panel = lv_timer_get_user_data(timer);
	empty_panel_t *state = lv_obj_get_user_data(panel);
	// Only while the panel is up on the page on show; a page left behind looks
	// again when it is opened.
	if (!state || lv_obj_is_hidden(panel) || lv_obj_get_screen(panel) != lv_screen_active()) {
		lv_timer_pause(timer);
		return;
	}
	if (gui_card_available()) {
		lv_timer_pause(timer);
		if (state->card_back) {
			state->card_back();
		}
	}
}

void gridpage_show_no_card(lv_obj_t *grid, lv_obj_t *panel, void (*card_back)(void)) {
	if (grid) {
		lv_obj_set_hidden(grid, true);
	}
	if (!panel) {
		return;
	}
	empty_panel_say(panel, &icon_sd_card, usb_storage_active() ? "usb_storage_shared" : "sd_card_missing", false);
	lv_obj_set_hidden(panel, false);

	empty_panel_t *state = lv_obj_get_user_data(panel);
	if (!state) {
		return;
	}
	state->card_back = card_back;
	if (!state->card_timer) {
		state->card_timer = lv_timer_create(card_check_cb, CARD_CHECK_MS, panel);
	}
	lv_timer_resume(state->card_timer);
}

void gridpage_show_empty(lv_obj_t *grid, lv_obj_t *panel, bool empty) {
	if (grid) {
		if (empty) {
			lv_obj_set_hidden(grid, true);
		} else {
			lv_obj_set_hidden(grid, false);
		}
	}
	if (panel) {
		empty_panel_t *state = lv_obj_get_user_data(panel);
		stop_card_check(state);
		if (state) {
			empty_panel_say(panel, state->icon, state->text, true);
		}
		if (empty) {
			// The accent may have changed since the panel was built.
			lv_obj_set_style_bg_color(lv_obj_get_child(panel, 2), theme()->accent, 0);
			lv_obj_set_hidden(panel, false);
		} else {
			lv_obj_set_hidden(panel, true);
		}
	}
}

// ---------------------------------------------------------------------------
// The pull down on the tiles (gridpage_attach_pull).

#define PULL_START_PX 12 // downward travel before the pull takes the press
#define PULL_MAX_PX 140	 // the tiles follow the finger at half its travel, up to this
#define PULL_BACK_MS 220 // the tiles going back up when the finger lifts
#define PULL_DISC_SIZE 56

static struct {
	lv_obj_t *grid;
	lv_obj_t *indicator; // above the tiles: a disc with an arrow, and a line
	lv_obj_t *disc;
	lv_obj_t *icon;
	lv_obj_t *label;
	const char *hint;
	const char *release;
	void (*action)(void);
	int commit_px; // finger travel past which letting go asks for the action
	int armed;	   // what the indicator shows now: 1 release, 0 hint, -1 not drawn yet
	bool going_back;
	bool fire;	  // ask for the action once the tiles are back
	bool enabled; // gridpage_pull_set_enabled
} pull;

// True from the moment the pull takes the press until one tick after it ends:
// the press started on a tile, and the tile gets its CLICKED when the finger
// lifts all the same.
static bool pull_engaged;

bool gridpage_pull_active(void) { return pull_engaged; }

void gridpage_pull_set_enabled(bool on) { pull.enabled = on; }

// Runs from lv_async_call, after the CLICKED this flag exists to swallow.
static void pull_engaged_clear_cb(void *unused) {
	(void)unused;
	pull_engaged = false;
}

static void pull_show_armed(bool armed) {
	if (pull.armed == (int)armed) {
		return;
	}
	pull.armed = armed;
	lv_image_set_src(pull.icon, armed ? &icon_refresh : &icon_chevron_down);
	if (armed) {
		lv_obj_remove_style(pull.disc, &theme_style_card, 0);
		lv_obj_add_style(pull.disc, &theme_style_accent_bg, 0);
		lv_obj_set_style_image_recolor(pull.icon, lv_color_white(), 0);
	} else {
		lv_obj_remove_style(pull.disc, &theme_style_accent_bg, 0);
		lv_obj_add_style(pull.disc, &theme_style_card, 0);
		lv_obj_remove_local_style_prop(pull.icon, LV_STYLE_IMAGE_RECOLOR, 0);
	}
	lv_label_set_text(pull.label, tr(armed ? pull.release : pull.hint));
}

// How far the tiles stand below their place; the indicator fades in over the
// first half of the way.
static void pull_set_offset(int32_t offset) {
	lv_obj_set_style_translate_y(pull.grid, offset, 0);
	int32_t half = PULL_MAX_PX / 2;
	lv_obj_set_style_opa(pull.indicator, offset >= half ? LV_OPA_COVER : (lv_opa_t)(offset * LV_OPA_COVER / half), 0);
}

static void pull_back_exec(void *obj, int32_t offset) {
	(void)obj;
	pull_set_offset(offset);
}

static void pull_back_done(lv_anim_t *a) {
	(void)a;
	pull.going_back = false;
	lv_obj_set_hidden(pull.indicator, true);
	if (pull.fire) {
		pull.fire = false;
		pull.action();
	}
}

static void pull_drag_cb(lv_event_t *e) {
	static bool tracking;
	static bool following;
	static lv_point_t start;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_event_code_t code = lv_event_get_code(e);

	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		lv_area_t area;
		lv_obj_get_coords(pull.grid, &area);
		// Only from the top half of the tiles, with the page at its top: the
		// bottom edge belongs to the album carousel, and a page scrolled down
		// pulls back up to its top first.
		tracking = pull.enabled && !pull.going_back && !player_sheet_is_open() && lv_obj_get_scroll_y(pull.grid) <= 0 && start.y < area.y1 + lv_area_get_height(&area) / 2;
		following = false;
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t point;
	lv_indev_get_point(indev, &point);
	int dy = point.y - start.y;
	int dx = point.x - start.x;
	int adx = dx < 0 ? -dx : dx;

	if (code == LV_EVENT_PRESSING) {
		if (!following) {
			// Upwards is a scroll of the page, sideways the swipe back or the
			// player: theirs from here on.
			if (dy < 0 || adx >= PULL_START_PX || player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active()) {
				tracking = false;
				return;
			}
			if (dy < PULL_START_PX || dy <= 2 * adx) {
				return;
			}
			following = true;
			pull_engaged = true;
			pull.armed = -1;
			pull_show_armed(false);
			lv_obj_set_hidden(pull.indicator, false);
			lv_obj_move_foreground(pull.indicator);
		}
		int offset = dy / 2;
		pull_set_offset(offset > PULL_MAX_PX ? PULL_MAX_PX : offset);
		pull_show_armed(dy >= pull.commit_px);
		return;
	}

	// LV_EVENT_RELEASED or LV_EVENT_PRESS_LOST
	tracking = false;
	if (!following) {
		return;
	}
	following = false;
	pull.fire = code == LV_EVENT_RELEASED && dy >= pull.commit_px;
	pull.going_back = true;

	int offset = dy / 2;
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, pull.grid);
	lv_anim_set_exec_cb(&a, pull_back_exec);
	lv_anim_set_values(&a, offset > PULL_MAX_PX ? PULL_MAX_PX : offset, 0);
	lv_anim_set_duration(&a, PULL_BACK_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, pull_back_done);
	lv_anim_start(&a);

	lv_async_call(pull_engaged_clear_cb, NULL);
}

void gridpage_attach_pull(lv_obj_t *grid, gui_config_t *cfg, const char *hint, const char *release, void (*action)(void)) {
	if (!grid || !action) {
		return;
	}
	pull.grid = grid;
	pull.hint = hint;
	pull.release = release;
	pull.action = action;
	pull.commit_px = (int)cfg->screen_height / 4;

	// At its top the grid cannot scroll further down, and without the chain
	// LVGL does not hand the pull to the screen behind it either, so the
	// finger moves the tiles alone.
	lv_obj_set_scroll_chain_ver(grid, false);

	lv_obj_t *screen = lv_obj_get_parent(grid);
	lv_obj_update_layout(screen);

	pull.indicator = lv_obj_create(screen);
	lv_obj_remove_style_all(pull.indicator);
	lv_obj_set_size(pull.indicator, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_align(pull.indicator, LV_ALIGN_TOP_MID, 0, lv_obj_get_y(grid) + cfg->padding);
	lv_obj_set_flex_flow(pull.indicator, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(pull.indicator, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(pull.indicator, 8, 0);
	lv_obj_set_clickable(pull.indicator, false);
	lv_obj_set_scrollable(pull.indicator, false);
	lv_obj_set_hidden(pull.indicator, true);

	pull.disc = lv_obj_create(pull.indicator);
	lv_obj_remove_style_all(pull.disc);
	lv_obj_add_style(pull.disc, &theme_style_card, 0);
	lv_obj_set_size(pull.disc, PULL_DISC_SIZE, PULL_DISC_SIZE);
	lv_obj_set_style_radius(pull.disc, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(pull.disc, 0, 0);
	lv_obj_set_style_shadow_width(pull.disc, 0, 0);
	lv_obj_set_clickable(pull.disc, false);
	lv_obj_set_scrollable(pull.disc, false);

	pull.icon = lv_image_create(pull.disc);
	lv_image_set_src(pull.icon, &icon_chevron_down);
	lv_obj_add_style(pull.icon, &theme_style_icon, 0);
	lv_obj_center(pull.icon);

	pull.label = lv_label_create(pull.indicator);
	lv_obj_add_style(pull.label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(pull.label, &font_ui_22, 0);
	lv_label_set_text(pull.label, tr(hint));

	lv_obj_add_event_cb(grid, pull_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(grid, pull_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(grid, pull_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(grid, pull_drag_cb, LV_EVENT_PRESS_LOST, NULL);
}
