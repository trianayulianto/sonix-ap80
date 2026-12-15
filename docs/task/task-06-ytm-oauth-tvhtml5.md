# Task 06 — YTM: OAuth TVHTML5, refresh otomatis, dan deteksi logout

> **Status:** Draft<br>
> **Catatan:** Implementasi Sonix selesai dengan uji host
> (`test_ytm_oauth`, `test_ytm_tv`); verifikasi di AP80 dan konsistensi
> pasca-restart belum dilakukan.

## Masalah

Di Sonix AP80 2.1.1, YouTube bisa meminta login ulang lewat HTTP 200.
Sonix tetap menganggap sesi aktif dan menampilkan **No results**. Pengguna
harus menyalin cookie baru untuk memulihkan akses.

Tujuan: **My Playlists**, **Liked Songs**, **Favourite Albums**, dan daftar
lagu dalam album tetap bisa dibaca setelah refresh OAuth tanpa menyalin
cookie. Jika sesi ditolak, bedakan permintaan login dari koleksi kosong
dan gangguan jaringan. Pertahankan login cookie sebagai alternatif.

## Bukti — 14 Desember 2026

### Sesi browser ditolak meski HTTP 200

Kedua daftar awalnya tampil normal. File sesi lama di SD card terakhir
ditulis 12 Desember pukul 14:01 WIB. Pada 14 Desember pukul 16:16:39 WIB,
`sonix/sonix_player.log:26` mencatat `ytmusic: cookie session`. Ini status
lokal, bukan konfirmasi YouTube. Tidak ada perubahan di
`sonix-player/src/system/streaming/ytm{,_auth}.c` maupun
`sonix-player/src/system/net/http.c` antara `bafb2e6` dan `9b56447`.

Di host `9b56447`, permintaan bertanda tangan dengan sesi SD card lama
untuk My Playlists dan Liked Songs (halaman pertama, batas 50) menghasilkan
HTTP 200, `logged_in=0`, `yt_li=0`, `signInEndpoint` dan `messageRenderer`
yang mengajak login. Parser menghasilkan 0 item, `ytm_logged_in()` tetap
benar dan `ytm_last_error()` kosong. Cookie baru memulihkan kedua menu di
AP80. Uji host berikutnya dengan ekspor itu menemukan penanda logout yang
sama pada ketiga menu, termasuk Favourite Albums.

Simulasi dengan cookie fiktif menunjukkan Sonix tetap mengirim cookie A
setelah server mengirim B lewat `Set-Cookie`. Respons YouTube yang diuji
tidak mengirim pengganti. Penyebab penolakan dan masa berlaku cookie belum
diketahui; refresh OAuth bukan mekanisme untuk memperbarui cookie.

### OAuth: hasil baca sebelum dan sesudah refresh

Uji host memakai `ytmusicapi` 1.12.4, device flow Google dan scope `youtube`.
Dengan token yang sama, `WEB_REMIX` ditolak (400 `INVALID_ARGUMENT`),
sedangkan `TVHTML5` berhasil (200, `logged_in=1`, tanpa ajakan login).
Permintaan TV tanpa cookie browser atau inisialisasi visitor juga berhasil.

| Tampilan | `browseId` | Sebelum refresh TV | Sesudah refresh TV |
|---|---|---:|---:|
| My Playlists | `FEmusic_liked_playlists` | 4 playlist | 4 playlist |
| Liked Songs | `VLLM` | 1 lagu | 1 lagu |
| Favourite Albums | `FEmusic_liked_albums` | 1 album | 1 album |
| Detail album favorit | ID dari kartu album | 13 lagu | 13 lagu |

Empat playlist termasuk Liked Songs. Pada uji album pertama, sesi valid
tetapi tidak ada kartu. Uji ulang menemukan satu album dengan judul, sampul
dan metadata, serta 13 lagu unik dengan judul dan durasi. ID dan urutan
setiap daftar sama sebelum dan sesudah refresh. Sampel tidak memiliki
halaman lanjutan. Angka ini hasil uji, bukan syarat isi akun.

Untuk memicu refresh, waktu kedaluwarsa **lokal** diatur tersisa 25 detik.
Google menerbitkan access token berbeda (HTTP 200, 3.599 detik).
`refresh_token_expires_in` pada izin uji adalah 604.799 detik (hampir 7 hari).
Status publikasi dan audiens proyek belum diverifikasi. Jangan menganggap
refresh access token memperpanjang izin atau menghilangkan login ulang selamanya.

## Akar masalah

- Di `9b56447`, `sonix-player/src/system/streaming/ytm.c:313-326,512-558`
  menilai sesi dari cookie lokal dan `session_refused`. HTTP 200 melewati
  penanganan 401/403. `music_call()` tidak memeriksa status login dalam JSON.
- `sonix-player/src/gui/streaming/ytmpage.c:1437-1450` memeriksa ulang
  status lokal setelah meminta Liked Songs sehingga impor bisa dilaporkan
  sukses. Jika jumlah item nol, UI menampilkan pesan kosong (`:582-586,2443-2444`).
- Sonix lama (`0357da5`, `sonix-player/src/system/streaming/ytm.c:378-403,413-421,534-537`)
  menggabungkan OAuth dengan `WEB_REMIX`. Penolakan itu dapat direproduksi
  untuk profil tersebut, bukan untuk semua client.
- Di `9b56447`, `sonix-player/src/system/streaming/ytm.c:482-512,1310-1357,1389-1403,1426-1467`
  menggunakan `WEB_REMIX` dan mencari `musicTwoRowItemRenderer` atau
  `musicResponsiveListItemRenderer`. Respons TV memakai `tileRenderer`.
  Mengganti nama client saja masih bisa menghasilkan daftar kosong.

Referensi uji: `bkanuka/ytmusicapi` revisi `720c43ab1670`,
`ytmusicapi/constants.py:26-28`, `ytmusicapi/ytmusic.py:136-139,202-203`
dan `ytmusicapi/parsers/tv.py:96-168,235-279,343-359`. Versi TV `7.20250923.13.00`.

## Perilaku yang diharapkan

1. Sediakan login OAuth melalui device flow dan jalur cookie terpisah.
   Uji izin paling sempit yang mencukupi: `youtube.readonly` mendapat 403
   pada `WEB_REMIX`, tetapi belum diuji pada TV. Jangan mencampur kredensial.
2. Untuk OAuth, gunakan TV hanya untuk tiga daftar akun dan detail album
   di atas. Baca tab terpilih, grid, kartu dan baris lagu TV, termasuk
   `trackTileHeaderRenderer`. Pertahankan ID, urutan dan pagination.
   Jangan mengalihkan pencarian, playback, riwayat atau operasi tulis ke TV.
3. Periksa status sesi sebelum menghitung item, termasuk saat validasi
   impor. Gunakan penanda terstruktur sesi anonim dan ajakan login,
   bukan teks terjemahan, HTTP 200 saja, atau jumlah item.

| Kondisi | Tindakan |
|---|---|
| Access token hampir habis | Refresh sekali sebelum permintaan baca. |
| Access token kedaluwarsa saat permintaan | Jika belum refresh, perbarui sekali lalu ulangi permintaan yang sama satu kali. Jangan mengulang tanpa batas atau mencoba koleksi secara anonim. |
| Cookie ditolak, refresh token habis/dicabut, atau sesi tetap ditolak setelah refresh | Tampilkan `ytm_login_rejected` dan pulihkan **Sign in**. Jangan laporkan impor sebagai sukses. |
| Gangguan jaringan, izin kurang, atau format respons tidak dikenali | Tampilkan kesalahan yang sesuai, bukan logout atau daftar kosong. Pertahankan sesi. |
| Sesi valid dan respons koleksi dikenali | Tampilkan item; hanya koleksi yang benar-benar kosong menampilkan **No results**. |

## Keputusan Data

**Penghapusan otomatis: tidak dikerjakan.** Penolakan sesi atau kegagalan
jaringan tidak boleh menjalankan **Leave**, menghapus file sesi, atau
membersihkan cache audio AP80. `do_logout()` memang menghapus data lokal
(`sonix-player/src/gui/streaming/ytmpage.c:2189-2196`); tindakan pengguna
itu terpisah dari deteksi logout. Uji koleksi hanya membaca data.

## Kriteria penerimaan

- [x] Uji host dengan respons tersanitasi: HTTP 200 berisi ajakan login
  pada ketiga menu dan validasi impor tidak menghasilkan **No results**
  atau login sukses. **Sign in** tersedia lagi; pencarian anonim tetap jalan.
- [x] Uji data fiktif untuk daftar kosong yang valid, daftar berisi, tab
  terpilih, pagination, dan format tak dikenal. Cek ID, judul dan urutan,
  sampul album, serta judul dan durasi lagu saat album dibuka.
- [ ] Uji refresh sebelum permintaan dan setelah token ditolak: maksimal
  satu refresh dan satu pengulangan per permintaan. Verifikasi ketiga menu
  dan detail album tetap konsisten setelah refresh dan setelah Sonix dimulai ulang.
- [x] Bedakan izin dicabut atau refresh token habis dari timeout dan izin
  kurang. Hanya penolakan sesi yang pasti meminta login ulang. File sesi
  dan cache audio tetap utuh ketika permintaan gagal.
- [ ] Verifikasi kedua jalur login di AP80 dengan akun uji. Cookie tetap
  berfungsi tanpa OAuth. Kredensial hanya dikirim ke host yang dituju.
  Jangan menyimpan token, cookie, header autentikasi atau data koleksi
  pengguna di repo, log, fixture atau paket rilis.
