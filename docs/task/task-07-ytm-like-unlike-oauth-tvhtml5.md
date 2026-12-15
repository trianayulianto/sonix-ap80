# Task 07 — YTM: like/unlike lagu lewat OAuth TVHTML5 dan sinkronisasi favorit

> **Status:** Done<br>
> **Diselesaikan:** 15 Desember 2026 — dikerjakan langsung tanpa sesi plan (`/tca-execute docs/task/task-07-ytm-like-unlike-oauth-tvhtml5.md`), runner `codex`, git user Triana Yulianto <triana.yulianto@tonjoo.com><br>
> **Tanggal:** 15 Desember 2026<br>
> **Prasyarat:** Sonix sudah membaca Liked Songs lewat TVHTML5, memperbarui token OAuth, dan menyediakan aksi favorit lewat sesi cookie.<br>
> **Menggantikan:** `docs/task/task-06-ytm-oauth-tvhtml5.md` §Perilaku yang diharapkan, butir 2 (baris 94–97), hanya untuk operasi tulis favorit lagu.<br>
> **Cakupan:** bintang Now Playing, menu lagu, tampilan Liked Songs, dan daftar ID favorit di memori.

## Masalah

Pengguna OAuth bisa membaca Liked Songs, tetapi menekan bintang atau memilih
aksi favorit dari menu lagu berakhir dengan `ytm_not_supported`. Kedua jalur
memanggil `like_video()` yang meneruskan permintaan ke `simple_action()`,
khusus cookie. Selain itu, `ytm_favorite_track_ids()` hanya meminta halaman
pertama. Lagu di halaman berikutnya bisa tampil dengan bintang kosong.

Titik masuk pada `1714ba6`: `sonix-player/src/gui/nowplaying/player.c:4841–4845,4960–4970`,
`sonix-player/src/gui/streaming/ytmpage.c:312–327,429–445` dan
`sonix-player/src/system/streaming/ytm.c:1724–1768`.

## Bukti uji live — 15 Desember 2026

Uji API dari host dengan satu lagu netral, tanpa cookie, berhasil sebelum
dan sesudah refresh OAuth. Keempat respons HTTP 200 memuat status di
`frameworkUpdates.entityBatchUpdate.mutations[].payload.likeStatusEntity.likeStatus`.

| Aksi | Endpoint TVHTML5 | Status yang diharapkan | Hasil baca ulang Liked Songs (`VLLM`) |
|---|---|---|---|
| Like | `like/like` | `LIKE` | Lagu muncul satu kali |
| Unlike | `like/removelike` | `INDIFFERENT` | Lagu hilang; ID dan urutan awal pulih |

Setelah refresh, lagu belum terlihat pada detik ke-0,8 dan sudah terlihat
pada detik ke-4,3. `videos.getRating` tetap menjawab `none` sampai detik
ke-32,3 meski lagu terlihat di `VLLM`. Angka ini hasil pengamatan, bukan
batas waktu implementasi. Uji ini membuktikan perilaku API, bukan aplikasi AP80.

## Perilaku yang diharapkan

1. **Kirim aksi sesuai sesi.** Untuk OAuth, gunakan TVHTML5 dengan `target.videoId`
   dari lagu pilihan dan scope `youtube` yang sudah dipakai. Jangan kirim bearer
   ke WEB_REMIX, ikuti redirect, atau coba ulang secara anonim maupun dengan
   cookie. Login cookie tetap memakai WEB_REMIX. Tanpa sesi atau ID lagu yang
   valid, tolak sebelum mengirim permintaan.
2. **Validasi jawaban.** Periksa sesi dan status HTTP sebelum membaca mutasi.
   Telusuri array mutasi, bukan hanya elemen pertama. Hanya status yang sesuai
   tabel menandakan sukses. JSON rusak, respons error, status hilang, ambigu,
   atau berlawanan tidak boleh menghasilkan notifikasi sukses. Jangan gunakan
   `videos.getRating` atau pembacaan ulang seketika sebagai penentu hasil tulis.
3. **Batasi refresh.** Gunakan mekanisme `ytm_session_bearer()` dan pemeriksaan
   generasi sesi yang sama dengan pembacaan TV. Maksimal satu refresh per aksi,
   termasuk refresh sebelum kirim. Hanya penolakan autentikasi (401 atau ajakan
   login terstruktur) yang boleh memicu satu pengulangan jika belum refresh.
   Jangan ulangi penulisan setelah timeout, 403, 5xx atau jawaban tak dikenal.
   Pertahankan sesi kecuali izin dicabut atau sesi tetap ditolak setelah refresh.
   Lihat `sonix-player/src/system/streaming/ytm_tv.c:159–213` dan
   `sonix-player/src/system/streaming/ytm_session.c:221–258`.
4. **Sinkronkan bintang.** Baca halaman `VLLM` berurutan selama ada continuation
   hingga batas pemanggil (saat ini 500 ID). Hentikan jika tidak ada kemajuan.
   Jika halaman lanjutan gagal, jangan terbitkan hasil parsial sebagai daftar
   lengkap. Batas tampilan tetap 200 baris, terpisah dari kapasitas ID.
   Lihat `sonix-player/src/system/streaming/streamsync.h:23`,
   `sonix-player/src/system/streaming/streamsync.c:74–108,272–287` dan
   `sonix-player/src/gui/streaming/ytmpage.c:62–66`.
5. **Perbarui tampilan tanpa menunggu server.** Bintang merespons segera dan
   kembali ke keadaan semula jika gagal. Setelah unlike dikonfirmasi, hilangkan
   hanya lagu itu dari tampilan Liked Songs yang masih relevan, tanpa reload
   langsung yang bisa memunculkannya kembali. Cocokkan ID lagu dan konteks
   daftar, bukan indeks menu lama. Pertahankan urutan, aksi baris berikutnya,
   pagination dan antrean putar. Jika daftar benar-benar habis, tampilkan
   keadaan kosong. Respons terlambat tidak boleh mengubah layar atau akun lain.
   Lihat `sonix-player/src/gui/streaming/ytmpage.c:267–298,501–546,586–592,1763–1782`.

**Di luar cakupan:** dislike, perubahan album atau playlist, riwayat pemutaran,
perubahan login dan scope, penghapusan `browser.json`, serta perubahan pencarian,
Start Mix atau playback.

## Keputusan Data

- **Environment:** host pengembangan Sonix; akun YouTube dan data AP80 diperlakukan sebagai data berharga.
- **Verdict:** `tidak dikerjakan` untuk operasi destruktif dan perubahan akun nyata oleh pengujian otomatis.
- **Radius dan operasi tercakup:** tes host memakai HTTP tiruan, sesi dan ID fiktif. Saat aplikasi dipakai, hanya tindakan eksplisit pengguna yang boleh mengubah status favorit lagu pilihannya. Unlike bukan penghapusan lagu, file audio, atau isi playlist lain.
- **Pemulihan:** jika aksi gagal, pulihkan tampilan lokal tanpa mengirim aksi kebalikan. Jangan hapus sesi atau cache audio. Jangan masukkan kredensial, header autentikasi atau data koleksi nyata ke log, fixture, repo maupun paket rilis.

## Kriteria penerimaan

- [x] Tes host memeriksa kedua endpoint, `target.videoId`, pemisahan kredensial, status mutasi yang cocok dan tidak cocok, serta HTTP 200 tanpa bukti sukses. Ganti ekspektasi penolakan OAuth di `sonix-player/tests/test_ytm_library.c:173`.
- [x] Uji token hampir habis, 401, ajakan login dalam HTTP 200, penolakan berulang, pergantian sesi, 403 dan timeout. Periksa jumlah permintaan, hasil aksi, dan status login. Jalur cookie dan kondisi logout tetap benar.
- [x] Uji favorit lintas halaman, batas kapasitas, akhir daftar, continuation berulang dan kegagalan halaman kedua. Lagu dari halaman berikutnya dikenali tanpa satu permintaan per lagu.
- [x] Dengan data tiruan, verifikasi bintang dan menu lagu saat sukses/gagal, unlike baris tengah dan terakhir, serta pindah daftar sebelum respons tiba. Tidak ada baris salah hapus, lagu yang muncul kembali karena reload langsung, atau perubahan antrean aktif.
- [x] Dari `sonix-player/`, bangun dan jalankan `build_tests/test_ytm_library`, `build_tests/test_ytm_auth`, dan `build_tests/test_streamsync`. `make host` dan `make target` lulus, termasuk pemeriksaan ABI MIPS (`sonix-player/Makefile:239,291–296,479–492,510–511`).

**QA manual terpisah, bukan syarat selesai:** pada AP80, developer dapat memeriksa
bintang Now Playing, menu lagu, dan Liked Songs setelah refresh dan restart.
Gunakan akun uji serta satu lagu netral, lalu kembalikan status awal dan cek
ulang daftar setelah sinkronisasi. Laporkan hasil perangkat terpisah dari tes host.
