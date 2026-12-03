#include "ccsettings.h"

#include <string.h>

#include "reorderlist.h"
#include "src/gui/shell/quickpanel.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

lv_obj_t *ccsettings_screen;

// The control centre's buttons: the panel's order on top, the ones left out
// below. The two lists, the grip, the drop rule and the edge scroll are the
// shared reorder page.

static reorderlist_t reorder;

// The page in Czech? Its two lines of help are not in the language files.
static bool page_czech(void) {
	const char *language = lang_current();
	return language && strncmp(language, "\xC4\x8C" "e", 3) == 0; // "Čeština"
}

static const char *page_hint(void) {
	return page_czech() ? "Dvoj\xC3\xADm \xC5\xA5uknut\xC3\xADm \xC5\x99\xC3\xA1" "dek p\xC5\x99" "esune\xC5\xA1 mezi seznamy, "
						   "ta\xC5\xBE" "en\xC3\xADm za te\xC4\x8Dky zm\xC4\x9Bn\xC3\xAD\xC5\xA1 po\xC5\x99" "ad\xC3\xAD."
						: "Double-tap a row to move it to the other list, drag it by the dots to reorder.";
}

static void panel_full(void) {
	toast_plain(page_czech() ? "Panel je pln\xC3\xBD, nejd\xC5\x99\xC3\xADv n\xC4\x9B" "co odeber."
							 : "The panel is full, take something out first.");
}

static int in_use_at(int position) { return (int)quickpanel_in_use_at(position); }

static int hidden_at(int position) { return (int)quickpanel_hidden_at(position); }

static const lv_image_dsc_t *icon_for(int item) { return quickpanel_button_icon((quickpanel_button_t)item); }

static const char *label_for(int item) { return quickpanel_button_tag((quickpanel_button_t)item); }

static void move_in_use(int item, int position) { quickpanel_move_in_use((quickpanel_button_t)item, position); }

static bool move_hidden(int item, int position) {
	quickpanel_move_hidden((quickpanel_button_t)item, position);
	return true;
}

static const reorderlist_ops_t ops = {
	.title_key = "control_centre",
	.in_use_heading_key = "in_use",
	.others_heading_key = "controlcentre_not_in_use",
	.hint = page_hint,
	.max_items = QP_BTN_COUNT,
	.slots = QP_SLOT_COUNT,
	.flat_row = true,
	.tile_icons = false,
	.double_tap = true,
	.title_corner_slots = false,
	.in_use_count = quickpanel_in_use_count,
	.hidden_count = quickpanel_hidden_count,
	.in_use_at = in_use_at,
	.hidden_at = hidden_at,
	.icon = icon_for,
	.label = label_for,
	.move_in_use = move_in_use,
	.move_hidden = move_hidden,
	.full = panel_full,
};

void ccsettings_init(gui_config_t *cfg) {
	reorderlist_init(&reorder, cfg, &ops);
	ccsettings_screen = reorderlist_screen(&reorder);
}
