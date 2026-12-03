#include "dlna.h"

#include <stdio.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "receiverpage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/alsa-controls.h"
#include "src/system/audio/audio.h"
#include "src/system/playback/device_state.h"
#include "src/system/remote/dlna.h"
#include "src/system/core/lang.h"
#include "src/system/device/system.h"

lv_obj_t *dlna_screen;

// The command pump does not tick at the page's rate: commands arrive while the
// page is closed too, and that is exactly when they have to work.
#define PUMP_MS 120
#define PAGE_POLL_MS 400

#define DL_UNAVAILABLE "dlna_unavailable"
#define DL_OFF_HELP "dlna_off_note"
#define DL_STARTING "turning_on"
#define DL_WAIT "dlna_waiting_for_a_device"
#define DL_RECEIVING "dlna_playing_from_dlna"
#define DL_FETCHING "dlna_downloading_the_track"
#define DL_NO_CARD "dlna_no_card_note"

static receiverpage_t page;

// ---------------------------------------------------------------------------
// the pump: the phone's commands, carried out here
// ---------------------------------------------------------------------------
//
// system/dlna.c collects them on a network thread and leaves them in a queue;
// this is the only place playback is touched from.

static void apply_command(const dlna_command_t *cmd) {
	switch (cmd->kind) {
	case DLNA_CMD_PLAY: {
		// A queue of exactly one track: the real queue lives on the phone,
		// which sends the next track when this one ends. With one entry,
		// auto-advance stops on its own instead of picking something at random
		// from the user's library.
		const char *one[1] = {cmd->path};
		device_state_play_list(one, 1, 0);
		if (cmd->position > 0.5) {
			device_state_seek(cmd->position);
		}
		dlna_report_playing(cmd->path);
		player_refresh_now_playing();
		// The track comes from outside and was not asked for here, so showing
		// the player is the only way to signal that something is happening.
		if (!player_sheet_is_open()) {
			player_sheet_open(true);
		}
		break;
	}
	case DLNA_CMD_PAUSE:
		if (audio_get_status() == AUDIO_STATUS_PLAYING) {
			player_key_play_pause();
		}
		break;
	case DLNA_CMD_RESUME:
		if (audio_get_status() != AUDIO_STATUS_PLAYING) {
			player_key_play_pause();
		}
		break;
	case DLNA_CMD_STOP:
		device_state_stop();
		dlna_report_stopped();
		player_refresh_now_playing();
		break;
	case DLNA_CMD_SEEK:
		device_state_seek(cmd->position);
		break;
	case DLNA_CMD_VOLUME:
		set_volume_percent(cmd->volume);
		gui_notify_volume(get_volume_percent());
		break;
	case DLNA_CMD_NONE:
	default:
		break;
	}
}

// How slowly the pump ticks while DLNA is off. It cannot stop entirely, since
// it is also what notices DLNA being switched on, but with the service down no
// command can arrive, and two seconds is the worst-case delay between the
// switch being touched and the first useful tick. (Touching the switch also
// restores the fast period directly, below.)
#define PUMP_IDLE_MS 2000

static lv_timer_t *pump_timer;

// Puts the pump back at the rate the current state calls for.
static void pump_pace(void) {
	if (pump_timer) {
		lv_timer_set_period(pump_timer, dlna_get_enabled() ? PUMP_MS : PUMP_IDLE_MS);
	}
}

static void pump_cb(lv_timer_t *timer) {
	// Eight wakeups a second for a service that is off is a cost paid all night
	// in standby. While it is on the rate is unchanged.
	lv_timer_set_period(timer, dlna_get_enabled() ? PUMP_MS : PUMP_IDLE_MS);
	if (!dlna_get_enabled()) {
		return;
	}

	dlna_command_t cmd;
	while (dlna_take_command(&cmd)) {
		apply_command(&cmd);
	}

	if (!dlna_owns_playback()) {
		return;
	}

	// Something else has taken the player: a local track, the radio, an album
	// opened from the library. From here DLNA has nothing left to report, and
	// the phone learns it from its next request.
	char current[512];
	audio_get_current_file(current, sizeof(current));
	if (!dlna_owns_path(current)) {
		dlna_report_stopped();
		return;
	}

	double position = 0, duration = 0;
	audio_get_progress(&position, &duration);
	dlna_report_progress((int)position, (int)duration, get_volume_percent());
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static void refresh(receiverpage_t *page) {
	if (!dlna_available()) {
		lv_label_set_text(page->status_label, tr(DL_UNAVAILABLE));
		lv_obj_add_state(page->toggle, LV_STATE_DISABLED);
		receiverpage_hide_media(page);
		receiverpage_show_wifi_row(page, false);
		return;
	}

	if (!receiverpage_wifi_connected()) {
		// The same line every network-backed page uses, in the normal text
		// colour: it is an instruction, not a footnote.
		lv_label_set_text(page->status_label, tr("enable_wi_fi_first"));
		lv_obj_set_style_text_color(page->status_label, theme()->text_primary, 0);
		lv_obj_add_state(page->toggle, LV_STATE_DISABLED);
		receiverpage_hide_media(page);
		receiverpage_show_wifi_row(page, true);
		return;
	}
	lv_obj_remove_local_style_prop(page->status_label, LV_STYLE_TEXT_COLOR, 0);

	lv_obj_remove_state(page->toggle, LV_STATE_DISABLED);
	receiverpage_show_wifi_row(page, false);

	if (!receiverpage_switch_is_on(page)) {
		const char *root = storage_sd_root();
		lv_label_set_text(page->status_label, root && root[0] ? tr(DL_OFF_HELP) : tr(DL_NO_CARD));
		receiverpage_hide_media(page);
		return;
	}

	dlna_state_t s;
	dlna_get_state(&s);

	// The error is checked before the "starting" state: when startup fails,
	// dlna_running() stays false forever, and in the other order the page would
	// say "starting" indefinitely instead of what went wrong.
	if (s.error[0]) {
		lv_label_set_text(page->status_label, tr(s.error));
		receiverpage_hide_media(page);
		return;
	}

	// On, but dmrd takes a moment: sys_server queues the request and waits for
	// the renderer to report that it has started.
	if (!dlna_running()) {
		lv_label_set_text(page->status_label, tr(DL_STARTING));
		receiverpage_hide_media(page);
		return;
	}

	receiverpage_show_media(page, s.title, s.artist, s.album);

	if (s.fetching) {
		lv_label_set_text(page->status_label, tr(DL_FETCHING));
		return;
	}
	if (dlna_owns_playback()) {
		lv_label_set_text(page->status_label, tr(DL_RECEIVING));
		return;
	}

	// Nothing has claimed the renderer yet, so show the name to look for on the
	// phone: a music app's device list never says which of the names belongs to
	// this player.
	lv_label_set_text_fmt(page->status_label, "%s\n\xC2\xAB%s\xC2\xBB", tr(DL_WAIT), dlna_name());
}

// Re-check the scratch directory now: the card may have been inserted after
// boot. Only when one is really there, though -- main.c has already set a
// fallback root, and overwriting it with NULL would leave DLNA nowhere to write.
static bool prepare_on(void) {
	const char *root = storage_sd_root();
	if (root && root[0]) {
		dlna_set_root(root);
	} else {
		gui_notify_popup(DL_NO_CARD);
	}
	return true;
}

static void set_enabled(bool on) {
	dlna_set_enabled(on);
	pump_pace(); // no wait between the switch and the first command served
}

static const receiver_ops_t ops = {
	.title_key = "dlna",
	.glyph = &icon_dlna_page,
	.poll_ms = PAGE_POLL_MS,
	.unavailable_key = DL_UNAVAILABLE,
	.available = dlna_available,
	.running = dlna_running,
	.enabled = dlna_get_enabled,
	.set_enabled = set_enabled,
	.name = dlna_name,
	.prepare_on = prepare_on,
	.refresh = refresh,
};

void dlna_page_init(gui_config_t *cfg) {
	receiverpage_init(&page, cfg, dlna_screen, &ops);

	// This timer never stops, not even with the screen off: it is the bridge
	// between the network thread and playback, and a phone pushing a track
	// while another page is open still has to be served. It only slows down
	// while DLNA is off, which is nearly always.
	pump_timer = lv_timer_create(pump_cb, PUMP_IDLE_MS, NULL);
	pump_pace();

	// No dlna_set_root() here: main.c has already called it with the real card
	// or the fallback root, and this runs later, so repeating it with whatever
	// storage_sd_root() answers now (NULL without a card) would undo it.
}
