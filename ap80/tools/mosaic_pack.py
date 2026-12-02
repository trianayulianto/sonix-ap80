"""Builds the "Mosaic" icon pack: flat square colour tiles with a thin white
glyph, and thin white glyphs for the small icons.

Our own skin in the spirit of the tiled players and phones of the early 2010s:
the glyphs are Fluent UI System Icons (MIT, @fluentui/svg-icons), the colours
are our own palette, no artwork, logo or font of any of those products is used.

usage: python3 mosaic_pack.py <repo root> <@fluentui/svg-icons package/icons dir>
"""
import io, os, shutil, sys
import cairosvg
from PIL import Image

ROOT, FLUENT = sys.argv[1:3]
OUT = os.path.join(ROOT, "ap80/sdcard/sonix-resource-overlay/icons/Mosaic")

# Our palette. Flat, saturated, readable with white on top.
PINK, ORANGE, CYAN, VIOLET = "#E5337A", "#EE6A24", "#1597CF", "#7650CF"
TEAL, LIME, AMBER, RED = "#10A08E", "#6FA52B", "#DE9A12", "#D33A2E"
INDIGO, GRAPHITE, PLUM, SKY = "#3E55C4", "#4C5765", "#A5328D", "#2AA9DD"

# tile name -> (Fluent glyph, colour)
TILES = {
    "music": ("music_note_2", PINK),
    "all": ("music_note_1", ORANGE),
    "album": ("album", VIOLET),
    "artist": ("person", CYAN),
    "album_artist": ("people", TEAL),
    "genre": ("tag_multiple", PLUM),
    "year": ("calendar", AMBER),
    "favourites": ("heart", RED),
    "most-played": ("arrow_trending", LIME),
    "explorer": ("folder", INDIGO),
    "file-explorer": ("folder", INDIGO),
    "playlist": ("text_bullet_list", SKY),
    "streaming": ("cloud", ORANGE),
    "navidrome": ("server", INDIGO),
    "wireless": ("wifi_1", CYAN),
    "wifi-settings": ("wifi_1", CYAN),
    "bluetooth": ("bluetooth", INDIGO),
    "airplay": ("cast", VIOLET),
    "wifi-transfer": ("arrow_swap", TEAL),
    "sonixlink": ("link", PINK),
    "dlna": ("tv", AMBER),
    "tidal": ("sound_wave_circle", GRAPHITE),
    "ytmusic": ("play_circle", RED),
    "qobuz": ("headphones_sound_wave", SKY),
    "radio": ("live", ORANGE),
    "podcast": ("mic", PLUM),
    "lastfm": ("pulse", RED),
    "audiobooks": ("book_open_microphone", TEAL),
    "audiobook-library": ("library", TEAL),
    "audiobook-series": ("book_number", VIOLET),
    "audiobook-author": ("person", CYAN),
    "audiobook-continue": ("book_arrow_clockwise", ORANGE),
    "settings": ("settings", GRAPHITE),
    "more": ("grid_dots", LIME),
    "dac": ("speaker_usb", AMBER),
    "gearboy": ("games", LIME),
    "flappy-bird": ("airplane_take_off", SKY),
    "ebook": ("book_open", VIOLET),
    "metronome": ("timer", PLUM),
    "dac-icon-page": ("speaker_usb", AMBER),
    "sonixlink-icon-page": ("link", PINK),
    "bluetooth-receiver-icon-page": ("speaker_bluetooth", INDIGO),
}

# small icon -> Fluent glyph. Battery, Wi-Fi bars and the quality badges stay
# Sonix's own: they are drawn in pieces or carry text.
GLYPHS = {
    "chevron-left": "chevron_left", "chevron-right": "chevron_right",
    "chevron-up": "chevron_up", "chevron-down": "chevron_down",
    "check": "checkmark", "close": "dismiss", "x": "dismiss",
    "eye": "eye", "eye-off": "eye_off", "folder": "folder", "folder-open": "folder_open",
    "folder-root": "folder", "folder-new": "folder_add", "file": "document", "file-down": "arrow_download",
    "repeat": "arrow_repeat_all", "repeat-1": "arrow_repeat_1", "repeat-off": "arrow_repeat_all_off",
    "pencil": "edit", "play": "play", "pause": "pause", "stop": "stop",
    "play-status": "play", "pause-status": "pause",
    "skip-back": "previous", "skip-forward": "next",
    "music-note": "music_note_1", "music-2": "music_note_2", "headphones": "headphones",
    "volume": "speaker_2", "volume-1": "speaker_1", "volume-2": "speaker_2",
    "power-off": "power", "reboot": "arrow_clockwise", "artist": "person", "album": "album",
    "list-a-z": "text_sort_ascending", "list-z-a": "text_sort_descending",
    "history": "history", "ellipsis-vertical": "more_vertical", "circle-play": "play_circle",
    "list-music": "text_bullet_list", "list-plus": "add_circle", "star-plus": "star_add",
    "star-x": "star_dismiss", "search": "search", "bluetooth": "bluetooth",
    "sun": "weather_sunny", "shift": "keyboard_shift", "caps-lock": "keyboard_shift_uppercase",
    "delete": "backspace", "equalizer": "options", "trash": "delete",
    "plus": "add", "minus": "subtract", "import": "arrow_import", "reset": "arrow_reset",
    "circle-check": "checkmark_circle", "circle-alert": "error_circle", "sd-card": "storage",
    "arrow-down-to-line": "arrow_download", "shuffle": "arrow_shuffle", "arrow-down-up": "arrow_sort",
    "star": "star", "heart": "heart", "refresh": "arrow_sync", "zap": "flash", "zap-off": "flash_off",
    "log-out": "sign_out", "save-state": "save", "load-state": "arrow_counterclockwise",
    "prev_10": "skip_back_10", "next_10": "skip_forward_10", "next_30": "skip_forward_30",
    "font-settings": "text_font", "book-theme": "paint_brush", "bookmark": "bookmark",
    "bookmark-check": "bookmark_multiple", "play-speed": "top_speed", "podcast-list": "mic",
    "radio-player": "live", "files-music": "music_note_2", "files-image": "image",
    "files-text": "text_description", "files-book": "book", "files-gamepad": "games",
    "grip-horizontal": "re_order_dots_horizontal", "move-vertical": "arrows_bidirectional",
    "now-playing": "music_note_2", "usb-audio-out": "speaker_usb", "wifi": "wifi_1",
    "wifi-off": "wifi_off", "control-center-line": "line_horizontal_1", "chapter": "book_number",
    "sleep-timer-music": "sleep", "sleep-timer-audiobook": "sleep", "sleep-timer-podcast": "sleep",
    # Only the text look's player draws these (no built-in icon has the name).
    "arrow-left": "arrow_left", "mic": "mic", "heart-filled": "heart:filled",
}

TILE_PX, GLYPH_PX = 160, 96


def fluent_svg(name, weight="regular"):
    p = os.path.join(FLUENT, f"{name}_24_{weight}.svg")
    svg = open(p).read()
    # Fluent paths carry no fill: black by default. White, as every pack.
    return svg.replace("<svg ", '<svg fill="#ffffff" ', 1)


def render(svg, px):
    png = cairosvg.svg2png(bytestring=svg.encode(), output_width=px, output_height=px)
    return Image.open(io.BytesIO(png)).convert("RGBA")


def hex_rgb(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


def tile(glyph, colour):
    # A flat square to the edge (Sonix's flat tiles fill the rest of the cell
    # with this colour, so the corners must be the plate), glyph at 42 %.
    im = Image.new("RGBA", (TILE_PX, TILE_PX), hex_rgb(colour) + (255,))
    g = int(TILE_PX * 0.42)
    gl = render(fluent_svg(glyph), g)
    off = (TILE_PX - g) // 2
    im.alpha_composite(gl, (off, off))
    return im


def main():
    os.makedirs(os.path.join(OUT, "tiles"), exist_ok=True)
    n = 0
    for name, (glyph, colour) in TILES.items():
        tile(glyph, colour).save(os.path.join(OUT, "tiles", name + ".png"), optimize=True)
        n += 1
    for name, glyph in GLYPHS.items():
        glyph, _, weight = glyph.partition(":")
        render(fluent_svg(glyph, weight or "regular"), GLYPH_PX).save(os.path.join(OUT, name + ".png"), optimize=True)
        n += 1
    with open(os.path.join(OUT, "LICENSE.txt"), "w") as f:
        f.write(
            "Mosaic pack for Sonix, made for this AP80 port (ap80/tools/mosaic_pack.py).\n"
            "Glyphs from Fluent UI System Icons (@fluentui/svg-icons),\n"
            "https://github.com/microsoft/fluentui-system-icons\n"
            "MIT License, Copyright (c) 2020 Microsoft Corporation.\n"
            "Tile colours and layout are our own.\n\n"
            "Permission is hereby granted, free of charge, to any person obtaining a copy of this software and\n"
            "associated documentation files (the \"Software\"), to deal in the Software without restriction,\n"
            "including without limitation the rights to use, copy, modify, merge, publish, distribute,\n"
            "sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is\n"
            "furnished to do so, subject to the following conditions:\n\n"
            "The above copyright notice and this permission notice shall be included in all copies or\n"
            "substantial portions of the Software.\n\n"
            "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING\n"
            "BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND\n"
            "NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,\n"
            "DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,\n"
            "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.\n")
    print(f"{n} pictures in {OUT}")


main()
