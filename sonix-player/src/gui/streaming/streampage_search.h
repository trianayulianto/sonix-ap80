#ifndef STREAMPAGE_SEARCH_H
#define STREAMPAGE_SEARCH_H

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/keyboard.h"

// The search page shared by the Qobuz, Tidal and YouTube Music pages.
//
// It owns the parts that are the same everywhere: the text field, the clear
// button, the keyboard, the selected-kind index and the open/clear/focus
// sequence. Everything the services disagree about stays with its page: the
// job enum the pick maps to, the query copy, the pill labels and geometry,
// and the title key. The provider supplies those through the small ops table
// below; this module never knows which page it belongs to.

#define STREAMPAGE_SEARCH_MAX_KINDS 4

typedef struct streampage_search streampage_search_t;

typedef struct {
	const char *title_key;
	int kind_count;
	// Creates this page's kind pills, stores them in s->pills and attaches
	// the click callbacks that call streampage_search_choose_kind().
	void (*build_pills)(streampage_search_t *s, gui_config_t *cfg, int top);
	// A non-empty query was submitted; `kind` is the selected pill index.
	void (*submit)(void *user, int kind, const char *text);
	void *user;
	// The page's no-argument theme refresh adapter.
	void (*theme_refresh)(void);
} streampage_search_ops_t;

struct streampage_search {
	lv_obj_t *screen;
	lv_obj_t *field;
	lv_obj_t *clear_btn;
	keyboard_t *keyboard;
	int kind;
	int kind_count;
	lv_obj_t *pills[STREAMPAGE_SEARCH_MAX_KINDS];
	const streampage_search_ops_t *ops;
};

void streampage_search_build(streampage_search_t *s, gui_config_t *cfg, const streampage_search_ops_t *ops);
// Clears the text, focuses the field and switches to the search screen.
void streampage_search_open(streampage_search_t *s);
// Repaints the pills for the current kind and theme.
void streampage_search_paint_pills(streampage_search_t *s);
// Selects a kind from a pill tap.
void streampage_search_choose_kind(streampage_search_t *s, int kind);

#endif /* STREAMPAGE_SEARCH_H */
