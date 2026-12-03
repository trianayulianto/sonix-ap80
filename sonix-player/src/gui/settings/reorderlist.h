#ifndef REORDERLIST_H
#define REORDERLIST_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

// Two lists on one canvas: the items in use on top, the ones left out below,
// each with a heading. A row is carried by its grip and dropped by position;
// both lists live on one canvas so a row crossing between them is one
// coordinate. The page follows the finger at either edge.
//
// The control centre's buttons and the Music page's tiles are the same page
// with different item accessors; they live in reorderlist_ops_t.

#define REORDERLIST_MAX 40

typedef struct {
	lv_obj_t *row;
	lv_obj_t *icon;
	lv_obj_t *name;
	lv_obj_t *grip;
} reorderlist_entry_t;

typedef struct reorderlist_ops {
	const char *title_key;
	const char *in_use_heading_key;
	const char *others_heading_key;
	const char *(*hint)(void); // already translated

	int max_items;
	int slots; // capacity of the in-use list

	bool flat_row;          // theme_flat_row() on the row
	bool tile_icons;        // half-size, untinted pictures
	bool double_tap;        // two taps move a row; one tap for the Music tiles
	bool title_corner_slots;

	int (*in_use_count)(void);
	int (*hidden_count)(void);
	int (*in_use_at)(int position);
	int (*hidden_at)(int position);
	const lv_image_dsc_t *(*icon)(int item);
	const char *(*label)(int item); // translation tag
	void (*move_in_use)(int item, int position);
	bool (*move_hidden)(int item, int position); // false when refused
	void (*refused_hidden)(void);                // optional toast
	void (*full)(void);                          // optional toast
} reorderlist_ops_t;

typedef struct {
	gui_config_t *cfg;
	const reorderlist_ops_t *ops;

	lv_obj_t *screen;
	lv_obj_t *page;
	lv_obj_t *body;
	lv_obj_t *in_use_count;
	lv_obj_t *others_heading;
	lv_obj_t *drop_line;

	reorderlist_entry_t entries[REORDERLIST_MAX];
	int row_item[REORDERLIST_MAX];
	int row_count;

	int drag_row;
	bool drag_moved;
	lv_point_t drag_from;

	int tapped_item;
	uint32_t tapped_ms;
} reorderlist_t;

void reorderlist_init(reorderlist_t *rl, gui_config_t *cfg, const reorderlist_ops_t *ops);
void reorderlist_refresh(reorderlist_t *rl);
lv_obj_t *reorderlist_screen(reorderlist_t *rl);

// Moves the page under a held row when the finger reaches either edge. Also
// used by the keyboard layout page, whose rows are carried as a floating copy.
void reorderlist_edge_scroll(lv_obj_t *page, lv_point_t point);

#endif /* REORDERLIST_H */
