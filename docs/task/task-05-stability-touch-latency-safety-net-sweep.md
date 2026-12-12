# Task 05 — Program stabilitas: latency sentuh, audit safety net, sweep race

> **Status:** Draft<br>
> **Tanggal:** 2026-12-12<br>
> **Prasyarat:** crash handler (SIGSEGV/BUS/ILL/FPE/ABRT, stack trace + crumbs + park) dan watchdog SCHED_RR sudah ada dan jalan; queue/prefetch streaming sudah terekstrak dengan host test; `lastfm.c` 1491 baris. Baseline uji: branch `refactor/ponytail-audit-safe-batch` @ `de35709`. Dokumen ini bebas mengubah apa pun di kode kalau tuntutan di bawah menuntutnya.<br>
> **Cakupan:** pengukuran + tuning latency touchscreen, audit safety net yang ada, sweep race di subsystem berriwayat padat.

## Masalah

Tidak ada crash yang bisa direproduksi. Dua pemicu kerja:

1. Touchscreen terasa kurang responsif di AP80.
2. Tanpa crash untuk dikejar, langkah yang berguna adalah membuat kegagalan
   murah didiagnosis dan mengeras-kan subsystem dengan riwayat fix terpadat —
   sebelum laporan field memaksanya.

## Bukti (terverifikasi di kode)

- Sentuh dibaca timer LVGL dengan periode `LV_DEF_REFR_PERIOD 16`
  (`sonix-player/lv_conf.h:101`); komentar di situ sendiri: kembalikan ke 33
  kalau scroll memakan dropout CPU.
- Main loop tidur via `poll()` dengan cap deadline timer +
  `power_main_loop_max_sleep_ms()` (`sonix-player/src/main.c:3017`) — tidak
  buta, tapi frame lambat = event sentuh menumpuk.
- Safety net sudah ada: crash handler async-signal-safe dengan stack trace +
  crumbs + park (`sonix-player/src/main.c:487`, sigaction `:1001`); watchdog
  SCHED_RR 20 dengan UI heartbeat, deteksi stall playback, dan thread dump
  (`sonix-player/src/main.c:854`).
- Leftover debug `MARK frame` masih tercetak di main loop.
- Riwayat race: last.fm `665e85d`–`15fba29`; sleep timer `4c0f5f1`.
  `streampage_queue.c`/`streampage_prefetch.c` sudah terekstrak + host test
  (`tests/test_streampage_queue.c`, `tests/test_streampage_prefetch.c`).
- Process exit di device ini = reboot (`sonix_launch`, lihat komentar
  `sonix-player/src/main.c:255`) — aturan park-don't-die berlaku.

## Workstream (urutan 1 → 2 → 3)

1. **Ukur, lalu tune latency sentuh.** Instrumentasi logging-only (frame
   time + jeda press→event), gated supaya build normal tidak bayar; jalankan
   di AP80 pada baseline di atas. Data yang memilih knob: read period indev
   terpisah dari refresh, refresh kembali 33 ms, atau potong biaya render per
   frame. Gestur dan rasa scroll tidak boleh berubah.
2. **Audit safety net.** Verifikasi cakupan watchdog (semua thread baru,
   deadlock vs stall), perluas crumbs bila kurang, bersihkan `MARK frame`.
   Tidak membuat mekanisme logging/watchdog kedua.
3. **Sweep race** di `src/system/lastfm/lastfm.c`,
   `src/system/playback/sleeptimer.c`, dan code decision streaming
   (`src/gui/streaming/streampage_queue.c`, `streampage_prefetch.c`).
   Output = guard + host test, bukan refactor — kecuali `lastfm.c` harus
   dipecah dulu karena aturan 750 baris.

Data workstream 1 boleh mem-prioritaskan ulang workstream 3 (render loop
stall mengubah urutan sweep).

## Scope

**In:** tiga workstream di atas; instrumentasi boleh tetap nyala di build
harian.

**Out:** fitur baru, redesign UI, perubahan format cache / translation key /
byte download (kontrak behavior repo), edit `lvgl/` vendored selain `lv_conf.h`
dan API publik, rewrite spekulatif subsystem tanpa gejala.

## Anti-goals

- Tidak menaikkan `LV_DEF_REFR_PERIOD` ke 33 sebagai langkah pertama —
  pengukuran yang memutuskan.
- Tidak membuat logging/watchdog kedua; perluas yang ada.

## Kriteria penerimaan

- [ ] Build terinstrumentasi jalan di AP80 baseline; log frame-time dan
  press→event terkumpul dan terbaca.
- [ ] Knob tuning dipilih dari data; gestur dan rasa scroll tidak berubah; tidak
  ada dropout scroll baru.
- [x] Audit: tabel cakupan watchdog (thread vs tercakup) + gap yang ditambal;
  `MARK frame` tidak lagi muncul.
- [x] Sweep: tiap target punya guard + host test, atau alasan tertulis kenapa
  tidak perlu perubahan.
- [x] `make test` dan `sh tests/run.sh` hijau; harness ABS hijau kalau streaming
  tersentuh.

Hasil host ada di `docs/stability-task-05-audit.md`. Probe frame-time sudah masuk
(gated `player/touch_latency_probe`, default off); knob belum diubah karena
menunggu data AP80, dan press→event tidak punya hook tanpa menyentuh LVGL
vendored. Dua kriteria pertama baru terpenuhi setelah pengukuran di perangkat.

## Referensi

- `sonix-player/lv_conf.h:95` — periode refresh/read input.
- `sonix-player/src/main.c:487` — crash handler; `:854` — watchdog;
  `:3017` — main loop.
