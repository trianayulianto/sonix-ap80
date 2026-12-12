#ifndef PLAYERSTYLEPAGE_H
#define PLAYERSTYLEPAGE_H

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

extern lv_obj_t *playerstylepage_screen;

void playerstylepage_init(gui_config_t *cfg);
// Every choice of the page back to what a new player starts with.
void playerstylepage_reset_defaults(void);

// Whole skin on: the skin's own player (Not a Thing the turntable, Mosaic its
// player, Glass the glass layout, any other the standard one).
void playerstylepage_follow_skin(const char *skin);
// Whole skin off: the layout last picked by hand on the page comes back.
void playerstylepage_own_choice(void);

#endif // PLAYERSTYLEPAGE_H
