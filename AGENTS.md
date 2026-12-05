# AGENTS.md

Entry point for coding agents working on Sonix for the AP80 (HiBy AP80 2.0).

## What this repo is

- `sonix-player/` — the C player: LVGL UI, audio pipeline, streaming providers,
  device services. This is where almost all work happens.
- `sonix-packer/` — packages the built binary and assets for the SD card.
- `ap80/` — card layout, build notes and the SD-card zip script.
- `tools/` — host harnesses (ABS, smoke tests) and the audio test helpers.
- `lvgl/` is vendored; do not edit it.

## Build and test

Run from `sonix-player/`:

```sh
make test          # pure host unit tests (no LVGL, no device)
sh tests/run.sh    # crossfade + language checks
make host          # SDL2 simulator; needs libsdl2-dev, freetype, opusfile, wavpack
make target        # MIPS build; needs the rockbox toolchain
```

ABS harnesses run from the repo root:

```sh
bash tools/audiobookshelf-outbox-test.sh
bash tools/audiobookshelf-profiles-test.sh
bash tools/audiobookshelf-absdirs-test.sh
bash tools/audiobookshelf-browse-test.sh
bash tools/audiobookshelf-queue-test.sh
```

If the host dependencies are missing on a dev VM, run `make host` inside a
container that has them; that is how the refactor batches were verified.

The four audiobook GUI smoke scripts share `tools/lib/host-smoke.sh`. Before
the first tap, use `host_smoke_wait_home` with that simulator launch's log: a
visible SDL window does not mean Home can take input. The ABS existing-copy
and offline-restart modes are separate scenarios; the latter must upload the
pending checkpoint after restart without starting playback.

## Coding standard

See `docs/coding-standard.md`. The short version:

- Keep files under 750 lines unless the file is generated/vendored or listed as
  an explicit exception in the refactor plan.
- When two or more provider pages repeat the same body, extract the common part
  behind an ops struct and keep the old public header as a thin facade.
- Behavior is part of the contract: refactors must not change user-visible
  behavior, cache formats, download bytes, or translation keys.
- Add or extend a host test when a pure module is extracted.

## Refactor plan

The active plan and its evidence live in `tmp/refactor-crisp-wave-48/plan.md`.
It completed the provider-page work the earlier plan left unfinished:

- `tools/lib/host-smoke.sh` is the shared polling/copy/display/window setup the
  four Xvfb smoke scripts source. It never starts a process or installs a trap
  on its own; each caller keeps its PID ownership and cleanup.
- `src/gui/streaming/streampage_search.{c,h}` owns the search field, clear
  button, keyboard and open/clear/focus sequence. The pages keep their job
  enums, kind mapping, query copy and pill geometry through a small ops table.
- `src/gui/streaming/streampage_queue.{c,h}` owns the one-tick queue decision
  (protect the readable queue paths, request the first missing owned track in
  current..current+2, drop stale waits, set the network demand). Each page
  supplies playlist/cache ops and one instance.
- `src/gui/streaming/streampage_prefetch.{c,h}` owns the per-page prefetch state
  machine (lazy start, wake, same-id retry, idle wait, completion bookkeeping).
  Typed lookup/copy, URL/manifest resolution, the provider cache and its
  abandon/resume callbacks stay in the page.

Host tests `tests/test_streampage_queue.c` and
`tests/test_streampage_prefetch.c` drive the production decision code with fake
playlist/cache/tick operations and run from `make test`. The three provider
pages still exceed 750 lines and remain recorded exceptions; they must shrink
when an extraction lands, which this batch did.
