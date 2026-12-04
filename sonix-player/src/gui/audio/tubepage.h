#ifndef TUBEPAGE_H
#define TUBEPAGE_H

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

// The Sound character page (tubesim.h): a drawn valve that glows with the
// music, the choice Off / Tube / Bright, the drive and voicing sliders and the
// analog noise floor (hiss and hum).

void tubepage_init(gui_config_t *cfg);
lv_obj_t *tubepage_screen(void);

#endif /* TUBEPAGE_H */
