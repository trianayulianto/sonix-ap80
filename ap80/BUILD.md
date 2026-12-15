# Building Sonix for the Hidizs AP80 Pro Max

Everything here is built from source. You supply the firmware file yourself.
If you only want to install, use the ready-made files on the
[Releases](https://github.com/Fos4ity/sonix-ap80/releases) page instead.

## 1. The player

```
cd sonix-player
make -j8 target        # -> ./sonix_player (MIPS, Ingenic X1600)
```

The first run builds the cross compiler with Rockbox's `rockboxdev.sh`
(binutils 2.38, gcc 9.5.0, glibc 2.27) and static copies of FreeType and the audio
libraries. It downloads source archives and takes a long time. Later builds are quick.

Packages needed on Debian / Ubuntu, besides the ones in the original
[README](../README.sonix.md):

```
sudo apt install libtool-bin texinfo libgmp-dev libmpfr-dev libmpc-dev \
                 gtk-doc-tools gettext autopoint libglib2.0-dev-bin gawk bison flex
```

Two warnings are expected and harmless: `format-truncation` in `theme.c` and `fonts.c`.

## 2. The SD card

```
./ap80/make_sdcard.sh            # -> ap80/out/
```

The card ends up like this:

```
sonix.sh                         started by the boot menu
.rockbox/                        only a note; Rockbox goes here if you install it
└── rb_bl_mode.txt               the boot menu's last choice (written by the menu)
sonix/
├── sonix_player                 the program
├── device_config.ini            Sonix's settings (written by Sonix, not in the package)
├── sonix_player.log             Sonix's log, overwritten at every start
├── sonix_log.txt                what sonix.sh saw (overwritten at every start)
├── boot_direct.txt              only while "Boot straight into Sonix" is on
└── resource/
    ├── components/              system-info.json says "Hidizs AP80 Pro Max";
    │                            streaming-keys.ini.example, an empty keys template
    ├── fonts/  fonts/custom/    Sonix's fonts, and the extra ones
    ├── icons/                   icon packs
    ├── themes/                  skins (*.theme)
    ├── language/  gui/
    └── cacert.pem               root certificates for HTTPS
```

On the AP80 Pro Max Sonix runs beside HiBy OS, which it recognises by
`/usr/bin/hiby_player` still being installed. In that case it keeps its settings,
the reader's file and the streaming sessions in `sonix/` on the card instead of
`/usr/data`, does not clear HiBy OS's data on its first start, and its factory
reset removes only its own files. Settings an earlier build left in `/usr/data`
are copied to the card once; the originals are not changed.

Sonix writes its log to `sonix/sonix_player.log` (`sonix.sh` sets `SONIX_LOG`);
`sonix/sonix_log.txt` holds what the start script itself saw.

### Skins

A skin is a small text file in `sonix/resource/themes/`:

```
name = Mosaic
screen = 0x000000
card = 0x141414
list_row = 0x1B1B1B
text_primary = 0xFFFFFF
text_muted = 0x9A9A9A
accent = 0xE5337A        # optional
```

The files of the Not a Thing skins are still called `Nothing.theme` and
`Nothing-Light.theme` (with `name = Nothing`), so settings saved by older
versions keep working; Sonix shows them as Not a Thing.

### Streaming keys

No API keys are in this repository. On the AP80 Pro Max, Qobuz and Tidal need no
keys file since 1.8: Sonix reads the application keys from the stock HiBy player
on the same device (`/usr/bin/hiby_player`) each time it starts, keeps them in
memory only and never writes them anywhere (`src/system/streaming/hibykeys.h`,
`hibytidal.h`). A keys file still wins over that. Podcast Index and Last.fm need
your own keys; see "Streaming keys" in the original [README](../README.sonix.md).
YouTube Music searches and plays without any key. For Google device sign-in,
fill in `[youtube]` `client_id` and `client_secret` in
`sonix/resource/components/streaming-keys.ini` (see the adjacent `.example`).
Restart Sonix, open *Streaming > YouTube Music > Sign in*, scan the QR code
and enter the displayed code. OAuth reads My playlists, Liked songs, Favourite
albums and their tracks. Account writes and play history require a browser session.

For browser sign-in, sign in to music.youtube.com on a computer, export the session with
[ytmusicapi](https://github.com/sigma67/ytmusicapi)'s `browser.json` helper
(or save the page's `Cookie` header as text), and upload the file to the card's
root folder with Wi-Fi Transfer. In YouTube Music choose *Import* (`browser.json`),
or *Sign in* if no OAuth keys are configured. Sonix checks the session before
keeping its own copy and deleting the uploaded file. Use a trusted network.

Last.fm keys can also be typed in on the player (Streaming > Last.fm > Enter
the keys); they are kept in `sonix/device_config.ini` under `[lastfm]`, and a
keys file wins over them. The Last.fm tiles are drawn by
`ap80/tools/lastfm_tile.py` (built-in) and `ap80/tools/lastfm_pack_tiles.py`
(icon packs).

### Releases and the updater

Sonix updates itself from this repository's releases
(`sonix-player/src/system/device/sonixpkg.h`, `ota.c`, `gui/settings/fwupdate.c`).
It only does so when it runs from the card beside HiBy OS (`/usr/bin/hiby_player`
exists and the program is `<card>/sonix/sonix_player`). For a release:

1. Set `SONIXPKG_VERSION` in `sonixpkg.h` to the new version, e.g. `"2.0"`, and build.
2. Tag it `ap80-v2.0`. Releases marked *pre-release* or *draft* are ignored.
3. Attach the card package under exactly this name: `sonix-ap80-sdcard.zip`
   (made by `make_sdcard.sh`, zipped from inside the output folder so that
   `sonix.sh` and `sonix/` are at the top of the zip). GitHub's SHA-256 digest of
   the asset is required; assets uploaded since mid-2025 have one.

Only `sonix.sh` and files under `sonix/` are installed; anything else in the zip is
ignored. To test against a real release without a new one, run with
`SONIX_UPDATE_FAKE_VERSION=1.0`; `SONIX_UPDATE_ROOT=<folder with sonix/ and
sonix.sh>` makes the simulator act as if it ran from that card, and `[update]
repo = owner/name` in `device_config.ini` points it at another fork.

## 3. The boot menu (optional)

Without this step Sonix starts from **TOOLS > Run script > sonix.sh**.
With it, the boot menu shows a fourth entry, SONIX.

The boot menu is Rockbox's hosted bootloader. Build it with our patch:

```
git clone https://github.com/Rockbox/rockbox.git
cd rockbox
git checkout c6593ee2540b585d04602854b0c632de759da459
git apply ../sonix-ap80/ap80/bootloader/rockbox-bootloader-ap80-sonix.patch
mkdir build-bl && cd build-bl
PATH=../../sonix-ap80/sonix-player/rockbox-toolchain/bin:$PATH \
    ../tools/configure --target=hidizsap80max --type=b
make -j4               # -> bootloader.ap80max
```

The patch:

- adds the SONIX entry, which runs `/data/mnt/sd_0/sonix.sh`,
- shows ROCKBOX and SONIX only when their files are on the SD card, so the
  player works with HiBy OS alone, with Sonix alone, or with all three,
- always gives you 10 seconds to choose before the last player starts again,
- starts Sonix at once, without the menu, while `sonix/boot_direct.txt` is on the
  card (the "Boot straight into Sonix" switch in Sonix, Settings > System). Any
  button other than Power held while the player starts shows the menu instead,
- restarts the player and starts HiBy OS first thing when memory is already too
  fragmented for it (after ADB, or a long time in the menu),
- remembers the choice in `sonix/` when the card has no `.rockbox` folder,
- keeps the TOOLS menu open until you choose Back,
- frees memory before HiBy OS starts (its display driver needs one 8 MB block
  and the player has 64 MB of RAM),
- ignores a stored choice that is out of range.
- gives a slow SD card up to 1.5 s after a cold power-on, silently, and keeps
  looking for it once a second while the menu is up, so ROCKBOX and SONIX
  appear as soon as the card does instead of staying hidden.

**Trying it before flashing** is possible but limited. Copy `bootloader.ap80max`
to the SD card as `bl_test` together with `ap80/bootloader/testbl.sh`, then run
*TOOLS > Run script > testbl.sh* in the existing boot menu. The new menu then runs
on top of the old one. This is good for looking at the menu, TOOLS and Sonix.
**Do not judge HiBy OS from this test:** started this way it can come up with a
black screen, because too little memory is left. Hold the power button to switch
off, and start HiBy OS normally.

**Put it into the firmware:**

```
sudo ./ap80/make_upt.sh ap80max.upt bootloader.ap80max
```

`ap80max.upt` is the file you already have: the Rockbox-patched one from
[rockbox.org](https://www.rockbox.org/wiki/HidizsPort), or the original from Hidizs.
The script replaces `/usr/bin/bootloader.rb` inside it and repacks it. Nothing else
changes. (`sudo` keeps file owners and device nodes intact when the image is unpacked.)

The script was checked by repacking a Rockbox-patched image: the result has the
same files as the input, with only the boot menu replaced. Starting from the
plain Hidizs original is less tested; installing Rockbox first is the safer way.

Copy the result to the SD card as `ap80max.upt` and install it in HiBy OS:
*System Settings > Firmware Update > via SD Card*. Afterwards remove the file from
the card so the update does not run a second time.

## Simulator on the PC

```
cd sonix-player
make -j8 host          # -> ./sonix_player_host (SDL2)
SONIX_PANEL=360x640 ./sonix_player_host
```

It looks for resources in `usr/resource/sonix` under the current folder.
`SONIX_SD_ROOT=<folder with Music/>` stands in for the SD card.
