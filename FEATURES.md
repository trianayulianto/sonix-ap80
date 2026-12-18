# Features

This is everything Sonix Player can do today. The list comes from the original Sonix Player, made for the HiBy **R1** and **R3 Pro II**. This port runs it on the **Hidizs AP80 Pro Max**, and everything here works on the AP80 Pro Max too, unless it says otherwise. The section [On the Hidizs AP80 Pro Max](#on-the-hidizs-ap80-pro-max) below lists the differences in one place.

> If something is not on this page, Sonix Player does not do it yet. It is not a bug: open a **Feature request**.

## On the Hidizs AP80 Pro Max

- **Charge limit** works: *Settings > Power > Charge limit 80%* stops charging early, and *Limit current to 500mA* charges more gently, the same two switches as on the R1. The AP80 Pro Max's battery normally charges to 4.35 V; with the limit on it stops at 4.20 V, which is roughly 85 % of a full charge rather than exactly 80 %. Switch it off and the player goes back to its own full charge. There is no 80-100 % slider (that one is only on the R3 Pro II).
- **Double tap to wake** is not available: the setting is hidden.
- **Screensaver pictures** can be up to 360x640, the size of the screen.
- **Updates**: *Settings > System > Update Sonix* updates Sonix itself from this repository's releases. It never touches HiBy OS or the boot menu.
- **Last.fm** is available here: you add your own Last.fm API key on the player (there is a guide for it), see the [README](README.md).
- **Tidal and Qobuz** read the app keys from the original HiBy player on your own device; a subscription is still needed.
- **Not yet confirmed on the AP80 Pro Max**: Bluetooth receiver mode, the SD card showing up on a computer over USB while Sonix runs, and the battery screen when the player is switched off. They are in the program, but have not been checked on this player yet. Reports are welcome.
- **Only in this port**: YouTube Music, Navidrome / Subsonic, Audiobookshelf, Rockbox DSP effects, PEQdB targets for AutoEq, skins, fonts, icon packs and more. See the [README](README.md).
- **Also only in this port** (since 2.1.2): SD card check, level meter, cover search, more lyrics sources and the power-off timer, described below.
- **Also only in this port** (since 2.1): listening statistics, Discover, star ratings with a Top rated playlist, the Cover player layout, and audiobooks from any album folder. They are described in the sections below.

---

## Supported audio formats

`.wav` `.flac` `.mp3` `.ogg` `.opus` `.m4a` `.m4b` `.mp4` `.aac` `.wv` `.wvc` `.ape` `.dsf` `.dff` `.aif` `.aiff` `.aifc` `.caf`

- **CUE sheets** - a whole disc ripped into one file with a `.cue` next to it shows up as separate tracks.
- **Tags in WAV and AIFF** are read too, cover included.

## First start

- Choose the language, then connect to Wi-Fi so the date and time are set by themselves. You can skip the Wi-Fi step.
- If there is no microSD card in the player, a message tells you.

## Music library

> Scan the library from Settings > Music. You choose which folders of the card are scanned.

- **Main page** - All tracks, Albums, Artists, Album artists, Genres, Years, Favourites, Most played, Playlists and Browse. You can rearrange the tiles and hide the ones you don't use.
- **Browse** - go through the folders of the card as they are. The browser remembers the folder and scroll position it was left at, and the scroll of the folders above it, so going back up after a restart lands where you left that folder; with nothing remembered it opens the restored track's folder when **Remember track** is on, then `Music`, then the card root.
- **Search** across tracks, albums and artists.
- **Sorting** - by name (A-Z or Z-A), by date added (newest or oldest first) or by year.
- **A-Z bar** on the side when you scroll a long list.
- **Sorting works with every alphabet**, ignores upper and lower case and accents, and skips words like "The" at the start (you can turn that off).
- **Albums with the same name stay apart** when they belong to different artists or folders.
- **Multi-disc albums are one album** - names like "Album (CD1)" and "Album (CD2)", or CD01 / CD02 folders, are shown as one album with a heading for each disc.
- **Find tags online** - look up an album on MusicBrainz from its page or a track's menu and fix wrong or missing titles. The fixes are kept in Sonix's library (`sonix/tag_fixes.txt`); your music files are never changed, and *Original tags* undoes them. *(this port, since 2.1.2)* The same search shows the album cover from the Cover Art Archive; *Apply* takes tags and cover, *Cover only* just the cover. The cover is saved as `cover.jpg` in the album folder (an old `cover.jpg` is kept as `cover.old.jpg`).
- **Filter field** in the album and artist lists: type a few letters to keep only the matching rows.
- **Natural sort** - "Track 2" comes before "Track 10".
- **Split artists and genres** - a track with "A & B" or "A feat. B" shows up under both names. You choose the symbols that split them, and you can add names that must never be split.
- **Join albums** - tracks of the same album in the same folder become one album, even if the artists are different.
- **Detect changes** - new tracks are added by themselves when the player starts, when the microSD goes back in, after USB or after Wi-Fi transfer. It can also pick up tracks you retagged.
- **Check for new music** - pull down on the Music page, or use Settings > Music > Scan options, to run the same check right away. It asks first, adds the new tracks and takes out the deleted ones without scanning again, and says how many changed. The pull can be switched off on the same settings page.
- **Alternative album view** - the album opens with its big cover on top, with title, artist, genre and year, and the tracks underneath.
- **Album grid** - Albums, Artists, Album artists and Playlists, and the albums of an artist, a genre or a year, as a grid of covers, two, three or four to a line. An artist shows the cover of one of their albums, a playlist the cover of its first track.
- **Tapping an artist, a genre or a year** can open its albums instead of its tracks.
- **Show artist** under the title in the lists you choose.
- **Audio quality** under the title, off by default: any of the quality icon, the format in the colour the LED lights for its sample rate, and details: bit depth and sample rate for a lossless file (24/96), the bitrate for a lossy one (320 kbps). Music > Library > Audio quality.
- **Go to current track** - the lists open on what is playing.
- **Favourites** and **Most played** - the player counts how many times you listen to every track.
- **Star ratings** *(this port)* - rate a track from 1 to 5 stars from its menu. *Top rated* in Playlists lists the tracks with 4 or 5 stars, *All tracks* can be sorted by rating, and *Music > Library > Show ratings* puts the stars in the lists.
- **Listening statistics** *(this port)* - the *Statistics* tile on the Music page shows listening time and plays per week, month, year and all time, a chart by day, a calendar of the year, and top artists, albums, tracks and genres. It is all counted on the player.
- **Selection** - long press a track, album or artist to select more, then add them all to the queue, to the favourites or to a playlist, or remove them from a playlist.
- **Delete tracks** from the card, after asking (turn it on in the settings first).
- **Playlists** - create, rename, reorder and delete. You can back them up to the card as `.m3u` files that other players can read, and import `.m3u` playlists back, even when some files were moved.
- **Use card playlists** - the `.m3u` and `.m3u8` files in the card's `Playlists` folder become your playlists, so you can keep them on a computer and copy them over. They are read only on the player, and the songs must be listed with paths relative to the playlist file. The player's own playlists come back when you turn it off.

## Playback

- **Playback modes** - normal, stop after the current track, repeat all, repeat one, shuffle, and a continuous shuffle that deals a new order every round.
- **Play albums back to back** - when an album ends, the next one starts.
- **Play by folder** - when a folder ends, playback goes on with the next folder.
- **Add to queue** - as the next track or at the end.
- **Queue** - reorder it, select tracks in it, and see the **history** of what you played today, yesterday and before.
- **Gapless** - no silence between tracks of the same album, also over Bluetooth. Tracks must share sample rate, bit depth and channel count.
- **Crossfade** - overlap the last seconds of one track with the first seconds of the next, from 1 to 12 seconds. Two equal-power envelopes cross in the overlap, so the level stays even. The setting lives in Music settings > Playback options. It builds on gapless: turning crossfade on turns gapless on, and turning gapless off turns crossfade off. Both tracks must share sample rate, bit depth and channel count. DSD is excluded because DoP markers cannot be mixed, and Bluetooth streams are excluded because the A2DP link cannot mix two tracks. Either falls back to gapless. The control centre has no crossfade toggle; its Fade button still drives the sequential fade.
- **Fade** - the sequential version of the effect, from 1 to 10 seconds: the end of a track ramps down to silence and the start of the next ramps up. Crossfade takes precedence at a boundary it handles, so the two never ramp the same track end twice. With crossfade off, Fade works as before, with or without gapless.
- **ReplayGain** - off, by track or by album, read from the tags.
- **Remember track** - the queue and the position are still there after a restart. You can also open Now Playing straight away at startup.
- **Sleep timer** - set a time and the playback pauses by itself when it runs out. There is one for music, one for audiobooks and one for podcasts.
- **Auto sleep timer** - switch it on in Settings and pick a start and end time; music and audiobooks arm themselves every night in that window with a 30-minute stretch when no manual sleep duration is set (otherwise that configured duration is used), and a button press starts the countdown again. No manual sleep duration needs to be set, and a manual timer already counting is left alone.

## Now Playing

- The cover fills the top of the screen, with the same picture blurred behind the controls.
- **Three layouts** - Standard, Waveform (the progress bar becomes the waveform of the track) and Alternative.
- *(this port)* More players in *Settings > Music > Player style*: Square, Carousel, Glass, the Not a Thing turntable and cassette, Mosaic, and **Cover**, where the cover fills the whole screen (double tap plays or pauses, swipe up for a small control bar). With *Whole skin* on, a skin brings its own player.
- **Cover colour** - the buttons and the bar take the main colour of the cover.
- **Cover Flow** - swipe up from the bottom edge of the Music page to flip through your albums.
- **Queue**, **Details** (format, bitrate, size, ReplayGain and more) and **Show album** from the menu.
- **Chapters** and **speed** when an audiobook or a podcast is playing.
- *(this port)* **Level meter** - bars, two dials or a 10-band spectrum under the cover. *Settings > Music > Player style > Level meter.*

## Lyrics

- Swipe on the cover to show the lyrics. Synced lyrics follow the song line by line, and the screen stays on while you read them.
- Lyrics are read from a `.lrc` or `.txt` file with the same name as the track, or from the tags of the file.
- **Download from LRCLIB** - when a track has no lyrics, the player can look for them online and you pick the one you want (synced or text only). If Wi-Fi is off, it asks to turn it on and starts the search by itself.
- *(this port)* The search also asks NetEase Cloud Music and YouTube Music, and shows where each result comes from. If nothing is found you can change the title and artist and search again.

## Sound

- **Graphic EQ** - 10 bands, ±12 dB, with 10 presets (Flat, Rock, Pop, Jazz, Classical, Dance, Bass, Treble, Vocal, Acoustic) and as many of your own as you like.
- **Parametric EQ (PEQ)** - 10 bands, each with its own frequency, gain, Q and shape (peak, low shelf, high shelf, low pass, high pass), plus a preamp. The graph shows the real curve. Tap a number to type it on a keypad.
  > PEQ presets are `.txt` files in the `PEQ` folder of the card, in the Equalizer APO format.
- **AutoEq** - type the name of your headphones and the player downloads their correction over Wi-Fi.
- **MSEB** - the same sound tuning as the stock HiBy player, with 10 sliders (Temperature, Extended bass, Bass texture, Note thickness, Vocals, Female overtones, Male vocal, Female vocal, Instruments, Air).
- **Soundfield** - make the stereo image narrower (down to mono) or wider.
- **Crossfeed** - mixes a bit of each channel into the other, like speakers do.
- **Channel balance** and **Mono audio**.
- The EQ, PEQ and MSEB also work on radio, streaming and the USB DAC (not on DSD).
- **DAC settings** - 4 digital filters, DRE, NOS, high gain, and gain compensation for DSD.
- **DSD** - played natively, or converted to PCM when the output cannot take it (for example over Bluetooth).

## Volume and outputs

- **The same volume curve** as the stock player.
- **Remember volume** - one level for each output: 3.5 mm, 4.4 mm, USB-C and Bluetooth.
- **Volume limit** - a maximum volume for each output.
- **Volume steps** - how much one press of the volume key changes the volume, from 1 to 10 percent.
- **Line out** - the jack goes to a fixed level for an amplifier, and your volume comes back when you turn it off.
- **USB DAC** - connect the player to a computer and it becomes its sound card, from 32 kHz to 384 kHz. The switch on its page applies the equaliser, PEQ and MSEB to what the computer plays, and the buttons beside it open the equaliser and the PEQ. You can choose whether it charges at the same time.
- **USB audio out** - plug a USB DAC or USB-C headphones into the player.

## Streaming

> Streaming needs Wi-Fi.

- **Tidal** - sign in with the code on screen or the QR code. Low, High, CD and Hi-Res quality. Search, albums, artists, playlists, favourites, new releases, most streamed and recommended. You can add and remove favourites and manage your playlists from the player.
- **Qobuz** - sign in with your account. MP3 320, FLAC 16/44.1, 24/96 and 24/192. Search, albums, artists, playlists, favourites and new releases. You can add and remove favourites and manage your playlists from the player.
- **Radio** - thousands of stations by country, language or genre, plus search, favourites and recently played. MP3, AAC and FLAC stations.
  > **My stations** - write your own list in a `radio.txt` file in the root of the card, one station per line: `name, address`.
- **ListenBrainz** - scrobbles what you listen to to ListenBrainz with a user token. Without Wi-Fi the plays are kept and sent the next time the player connects.

- **Last.fm** - scrobbles to Last.fm with your own API key, typed on the player (a guide with a QR code shows how to get one) or put in `streaming-keys.ini` on the card.
  > The original Sonix Player for the R1 and R3 Pro II ships with Last.fm switched off; this port has it on.
- **Discover** *(this port)* - artists you do not have yet, picked from the artists you play most, or artists like the one playing. Tap one to play it on YouTube Music. No account needed.
  > To find similar artists, Discover sends the names of up to 8 of your most played artists (or the artist playing) to Deezer's public catalogue, `api.deezer.com`. The artist pictures come from Deezer's servers too. Nothing else is sent, and only when you open Discover.

## Podcasts

- **Search** and **Trending** from the Podcast Index catalogue, or add a podcast by its feed address.
- **Follow** up to 100 podcasts.
- **Download** episodes to the card, one at a time or many together, and listen to them without Wi-Fi.
- **Podcasts on the card** - your own podcasts are played too.
  > One folder per podcast inside the `Podcast` folder. Title, date and cover are read from the tags.
- **Continue listening** - every episode remembers where you stopped.
- **Heard and to hear** - filter the episodes and mark them as heard or not. An episode counts as heard when you stop in its last 30 seconds, 1 minute or 2 minutes (you choose).
- **Play next**, delete downloaded episodes, newest or oldest first.
- **Speed** and **stop at the end of the episode**.
- **Skip buttons** - choose how far back and forward they jump: 10, 30 or 60 seconds.
- **OPML** - import the podcasts you follow in another app, and export yours.
  > Put the `.opml` file in the root of the card or in the `Podcast` folder.

## Audiobooks

> Audiobooks go in the `Audiobooks` folder, in any subfolder. `Audiobooks/Author/Series/...` is used for the author and the series when the tags don't say.
>
> *(this port)* The folder is created if it is missing. An album folder anywhere else on the card can be listed as a book too: select albums and tap the book button, or choose *Album as audiobook* in a track's menu. Such albums then show only under Audiobooks (*Hide books from Music*).

- **Library, Series, Authors and Continue**, each sortable. Continue shows the books you started, with the finished ones one tap away.
- **A book can be one file or a whole folder** - an `.m4b`, an `.mp3` or any other file with chapters, or a folder of files (with `CD 1`, `Disc 2` subfolders too).
- **Chapters** are read from the file, and the position is remembered for every book.
- *(this port)* A **chapter line** in every player ("Chapter 3/12", tap for the list) with previous and next chapter buttons. Holding the on-screen arrows, or the player's side buttons, changes chapter.
- **Speed** from 0.5x to 2.0x without changing the pitch.
- **Skip buttons** - choose how far back and forward they jump: 10, 30 or 60 seconds. The same sizes are used when a physical skip button is held, or when the wired headset's hold code seeks.
- **Rewind after pause** by a few seconds, so you don't lose the thread.
- **Stop at the end of the chapter**.
- **Bookmarks** (up to 64 per book) and the **summary** from the tags.
- The progress bar shows the whole book or just the current chapter.

## E-books

> `.epub` files go in the `Ebook` folder.

- EPUB 2 and 3, with covers, pictures, headings, lists, quotes and the table of contents.
- Japanese books that are written vertically are shown vertically.
- Text size, line spacing, word spacing and margins.
- Three reading themes (Paper, Sepia, Night) and three page-turn animations.
- **Bookmarks** - double tap the top of a page. Up to 64 per book.
- **Reading bar** at the bottom with chapter, page, progress, battery and clock, each one optional.

## More

- **File manager** - browse the card, with an A-Z index and scrollbar in long lists, create folders, rename, move, copy and delete. Pictures and text files open right there.
- **Metronome** - 30 to 250 BPM, up to 7 beats per bar, and tap tempo.
- **Game Boy** (Gearboy) - plays Game Boy and Game Boy Color games, with their real names, save states, five palettes, shaders and color correction.
  > ROMs (`.gb`, `.gbc` or zipped `.zip`) can sit in any folder on the card: the whole card is searched. The boot ROMs (optional), `dmg_boot.bin` and `cgb_boot.bin`, are found anywhere too.
- **Flappy Bird**, with sounds.

## Wireless

- **Wi-Fi** - see the networks around you, connect, forget, and see the details of the one you are on. A network that does not broadcast its name is joined by typing the name and the password on the same page.
- **Bluetooth headphones and speakers** - pair, connect and forget. *(this port)* A paired car system is reconnected by itself, a stalled Bluetooth stream is restarted, and quick track changes no longer skip or cut the start of a song. The best codec your device supports is chosen by itself, and you can see the list. The volume can be synced with the headphones, and you can rename your paired devices.
- **AirPods** - battery for each earbud and the case, and noise control (off, noise cancellation, transparency, adaptive). You choose which modes the stem switches between.
- **Bluetooth receiver** - a phone or a computer connects to the player and plays through it, like a speaker. The codec and the quality of what comes in are shown.
- **AirPlay** - play from an iPhone, iPad or Mac on the player.
- **DLNA** - send music to the player from an app on your phone (needs a microSD card).
- **Wi-Fi transfer** - open `sonix-transfer.local` (or the address on screen) in a browser on the same Wi-Fi to upload files and folders, download, rename, move and delete, and see hidden files. Music stops while it is on.
- **SonixLink** - control the player from the SonixLink app on your phone, over Wi-Fi or Bluetooth: browse the library, the queue and the favourites, with covers.
- **USB storage** - with the player on, connect it to a computer or a phone with the cable and the microSD shows up as a drive. With Detect changes on, the library picks up the new music when you unplug it. *(this port)* On the AP80 Pro Max the player asks first, each time you plug in, because Sonix runs from the card.

## Control centre and status bar

- Pull down from the status bar (or tap it) to open the **Control centre**: what is playing, brightness, and buttons for Wi-Fi, Bluetooth, AirPlay, DLNA, SonixLink, Wi-Fi transfer, EQ, PEQ, MSEB, Fade, Gapless, Gain, Line out and the three sleep timers.
- Tap the title or the artist of what is playing to open **Now Playing**.
- Choose which buttons are shown and in what order.
- The status bar shows the clock and the battery, and can stay on in Now Playing too.

## Buttons and remotes

- **Remap buttons** - give each media and volume button another action.
- **Double click** - two quick presses of a button do the action you choose.
- **Skip buttons** - choose **Track change** (a short press changes track, holding seeks) or **Seek** (a short press seeks, holding repeats; on the R1, holding play rewinds). **Seek step** sets the music jump to 10, 30 or 60 seconds; books and podcasts use their own skip sizes.
- **In-line remote** - on wired headphones: one click play/pause, two clicks next chapter or track, three clicks previous, hold rewind, click then hold fast-forward. USB-C headphones with buttons work too.
- **Lock the buttons** with the screen off: volume down + power. The power button and the remote always work.
- **Keyboard** - twelve layouts (English, Italian, German, Spanish, French, Dutch, Polish, Brazilian Portuguese, Czech, Norwegian, Russian, Japanese), as a full keyboard or as a phone keypad (T9). Japanese types romaji as hiragana or katakana, has a ten-key kana pad (tap a key again, or flick it, for the next kana of its row) and offers kanji candidates for the hiragana before the caret.
- **Screenshots** - turn them on in Settings > Buttons, then press volume up + power, or hold previous + next together, to save the screen to the card. Only while the screen is on.

## Screen and appearance

- **Dark and light theme**, 36 ready-made accent colours (or any colour with the hue and saturation sliders), and a **dynamic tint** that colours the whole interface with the accent.
- **Text size** normal or large, **rounded corners**, battery percentage, and clock on the left, in the centre, on the right or hidden.
- **Brightness** down to 1%, **screen-off time**, **double tap to wake** (not on the AP80 Pro Max), and **rotate the screen** by 180°.
- **Screensaver** - shows the cover of what is playing, or pictures from the `Screensaver` folder. With the cover you can add a moving spectrum visualizer, Neon or LED (*Settings > Screen > Screensaver > Visualizer*).
  > Pictures must be JPEG (not progressive), portrait, and no larger than 480x720 on the R3 Pro II, 480x800 on the R1 or 360x640 on the AP80 Pro Max.
- **Boot logo** - the default one follows your theme and accent colour, or pick your own picture.
  > Put JPEG or PNG pictures in the `Bootlogo` folder. They are cropped to fill the screen.

## Power and battery

- **Standby** after the time you choose, and **auto power-off** when nothing is playing. Standby wait is a slider with preset times from 1 min up to 720 min (12 h), plus a **Custom** field for any minute in `1-720`.
- **Battery screen when off** - plug in the charger with the player off and you see the battery level. Press the power button to see it again, hold it to start the player.
- **Charge limit** - stop charging before 100% to make the battery last longer: at 80% on the R1, at about 85% on the AP80 Pro Max, or anywhere from 80% to 100% on the R3 Pro II. On the R1 and the AP80 Pro Max you can also limit the charging current to 500 mA.
- **Low battery** - a warning at 5%, and at 1% the player turns itself off with a 10 second countdown, also in standby.
- **LED** - on or off, and off in standby.
- *(this port)* **Power-off timer** - switch the player off after 15 minutes to 3 hours, even while music plays. *Settings > Power > Power-off timer.* Auto power-off when idle also has its own control-centre button.
- **Power menu** - slide to power off or restart.

## System

- **Date and time** - automatic over Wi-Fi (the time zone is found by itself) or set by hand, with 24-hour or AM/PM clock and daylight saving time.
- **Languages** - English, Italiano, Deutsch, Español, Français, Nederlands, Norsk, Polski, Português BR, Čeština, Russian, Українська, Chinese and Japanese. Titles in Korean, Thai and Arabic are shown too.
- **Firmware update** - over the internet with the full list of changes, or from a `.upt` file on the card. On the AP80 Pro Max this is **Update Sonix** instead: it updates Sonix from this repository's releases and leaves HiBy OS alone.
- **About** - device, serial number, card space and version.
- *(this port)* **SD card** - used and free space, file system and whether the card was removed safely. *Check card* finds space lost after a power cut and frees it; music stops for the minute it takes. Deeper damage has to be fixed on a computer. *Settings > System > SD card.*
- **Factory reset** - settings, Wi-Fi networks and Bluetooth devices are erased. The music on the card is not touched.
- **Developer options** - tap "Build number" five times in About: ADB, log to the microSD, database log, Bluetooth log, and running processes and memory.
