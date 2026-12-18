#include "lyricsearch.h"
#include "src/gui/shell/scrolltext.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

lv_obj_t *lyricsearch_screen;

#define ROW_HEIGHT 92
#define ROW_RADIUS 12
#define APPLY_W 230
#define APPLY_H 64

static lv_obj_t *title_label;
static lv_obj_t *list;		   // the records
static lv_obj_t *preview;	   // the words of one of them
static lv_obj_t *preview_text; // inside `preview`
static lv_obj_t *apply_bar;	   // Apply, under the words

static char file_path[1024];
static lrclib_record_t *records;
static int record_count;
static int previewing = -1; // the record whose words are up, -1 on the list

// What was searched for, shown on the "Search another way" row and put into
// its fields; the length and album only help to order what a search finds.
static char query_title[256];
static char query_artist[256];
static char query_album[256];
static int query_duration;
static bool busy; // a search typed by hand is running
static gui_config_t *page_cfg;

static void query_show(void);
static bool query_open(void);
static void query_hide(void);
static void fill_list(void);

static void format_length(int seconds, char *out, size_t size) {
	if (seconds <= 0) {
		out[0] = '\0';
		return;
	}
	snprintf(out, size, "%d:%02d", seconds / 60, seconds % 60);
}

// The words as they are read: timed lines without their "[01:02.34]" stamps,
// and the tag lines of an LRC file ("[ar:...]") left out. Empty lines are kept,
// since they are where the verses break.
static char *readable_text(const char *text) {
	char *out = malloc(strlen(text) + 1);
	if (!out) {
		return NULL;
	}
	char *w = out;
	const char *line = text;
	while (*line) {
		const char *end = strchr(line, '\n');
		size_t len = end ? (size_t)(end - line) : strlen(line);
		const char *p = line;
		const char *stop = line + len;
		bool stamped = false;
		while (p < stop && *p == '[') {
			const char *close = memchr(p, ']', (size_t)(stop - p));
			if (!close) {
				break;
			}
			p = close + 1;
			stamped = true;
		}
		while (p < stop && (*p == ' ' || *p == '\t')) {
			p++;
		}
		size_t rest = (size_t)(stop - p);
		if (rest > 0 && p[rest - 1] == '\r') {
			rest--;
		}
		if (rest > 0 || !stamped) {
			memcpy(w, p, rest);
			w += rest;
			*w++ = '\n';
		}
		if (!end) {
			break;
		}
		line = end + 1;
	}
	while (w > out && w[-1] == '\n') {
		w--;
	}
	*w = '\0';
	return out;
}

static void show_list(void) {
	previewing = -1;
	lv_label_set_text(title_label, tr("lyrics_results"));
	lv_obj_set_hidden(preview, true);
	lv_obj_set_hidden(apply_bar, true);
	lv_obj_set_hidden(list, false);
}

static void show_preview(int index) {
	if (index < 0 || index >= record_count) {
		return;
	}
	char *text = readable_text(records[index].text);
	if (!text) {
		return;
	}
	previewing = index;
	lv_label_set_text(title_label, records[index].track[0] ? records[index].track : tr("lyrics_results"));
	lv_label_set_text(preview_text, text);
	free(text);
	lv_obj_scroll_to_y(preview, 0, LV_ANIM_OFF);
	lv_obj_set_hidden(list, true);
	lv_obj_set_hidden(preview, false);
	lv_obj_set_hidden(apply_bar, false);
}

// The chevron and the swipe-back from the words go back to the list.
static bool back_guard(void) {
	if (query_open()) {
		query_hide();
		return true;
	}
	if (previewing < 0) {
		return false;
	}
	show_list();
	return true;
}

static bool back_peek(void) { return previewing >= 0 || query_open(); }

static void row_clicked_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	show_preview((int)(intptr_t)lv_event_get_user_data(e));
}

static void apply_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active() || previewing < 0) {
		return;
	}
	if (!lrclib_save(file_path, records[previewing].text)) {
		toast_error("lyrics_not_saved");
		return;
	}
	// The path outlives the page, which lets go of everything once it is left.
	char path[sizeof(file_path)];
	snprintf(path, sizeof(path), "%s", file_path);
	show_list();
	back_btn_cb(NULL); // back into the player
	player_lyrics_reload(path);
	toast_success("lyrics_downloaded");
}

static void add_row(int index) {
	const lrclib_record_t *r = &records[index];

	lv_obj_t *row = lv_btn_create(list);
	lv_obj_set_size(row, lv_pct(100), ROW_HEIGHT);
	lv_obj_add_style(row, &theme_style_card, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(row, ROW_RADIUS, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, 16, 0);
	lv_obj_set_style_pad_ver(row, 10, 0);
	lv_obj_set_style_pad_column(row, 12, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_event_bubble(row, true);
	lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// Title over artist and album.
	lv_obj_t *names = lv_obj_create(row);
	lv_obj_remove_style_all(names);
	lv_obj_set_height(names, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(names, 1);
	lv_obj_set_flex_flow(names, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(names, 4, 0);
	lv_obj_set_scrollable(names, false);
	lv_obj_set_event_bubble(names, true);

	lv_obj_t *track = lv_label_create(names);
	lv_label_set_text(track, r->track[0] ? r->track : "-");
	scrolltext_auto(track);
	lv_obj_set_width(track, lv_pct(100));
	lv_obj_set_height(track, lv_font_get_line_height(&font_ui_24));
	lv_obj_add_style(track, &theme_style_text, 0);
	lv_obj_set_style_text_font(track, &font_ui_24, 0);

	// Length first: it tells versions of one song apart at a glance.
	char length[16];
	format_length(r->duration, length, sizeof(length));
	char who[400];
	int n = length[0] ? snprintf(who, sizeof(who), "%s · ", length) : 0;
	if (r->album[0]) {
		snprintf(who + n, sizeof(who) - (size_t)n, "%s - %s", r->artist, r->album);
	} else {
		snprintf(who + n, sizeof(who) - (size_t)n, "%s", r->artist);
	}
	lv_obj_t *sub = lv_label_create(names);
	lv_label_set_text(sub, who);
	scrolltext_auto(sub);
	lv_obj_set_width(sub, lv_pct(100));
	lv_obj_set_height(sub, lv_font_get_line_height(&font_ui_20));
	lv_obj_add_style(sub, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(sub, &font_ui_20, 0);

	// Where the words come from over their kind, on the right.
	lv_obj_t *facts = lv_obj_create(row);
	lv_obj_remove_style_all(facts);
	lv_obj_set_size(facts, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(facts, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(facts, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	lv_obj_set_style_pad_row(facts, 4, 0);
	lv_obj_set_scrollable(facts, false);
	lv_obj_set_event_bubble(facts, true);

	lv_obj_t *len_label = lv_label_create(facts);
	lv_label_set_text(len_label, r->source);
	lv_obj_add_style(len_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(len_label, &font_ui_20, 0);

	lv_obj_t *kind = lv_label_create(facts);
	lv_label_set_text(kind, tr(r->synced ? "lyrics_synced" : "lyrics_plain"));
	lv_obj_set_style_text_font(kind, &font_ui_20, 0);
	if (r->synced) {
		lv_obj_set_style_text_color(kind, theme()->accent, 0);
	} else {
		lv_obj_add_style(kind, &theme_style_text_dim, 0);
	}
}

// ---------------------------------------------------------------------------
// "Search another way": title and artist typed by hand
// ---------------------------------------------------------------------------

static void query_row_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	query_show();
}

static void add_query_row(void) {
	lv_obj_t *row = lv_btn_create(list);
	lv_obj_set_size(row, lv_pct(100), ROW_HEIGHT);
	lv_obj_add_style(row, &theme_style_card, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(row, ROW_RADIUS, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, 16, 0);
	lv_obj_set_style_pad_ver(row, 10, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_event_bubble(row, true);
	lv_obj_add_event_cb(row, query_row_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	lv_obj_set_style_pad_row(row, 4, 0);

	lv_obj_t *head = lv_label_create(row);
	lv_label_set_text(head, tr("lyrics_search_other"));
	lv_obj_set_style_text_font(head, &font_ui_24, 0);
	lv_obj_set_style_text_color(head, theme()->accent, 0);

	char asked[600];
	if (query_title[0] && query_artist[0]) {
		snprintf(asked, sizeof(asked), "%s · %s", query_title, query_artist);
	} else {
		snprintf(asked, sizeof(asked), "%s", query_title[0] ? query_title : tr("lyrics_title_field"));
	}
	lv_obj_t *sub = lv_label_create(row);
	lv_label_set_text(sub, asked);
	scrolltext_auto(sub);
	lv_obj_set_width(sub, lv_pct(100));
	lv_obj_set_height(sub, lv_font_get_line_height(&font_ui_20));
	lv_obj_add_style(sub, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(sub, &font_ui_20, 0);
}

static void fill_list(void) {
	lv_obj_clean(list);
	add_query_row();
	for (int i = 0; i < record_count; i++) {
		add_row(i);
	}
	lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
	show_list();
}

static lv_obj_t *query_layer;
static lv_obj_t *title_field;
static lv_obj_t *artist_field;
static keyboard_t *query_keyboard;

static bool query_open(void) { return query_layer && !lv_obj_is_hidden(query_layer); }

static void query_hide(void) {
	if (query_layer) {
		lv_obj_set_hidden(query_layer, true);
	}
}

static void focus_field(lv_obj_t *field) {
	keyboard_set_field(query_keyboard, field);
	lv_obj_t *fields[2] = {title_field, artist_field};
	for (int i = 0; i < 2; i++) {
		if (fields[i] == field) {
			lv_obj_add_state(fields[i], LV_STATE_FOCUSED);
		} else {
			lv_obj_remove_state(fields[i], LV_STATE_FOCUSED);
		}
		keyboard_show_caret(fields[i], fields[i] == field);
	}
}

static void field_clicked_cb(lv_event_t *e) { focus_field(lv_event_get_target(e)); }

static void query_cancel_cb(lv_event_t *e) {
	(void)e;
	query_hide();
}

typedef struct {
	char title[256];
	char artist[256];
	char album[256];
	int duration;
	lrclib_result_t result;
	lrclib_record_t *records;
	int count;
} manual_job_t;

static void manual_done(void *user) {
	manual_job_t *job = user;
	busy = false;
	toast_busy_end();
	if (lv_screen_active() == lyricsearch_screen) {
		lrclib_free(records, record_count);
		records = job->records;
		record_count = job->result == LRCLIB_OK ? job->count : 0;
		job->records = NULL;
		fill_list();
		switch (job->result) {
		case LRCLIB_OK:
			break;
		case LRCLIB_INSTRUMENTAL:
			toast_plain("lyrics_instrumental");
			break;
		case LRCLIB_NOT_FOUND:
		case LRCLIB_NO_TAGS:
			toast_plain("lyrics_not_found");
			break;
		default:
			toast_error("lyrics_download_failed");
			break;
		}
	}
	lrclib_free(job->records, job->count);
	free(job);
}

static void *manual_worker(void *arg) {
	manual_job_t *job = arg;
	job->result = lrclib_search(job->title, job->artist, job->album, job->duration, &job->records, &job->count);
	if (!gui_post(manual_done, job)) {
		lrclib_free(job->records, job->count);
		free(job);
	}
	return NULL;
}

static void query_accept_cb(lv_event_t *e) {
	(void)e;
	if (busy) {
		toast_busy_dismissable("lyrics_downloading");
		return;
	}
	const char *title = lv_textarea_get_text(title_field);
	const char *artist = lv_textarea_get_text(artist_field);
	if (!title || !title[0]) {
		toast_error("lyrics_no_title");
		focus_field(title_field);
		return;
	}
	manual_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	snprintf(query_title, sizeof(query_title), "%s", title);
	snprintf(query_artist, sizeof(query_artist), "%s", artist ? artist : "");
	snprintf(job->title, sizeof(job->title), "%s", query_title);
	snprintf(job->artist, sizeof(job->artist), "%s", query_artist);
	snprintf(job->album, sizeof(job->album), "%s", query_album);
	job->duration = query_duration;
	query_hide();

	pthread_t thread;
	if (pthread_create(&thread, NULL, manual_worker, job) != 0) {
		free(job);
		return;
	}
	pthread_detach(thread);
	busy = true;
	toast_busy_dismissable("lyrics_downloading");
}

static lv_obj_t *query_field(int y, const char *placeholder) {
	gui_config_t *cfg = page_cfg;
	lv_obj_t *field = lv_textarea_create(query_layer);
	lv_textarea_set_one_line(field, true);
	lv_textarea_set_max_length(field, 200);
	lv_textarea_set_placeholder_text(field, tr(placeholder));
	lv_obj_set_size(field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(field, LV_ALIGN_TOP_LEFT, cfg->padding, y);
	lv_obj_add_style(field, &theme_style_card, 0);
	lv_obj_set_style_radius(field, 12, 0);
	lv_obj_set_style_border_width(field, 0, 0);
	lv_obj_set_style_shadow_width(field, 0, 0);
	lv_obj_set_style_pad_all(field, 14, 0);
	lv_obj_set_style_text_font(field, &font_ui_24, 0);
	keyboard_style_caret(field);
	lv_obj_add_event_cb(field, field_clicked_cb, LV_EVENT_CLICKED, NULL);
	return field;
}

// Built the first time it is wanted: most visits never type anything.
static void query_build(void) {
	gui_config_t *cfg = page_cfg;
	query_layer = lv_obj_create(lyricsearch_screen);
	lv_obj_set_size(query_layer, cfg->screen_width, cfg->screen_height);
	lv_obj_align(query_layer, LV_ALIGN_TOP_LEFT, 0, 0);
	lv_obj_add_style(query_layer, &theme_style_screen, 0);
	lv_obj_set_style_bg_opa(query_layer, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(query_layer, 0, 0);
	lv_obj_set_style_radius(query_layer, 0, 0);
	lv_obj_set_style_pad_all(query_layer, 0, 0);
	lv_obj_set_scrollable(query_layer, false);

	int top = cfg->padding + cfg->top_bar_height;
	int heading_x = cfg->padding + 56 + 14;
	lv_obj_t *heading = lv_label_create(query_layer);
	lv_obj_add_style(heading, &theme_style_text, 0);
	lv_obj_set_style_text_font(heading, &font_ui_24, 0);
	lv_obj_set_width(heading, cfg->screen_width - heading_x - cfg->padding - 56 - 8);
	scrolltext_apply(heading);
	scrolltext_set(heading, tr("lyrics_search_title"));
	lv_obj_align(heading, LV_ALIGN_TOP_LEFT, heading_x, top + 10);

	lv_obj_t *cancel = lv_btn_create(query_layer);
	lv_obj_set_size(cancel, 56, 56);
	lv_obj_align(cancel, LV_ALIGN_TOP_RIGHT, -cfg->padding, top);
	lv_obj_set_style_bg_opa(cancel, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(cancel, 0, 0);
	lv_obj_set_style_shadow_width(cancel, 0, 0);
	lv_obj_set_style_pad_all(cancel, 0, 0);
	lv_obj_add_event_cb(cancel, query_cancel_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *cancel_icon = lv_image_create(cancel);
	lv_image_set_src(cancel_icon, &icon_close);
	lv_obj_add_style(cancel_icon, &theme_style_icon, 0);
	lv_obj_center(cancel_icon);

	title_field = query_field(top + 60, "lyrics_title_field");
	artist_field = query_field(top + 60 + 72, "tags_artist_field");
	query_keyboard = keyboard_create(query_layer, cfg->screen_width, 316, title_field, &icon_search, NULL,
									 query_accept_cb, NULL);
	lv_obj_set_hidden(query_layer, true);
}

static void query_show(void) {
	if (!query_layer) {
		query_build();
	}
	lv_textarea_set_text(title_field, query_title);
	lv_textarea_set_text(artist_field, query_artist);
	keyboard_reset(query_keyboard);
	focus_field(title_field);
	lv_obj_set_hidden(query_layer, false);
	lv_obj_move_foreground(query_layer);
}

void lyricsearch_open(const char *path, const char *title, const char *artist, const char *album, int duration_secs,
					  lrclib_record_t *records_in, int count) {
	lrclib_free(records, record_count);
	records = records_in;
	record_count = records_in ? count : 0;
	snprintf(file_path, sizeof(file_path), "%s", path);
	snprintf(query_title, sizeof(query_title), "%s", title ? title : "");
	snprintf(query_artist, sizeof(query_artist), "%s", artist ? artist : "");
	snprintf(query_album, sizeof(query_album), "%s", album ? album : "");
	query_duration = duration_secs;

	query_hide();
	fill_list();

	player_sheet_close(false);
	switch_screen(lyricsearch_screen);
	switcher_set_player_return(lyricsearch_screen);
	if (record_count == 0) {
		query_show(); // nothing found under the tags: straight to typing
	}
}

// Left, whichever way: the records go, they are a few hundred kilobytes at most
// but nothing needs them any more.
static void unloaded_cb(lv_event_t *e) {
	(void)e;
	query_hide();
	show_list();
	lv_obj_clean(list);
	lrclib_free(records, record_count);
	records = NULL;
	record_count = 0;
}

void lyricsearch_init(gui_config_t *cfg) {
	page_cfg = cfg;
	lv_obj_add_style(lyricsearch_screen, &theme_style_screen, 0);
	title_label = settingsrow_title(lyricsearch_screen, cfg, "lyrics_results");
	settingsrow_title_corner_slots(title_label, cfg, 0);

	int content_top = settingsrow_content_top(cfg);
	int height = cfg->screen_height - content_top;

	list = lv_obj_create(lyricsearch_screen);
	lv_obj_set_size(list, lv_pct(100), height);
	lv_obj_align(list, LV_ALIGN_TOP_LEFT, 0, content_top);
	lv_obj_set_style_bg_opa(list, 0, 0);
	lv_obj_set_style_border_width(list, 0, 0);
	lv_obj_set_style_radius(list, 0, 0);
	lv_obj_set_style_pad_hor(list, cfg->padding, 0);
	lv_obj_set_style_pad_top(list, 0, 0);
	lv_obj_set_style_pad_bottom(list, cfg->padding, 0);
	lv_obj_set_style_pad_gap(list, 8, 0);
	lv_obj_set_scroll_dir(list, LV_DIR_VER);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_event_bubble(list, true);
	switcher_attach_back_gesture(list);

	// The words, above a bar holding Apply.
	int bar_h = APPLY_H + 2 * cfg->padding;
	preview = lv_obj_create(lyricsearch_screen);
	lv_obj_set_size(preview, lv_pct(100), height - bar_h);
	lv_obj_align(preview, LV_ALIGN_TOP_LEFT, 0, content_top);
	lv_obj_set_style_bg_opa(preview, 0, 0);
	lv_obj_set_style_border_width(preview, 0, 0);
	lv_obj_set_style_radius(preview, 0, 0);
	lv_obj_set_style_pad_hor(preview, cfg->padding, 0);
	lv_obj_set_style_pad_ver(preview, 0, 0);
	lv_obj_set_scroll_dir(preview, LV_DIR_VER);
	lv_obj_set_event_bubble(preview, true);
	switcher_attach_back_gesture(preview);

	preview_text = lv_label_create(preview);
	lv_label_set_long_mode(preview_text, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(preview_text, lv_pct(100));
	lv_obj_set_style_text_align(preview_text, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_line_space(preview_text, 8, 0);
	lv_obj_add_style(preview_text, &theme_style_text, 0);
	lv_obj_set_style_text_font(preview_text, &font_ui_24, 0);
	lv_label_set_text(preview_text, "");

	apply_bar = lv_obj_create(lyricsearch_screen);
	lv_obj_remove_style_all(apply_bar);
	lv_obj_set_size(apply_bar, lv_pct(100), bar_h);
	lv_obj_align(apply_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_scrollable(apply_bar, false);

	lv_obj_t *apply = lv_btn_create(apply_bar);
	lv_obj_set_size(apply, APPLY_W, APPLY_H);
	lv_obj_center(apply);
	lv_obj_add_style(apply, &theme_style_card, 0);
	lv_obj_add_style(apply, &theme_style_accent_bg, 0);
	lv_obj_add_style(apply, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(apply, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(apply, 0, 0);
	lv_obj_set_style_shadow_width(apply, 0, 0);
	lv_obj_add_event_cb(apply, apply_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *apply_label = lv_label_create(apply);
	lv_label_set_text(apply_label, tr("lyrics_apply"));
	lv_obj_set_style_text_font(apply_label, &font_ui_24, 0);
	lv_obj_set_style_text_color(apply_label, lv_color_white(), 0);
	lv_obj_center(apply_label);

	show_list();

	switcher_set_back_guard(lyricsearch_screen, back_guard);
	switcher_set_back_guard_peek(lyricsearch_screen, back_peek);
	lv_obj_add_event_cb(lyricsearch_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
