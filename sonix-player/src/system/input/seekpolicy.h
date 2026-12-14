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

// How long a headset hold may scrub.
//
// The shipped earpods driver reports a hold once: a single value-1 after its
// 500 ms hold time, then nothing until the button comes up and the value-0
// arrives. (It does re-send value-1 every 200 ms internally, but the input
// core passes a key event on only when the key's state changes, so those
// never reach the reader.) So while the key is down there is no evidence of
// it at all, and the step timer is what moves the scrub on.
//
// A release can be lost -- the driver stops reading the remote the moment the
// plug leaves the socket, and sends nothing for a hold that was open -- and a
// hold that never ends would run the position back to zero. So a hold is cut
// off after this long, and a hold that is cut off, or whose headset is pulled
// out, is dropped rather than landed: the music stays where it is playing.
// Times are in ms from the same clock; the subtraction is wrap-safe.
#define SEEKPOLICY_HEADSET_MAX_MS 30000
bool seekpolicy_headset_hold_expired(uint32_t now_ms, uint32_t held_since_ms);

#endif /* SEEKPOLICY_H */
