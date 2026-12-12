# Task 05 — stability audit: safety net + race sweep

> **Status:** Partial — host-verifiable work done; device work pending<br>
> **Tanggal:** 12 Desember 2026<br>
> **Baseline:** `refactor/ponytail-audit-safe-batch` @ `de35709`<br>

This is the written output of `docs/task/task-05-stability-touch-latency-safety-net-sweep.md`.
It records what the host-side sweep found and what the device side still owes.

## 1. Touch-latency probe (workstream 1)

A logging-only frame-time probe was added to the main loop. It is gated behind
`player/touch_latency_probe` (default off), so a normal build reads one cached
bool per frame and pays nothing else.

- Probe helpers: `sonix-player/src/main.c:2325` (`touch_latency_now_ms`,
  `touch_latency_probe_on`).
- Loop instrumentation: `sonix-player/src/main.c:3068` — times
  `lv_timer_handler()` and logs `touch-latency: N frames/s, worst X ms, avg Y ms`
  once a second while enabled.

To collect data on the AP80: set `player/touch_latency_probe = 1`, run the
baseline build, scroll, and read the stderr log. The number that decides the
knob is `worst` during a scroll — that is the frame cost a dropout is made of.

**The knob is deliberately not changed.** `LV_DEF_REFR_PERIOD` stays at 16
(`sonix-player/lv_conf.h:101`). The task's anti-goal is explicit: measurement,
not a guess, picks between a separate indev read period, refresh back to 33 ms,
or cutting per-frame render cost. Until the device log exists, changing any of
those would be the guess the task forbids. Gestures and scroll feel are
untouched while the probe runs.

**press→event is not instrumented.** There is no custom indev read callback in
this player (touch is read by LVGL's built-in indev timer, `lv_conf.h:95`), so a
press→event gap has no clean probe point without editing vendored LVGL, which is
out of scope. Frame time is the half the `lv_conf.h` comment itself names as the
dropout signal, so it is the half implemented here.

## 2. Safety-net audit (workstream 2)

The existing net is a single async-signal-safe crash handler plus one SCHED_RR
watchdog. No second mechanism was added (anti-goal).

- Crash handler: `sonix-player/src/main.c:494` — SIGSEGV/BUS/ILL/FPE/ABRT,
  fault address, PC/RA/registers/stack, crumbs, then park (exit = reboot).
  Signals installed at `sonix-player/src/main.c:990`.
- Watchdog: `sonix-player/src/main.c:854`, started at `:3064`. SCHED_RR 20,
  above the playback thread (SCHED_RR 10).

### Watchdog coverage table

Detection is by two stall signals; on either trigger the watchdog dumps every
thread's tid/comm/state/wchan plus meminfo, which names the stuck thread and the
syscall it is in.

| Signal | Catches | Threshold | Reference |
|---|---|---|---|
| UI heartbeat (`ui_heartbeat`) | main loop / LVGL stall | 5 s no increment → dump | `main.c:753`, `main.c:3069` |
| Play-request age | playback thread not taking a request | 10 s → dump | `main.c:759` |
| Thread dump (on trigger) | all threads, named + wchan | — | `main.c:854` |

| Thread class | Examples | Covered by |
|---|---|---|
| Main/UI loop | `lv_timer_handler` | heartbeat stall detection |
| Playback | `playback_thread_func` (SCHED_RR 10) | play-request-age detection |
| Watchdog itself | `watchdog_thread` (SCHED_RR 20) | is the watcher; priority above all |
| Audio I/O | readahead, metronome, usbdac, output_reinit | appear in dump on any trigger |
| Streaming workers | ytm/qobuz/tidal/podcast/subsonic, prefetch | appear in dump |
| Library/file | gather, reader, batch, import, stats | appear in dump |
| Device/system | input, bt_input, card_supervisor, sd_hotplug, sysserver | appear in dump |
| Bluetooth | bluetooth_worker, btplayer, airpods, btreceiver | appear in dump |
| Remote | dlna, airplay, sonixlink | appear in dump |
| Misc | wallpaper, theme, ebook covers, flappy/gearboy | appear in dump |

### Gaps found

- **Blind spot:** a worker thread that deadlocks *without* stalling the UI loop
  or playback produces no dump. This is by design. Detecting it would need a
  per-thread watchdog — a second mechanism, which the task's anti-goal forbids —
  and a hang with no downstream impact is harmless. **Not patched.**
- **Crumbs:** last file / track / artwork (`main.c:467` region) already answer
  "which file was in hand", and the crash handler adds PC/RA/registers/stack.
  Extending crumbs with no crash symptom is speculative, so **not patched**.

No gap is patchable without violating the anti-goals, so the audit records the
coverage model as sound for the failure modes it targets.

### MARK frame

The leftover `MARK frame %d` debug block is removed from the main loop. The
one-shot startup markers (`MARK main`, `MARK fonts_init`, `MARK library_open`,
`MARK gui_init`) are deliberate boot breadcrumbs and are left alone; the
criterion was specifically `MARK frame`.

## 3. Race sweep (workstream 3)

Output = guard + host test, or a written reason no change is needed. Every
target was audited; all four are already guarded and/or host-tested, so no code
change is made and the reason is recorded per target.

| Target | Verdict | Reason |
|---|---|---|
| `src/system/playback/sleeptimer.c` | no change | Countdown state (`timers[]`, `playing_kind`, `auto_active`) is under `state_lock`; the input-thread entry points (`note_playing`, `note_activity`, `set_enabled`, `set_minutes`) take it. `auto_settings` is written by `auto_set` and read by `auto_get`/`check_auto`/`tick_needed`, all on the single LVGL UI thread, so there is no concurrent access. A concurrency test already exists: `test_activity_restart_survives_a_concurrent_expiry` in `tests/test_autosleep.c`. |
| `src/system/lastfm/lastfm.c` | no change | Single worker (`worker_main`) under `lock` + `wake` condvar; the sleep logic is written so a pending signal is never lost in a sleep (`lastfm.c:1187` region). The race history is already fixed: `665e85d` (retire expired tokens), `15fba29` (rearm Done watcher, guard Retry Wi-Fi), `ca65d16` (order worker wakeups, snapshot sign-in serials). Splitting the 1491-line file is a refactor, not a guard, and the task scopes output to guards + tests. |
| `src/gui/streaming/streampage_queue.c` | no change | Pure GUI-thread decision function: no threads, no shared state beyond the page-owned `q->paths`. Driven by `tests/test_streampage_queue.c`. |
| `src/gui/streaming/streampage_prefetch.c` | no change | Single-worker state machine. `want_id` is shared with the GUI thread and protected by `p->lock`; `failed_id`/`failed_ms` are touched only by `streampage_prefetch_serve`, which runs on the one worker thread, so they are worker-local. Driven by `tests/test_streampage_prefetch.c`. |

## 4. Verification (host)

- `make test` — all unit tests pass, language check OK.
- `sh tests/run.sh` — crossfade + language + disc-name, ALL PASS.
- `make test-autosleep` — sleep-timer tests pass (covers the sleeptimer sweep).
- `src/main.c` syntax-checks clean with the host flags (the one pre-existing
  `device_state_play_file` warning in `test_screen_cb` is untouched).
- Streaming code was not touched, so the ABS harnesses are not required.
