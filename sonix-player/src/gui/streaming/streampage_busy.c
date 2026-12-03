#include "streampage_busy.h"

#include "src/gui/shell/icons.h"
#include "src/gui/shell/spinner.h"

// A spinner in the middle of the screen, no text: understood without reading
// and needing no translation. The text callers pass is ignored on purpose.

void streampage_busy_init(streampage_busy_t *busy) {
	busy->layer = lv_obj_create(lv_layer_sys());
	lv_obj_set_size(busy->layer, lv_pct(100), lv_pct(100));
	lv_obj_set_pos(busy->layer, 0, 0);
	lv_obj_set_style_bg_color(busy->layer, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(busy->layer, LV_OPA_50, 0);
	lv_obj_set_style_border_width(busy->layer, 0, 0);
	lv_obj_set_style_radius(busy->layer, 0, 0);
	lv_obj_set_scrollable(busy->layer, false);
	lv_obj_set_hidden(busy->layer, true);
	lv_obj_set_flex_flow(busy->layer, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(busy->layer, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// White rather than the theme colour: the veil under it is 50% black over
	// any page, so the background here is dark in both themes.
	lv_obj_t *spin = spinner_create(busy->layer, &icon_loader_big);
	lv_obj_set_style_image_recolor(spin, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(spin, LV_OPA_COVER, 0);
}

void streampage_busy_hide(streampage_busy_t *busy) {
	if (busy->layer) {
		lv_obj_set_hidden(busy->layer, true);
	}
}

void streampage_busy_show(streampage_busy_t *busy, const char *text) {
	(void)text;
	if (!busy->layer) {
		return;
	}
	lv_obj_set_hidden(busy->layer, false);
	lv_obj_move_foreground(busy->layer);
}
