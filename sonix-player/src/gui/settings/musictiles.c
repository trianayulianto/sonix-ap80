#include "musictiles.h"

#include <string.h>

#include "reorderlist.h"
#include "src/gui/library/music.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

lv_obj_t *musictiles_screen;

// The Music page's tiles: the ones on the page on top, in their order, the ones
// left out below. The rows, drag, drop rule and edge scroll are the shared
// reorder page; only the tile accessors and the tap rule differ.

static reorderlist_t reorder;

static bool page_czech(void) {
	const char *language = lang_current();
	return language && strncmp(language, "\xC4\x8C" "e", 3) == 0; // "Čeština"
}

static const char *page_hint(void) {
	return page_czech() ? "\xC5\xA4uknut\xC3\xADm \xC5\x99\xC3\xA1" "dek p\xC5\x99" "esune\xC5\xA1 mezi seznamy, "
						   "ta\xC5\xBE" "en\xC3\xADm za te\xC4\x8Dky zm\xC4\x9Bn\xC3\xAD\xC5\xA1 po\xC5\x99" "ad\xC3\xAD."
						: "Tap a row to move it to the other list, drag it by the dots to reorder.";
}

static int in_use_at(int position) { return (int)music_tiles_in_use_at(position); }

static int hidden_at(int position) { return (int)music_tiles_hidden_at(position); }

static const lv_image_dsc_t *icon_for(int item) { return music_tile_icon((music_tile_t)item); }

static const char *label_for(int item) { return music_tile_tag((music_tile_t)item); }

static void move_in_use(int item, int position) { music_tiles_move_in_use((music_tile_t)item, position); }

static bool move_hidden(int item, int position) {
	return music_tiles_move_hidden((music_tile_t)item, position);
}

static void keep_one(void) { toast_error("musictiles_keep_one"); }

static const reorderlist_ops_t ops = {
	.title_key = "musicsettings_rearrange_main_page",
	.in_use_heading_key = "in_use",
	.others_heading_key = "controlcentre_not_in_use",
	.hint = page_hint,
	.max_items = MUSIC_TILE_COUNT,
	.slots = MUSIC_TILE_COUNT,
	.flat_row = false,
	.tile_icons = true,
	.double_tap = false,
	.title_corner_slots = true,
	.in_use_count = music_tiles_in_use_count,
	.hidden_count = music_tiles_hidden_count,
	.in_use_at = in_use_at,
	.hidden_at = hidden_at,
	.icon = icon_for,
	.label = label_for,
	.move_in_use = move_in_use,
	.move_hidden = move_hidden,
	.refused_hidden = keep_one,
};

void musictiles_init(gui_config_t *cfg) {
	reorderlist_init(&reorder, cfg, &ops);
	musictiles_screen = reorderlist_screen(&reorder);
}
