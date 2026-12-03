#include "reorderlist.h"

#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

#define ROW_HEIGHT 72
#define ROW_GAP 8
#define ROW_PITCH (ROW_HEIGHT + ROW_GAP)
#define ROW_RADIUS 12
#define ROW_PAD 20
#define ICON_BOX 56
#define ICON_SCALE (LV_SCALE_NONE / 2)
#define HEADING_H 40

// The grip is only as large as its glyph and a margin round it; the room kept
// for it at the end of the row is wider.
#define GRIP_SIZE 48
#define GRIP_SPACE 64

// Either list is a drop target even when it is empty, so neither is ever
// shorter than one row.
#define LIST_MIN_ROWS 1

// How far the finger has to travel before a release counts as a drop.
#define DROP_MIN_TRAVEL 8

// How close to the top or bottom of the page a held row has to be before the
// page moves under it, and how far it moves each time the event comes round.
#define EDGE_PX 70
#define EDGE_STEP 18

// How soon the second tap has to follow the first.
#define DOUBLE_TAP_MS 400

static int in_use_top(void) { return HEADING_H; }

static int others_heading_y(reorderlist_t *rl) {
	int n = rl->ops->in_use_count();
	return in_use_top() + (n < LIST_MIN_ROWS ? LIST_MIN_ROWS : n) * ROW_PITCH + 8;
}

static int others_top(reorderlist_t *rl) { return others_heading_y(rl) + HEADING_H; }

static void refresh_async(void *unused) {
	reorderlist_t *rl = unused;
	reorderlist_refresh(rl);
}

void reorderlist_refresh(reorderlist_t *rl) {
	const reorderlist_ops_t *ops = rl->ops;
	int in_n = ops->in_use_count();
	int out_n = ops->hidden_count();
	rl->row_count = 0;

	for (int i = 0; i < in_n && rl->row_count < ops->max_items; i++, rl->row_count++) {
		rl->row_item[rl->row_count] = ops->in_use_at(i);
		lv_obj_set_y(rl->entries[rl->row_count].row, in_use_top() + i * ROW_PITCH);
	}
	for (int i = 0; i < out_n && rl->row_count < ops->max_items; i++, rl->row_count++) {
		rl->row_item[rl->row_count] = ops->hidden_at(i);
		lv_obj_set_y(rl->entries[rl->row_count].row, others_top(rl) + i * ROW_PITCH);
	}

	for (int i = 0; i < ops->max_items; i++) {
		if (i >= rl->row_count) {
			lv_obj_set_hidden(rl->entries[i].row, true);
			continue;
		}
		lv_obj_set_hidden(rl->entries[i].row, false);
		lv_image_set_src(rl->entries[i].icon, ops->icon(rl->row_item[i]));
		lv_label_set_text(rl->entries[i].name, tr(ops->label(rl->row_item[i])));
	}

	lv_label_set_text_fmt(rl->in_use_count, "%d/%d", in_n, ops->slots);
	lv_obj_set_y(rl->others_heading, others_heading_y(rl) + 10);

	int rows_below = out_n < LIST_MIN_ROWS ? LIST_MIN_ROWS : out_n;
	lv_obj_set_height(rl->body, others_top(rl) + rows_below * ROW_PITCH + 8);
}

// Where a row would land if the finger lifted at `point`: which list, and the
// gap it would go into, counted with the carried row still in its place.
typedef struct {
	bool in_use;
	int at;
} target_t;

static target_t target_at(reorderlist_t *rl, lv_point_t point) {
	lv_area_t area;
	lv_obj_get_coords(rl->body, &area);
	int y = point.y - area.y1;

	target_t t;
	t.in_use = y < others_heading_y(rl);
	int top = t.in_use ? in_use_top() : others_top(rl);
	int count = t.in_use ? rl->ops->in_use_count() : rl->ops->hidden_count();
	t.at = (y - top + ROW_PITCH / 2) / ROW_PITCH;
	if (t.at < 0) {
		t.at = 0;
	}
	if (t.at > count) {
		t.at = count;
	}
	return t;
}

// The accent rule in the gap a drop would go into. On the canvas, so it
// scrolls with the rows.
static void drop_line_show(reorderlist_t *rl, target_t t) {
	int top = t.in_use ? in_use_top() : others_top(rl);
	lv_obj_set_pos(rl->drop_line, 0, top + t.at * ROW_PITCH - ROW_GAP / 2 - 2);
	lv_obj_set_hidden(rl->drop_line, false);
	lv_obj_move_foreground(rl->drop_line);
}

static void carried_look(reorderlist_t *rl, int index, bool on) {
	lv_obj_t *row = rl->entries[index].row;
	lv_obj_set_style_border_width(row, on ? 2 : 0, 0);
	if (on) {
		lv_obj_set_style_border_color(row, theme()->accent, 0);
		lv_obj_set_style_border_opa(row, LV_OPA_COVER, 0);
	}
}

// The gap is counted with the carried row in place; once it is lifted out,
// every gap below it in its own list is one earlier.
static void drop(reorderlist_t *rl, int index, target_t t) {
	int in_n = rl->ops->in_use_count();
	bool from_in_use = index < in_n;
	int from = from_in_use ? index : index - in_n;
	int at = t.at;
	if (t.in_use == from_in_use && from < at) {
		at--;
	}
	if (t.in_use == from_in_use && at == from) {
		return;
	}
	int item = rl->row_item[index];
	if (t.in_use) {
		rl->ops->move_in_use(item, at);
	} else if (!rl->ops->move_hidden(item, at) && rl->ops->refused_hidden) {
		rl->ops->refused_hidden();
	}
}

void reorderlist_edge_scroll(lv_obj_t *page, lv_point_t point) {
	lv_area_t view;
	lv_obj_get_coords(page, &view);
	int step = 0;
	if (point.y < view.y1 + EDGE_PX) {
		step = -EDGE_STEP;
	} else if (point.y > view.y2 - EDGE_PX) {
		step = EDGE_STEP;
	}
	if (step == 0) {
		return;
	}
	int scroll = lv_obj_get_scroll_y(page);
	int limit = scroll + lv_obj_get_scroll_bottom(page);
	int wanted = scroll + step;
	wanted = wanted < 0 ? 0 : (wanted > limit ? limit : wanted);
	if (wanted != scroll) {
		lv_obj_scroll_to_y(page, wanted, LV_ANIM_OFF);
	}
}

static void drag_cb(lv_event_t *e) {
	reorderlist_t *rl = lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);
	lv_obj_t *grip = lv_event_get_current_target(e);

	lv_indev_t *indev = lv_indev_active();
	lv_point_t point = {0, 0};
	if (indev) {
		lv_indev_get_point(indev, &point);
	}

	if (code == LV_EVENT_PRESSED) {
		rl->drag_row = -1;
		for (int i = 0; i < rl->row_count; i++) {
			if (rl->entries[i].grip == grip) {
				rl->drag_row = i;
			}
		}
		if (rl->drag_row < 0) {
			return;
		}
		rl->drag_moved = false;
		rl->drag_from = point;
		carried_look(rl, rl->drag_row, true);
		return;
	}

	if (rl->drag_row < 0) {
		return;
	}

	if (code == LV_EVENT_PRESSING) {
		reorderlist_edge_scroll(rl->page, point);
		if (LV_ABS(point.y - rl->drag_from.y) > DROP_MIN_TRAVEL ||
		    LV_ABS(point.x - rl->drag_from.x) > DROP_MIN_TRAVEL) {
			rl->drag_moved = true;
		}
		if (rl->drag_moved) {
			drop_line_show(rl, target_at(rl, point));
		}
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		int index = rl->drag_row;
		rl->drag_row = -1;
		lv_obj_set_hidden(rl->drop_line, true);
		carried_look(rl, index, false);

		if (code == LV_EVENT_RELEASED && rl->drag_moved) {
			drop(rl, index, target_at(rl, point));
		}
		// Not here: the repaint rebinds the very row whose release is being
		// handled. It waits for the event to unwind.
		lv_async_call(refresh_async, rl);
	}
}

static void row_tapped_cb(lv_event_t *e) {
	reorderlist_t *rl = lv_event_get_user_data(e);
	if (switcher_back_drag_active() || rl->drag_row >= 0) {
		return; // a swipe back across the row, or a row in the hand
	}
	lv_obj_t *row = lv_event_get_current_target(e);
	int in_n = rl->ops->in_use_count();
	for (int i = 0; i < rl->row_count; i++) {
		if (rl->entries[i].row != row) {
			continue;
		}
		int item = rl->row_item[i];
		bool from_in_use = i < in_n;
		if (rl->ops->double_tap) {
			uint32_t now = lv_tick_get();
			bool second = rl->tapped_item == item && lv_tick_diff(now, rl->tapped_ms) <= DOUBLE_TAP_MS;
			rl->tapped_item = item;
			rl->tapped_ms = now;
			if (!second) {
				return;
			}
			rl->tapped_item = -1;
		}
		if (from_in_use) {
			if (!rl->ops->move_hidden(item, 0) && rl->ops->refused_hidden) {
				rl->ops->refused_hidden();
			}
		} else if (in_n >= rl->ops->slots) {
			if (rl->ops->full) {
				rl->ops->full();
			}
		} else {
			rl->ops->move_in_use(item, in_n);
		}
		lv_async_call(refresh_async, rl);
		return;
	}
}

static lv_obj_t *make_heading(lv_obj_t *parent, const char *tag, int y) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, tr(tag));
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_22, 0);
	lv_obj_set_pos(label, 4, y + 10);
	return label;
}

static void make_hint(reorderlist_t *rl, lv_obj_t *parent) {
	lv_obj_t *hint = lv_label_create(parent);
	lv_label_set_text(hint, rl->ops->hint());
	lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(hint, lv_pct(100));
	lv_obj_add_style(hint, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(hint, &font_ui_20, 0);
	lv_obj_set_style_pad_hor(hint, 4, 0);
}

static void make_row(reorderlist_t *rl, reorderlist_entry_t *entry, int width) {
	lv_obj_t *row = lv_obj_create(rl->body);
	lv_obj_set_size(row, width, ROW_HEIGHT);
	lv_obj_set_x(row, 0);
	lv_obj_add_style(row, &theme_style_card, 0);
	if (rl->ops->flat_row) {
		theme_flat_row(row);
	}
	lv_obj_set_style_radius(row, ROW_RADIUS, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, ROW_PAD, 0);
	lv_obj_set_style_pad_ver(row, 0, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_add_event_cb(row, row_tapped_cb, LV_EVENT_CLICKED, rl);
	entry->row = row;

	lv_obj_t *box = lv_obj_create(row);
	lv_obj_remove_style_all(box);
	lv_obj_set_size(box, ICON_BOX, ROW_HEIGHT);
	lv_obj_align(box, LV_ALIGN_LEFT_MID, 0, 0);
	lv_obj_set_clickable(box, false);

	entry->icon = lv_image_create(box);
	if (rl->ops->tile_icons) {
		// The tile's picture keeps its colours, as on the tile.
		lv_image_set_scale(entry->icon, ICON_SCALE);
	} else {
		lv_obj_add_style(entry->icon, &theme_style_icon, 0);
		lv_obj_set_style_image_recolor_opa(entry->icon, LV_OPA_COVER, 0);
	}
	lv_obj_center(entry->icon);

	entry->name = lv_label_create(row);
	lv_obj_add_style(entry->name, &theme_style_text, 0);
	lv_obj_set_style_text_font(entry->name, &font_ui_24, 0);
	lv_label_set_long_mode(entry->name, LV_LABEL_LONG_DOT);
	lv_obj_set_width(entry->name, width - ROW_PAD - ICON_BOX - 16 - GRIP_SPACE);
	lv_obj_align(entry->name, LV_ALIGN_LEFT_MID, ICON_BOX + 16, 0);

	// The handle, and the only part of the row that can be taken hold of. Not
	// a button: a tap on it does nothing. A drag on it must not find the page
	// and scroll it, hence no scroll chain.
	entry->grip = lv_obj_create(row);
	lv_obj_set_size(entry->grip, GRIP_SIZE, GRIP_SIZE);
	// Centred in its room, which runs into the row's right padding.
	lv_obj_align(entry->grip, LV_ALIGN_RIGHT_MID, ROW_PAD - (GRIP_SPACE - GRIP_SIZE) / 2, 0);
	lv_obj_set_style_bg_opa(entry->grip, 0, 0);
	lv_obj_set_style_border_width(entry->grip, 0, 0);
	lv_obj_set_style_pad_all(entry->grip, 0, 0);
	lv_obj_set_scrollable(entry->grip, false);
	lv_obj_set_scroll_chain_ver(entry->grip, false);
	lv_obj_set_scroll_chain_hor(entry->grip, false);
	lv_obj_set_clickable(entry->grip, true);

	lv_obj_t *grip_icon = lv_image_create(entry->grip);
	lv_image_set_src(grip_icon, &icon_grip);
	lv_obj_add_style(grip_icon, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(grip_icon, LV_OPA_COVER, 0);
	lv_obj_center(grip_icon);

	lv_obj_add_event_cb(entry->grip, drag_cb, LV_EVENT_PRESSED, rl);
	lv_obj_add_event_cb(entry->grip, drag_cb, LV_EVENT_PRESSING, rl);
	lv_obj_add_event_cb(entry->grip, drag_cb, LV_EVENT_RELEASED, rl);
	lv_obj_add_event_cb(entry->grip, drag_cb, LV_EVENT_PRESS_LOST, rl);
}

static void loaded_cb(lv_event_t *e) {
	reorderlist_t *rl = lv_event_get_user_data(e);
	reorderlist_refresh(rl);
}

void reorderlist_init(reorderlist_t *rl, gui_config_t *cfg, const reorderlist_ops_t *ops) {
	rl->cfg = cfg;
	rl->ops = ops;
	rl->drag_row = -1;
	rl->tapped_item = -1;

	rl->screen = lv_obj_create(NULL);
	lv_obj_add_style(rl->screen, &theme_style_screen, 0);

	rl->page = settingsrow_page(rl->screen, cfg, ops->title_key);
	if (ops->title_corner_slots) {
		// No buttons in the corner, so the heading may run to the edge.
		settingsrow_title_corner_slots(settingsrow_page_title(rl->screen), cfg, 0);
	}

	int width = cfg->screen_width - 2 * cfg->padding;

	make_hint(rl, rl->page);

	rl->body = lv_obj_create(rl->page);
	lv_obj_set_width(rl->body, width);
	lv_obj_set_height(rl->body, ROW_PITCH);
	lv_obj_set_style_bg_opa(rl->body, 0, 0);
	lv_obj_set_style_border_width(rl->body, 0, 0);
	lv_obj_set_style_pad_all(rl->body, 0, 0);
	lv_obj_set_scrollable(rl->body, false);

	make_heading(rl->body, ops->in_use_heading_key, 0);
	rl->others_heading = make_heading(rl->body, ops->others_heading_key, 0);

	// How many places are taken, level with the first heading.
	rl->in_use_count = lv_label_create(rl->body);
	lv_obj_add_style(rl->in_use_count, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(rl->in_use_count, &font_ui_22, 0);
	lv_obj_align(rl->in_use_count, LV_ALIGN_TOP_RIGHT, -4, 10);

	for (int i = 0; i < ops->max_items; i++) {
		make_row(rl, &rl->entries[i], width);
	}

	rl->drop_line = lv_obj_create(rl->body);
	lv_obj_set_size(rl->drop_line, width, 4);
	lv_obj_set_scrollable(rl->drop_line, false);
	lv_obj_set_clickable(rl->drop_line, false);
	lv_obj_set_style_border_width(rl->drop_line, 0, 0);
	lv_obj_set_style_shadow_width(rl->drop_line, 0, 0);
	lv_obj_set_style_pad_all(rl->drop_line, 0, 0);
	lv_obj_add_style(rl->drop_line, &theme_style_accent_bg, 0);
	lv_obj_set_style_radius(rl->drop_line, 2, 0);
	lv_obj_set_hidden(rl->drop_line, true);

	lv_obj_add_event_cb(rl->screen, loaded_cb, LV_EVENT_SCREEN_LOADED, rl);
	switcher_attach_back_gesture(rl->screen);

	reorderlist_refresh(rl);
}

lv_obj_t *reorderlist_screen(reorderlist_t *rl) { return rl->screen; }
