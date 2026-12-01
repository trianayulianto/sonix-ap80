# YTM: ekstensi queue tidak cocok dengan container asli → lagu terpotong & lompat

> **Status:** In Progress — implementasi selesai, verifikasi AP80 tersisa<br>
> **Tanggal:** 1 Desember 2026<br>

## Masalah dan bukti

Pada AP80, lagu YouTube Music terpotong setelah bunyi sebentar, lalu diam atau
otomatis pindah track. Log `docs/sonix_player.log` (sesi 19:40:16–19:44:30)
memperlihatkan dua track saling mengejar dan diunduh berulang:

- `19:40:16.393` `ytm: '.../422940650.opus' not ready (id=422940650, downloading=1826263762): stopping and requesting it` (log:3690)
- `19:40:21.118` `ytm: '.../1826263762.opus' not ready (id=1826263762, downloading=422940650): ...` (log:3712)
- `19:41:26.127` `ytm: '.../422940650.opus' -- growfile says 0, the cache says 1: THEY DISAGREE` (log:3866)
- `19:41:26.128` `ytm: something arrived but the queue is waiting for '.../422940650.opus', which is not ready` (log:3867)
- `19:41:30.589` `ytmcache: 422940650 complete (3581 KB)` — file yang lengkap adalah `.aac`
- `19:41:31.013` `opus: /.../422940650.opus -- 48000 Hz, 2 ch, 2399688 frame` (log:3875) — tepat **50,0 detik**, lalu berakhir dan lompat track. Track yang sama diputar dari path yang sama lagi di `19:44:08.442` (log:4100) dan `19:48:48.838` (log:4273).

Track id yang sama diunduh sebagai dua container berbeda pada dua percobaan:
`422940650.opus` di `19:40:17` lalu `422940650.aac` di `19:41:25`;
`1826263762.opus` di `19:40:22` lalu `1826263762.aac` di `19:44:09`.

## Akar masalah

1. Queue YTM dibangun dengan **ekstensi tebakan** dari kualitas
   (`ytm_expected_mime()`), di `sonix-player/src/gui/streaming/ytmpage.c:1397–1411`.
   Container sebenarnya ditentukan manifest saat unduh, dan bisa berbeda per
   track/per percobaan. Nama di queue (`.opus`) jadi tidak sama dengan file
   nyata (`.aac`).

2. `track_is_playable()` menghitung `downloading` berdasarkan id tetapi
   **mengembalikan `growing`** (berbasis path tebakan) di
   `ytmpage.c:1079–1091`. Ini berbeda dari versi Qobuz yang terbukti lebih dulu,
   `qobuzpage.c:966–985`, yang mengembalikan `growing || downloading`. Akibatnya
   track yang sedang diunduh dengan ekstensi lain dianggap "not ready",
   playback dihentikan, dan unduhan aktif di-abandon ("not completed").

3. Saat file lengkap dengan nama lain selesai, `ytmcache_find(id)` menemukannya,
   sehingga `track_is_playable()` menjawab "bisa diputar", lalu
   `resume_if_waiting_async()` memanggil `device_state_play_queue_index(index)`
   (`ytmpage.c:1062`). Itu membuka **path queue apa adanya**
   (`device_state.c:914–925`), yaitu `.opus` parsial yang tertinggal (marker
   `.incompleto`). File parsial 50 detik itu diputar, lalu EOF dan auto-advance.

4. `ytmcache_find()` sendiri sudah benar menolak file yang markernya masih ada
   (`ytmcache.c:200–215`), tetapi jalur putar tidak memakai hasil itu untuk
   mengganti path.

## Perbaikan yang diusulkan

Pilih salah satu, keduanya menutup seluruh gejala:

**A. Resolusi path nyata saat mulai memutar (disarankan).**
- Tambah getter `const char *ytmcache_downloading_path(void)` (path unduhan aktif).
- Tambah `bool playlist_replace_path(int order_index, const char *path)` untuk
  custom queue (YTM selalu custom list).
- `resume_if_waiting_async()`: resolve `ytmcache_find(id)` (lengkap, ekstensi apa
  pun) atau `ytmcache_downloading_path()` (growing); bila berbeda dari path queue,
  `playlist_replace_path(index, real)` sebelum `device_state_play_queue_index`.
- `ytmpage_prepare_track()`: bila path queue bukan path nyata, replace entry lalu
  restart lewat jalur resume yang ada (return false + `gui_post(resume_if_waiting_async)`)
  agar path yang dipakai benar.
- Setelah resolusi tersedia, samakan `track_is_playable()` dengan Qobuz:
  `return growing || downloading;`.

**B. Nama cache stabil.** Selalu menamai file dengan satu ekstensi per kualitas
dan membiarkan decoder mengenali container dari isi (`decode_detect_format`
sudah sniffing). Lebih kecil, tetapi menyentuh penamaan sidecar `.tags` dan file
cache lama; risiko regresi lebih tinggi.

## Kriteria lulus

- [ ] Album YTM berisi campuran Opus/AAC: track yang belum diunduh tetap diputar
  (growing atau lengkap) walau container hasil manifest berbeda dari tebakan;
  tidak ada lagi "not ready"/abandon loop untuk track yang sedang diunduh.
  — perlu uji AP80.
- [x] File ber-marker `.incompleto` tidak pernah diputar sebagai track penuh.
  — dijamin kode: semua jalur putar YTM lewat `resolve_real_path()`, dan
  `ytmcache_find()` menolak file ber-marker.
- [ ] Log tidak lagi memuat `THEY DISAGREE` untuk track yang sedang diunduh, dan
  tidak ada track yang berakhir jauh sebelum durasinya. — perlu uji AP80.
- [ ] Skip/next/prev cepat tidak memicu unduhan ulang berulang atau lompat balik.
  — perlu uji AP80.
- [x] Perilaku file lokal, Qobuz, Tidal, dan podcast tidak berubah.
  — dijamin kode: perubahan YTM hanya aktif bila `ytmcache_owns(path)`.
- [ ] Diverifikasi di AP80; host test tidak menggantikan uji perangkat.

## Hasil Implementasi

Dikerjakan langsung (Mode Langsung `/tca-execute`, tanpa sesi plan) pada commit
berikutnya. Opsi A.

- `sonix-player/src/system/streaming/ytmcache.c` — `active_path` di samping
  `active_track_id`; diisi di `ytmcache_start()`, dibersihkan di `download_end()`;
  getter baru `ytmcache_downloading_path(char *out, size_t)`.
- `sonix-player/src/system/streaming/ytmcache.h` — deklarasi getter.
- `sonix-player/src/system/playback/playlist.c` — `playlist_replace_path()`:
  mengganti path pada posisi playback untuk custom queue (menolak baris library).
- `sonix-player/src/system/playback/playlist.h` — deklarasi.
- `sonix-player/src/gui/streaming/ytmpage.c` — `resolve_real_path()` (file lengkap
  via `ytmcache_find`, atau path unduhan aktif via `ytmcache_downloading_path`);
  `ytmpage_prepare_track()` mengoreksi entry queue lalu memulai ulang lewat jalur
  resume; `resume_if_waiting_async()` mengoreksi sebelum memutar;
  `track_is_playable()` kini `growing || downloading` seperti Qobuz.

Deviasi kecil dari usulan: getter mengisi buffer (`bool ...(char*, size_t)`)
alih-alih mengembalikan `const char *`, supaya tidak ada pointer ke state yang
sedang berubah. `track_is_playable()` tetap ada (dipakai setelah resolusi),
bukan dihapus.

Verifikasi yang bisa dilakukan di host: `gcc -fsyntax-only -Wall -Wextra` bersih
untuk kelima file. Belum ada uji perangkat.

## Hubungan dengan dokumen lain

Melanjutkan `docs/task/task-01-ytm-streaming-progresif.md`; bug ini terpisah dari
perbaikan growfile (EOF palsu setelah pause) dan dari durasi `0:00`, yang sudah
dikerjakan di sesi debug ini.
