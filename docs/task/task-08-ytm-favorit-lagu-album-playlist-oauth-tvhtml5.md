# Task 08 — YTM: favorit lagu, album dan playlist lewat OAuth TVHTML5

> **Status:** Done<br>
> **Diselesaikan:** 15 Desember 2026 — dikerjakan langsung tanpa sesi plan (`/tca-execute docs/task/task-08-ytm-favorit-lagu-album-playlist-oauth-tvhtml5.md`), runner `codex`, git user Triana Yulianto <triana.yulianto@tonjoo.com><br>
> **Tanggal:** 15 Desember 2026<br>
> **Prasyarat:** Sonix sudah membaca library dan isi playlist privat, memperbarui token OAuth serta menjalankan like/unlike lagu lewat TVHTML5.<br>
> **Menggantikan:** `docs/task/task-06-ytm-oauth-tvhtml5.md` §Perilaku yang diharapkan, butir 2 (baris 94–97), untuk detail target dan penulisan favorit album serta playlist.<br>
> **Cakupan:** tambah/lepas favorit album dan playlist publik yang dapat disimpan; regresi favorit lagu.

## Masalah

Setelah login OAuth, cari album lalu pilih **⋯ → Add to favourites**. Sonix
menampilkan **Not available for YouTube Music**. Pada `10f720a` menu mengirim
ID untuk membuka album, lalu `ytm_favorite_add_album()` selalu mengembalikan
`false` dengan `ytm_not_supported`, bahkan sebelum ada permintaan jaringan.
Jalur lepas favorit memakai aksi khusus cookie. Menu playlist hasil pencarian
juga perlu menawarkan tambah favorit.

Titik masuk: `sonix-player/src/gui/streaming/ytmpage.c:235–256,308–349,393–413`
dan `sonix-player/src/system/streaming/ytm.c:1729–1761,1804–1823`.

## Bukti uji live — 15 Desember 2026

Uji API dari host, tanpa cookie, pada satu album dan satu playlist publik
yang belum disimpan. Untuk setiap objek, siklus tambah → baca → lepas → baca
dijalankan sekali sebelum dan sekali sesudah refresh.
Semua **8 penulisan** menghasilkan HTTP 200 dengan satu status yang sesuai di
`frameworkUpdates.entityBatchUpdate.mutations[].payload.likeStatusEntity.likeStatus`.

| Aksi | Endpoint TVHTML5 | Status | Hasil yang diperiksa |
|---|---|---|---|
| Tambah | `like/like` | `LIKE` | Tombol detail aktif; item muncul di library |
| Lepas | `like/removelike` | `INDIFFERENT` | Tombol detail nonaktif; ID dan urutan daftar awal pulih |

- **Album:** pada siklus awal, tombol aktif tetapi pencocokan ID langsung gagal.
  Sesudah refresh, kartu baru memakai ID lain. Judul dan urutan 15 lagu pertama
  sama; kedua perintah favorit pada detail kartu menunjuk ke ID audio asal.
  Judul dan lagu hanya bukti uji, **bukan** aturan pencocokan aplikasi.
- **Playlist:** ID cocok setelah prefiks `VL` dilepas. Perubahan baru terlihat
  di My Playlists setelah sekitar 7,7 detik pada salah satu pembacaan. Ini
  bukan batas waktu, alasan untuk menunggu di UI, atau alasan mengulang tulis.
- Kedua daftar dan kedua tombol kembali ke keadaan awal. Ini bukti API, bukan
  uji aplikasi di AP80. Bukti lagu: `docs/task/task-07-ytm-like-unlike-oauth-tvhtml5.md`
  §Bukti uji live — 15 Desember 2026 (baris 22–36).

## Perilaku yang diharapkan

**Pilihan developer: menu sesuai daftar, pembaruan hanya di tampilan aktif.**
Gunakan menu baris dan teks terjemahan yang ada. Tidak perlu mengecek status
setiap hasil pencarian untuk mengubah menu menjadi toggle.

| Objek | Tambah | Lepas | Target tulis |
|---|---|---|---|
| Lagu | Bintang Now Playing atau menu lagu | Pertahankan bintang, menu dan Liked Songs | `target.videoId` |
| Album | Pencarian album, halaman artis, rilis baru | Favourite Albums | `target.playlistId` audio album |
| Playlist publik | Pencarian playlist | My Playlists | `target.playlistId` playlist yang dipilih |

1. **Pisahkan ID navigasi dan ID tulis.** Pertahankan ID kartu untuk membuka
   detail dan mengenali baris. Untuk tambah album, ambil ID audio dari aksi
   album yang dipilih, bukan `MPRE…`, radio, rekomendasi atau lagu pertama.
   Pada sampel katalog, `playNavigationEndpoint.watchPlaylistEndpoint.playlistId`
   dan `likeEndpoint.target.playlistId` pada menu menunjuk ke `OLAK5…` yang
   sama. Untuk playlist, lepas satu prefiks navigasi `VL` dari `browseId`,
   bukan dari ID target yang sudah siap tulis.
2. **Tentukan target dari item terpilih.** Untuk melepas album, buka detail
   TV memakai ID kartu library. Gunakan `likeEndpoint.target.playlistId` dari
   tombol favorit yang aktif, bukan ID kartu tanpa `VL`. Pada uji live,
   tombol berada di `twoColumnRenderer.leftColumn.entityMetadataRenderer.buttons[]`:
   `toggleButtonRenderer` memuat `isToggled` dan pasangan
   `defaultServiceEndpoint` / `toggledServiceEndpoint` melalui
   `authDeterminedCommand.authenticatedCommand.likeEndpoint` (`LIKE` /
   `INDIFFERENT`, target sama). Jika target tidak valid, ambigu atau tidak
   dapat diverifikasi, jangan menulis. Baca detail hanya untuk item yang
   dipilih, di luar thread UI.
3. **Bedakan playlist tersimpan dari playlist milik sendiri.** Tambah dari
   hasil publik yang menawarkan aksi simpan. Di My Playlists, kecualikan
   Liked Songs (`VLLM`/`LM`). Sebelum menawarkan lepas, cek detail pilihan:
   pada sampel TV, `twoColumnRenderer.rightColumn.playlistVideoListRenderer.isEditable`
   bernilai `false`, `isToggled` bernilai `true`, dan kedua aksi favorit
   menunjuk ke ID playlist pilihan tanpa `VL`. Wajibkan ketiga bukti ini.
   Bila salah satunya hilang, ID berbeda, atau ada penanda milik sendiri,
   privat atau bisa diedit, jangan tawarkan lepas dan jangan menulis.
   Tombol aktif atau nama pemilik saja tidak cukup.
4. **Lindungi sesi dan hasil tulis.** Ikat jenis objek, ID baris, daftar dan
   generasi sesi saat menu dibuka hingga callback selesai. Jangan menimpa aksi
   favorit yang masih menunggu. Gunakan TVHTML5 dan scope `youtube` yang sudah
   ada; pertahankan perilaku login cookie tanpa menambah aksi baru di jalur itu.
   Tanpa login jangan menulis. Jangan kirim bearer ke WEB_REMIX, mengikuti
   redirect, atau beralih sesi saat gagal.
   Batasi refresh sekali per aksi, termasuk pencarian target dan refresh sebelum
   kirim. Hanya 401 atau ajakan login terstruktur yang boleh memicu satu
   pengulangan permintaan yang ditolak jika belum refresh. Timeout, 403, 5xx
   dan respons tak jelas tidak boleh memicu penulisan ulang. Sukses memerlukan
   sesi yang sama, HTTP 200 tanpa error dan satu mutasi yang cocok, bukan
   pembacaan ulang library.
5. **Perbarui UI album dan playlist setelah konfirmasi server.** Tambah
   menampilkan notifikasi sukses tanpa mengubah hasil pencarian.
   Lepas meminta konfirmasi nama item;
   batal tidak menulis. Setelah sukses, hilangkan hanya baris yang dipilih
   pada daftar asal yang masih aktif. Jangan reload langsung, mengandalkan
   indeks menu lama, atau mengubah antrean putar. Pertahankan urutan, sampul,
   aksi baris berikutnya dan pagination. Tampilkan keadaan kosong hanya saat
   tidak ada baris tersisa dan tidak ada halaman berikutnya. Gagal: tampilkan
   kesalahan pada tampilan terkait dan pertahankan baris. Abaikan respons
   untuk layar atau akun lain. Saat daftar dibuka ulang, baca server kembali;
   tidak ada penimpaan lokal lintas layar walaupun server masih tertinggal.

**Di luar cakupan:** membuat, menghapus atau mengedit playlist, mengubah isi
playlist, dislike, riwayat, perubahan login/scope, penghapusan login cookie,
perubahan playback dan pengemasan SD card. Lepas favorit bukan **Delete playlist**.

## Keputusan Data

- **Environment:** host pengembangan Sonix; data akun dan SD card AP80 dianggap berharga.
- **Verdict:** `tidak dikerjakan` untuk operasi destruktif dan penulisan ke akun nyata selama implementasi dan pengujian otomatis.
- **Radius dan operasi tercakup:** tes host dan simulator memakai HTTP tiruan, ID serta sesi fiktif. Saat aplikasi dipakai, hanya tindakan eksplisit pengguna yang boleh mengubah status favorit item terpilih. Jangan panggil `playlist/delete` atau `browse/edit_playlist` dari aksi favorit.
- **Pemulihan:** pertahankan keadaan lokal saat gagal, tanpa aksi kebalikan otomatis. Jangan hapus sesi, cache, playlist atau file audio. Jangan simpan kredensial atau data koleksi nyata dalam log, fixture, dokumen maupun paket.

## Kriteria penerimaan

- [x] Tes HTTP tiruan memeriksa kedua endpoint dan payload untuk ketiga objek. Kasus album memakai tiga ID berbeda: navigasi katalog, kartu library dan target audio. Lepas dari kartu tetap mengirim target audio, termasuk setelah restart tanpa riwayat tambah lokal.
- [x] Uji playlist publik tersimpan, ID dengan/tanpa `VL`, playlist milik sendiri, `isEditable` hilang/benar, Liked Songs, target radio pengalih, ID rusak/terpotong, tombol ambigu dan pembatalan. Untuk kasus tak sah atau batal, jumlah penulisan nol. Tidak ada permintaan detail per baris saat memuat daftar.
- [x] Uji HTTP 200 tanpa mutasi, status salah/ganda, token hampir habis, 401, ajakan login, penolakan berulang, 403, timeout, 5xx, logout, pergantian sesi di antara baca dan tulis, serta dua aksi berdekatan. Periksa jumlah permintaan, notifikasi dan pemisahan kredensial.
- [x] Di simulator SDL dengan data tiruan, periksa menu tiap sumber, tambah sukses/gagal, lepas baris tengah dan terakhir, halaman lanjutan, server tertinggal, pindah layar dan buka ulang. Tidak ada salah baris, sukses palsu, atau perubahan antrean.
- [x] Regresi bintang Now Playing, menu lagu, Liked Songs lintas halaman, pembukaan album, playlist privat, login cookie dan perilaku provider lain yang menggunakan worker bersama.
- [x] Dari `sonix-player/`, bangun dan jalankan `build_tests/test_ytm_library`, `build_tests/test_ytm_auth` dan `build_tests/test_streamsync`. `make host`, `make target` dan pemeriksaan ABI MIPS harus lulus. QA AP80 fisik terpisah, bukan syarat selesai.

## Acuan kode pada `10f720a`

- Kartu dan akses library: `sonix-player/src/system/streaming/ytm.c:760–803,954–975,1325–1406`, `sonix-player/src/system/streaming/ytm_tv.c:53–113`, `sonix-player/src/gui/streaming/ytmpage.c:1425–1429`.
- Autentikasi dan validasi: `sonix-player/src/system/streaming/ytm_oauth.c:13–15`, `sonix-player/src/system/streaming/ytm_session.c:230–258`, `sonix-player/src/system/streaming/ytm_tv.c:146–204,230–270`.
- Worker dan tampilan: `sonix-player/src/system/streaming/streamsync.c:204–210,279–303,364–375`, `sonix-player/src/system/streaming/ytmsync.c:20–27,40–50`, `sonix-player/src/gui/streaming/ytm_favorites.c:25–100`, `sonix-player/src/gui/streaming/ytmpage.c:264–306,449–469,1724–1759,1802–1827`.
- Uji dan build: `sonix-player/tests/test_ytm_library.c:51–105,161–265,298–348`, `sonix-player/tests/test_streamsync.c:281–311`, `sonix-player/Makefile:239,291–296,363–376,479–492,510–513`.
