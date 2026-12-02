#ifndef FPSMETER_H
#define FPSMETER_H

#include <stdbool.h>

// A small frame counter in the bottom-left corner, over everything, for
// telling how smoothly the interface really runs on the device.
//
// It counts only frames LVGL actually drew, and shows, for the last half
// second in which something moved: frames per second, the average time one
// frame took to draw and push to the panel, and the slowest one. When nothing
// moves it keeps the last figures (dimmed), so they can be read after an
// animation has finished. Every busy half second also goes to the log as a
// "perf:" line.
//
// Kept in device_config.ini as [ui] fps_meter (off by default).

void fpsmeter_init(void);
bool fpsmeter_enabled(void);
void fpsmeter_set_enabled(bool on);

#endif /* FPSMETER_H */
