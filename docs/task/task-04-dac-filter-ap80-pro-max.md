# Task 04 — Sesuaikan menu DAC Sonix dengan AP80 Pro Max

> **Status:** Done<br>
> **Diselesaikan:** 11 Desember 2026 — dikerjakan langsung tanpa sesi plan
> (`/tca-execute docs/task/task-04-dac-filter-ap80-pro-max.md`),
> runner `opencode`, git user Triana Yulianto <triana.yulianto@tonjoo.com><br>
> **Tanggal:** 11 Desember 2026<br>
> **Prasyarat:** Sonix sudah mengenali model Hidizs AP80 Pro Max dan menyimpan pilihan filter di `audio.dac_filter`.<br>
> **Cakupan:** filter PCM serta kontrol NOS/DRE di AP80 Pro Max. Perilaku HiBy R1 dan R3 Pro II tetap. Validasi software cukup untuk menutup task.

## Masalah dan perilaku tujuan

Sonix mengirim indeks empat baris menu (`0..3`) langsung ke ALSA. Pada driver ES9219 AP80, semuanya memilih bentuk filter yang sama. Gunakan identitas model untuk memilih label dan mapping berikut. Angka di kolom **indeks** adalah preferensi pengguna; kolom **ALSA** adalah nilai kontrol `Digital Filter`.

| Label stock (English) | Indeks tersimpan | ALSA |
|---|---:|---:|
| Apodizing fast roll-off | 0 | 0 |
| Linear phase fast roll-off | 1 | 6 |
| Minimum-phase | 2 | 6 |

Pertahankan tiga pilihan walaupun dua terakhir mengirim nilai yang sama. Saat pengguna berpindah dari indeks `1` ke `2`, centang dan preferensi harus ikut berpindah; penulisan ulang nilai `6` yang sudah berhasil tidak diperlukan. Gunakan resource bahasa Sonix agar nama pilihan terbaca di semua bahasa paket AP80. Sembunyikan NOS dan DRE di AP80 dan cegah setter mengirim `NOS_EN` atau `DRE_EN`, termasuk saat memuat konfigurasi lama. Tidak perlu mengubah jalur playback, resume, atau MQA.

## Bukti yang mendasari mapping

Path firmware berikut relatif terhadap `tmp/ap80max-extracted/rootfs/`:

- `usr/resource/layout/theme1/dialog/settings_digital_filter.dlg:52,83,114` dan `usr/resource/str/english/play_settings.ini:39–41`: urutan key `sharp`, `slow`, `minimum_phase` dan labelnya. Di `usr/bin/hiby_player`, tabel pada **file offset** `0x51121c`, `0x51124c`, `0x51127c` memasangkan key dengan indeks; `system_if_set_digital_filter` pada **alamat** `0x480b40–0x480bdc` mengirim `0/6/6`.
- `module_driver/codec_es9219_v2.ko`: `es9219_digital_filter_put` (`0x1824–0x1844`) hanya mempertahankan nilai `6`. `es9219_set_digital_filter` (`0x15cc–0x1608`) menerapkan mask `0xE0` pada register 7; saat `user_mqa_source` aktif bentuk dipaksa nol. Getter kontrol (`.rodata+0x120`) adalah `es9219_dummy_get` (`0x1154`), sehingga `amixer cget` **bukan** bukti nilai register.
- Di Sonix: tabel model `sonix-player/src/system/device/sysinfo.c:23–61`; pilihan dan penerapan awal `sonix-player/src/gui/settings/musicsettings.c:49–89,2416–2442`; setter dan cache `sonix-player/src/system/audio/alsa-controls.c:347–399`. Paket AP80 menyalin resource bahasa R3PII lalu overlay AP80 (`ap80/make_sdcard.sh:22–24`).

## Keputusan Data

- **Verdict operasi destruktif:** tidak dikerjakan. Tidak ada reset atau migrasi konfigurasi. Pada AP80, baca indeks lama `0..2` apa adanya; untuk `3`, nilai tidak valid, atau preferensi yang belum disetel, tampilkan dan terapkan indeks `0` tanpa menulis ulang file saat dibaca. Pilihan baru disimpan melalui alur pengaturan biasa. Abaikan preferensi NOS/DRE lama di AP80 tanpa menghapusnya.

## Kriteria selesai

- [x] Pada AP80, menu menampilkan tepat tiga label sesuai tabel, tanpa key terjemahan mentah dan tanpa baris NOS/DRE. Di R1 dan R3 Pro II empat filter tetap memakai `0..3`; visibilitas dan perilaku NOS/DRE masing-masing board tetap seperti sebelumnya.
- [x] Uji host pada jalur produksi dengan pencatat panggilan mixer membuktikan nilai `0/6/6` untuk ketiga pilihan dari keadaan awal. Dalam urutan `1 → 2 → restart`, pilihan akhir tetap **Minimum-phase** dan penerapan awal setelah restart mengirim `6`. Indeks lama `3` di AP80 menghasilkan default `0`, sedangkan `3` pada board lain tetap valid.
- [x] Dengan preferensi NOS/DRE lama aktif, tidak ada panggilan ke kedua kontrol pada AP80. Jika penulisan `Digital Filter` gagal, kegagalan tercatat dan percobaan berikutnya untuk pilihan yang sama tidak dilewati seolah sudah berhasil.
- [x] Dari `sonix-player/`, `make test` dan `sh tests/run.sh` lulus. Pengukuran respons analog `0` vs `6` saat playback PCM non-MQA bersifat opsional; tidak ada klaim tiga respons analog yang berbeda.
