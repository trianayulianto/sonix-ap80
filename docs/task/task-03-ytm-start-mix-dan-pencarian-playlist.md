# Task 03 — YouTube Music: Mulai mix dan cari playlist resmi

> **Status:** Done<br>
> **Diselesaikan:** 1 Desember 2026 — dikerjakan langsung tanpa sesi plan
> (`/tca-execute docs/task/task-03-ytm-start-mix-dan-pencarian-playlist.md`),
> runner `opencode`, git user Triana Yulianto <triana.yulianto@tonjoo.com><br>
> **Tanggal:** 1 Desember 2026<br>
> **Prasyarat:** halaman YouTube Music (YTM) sudah dapat memainkan daftar track dan membuka isi playlist.<br>
> **Cakupan:** dua aksi di halaman YTM Sonix AP80: memulai mix dari satu lagu dan mencari playlist kurasi YouTube Music.

## Mulai mix dari lagu

Tambahkan **Start mix** («Mulai mix» pada referensi UI developer) dengan ikon di menu tiga titik untuk track yang bisa diputar, setelah aksi favorit. Tap biasa tetap memutar lagu dari daftar asal. Gunakan ikon opsional agar menu lain bisa tetap hanya menampilkan teks. Titik integrasi: `sonix-player/src/gui/streaming/ytmpage.c:268–285,415–464` dan `sonix-player/src/gui/shell/popover.h:13–27`.

- Dari worker YTM, minta satu mix lewat `next` dengan `videoId` lagu, `playlistId` = `RDAMVM` + `videoId`, `params` = `wAEB`, `enablePersistentPlaylistPanel` dan `isAudioOnly` bernilai `true`, serta `tunerSettingValue` = `AUTOMIX_SETTING_NORMAL`. Gunakan jalur request di `sonix-player/src/system/streaming/ytm.c:523–556`.
- Baca `playlistPanelVideoRenderer` dari panel queue: `videoId`, judul, artis, durasi, dan thumbnail. Pada byline, ambil nama artis sebelum pemisah ` • ` pertama; views dan likes bukan bagian nama artis.
- Bentuk satu antrean dengan lagu pilihan di posisi pertama, satu kali saja. Ambil **maksimal 50 lagu termasuk lagu pilihan**; respons yang lebih pendek tetap valid. Mulai putar langsung lewat jalur queue YTM (`sonix-player/src/gui/streaming/ytmpage.c:1455–1489`). Tidak ada pengambilan halaman kedua atau isi ulang otomatis. Jika permintaan gagal atau tidak menghasilkan track yang bisa diputar, tampilkan pesan dan pertahankan antrean aktif.

## Cari playlist resmi

Tambahkan **Playlists** sebagai filter keempat di Search YTM, di samping Tracks, Albums, dan Artists (`sonix-player/src/gui/streaming/ytmpage.c:2171–2184,2238–2269`). Gunakan kategori **Featured playlists** dari YTM untuk kata kunci pengguna; Community playlists dan pencarian di My Playlists di luar cakupan.

- Nilai `params` filter pada capture: `EgeKAQQoADgBahIQBRAJEAMQChAEEBUQEBAOEBE=`. Kenali playlist melalui `browseEndpoint` dan `pageType` bertingkat `MUSIC_PAGE_TYPE_PLAYLIST`, yang sudah dibaca oleh `browse_target()` (`sonix-player/src/system/streaming/ytm.c:736–746,1044–1074`). Jangan melonggarkan validasi tipe untuk semua hasil.
- Untuk baris search, baca judul dari `flexColumns[0]`, pemilik dan jumlah lagu dari `flexColumns[1]`, serta cover dari `thumbnail.musicThumbnailRenderer`. Contoh: **Y2K Pop Party** — *YouTube Music · 36*. Jika jumlah tidak diberikan, hilangkan angka, bukan menampilkan nol. Pertahankan pembacaan format kartu untuk My Playlists.
- Tap hasil membuka isi playlist menggunakan `browseId` asli (`sonix-player/src/system/streaming/ytm.c:1293–1302`); tap lagu memulai playback. Hasil publik tidak menampilkan aksi hapus. Gunakan paging search yang tersedia bila ada continuation yang dikenali; satu halaman hasil cukup jika tidak ada.

## Bukti dan batas verifikasi

Capture anonim WEB_REMIX `1.20261128.03.00` pada 1 Desember 2026: `next` untuk **Despacito** mengembalikan 50 ID unik dengan lagu pilihan ditandai `selected`; `browse` untuk `VLRDAMVM` + ID yang sama mengembalikan nol track. Untuk **Owl City**, filter Featured mengembalikan **Y2K Pop Party** dan membuka playlist itu menghasilkan 36 track. Ini bukti untuk sampel tersebut, bukan jaminan jumlah hasil. Versi default player berbeda (`sonix-player/src/system/streaming/ytm.c:45,282–285`); pertahankan dukungan konfigurasi versi/region perangkat.

## Kriteria penerimaan

- [x] Dari baris track di hasil pencarian, album, playlist, atau favorit, Start mix langsung memainkan lagu pilihan, lalu rekomendasi YTM; Next/Prev berjalan dalam antrean baru yang berisi 1–50 lagu. Kegagalan memuat mix tidak mengganti antrean lama.
- [x] Keempat filter dapat dipilih pada layar AP80 360 px. Playlists menampilkan hasil kurasi untuk kata kunci, atau keadaan hasil kosong; memilih hasil membuka daftar lagu yang dapat diputar.
- [x] Label baru `start_mix` disediakan di seluruh file bahasa pada kedua tree `sonix-packer/assets/{R1,R3PII}/usr/resource/sonix/language/`; filter memakai key `playlists` yang sudah ada (`sonix-packer/assets/R1/usr/resource/sonix/language/English.ini:480`).
- [x] Pemeriksaan kompilasi sumber yang berubah dengan `-Wall -Wextra`. **Uji perangkat AP80 dilewati** atas permintaan developer; hasil kompilasi tidak dinyatakan sebagai bukti playback di perangkat.

## Hasil verifikasi

- `gcc -c -O2/-O3 -Wall -Wextra` untuk `sonix-player/src/system/streaming/ytm.c`, `sonix-player/src/gui/streaming/ytmpage.c`, dan `sonix-player/src/gui/shell/popover.c`: berhasil, tanpa peringatan baru dari kode yang ditambahkan. Peringatan `-Wformat-truncation` yang tersisa berasal dari kode lama di `ytm.c` (mis. `refresh_locked`, `track_from_item`).
- `make test` di `sonix-player/` (seekpolicy, keymap, hookclicks, `tests/check_language_keys.py`): semua lulus; kedua tree bahasa lengkap.
- Uji playback dan tata letak pada AP80 **tidak dijalankan** sesuai batas verifikasi di atas.

## Keputusan Data

**Verdict: tidak dikerjakan** untuk operasi destruktif pada data tersimpan. Mulai mix hanya mengganti antrean pemutaran aktif setelah mix siap; pencarian dan pembukaan playlist membaca katalog tanpa mengubah playlist akun, favorit, atau koleksi lokal.
