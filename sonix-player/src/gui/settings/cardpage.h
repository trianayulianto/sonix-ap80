#ifndef CARDPAGE_H
#define CARDPAGE_H

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

// Settings > System > SD card: how full the card is, its filesystem, whether
// it is writable, and a check that can free lost clusters (see
// storage_check_card in system.h).
extern lv_obj_t *cardpage_screen;

void cardpage_init(gui_config_t *cfg);

#endif /* CARDPAGE_H */
