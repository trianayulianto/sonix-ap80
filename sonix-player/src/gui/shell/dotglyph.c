#include "dotglyph.h"
#include "lvgl/src/misc/cache/instance/lv_image_cache.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
	const lv_image_dsc_t *src;
	const uint8_t *src_data; // the pixels it was made from: a pack swap changes them
	lv_image_dsc_t dot;
} dotglyph_t;

#define DOTGLYPH_MAX 96
static dotglyph_t cache[DOTGLYPH_MAX];
static int cache_count;

static bool dottable(const lv_image_dsc_t *d) {
	return d && d->header.magic == LV_IMAGE_HEADER_MAGIC && d->header.cf == LV_COLOR_FORMAT_ARGB8888 && d->data &&
		   d->header.w >= 12 && d->header.h >= 12 && d->header.w <= 96 && d->header.h <= 96;
}

// The first cell of a grid shifted by `phase`: it may start just outside the
// picture, so the edge cells are not lost.
static int pyo_start(int phase, int pitch) { return phase == 0 ? 0 : phase - pitch; }

// How much of the cell at (x0, y0), `pitch` across, the glyph covers: 0..255.
static int cell_cover(const lv_image_dsc_t *s, int x0, int y0, int pitch) {
	int w = (int)s->header.w, h = (int)s->header.h, stride = (int)s->header.stride;
	int sum = 0;
	for (int y = y0; y < y0 + pitch; y++) {
		if (y < 0 || y >= h) continue;
		for (int x = x0; x < x0 + pitch; x++) {
			if (x < 0 || x >= w) continue;
			sum += s->data[(size_t)y * stride + (size_t)x * 4 + 3];
		}
	}
	return sum / (pitch * pitch);
}

// Paints the dots: cells of `pitch` pixels, a dot wherever the glyph covers
// a third of its cell. The grid is shifted to whichever of its `pitch` x
// `pitch` positions lines up best with the glyph's strokes (the cells come out
// most nearly full or empty), so a thin bar lands on a row of dots instead of
// falling between two.
static void make_dots(const lv_image_dsc_t *s, lv_image_dsc_t *o) {
	int w = (int)s->header.w, h = (int)s->header.h;
	int side = w < h ? w : h;
	int pitch = (side + 5) / 11;
	if (pitch < 3) {
		pitch = 3;
	}
	uint8_t *px = calloc(1, (size_t)w * (size_t)h * 4);
	if (!px) {
		return;
	}
	int best_x = 0, best_y = 0;
	long best = -1;
	for (int py = 0; py < pitch; py++) {
		for (int pxo = 0; pxo < pitch; pxo++) {
			long score = 0;
			for (int y0 = pyo_start(py, pitch); y0 < h; y0 += pitch) {
				for (int x0 = pyo_start(pxo, pitch); x0 < w; x0 += pitch) {
					int c = cell_cover(s, x0, y0, pitch);
					score += (long)c * c;
				}
			}
			if (score > best) {
				best = score;
				best_x = pxo;
				best_y = py;
			}
		}
	}
	// Dot radius in 1/16 px; about four fifths of the pitch across.
	int r16 = pitch * 16 * 4 / 10;
	for (int y0 = pyo_start(best_y, pitch); y0 < h; y0 += pitch) {
		for (int x0 = pyo_start(best_x, pitch); x0 < w; x0 += pitch) {
			if (cell_cover(s, x0, y0, pitch) * 3 < 255) {
				continue;
			}
			int mx16 = x0 * 16 + pitch * 8, my16 = y0 * 16 + pitch * 8;
			for (int y = y0; y < y0 + pitch; y++) {
				if (y < 0 || y >= h) continue;
				for (int x = x0; x < x0 + pitch; x++) {
					if (x < 0 || x >= w) continue;
					// Coverage by 4x4 subsamples, for a soft round edge.
					int in = 0;
					for (int sy = 0; sy < 4; sy++) {
						for (int sx = 0; sx < 4; sx++) {
							int dx = x * 16 + sx * 4 + 2 - mx16, dy = y * 16 + sy * 4 + 2 - my16;
							in += dx * dx + dy * dy <= r16 * r16;
						}
					}
					uint8_t *p = px + ((size_t)y * w + x) * 4;
					p[0] = p[1] = p[2] = 255;
					p[3] = (uint8_t)(in * 255 / 16);
				}
			}
		}
	}
	o->header.magic = LV_IMAGE_HEADER_MAGIC;
	o->header.cf = LV_COLOR_FORMAT_ARGB8888;
	o->header.w = (uint32_t)w;
	o->header.h = (uint32_t)h;
	o->header.stride = (uint32_t)w * 4;
	free((void *)o->data);
	o->data = px;
	o->data_size = (uint32_t)w * (uint32_t)h * 4;
}

const void *dotglyph_get(const void *src) {
	if (lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) {
		return src;
	}
	for (int i = 0; i < cache_count; i++) {
		if (&cache[i].dot == src) {
			return src;
		}
	}
	const lv_image_dsc_t *d = src;
	if (!dottable(d)) {
		return src;
	}
	for (int i = 0; i < cache_count; i++) {
		if (cache[i].src == d) {
			if (cache[i].src_data != d->data) {
				make_dots(d, &cache[i].dot);
				cache[i].src_data = d->data;
				lv_image_cache_drop(&cache[i].dot);
			}
			return &cache[i].dot;
		}
	}
	if (cache_count >= DOTGLYPH_MAX) {
		return src;
	}
	dotglyph_t *e = &cache[cache_count];
	memset(e, 0, sizeof(*e));
	make_dots(d, &e->dot);
	if (!e->dot.data) {
		return src;
	}
	e->src = d;
	e->src_data = d->data;
	cache_count++;
	return &e->dot;
}

const void *dotglyph_original(const void *src) {
	for (int i = 0; i < cache_count; i++) {
		if (&cache[i].dot == src) {
			return cache[i].src;
		}
	}
	return src;
}
