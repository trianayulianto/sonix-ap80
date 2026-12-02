#ifndef FONTS_H
#define FONTS_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The UI fonts -- every size the interface draws with.
//
// There are no fonts inside the binary. Everything is rendered through
// FreeType from the faces shipped in /usr/resource/sonix/fonts:
//
//   default.otf   MiSans Regular -- Latin, Greek, Cyrillic, kana, full CJK
//   bold.otf      optional bold weight for the headings; regular stands in
//                 when it is not there
//   korean.otf    Hangul, and the few Japanese marks MiSans lacks (the
//                 middle dot, the wave dash): a subset of Pretendard
//                 matched to MiSans
//   thai.otf      MiSans Thai
//   arabic.otf    MiSans Arabic
//   hebrew.otf    Noto Sans Hebrew
//   japanese.otf  FOT-Rodin, for kana, kanji and CJK punctuation when the
//                 interface is in Japanese
//
// The last five each have a -bold file for the bold sizes, optional like
// bold.otf. fonts_init() opens them once and builds one fallback chain per
// size: default answers first, Korean, Thai, etc. fill in what it lacks.
// In Japanese, Rodin answers the CJK letters ahead of default (see fonts.c).
// FreeType maps the files -- nothing is decoded up front -- and rendered
// glyphs live in the shared FTC cache (LV_FREETYPE_CACHE_FT_GLYPH_CNT), so
// memory stays flat no matter how much text is on screen.
//
// Arabic is drawn right to left and in its joined forms by LVGL itself
// (LV_USE_BIDI and LV_USE_ARABIC_PERSIAN_CHARS in lv_conf.h); the face only
// has to carry the presentation forms, which MiSans Arabic does.
//
// These are real objects, not pointers, so `&font_ui_24` is a valid
// lv_font_t * at every call site.

extern lv_font_t font_ui_14;
extern lv_font_t font_ui_16;
extern lv_font_t font_ui_18;
extern lv_font_t font_ui_20;
extern lv_font_t font_ui_20_bold; // bold text in the release notes of the update card
extern lv_font_t font_ui_22;
extern lv_font_t font_ui_22_bold; // headings in the release notes of the update card
extern lv_font_t font_ui_24;
extern lv_font_t font_ui_24_bold;
extern lv_font_t font_ui_26;
extern lv_font_t font_ui_28;
extern lv_font_t font_ui_32;
// The A and B letters on the Gearboy buttons, nothing else: on a 110 pixel
// circle the regular weight is lost.
extern lv_font_t font_ui_36_bold;
// The letter shown in the middle of the screen while the A-Z list index is in
// use: one letter at a time, and it has to read from a distance.
extern lv_font_t font_ui_64_bold;
extern lv_font_t font_ui_72; // the screensaver's clock, nothing else is this big

// Loads the faces and fills the objects above. Must run after lv_init() (it
// uses LVGL's FreeType binding) and before the first widget is created.
// Returns false when the default face could not be opened at all -- nothing
// can be drawn without it, so the caller should treat that as fatal.
bool fonts_init(void);

// Settings -> Appearance -> Text size, stored as [ui] text_size and read by
// fonts_init().
#define FONTS_TEXT_NORMAL 0
#define FONTS_TEXT_LARGE 1

// Settings -> Appearance -> UI font: built-in default, or a .ttf/.otf font
// file picked from the microSD card (stored as [ui] font_path).
void fonts_set_card_root(const char *sd_root);
void fonts_update_card_root_only(const char *sd_root);
const char *fonts_get_custom_file(void);
bool fonts_set_custom_file(const char *path);

// Whether the small sizes are drawn larger (see fonts.c).
bool fonts_large_text(void);

// Switches the size on the running interface: the objects above are drawn at
// the other size from the next frame, and every page is measured and laid out
// again. Does not touch the config. False, changing nothing, when the faces
// cannot be opened at the new sizes.
bool fonts_set_large_text(bool large);

// Called after every such switch, for a page that worked something out from a
// font when it was built and has to work it out again.
void fonts_register_change(void (*cb)(void));

// A page is about to be shown: if the faces changed while it was out of
// sight, its labels are measured again now (see fonts.c).
void fonts_notify_screen_shown(lv_obj_t *screen);

// The language file whose interface draws CJK letters from japanese.otf.
#define FONTS_JAPANESE_LANGUAGE "Japanese"

// The interface language is about to become `name` (a language file's name,
// as lang_set() takes it). Call before lang_set(), so the relabelled pages are
// measured with the right faces.
void fonts_set_language(const char *name);

// Your own fonts (Settings -> Appearance -> Font). Each one is a folder in
// SONIX_RESOURCE_DIR "/fonts/custom/<name>/" holding a .ttf or .otf (a file
// with "bold" in its name is used for the bold sizes), or a single
// .ttf/.otf file put straight into fonts/custom. The scripts it lacks still
// come from the Korean, Thai, Arabic and Japanese faces. Stored as [ui] font;
// empty is the built-in MiSans.
#define FONTS_CUSTOM_MAX 24
int fonts_custom_count(void);			 // rescans the folder
const char *fonts_custom_name(int index); // valid until the next rescan
const char *fonts_get_custom(void);		 // "" for the built-in font
// Switches the running interface to `name` ("" = built-in) and saves it.
// False, changing nothing, when the file cannot be opened.
bool fonts_set_custom(const char *name);

// For the font picker: `name`'s regular face ("" = built-in) at `size`, apart
// from the interface's fonts. Close it once nothing draws with it any more.
lv_font_t *fonts_preview_open(const char *name, int size);
// The same for its bold face (the regular one where it has none).
lv_font_t *fonts_preview_open_bold(const char *name, int size);
void fonts_preview_close(lv_font_t *font);

// For the developer options page: which font files are in use, e.g.
// "default.otf, bold.otf, Korean + Thai + Arabic". Never NULL.
const char *fonts_summary(void);

#endif // FONTS_H
