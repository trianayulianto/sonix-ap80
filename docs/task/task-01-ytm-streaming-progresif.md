# YTM: mulai putar dari prebuffer di microSD

## Masalah dan bukti

Pada AP80 Pro Max, setelah lagu YTM dipilih, layar kadang terlihat hang sebelum Now Playing muncul. Pengujian pengguna juga menemukan kejadian tanpa restart; reboot bukan syarat reproduksi. Belum diketahui apakah antarmuka benar-benar berhenti merespons atau audio saja yang menunggu: `JOB_PLAY` berjalan di worker tanpa indikator loading (`sonix-player/src/gui/streaming/ytmpage.c:1953–1959,2014–2022`). Tujuannya sama dengan Tidal/Qobuz: audio mulai setelah ada cukup data untuk decoder, sementara sisa lagu masih diunduh ke SD. Tidak ada perubahan codec atau kualitas audio yang diminta.

Repro lokal pada `2a43653`: panggil `ytmcache_start()` dengan cache kosong dan WebM/Opus sintetis 9 menit, 160 kb/s. Server HTTP lokal melayani Range pertama, lalu menahan respons Range kedua. Setelah **8.388.608 dari 10.993.379 byte** terkirim, belum ada file `.opus` di cache dan panggilan belum kembali. Setelah respons terakhir dilepas, panggilan berhasil dan file cache berukuran 10.869.113 byte. Ini membuktikan keharusan menunggu seluruh lagu, **bukan** penyebab reboot perangkat. Log AP80 yang sebelumnya diperiksa di sesi debug (1 Desember 2026, 12:09:58–12:10:46) hanya merekam inisialisasi YTM dan pemulihan track lokal; tidak ada pemilihan lagu YTM atau pesan OOM.

## Akar masalah yang terbukti

- YTM memilih AAC/fMP4 atau Opus/WebM sebagai `YTM_STREAM_FILE` (`sonix-player/src/system/streaming/ytm.c:1474–1503`). `start_file()` mengalokasikan seluruh input, menyalin Range hingga 8 MiB per respons, baru kemudian membuka output dan melakukan remux (`sonix-player/src/system/streaming/ytmcache.c:1004–1089`). Ini berbeda dengan buffer baca 32 KiB dan penulisan bertahap jalur file Qobuz/Tidal (`qobuzcache.c:685–711`, `tidalcache.c:777–805`, di direktori yang sama).
- Menulis input ke SD lalu `mmap` **setelah** download lengkap tidak mengubah waktu mulai. Kedua remuxer saat ini menerima satu buffer lengkap (`sonix-player/src/system/library/mp4adts.h:19–31`, `webmogg.h:20–31`). Di sisi pembaca, AAC mengindeks file saat dibuka dan Opus membuka path biasa (`sonix-player/src/system/decode/decode.c:2134–2153,2219–2227`).

## Perubahan yang diperlukan

1. Pertahankan HTTP Range dan User-Agent YTM. Baca bertahap dengan buffer terbatas; batas Range di jaringan tidak harus menjadi ukuran alokasi RAM. Bila memakai API HTTP streaming bersama, dukungan `206` dan validasi posisi/panjang respons dibatasi pada permintaan Range; perilaku pemanggil lain jangan berubah (`sonix-player/src/system/net/http.c:1123–1148`).
2. Untuk AAC/fMP4 dan Opus/WebM, remux bagian yang sudah lengkap ke file cache SD tanpa transcode. Pertahankan state antar-read/Range supaya frame atau halaman yang melintasi batas tidak hilang atau terduplikasi. Gunakan mekanisme `growfile` dan worker yang sudah ada; umumkan *siap diputar* hanya setelah output valid dan prebuffer telah di-flush. Hitung kemajuan input dan output terpisah karena ukuran berubah saat remux.
3. Buat decoder YTM yang membaca cache bertumbuh menunggu data berikutnya, bukan mengartikan akhir sementara sebagai EOF atau durasi final. Jangan ubah jalur file lokal yang sudah lengkap; pertahankan cache hit, seek yang aman dan fallback MP4 biasa (`ytmcache.c:1089–1105`). Jika metadata MP4 biasa ada di akhir, jangan nyatakan siap sebelum metadata tersebut tersedia.
4. Mulai playback dan tampilkan Now Playing ketika prebuffer siap, tanpa menunggu pengambilan cover (`sonix-player/src/gui/streaming/ytmpage.c:1428–1439`). Pertahankan giliran download bersama: prefetch tidak memotong lagu aktif; skip, gagal jaringan, atau kartu penuh membangunkan pembaca dan tidak mengubah file parsial menjadi cache hit (`ytmcache.c:125–146,723–780`).

## Kriteria lulus

- Saat bagian unduhan ditahan, cek terpisah apakah daftar lagu masih bisa digulir dan apakah audio sudah mulai. Pada AP80, catat apakah antarmuka pulih sendiri, tetap tidak responsif, atau perangkat reboot; tidak adanya reboot saja bukan tanda lulus.

- Cache kosong, uji AAC/fMP4 dan Opus/WebM masing-masing ≥9 menit. Dengan server menahan bagian akhir, Now Playing muncul **dan decoder sudah menghasilkan audio**, sebelum byte terakhir diterima. Setelah server lanjut, audio melewati batas prebuffer hingga akhir tanpa kembali ke 0:00, terpotong, atau berpindah track sendiri.
- Bandingkan track pendek dan panjang dengan bitrate setara: buffer input dibatasi dan heap download tidak tumbuh sebesar ukuran lagu. Catat waktu audio pertama terhadap waktu download selesai serta puncak memori; lolos kompilasi saja tidak cukup.
- Uji terarah: skip saat jaringan tertahan, respons terpotong, cache hit setelah sukses, dan playback lokal AAC/Opus. Tidak ada cache parsial yang ditandai lengkap. Ulangi skenario lagu bermasalah di AP80; hasil host tidak menggantikan verifikasi reboot di perangkat.

Tidak ada migrasi, penghapusan koleksi/cache pengguna, atau perubahan layanan Tidal/Qobuz.

## Status Pelaksanaan

Dikerjakan langsung (tanpa sesi plan) pada branch `feat/ytm-streaming-progresif`.

Implementasi yang sudah ada di kode:

- `ytmcache.c`: unduhan Range berbatas buffer (512 KiB per permintaan) + remux bertahap; progres input dan output dihitung terpisah; prebuffer dari durasi/ukuran lagu; sisa unduhan lanjut di worker thread; input belum tuntas atau kartu penuh/gagal jaringan membiarkan penanda, sehingga file parsial tidak menjadi cache hit.
- `mp4adts.c` / `webmogg.c`: API streaming baru yang menyimpan state antar-read; fragmen AAC dan cluster WebM yang melintasi batas unduhan tidak hilang atau terduplikasi.
- `decode.c` / `opusdec.c`: decoder AAC/Opus membaca cache bertumbuh lewat `growfile` (menunggu data berikut, bukan EOF); jalur file lokal lengkap tidak berubah; fallback MP4 biasa tetap ada; durasi tidak dikunci saat masih bertumbuh.
- `ytmpage.c`: Now Playing ditampilkan sebelum cover selesai diunduh.

Verifikasi di host (sudah):

- `ytmcache.c`, `decode.c`, `mp4adts.c`, `webmogg.c` lolos `gcc -fsyntax-only`/`-c` dengan `-Wall -Wextra`.
- Uji diferensial remuxer streaming vs buffer penuh: fMP4 dua fragmen dan WebM dua cluster, diumpan dalam potongan 1..100000 byte; keluaran identik di semua ukuran potongan.

Belum, menunggu AP80 (host tidak menggantikan verifikasi perangkat):

- [ ] Daftar lagu tetap bisa digulir dan audio mulai saat unduhan ditahan.
- [ ] Cache kosong, AAC/fMP4 dan Opus/WebM masing-masing ≥9 menit: Now Playing dan audio sebelum byte terakhir; lewat batas prebuffer tanpa 0:00, terpotong, atau pindah track.
- [ ] Buffer input dibatasi, heap tidak tumbuh sebesar lagu; catat waktu audio pertama dan puncak memori.
- [ ] Skip saat jaringan tertahan, respons terpotong, cache hit, dan playback lokal AAC/Opus; ulangi skenario lagu bermasalah yang memicu reboot.
- [ ] Kompilasi target (`make target`) dengan toolchain perangkat.
