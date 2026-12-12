#ifndef MENUSTYLEPAGE_H
#define MENUSTYLEPAGE_H

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

extern lv_obj_t *menustylepage_screen;

void menustylepage_init(gui_config_t *cfg);
// Every choice of the page back to what a new player starts with.
void menustylepage_reset_defaults(void);

#endif // MENUSTYLEPAGE_H
