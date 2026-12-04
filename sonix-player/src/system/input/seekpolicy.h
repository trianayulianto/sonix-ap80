#ifndef SEEKPOLICY_H
#define SEEKPOLICY_H

#include <stdbool.h>
#include <stdint.h>

// The decisions behind the seek gestures, with no LVGL and no device state, so
// that they can be tested on a PC (tests/test_seekpolicy.c). The callers -- the
// keymap, the device state and the input loop -- keep the timers, the audio
// position and the display; this module only answers the questions they ask.

typedef enum { SEEK_STATUS_STOPPED = 0, SEEK_STATUS_PLAYING, SEEK_STATUS_PAUSED } seek_status_t;
typedef enum { SEEK_SKIP_TRACK = 0, SEEK_SKIP_SEEK } seek_skip_mode_t;

// A step of 10, 30 or 60 seconds; anything else falls back to 10.
int seekpolicy_clamp_step(int seconds);

// The skip mode a settings name stands for: "seek" is seek, and every other
// name (including a NULL or a value from an older settings file) is track.
seek_skip_mode_t seekpolicy_mode_from_name(const char *name);
const char *seekpolicy_mode_name(seek_skip_mode_t mode);

// Skip gestures belong to the player alone: a receiver session or a DLNA cast
// is playing the music, so the skip keys must not also jump the local player.
bool seekpolicy_skip_mode_applies(bool receiver_active, bool dlna_owns_playback);

// The direction is crossed: the shipped earpods driver counts presses, so one
// press is FF and two presses are REW, while the player convention is that a
// plain hold rewinds. Physical REWIND therefore means forward to the player.
bool seekpolicy_headset_forward(int code);

// A seek needs a track loaded (not stopped), a known length (total > 0) and is
// pointless on a live stream, which has no timeline to move along.
bool seekpolicy_can_start(seek_status_t status, bool live, double total);

// Only a commit needs somewhere to seek to: a pause is still on the track.
bool seekpolicy_can_commit(seek_status_t status);

// A headset hold is only known to be down while the driver keeps repeating its
// value-1, about every 200 ms. The app's own step timer is no evidence of that:
// if the release is lost (a jack being plugged in can send a hold with no
// release at all), a hold judged by the timer never ends, and the scrub runs
// the position back to zero and keeps it there while the music plays on.
//
// So a held headset key steps only while a repeat has arrived recently, and
// the hold is over once none has arrived for a while. Times are in ms from the
// same clock; the subtraction is wrap-safe.
#define SEEKPOLICY_HEADSET_STEP_MS 450
#define SEEKPOLICY_HEADSET_LOST_MS 1000
bool seekpolicy_headset_hold_steps(uint32_t now_ms, uint32_t last_repeat_ms);
bool seekpolicy_headset_hold_lost(uint32_t now_ms, uint32_t last_repeat_ms);

#endif /* SEEKPOLICY_H */
