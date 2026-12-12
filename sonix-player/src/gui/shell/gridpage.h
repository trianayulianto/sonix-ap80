#ifndef GRIDPAGE_H
#define GRIDPAGE_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The tiled page layout, shared by the main menu and the Music section so the
// two look and behave identically.

typedef struct {
	const char *label;
	const lv_image_dsc_t *icon;

	// Where the tile goes. NULL for a section that does not exist yet: the
	// tile is dimmed and says so when tapped, rather than silently doing
	// nothing.
	lv_obj_t **target;

	// Alternative to `target` for tiles whose destination needs preparing
	// before it can be shown (the library index pages load their list first).
	// Checked only when `target` is NULL; entries that set neither are the
	// dimmed not-yet-available tiles.
	void (*action)(void);
} grid_entry_t;

// Fills `screen` with a `columns` x `rows` grid of tiles sized from the config.
// The grid is also a surface the player can be dragged in from, including from
// the tiles themselves.
// `clear_corner_buttons` starts the grid below the floating back button and
// any icon in the opposite corner, so the cards never sit under them.
// Repaints one tile in place: its picture and its caption, so a page whose
// tiles change does not have to build its grid again.
void gridpage_set_tile(lv_obj_t *grid, int index, const lv_image_dsc_t *icon, const char *label);

lv_obj_t *gridpage_build(lv_obj_t *screen, gui_config_t *cfg, const grid_entry_t *entries, int count, int columns, int rows,
					bool clear_corner_buttons);

// Puts a different set of tiles on a grid gridpage_build() made, with the same
// arguments as it took: for a page whose tiles the user arranges.
void gridpage_set_entries(lv_obj_t *grid, gui_config_t *cfg, const grid_entry_t *entries, int count, int columns,
						  int rows, bool clear_corner_buttons);

// To be called when the tiles' pictures have changed under them, as when
// another icon pack is chosen: the one-colour drawing of each tile is worked
// out again from the new pixels.
void gridpage_icons_changed(void);

// The text menu (a flat-tile skin's tiled pages as lists of large words): when
// `screen` is such a page its words make their entrance, from the right for
// `dir` > 0, from the left for `dir` < 0, none for 0, and true is returned so
// that the caller leaves the page glide out.
bool gridpage_text_enter(lv_obj_t *screen, int dir);

// Lets the tiles of a grid be put in another order by hand, the way icons on
// a phone's home screen are: a tile held for a moment comes up under the
// finger, the others make room where it is carried, and it stays where it is
// let go.
//
// With `key`, the grid keeps the order itself, under [tiles] `key` in the
// config, and puts its tiles in that order here. A page that keeps its own
// order (Music) passes NULL and is told through `moved` instead: the tile's
// tag and the place it now has. `moved` is called once the release has
// unwound, so it may rebuild the grid.
typedef void (*grid_moved_cb_t)(const char *label, int position);
void gridpage_set_arrangeable(lv_obj_t *grid, const char *key, grid_moved_cb_t moved);

// True while a tile is being carried.
bool gridpage_carry_active(void);

// Lets a grid built with more entries than `columns` x `rows` scroll to the
// rest, the tiles keeping the size that grid gives them.
void gridpage_set_scrolling(lv_obj_t *grid);

// Shows the scrollbar of a grid that scrolls for a moment, so a page whose
// tiles run past the screen says so when it is opened. Nothing when the tiles
// all fit.
void gridpage_hint_scroll(lv_obj_t *grid);

// What a section page shows instead of its tiles while its index is empty: a
// picture, a line saying a scan is needed and a Scan button calling `scan_cb`.
// Hidden until gridpage_show_empty() is told otherwise.
lv_obj_t *gridpage_empty_panel(lv_obj_t *screen, gui_config_t *cfg, const lv_image_dsc_t *icon, const char *text,
							   lv_event_cb_t scan_cb);

// Either the tiles or the panel.
void gridpage_show_empty(lv_obj_t *grid, lv_obj_t *panel, bool empty);

// The same panel saying there is no card instead -- none in the slot, or the
// card is at a computer over USB -- with no Scan button: the index lives on
// the card, so there is nothing to scan. While it shows, the card is looked
// for every second; when it is back, `card_back` is called (the page decides
// again between its tiles and the scan panel).
void gridpage_show_no_card(lv_obj_t *grid, lv_obj_t *panel, void (*card_back)(void));

// The words of the text page on `screen` arriving one after another, as on the
// first page: for a page that comes back into view without a step in the
// history (the player put away over it). False when it is not a text page.
bool gridpage_text_reveal(lv_obj_t *screen);

// A word of the text menu has just been touched and the page it opens is not a
// text page: `head` is that page's large heading, which the word grows into
// (`opa` is how faint the heading is drawn, of 255). Does nothing when no word
// is waiting.
void gridpage_text_fly_to(lv_obj_t *head, int opa);

// `src` in capitals or in small letters (UTF-8, the Latin, Greek and Cyrillic
// letters), as the text look writes its words.
void gridpage_text_case(char *dst, size_t cap, const char *src, bool upper);
// A pull down on the tiles, with the page scrolled to its top, that asks for
// `action` when the finger lets go after a quarter of the screen's height. A
// disc and a line above the tiles follow the finger: `hint` while it is short
// of that, `release` past it (translation tags). One page has it at a time.
void gridpage_attach_pull(lv_obj_t *grid, gui_config_t *cfg, const char *hint, const char *release, void (*action)(void));

// True while that pull is followed, and for one tick afterwards. It starts on
// a tile, and the tile still gets its CLICKED when the finger lifts, so the
// grid's tap handlers ask, as they do for the other drags.
bool gridpage_pull_active(void);

// Turns that pull on or off; off, a press on the tiles is only a press.
void gridpage_pull_set_enabled(bool on);

#endif /* GRIDPAGE_H */
