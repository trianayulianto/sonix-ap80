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

The active plan and its evidence live in `tmp/refactor-noble-ridge-22/plan.md`.
The provider pages (`tidalpage`/`ytmpage`/`qobuzpage`) share their art, busy and
row helpers. The remaining per-provider code (job queue/worker, login, search,
settings) still needs the staged `stream_page_ops_t` work described under entry
7b; do not split it into include fragments just to satisfy the line count.
