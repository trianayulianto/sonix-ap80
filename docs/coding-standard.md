# Coding standard

The conventions the player already follows, plus the rules the
`refactor-noble-ridge-22` batches established.

## C style

- Tabs for indentation, one statement per line, braces on the same line.
- `static` for everything a translation unit does not export; headers export
  only what another file needs.
- Names are plain English words: `download_pump`, `streamcache_store_read_tag`,
  `receiverpage_sync_switch`. No abbreviations that need a decoder ring.
- Comments explain why, not what. A non-obvious order (marker before file, turn
  released last) gets the reason written down.
- No `//`-style noise around obvious code; the block comments at the top of a
  module say what the module is for and what it is deliberately not.

## File size

- Target: **750 lines per hand-written C file**.
- Exceptions are limited to generated or vendored code (`icons.c`,
  `sqlite3*`, `dr_*`, `stb_*`, `lvgl/`, `gb/core/`) and the entries recorded in
  `tmp/refactor-noble-ridge-22/plan.md` and
  `tmp/refactor-crisp-wave-48/plan.md`.
- A file that grows past the target is split by responsibility, not by line
  number: store, fetch, DASH, sidecar, rows, search, queue watch, prefetch,
  login, settings.
- Do not split a file into include fragments (`*_partN.h`) just to satisfy the
  750-line limit. Split by responsibility behind a real interface; if the
  boundary needs an ops rewrite, do the rewrite or record the file as an
  explicit exception.

## Sharing code between providers

When Qobuz, Tidal, YouTube Music or podcasts repeat the same body (the rule of
three, not the rule of two):

1. Put the shared mechanism in a module with a small `*_ops_t` (function
   pointers + a label) and a per-provider instance.
2. Keep the old public header and function names; the provider `.c` becomes a
   thin facade that fills the ops table and forwards. Call sites must not
   change.
3. Never put provider-specific behavior in the shared module behind a boolean
   when a callback will do, and never make the shared module know a provider's
   struct layout beyond the ops it was given.
4. Behavior is part of the contract: byte-identical downloads, identical cache
   paths and sidecars, identical translation keys and toasts.

The landed provider boundaries:

- `streampage_search` — field, clear button, keyboard, open/clear/focus. The
  page keeps its title key, job enum, kind mapping and pill geometry.
- `streampage_queue` — one queue-watchdog tick. The page supplies playlist and
  cache ops; protection and the requested track are separate questions.
- `streampage_prefetch` — lazy worker start, wake, retry and completion. The
  page keeps typed lookup/copy, URL/manifest resolution and its own cache.
- Art, busy and rows stay in `streampage_art`, `streampage_busy` and
  `streampage_rows`.

## Tests

- Pure modules get a host test in `sonix-player/tests/` and a target in
  `sonix-player/Makefile` under `TEST_BINS`, run by `make test`.
- A test uses a temporary directory or stubbed provider calls, never a real
  network or card.
- For refactors, the gate is `make host` + `make test` + `sh tests/run.sh`,
  plus the relevant `tools/audiobookshelf-*-test.sh` harnesses.

## Language and UI text

- UI strings go through `tr()` with the existing key. Do not rename a key
  during a refactor; `scripts/check_languages.py` must stay green.
- A status line that can be empty is hidden, not left as an empty label.

## Commits and evidence

- One refactor entry = one focused change; do not mix a provider rewrite with
  formatting or unrelated cleanups.
- Record what was run in the plan's status line (host, unit, harness names), so
  a later reader can reproduce the gate.
