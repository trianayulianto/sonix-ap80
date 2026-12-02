#ifndef DOTGLYPH_H
#define DOTGLYPH_H

#include "lvgl/lvgl.h"

// Dot-matrix versions of the tinted glyph icons, for the Not a Thing skin's
// dotted control centre. The glyph's shape is sampled on a grid and every cell
// it mostly covers becomes a round dot, so any icon (and any icon pack) gets
// the look without drawing a second set.
//
// dotglyph_get returns the dotted copy of `src` (made on first use and kept),
// or `src` itself when it cannot be dotted (not ARGB8888, not an image
// descriptor). dotglyph_original maps a dotted copy back to its source; any
// other pointer comes back unchanged. Copies are remade when an icon pack
// swaps the pixels of the source.
const void *dotglyph_get(const void *src);
const void *dotglyph_original(const void *src);

#endif
