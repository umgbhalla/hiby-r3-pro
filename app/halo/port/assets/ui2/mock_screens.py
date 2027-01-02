"""The 360 x 480 screens of the player, one function each. Names, songs and covers are invented."""
import numpy as np

import mock_covers
from mock_base import BAR, H, NP_N, NP_Y, ROW, W, song_art

SCREENS = {}


def screen(fn):
    SCREENS[fn.__name__] = fn
    return fn


# --- Home -------------------------------------------------------------------------------------------------------
HOME = [[("music", "Music"), ("now_playing", "Now Playing"), ("playlists", "Playlists"), ("folders", "Folders"), ("equalizer", "Equalizer"), ("settings", "Settings")],
        [("favourites", "Favourites"), ("recently", "Recent"), ("search", "Search"), ("bluetooth", "Bluetooth"), ("wifi", "Wi-Fi"), ("usb", "USB")]]
HOME_X, HOME_Y = (101, 259), (90, 232, 374)                   # middles of the discs


def home(s, shifts, page, pressed=None):
    s.pic("wall_graphite", 0, 0)
    for p, dx in enumerate(shifts):
        if dx is None:
            continue
        for i in range(6):
            n, t = HOME[p][i]
            cx, cy = HOME_X[i % 2] + dx, HOME_Y[i // 2]
            if cx + 70 <= 0 or cx - 70 >= W:
                continue
            s.pic("icon_" + n, cx - 70, cy - 62, .76 if pressed == i else 1.)
            label(s, t, cx, cy + 74)
            if dx == 0 and p == page:
                s.touch(t, (20, 180)[i % 2], (44, 166, 308)[i // 2], 160, (122, 142, 142)[i // 2], "tap: open")
    s.bar(dark=True, back=False, fill=False, home=True)
    for d in range(2):
        s.pic("dot_on" if d == page else "dot_off", 180 - 14 + d * 16, 461)


def label(s, t, cx, y):
    """Icon label. It may hang over the screen edge while a page slides."""
    w = s.width(t, "label")
    if cx - w / 2 < 0 or cx + w / 2 > W:
        keep = s.low[:]
        s.text(t, cx, y, "label", "c", maxw=400)
        s.low = keep
    else:
        s.text(t, cx, y, "label", "c", maxw=156)


@screen
def home_1(s):
    home(s, (0, None), 0)
    s.touch("Page", 0, 450, W, 30, "swipe anywhere: next page")


@screen
def home_2(s):
    home(s, (None, 0), 1)
    s.touch("Page", 0, 450, W, 30, "swipe anywhere: next page")


@screen
def home_swipe_half(s):
    home(s, (-180, 180), 0)
    s.touch("Page", 0, 44, W, 436, "icons and labels follow the finger; wallpaper, time, battery and dots stay")


@screen
def home_pressed(s):
    home(s, (0, None), 0, pressed=0)


# --- lists ---------------------------------------------------------------------------------------------------------
STRIP_HELP = "drag: letter tile; lift: the list jumps"


@screen
def music_menu(s):
    items = [("now_playing", "Now Playing", "Cranes, Night Ferry"), ("playlists", "Playlists", ""), ("artists", "Artists", ""), ("albums", "Albums", ""),
             ("songs", "Songs", ""), ("genres", "Genres", ""), ("folders", "Folders", "")]
    for i in s.rows(7):
        n, t, d = items[i]
        y, on = BAR + i * ROW, i == 3
        if on:
            s.loud("pressed row")
            s.tile("row_selected", 0, y, W, ROW)
        else:
            s.white_row(y)
        tx = 16 if i == 0 else 60                      # Now Playing row: no sign at the left
        if i != 0:
            s.pic("list_" + n + ("_sel" if on else ""), 12, y + 14)
        s.text(t, tx, y + (27 if d else 39), "row_sel" if on else "row", maxw=250 + (44 if i == 0 else 0))
        if d:
            s.text(d, tx, y + 50, "sub", maxw=250 + (44 if i == 0 else 0))
            s.pic("mark_playing", 328, y + 20)
        else:
            s.pic("row_arrow_sel" if on else "row_arrow", 334, y + 22)
        s.touch("Row: " + t, 0, y, W, ROW, "tap: open")
    s.also("pictures of rows 1 to 7: Now Playing has no left sign; " + ", ".join("list_" + n for n, _, _ in items[1:]))
    s.also("rows 8 to 11, below the edge: Album Artists (list_album_artists), Favourites (list_favourites), Recently Played (list_recently), Recently Added (list_recently)")
    s.bar("Music")
    s.under_bar()


def strip(s):
    s.pic("index_strip", 336, BAR)
    s.touch("Letter strip", 328, BAR, 32, 448, STRIP_HELP)


def cover_list(s, title, items, top=None, playing=None):
    y = BAR
    if top:
        s.white_row(y, True)
        s.pic(top[0], 14, y + 14)
        s.text(top[1], 76, y + 27, "row", maxw=240)
        s.text(top[2], 76, y + 50, "sub", maxw=240)
        s.touch("Row: " + top[1], 0, y, 328, ROW, "tap: open")
        y += ROW
    for i in s.rows((H - y) // ROW):
        c, t, d = items[i]
        yy, on = y + i * ROW, playing == i
        s.white_row(yy, True)
        s.thumb(c, yy)
        s.text(t, 76, yy + 27, "row", maxw=222 if on else 246)
        s.text(d, 76, yy + 50, "sub", maxw=222 if on else 246)
        if on:
            s.loud("the row that plays")
            s.pic("mark_playing", 304, yy + 20)
        s.touch("Row: " + t, 0, yy, 328, ROW, "tap: open; hold 0.5 s: row menu")
    strip(s)
    s.bar(title)
    s.under_bar()


@screen
def artists(s):
    cover_list(s, "Artists", [("amber_hour", "Copper & Pine", "3 albums, 31 songs"), ("static_bloom", "Hana Reyes", "1 album, 9 songs"), ("glass_gardens", "Ivory Static", "2 albums, 24 songs"),
                              ("low_tide", "Juno Vale", "4 albums, 46 songs"), ("slow_train", "The Lanterns", "2 albums, 19 songs"), ("paper_birds", "Marlow Finch", "5 albums, 58 songs"), ("harbour", "Night Ferry", "3 albums, 33 songs")], playing=6)


ALBUMS = [("amber_hour", "Amber Hour", "Copper & Pine"), ("glass_gardens", "Glass Gardens", "Ivory Static"), ("harbour", "Harbour Lights", "Night Ferry"), ("low_tide", "Low Tide", "Juno Vale"),
          ("north_window", "North Window and Other Rooms", "Marlow Finch"), ("paper_birds", "Paper Birds", "Marlow Finch"), ("slow_train", "Slow Train", "The Lanterns")]


@screen
def albums(s):
    cover_list(s, "Albums", ALBUMS, ("list_songs", "All Songs", "412 songs"), playing=2)


@screen
def album_page(s):
    s.tile("page_empty", 0, 32, W, 448)
    s.nine("cover_shadow_light", 8, 42, 136, 136)
    s.cover("harbour", 16, 50, 120)
    s.text("Harbour Lights", 150, 70, "row", maxw=202)
    s.text("Night Ferry", 150, 92, "sub", maxw=202)
    s.text("2019, 11 songs", 150, 112, "sub", maxw=202)
    s.button("btn_small", 150, 128, 96, "Play", "button_dark", 42)
    s.button("btn_small", 254, 128, 98, "Shuffle", "button_dark", 42)
    s.touch("Play", 146, 122, 104, 62, "tap: play from song 1")
    s.touch("Shuffle", 250, 122, 110, 62, "tap: play all, mixed")
    s.rect(0, 187, W, 1, "B9BDC2")
    for i in s.rows(5):
        t, d = (("Cranes", "4:12"), ("Harbour Lights", "3:38"), ("Last Boat Home", "5:04"), ("Salt on the Glass", "3:51"), ("Signal Fires", "4:27"))[i]
        y = 188 + i * ROW
        s.white_row(y)
        s.text(str(i + 1), 34, y + 39, "sub", "r", maxw=30, edge=True)
        s.text(t, 48, y + 39, "row", maxw=216, edge=True)
        s.text(d, 344, y + 39, "dur", "r", maxw=52, edge=True)
        if i == 0:
            s.loud("the row that plays")
            s.pic("mark_playing", 270, y + 20)
        if H - y >= 44:
            s.touch("Row: " + t, 0, y, W, min(ROW, H - y), "tap: play from this song; hold 0.5 s: row menu")
    s.bar("Album")
    s.under_bar()


SONGS = [("Aerial Lines", "Ivory Static"), ("All the Small Hours", "Copper & Pine"), ("Amber Hour", "Copper & Pine"), ("Bright Water", "Juno Vale"), ("Cranes", "Night Ferry"), ("Every Window in the Street Was Lit", "Hana Reyes")]


def song_list(s):
    s.white_row(BAR, True)
    s.text("Shuffle", 16, BAR + 39, "row", maxw=250)
    s.pic("list_shuffle", 292, BAR + 14)
    s.touch("Row: Shuffle", 0, BAR, 328, ROW, "tap: play all, mixed")
    for i in s.rows(6):
        y, on = 96 + i * ROW, i == 4
        s.white_row(y, True)
        s.text(SONGS[i][0], 16, y + 27, "row", maxw=282 if on else 306)
        s.text(SONGS[i][1], 16, y + 50, "sub", maxw=282 if on else 306)
        if on:
            s.loud("the row that plays")
            s.pic("mark_playing", 304, y + 20)
        s.touch("Row: " + SONGS[i][0], 0, y, 328, ROW, "tap: play; hold 0.5 s: row menu")
    strip(s)
    s.bar("Songs")
    s.under_bar()


@screen
def songs(s):
    song_list(s)


@screen
def songs_index(s):
    with s.part_of("everything from songs"):
        song_list(s)
    s.pic("index_tile", 106, 182)
    s.text("H", 180, 279, "tile", "c")


@screen
def playlist_edit(s):
    """Playlist pulled down and in edit mode."""
    s.tile("strip_tool", 0, BAR, W, 52)
    s.button("tool_slate", 8, 39, 100, "Add", h=40)
    s.button("tool_blue", 252, 39, 100, "Done", h=40)
    s.touch("Add", 0, 32, 120, 52, "tap: pick songs, each with a blue plus")
    s.touch("Done", 240, 32, 120, 52, "tap: ends the edit mode")
    items = [("Cranes", "Night Ferry"), ("Bright Water", "Juno Vale"), ("Folded Wings", "Marlow Finch"), ("Window Seat", "The Lanterns"), ("Rain Song", "Odd Weather"), ("Aerial Lines", "Ivory Static"), ("Slow Train", "The Lanterns")]
    for i in s.rows(7):
        y = 84 + i * ROW
        s.white_row(y)
        s.pic("sign_minus", 10, y + 16)
        if H - y < 20:
            continue
        s.text(items[i][0], 54, y + 27, "row", maxw=170 if i == 1 else 250)
        s.text(items[i][1], 54, y + 50, "sub", maxw=170 if i == 1 else 250)
        if i == 1:
            s.loud("after a tap on its minus")
            s.button("tool_red", 264, y + 12, 88, "Delete", h=40)
            s.touch("Delete", 256, y, 104, ROW, "tap: takes the song out of the list")
        else:
            s.pic("sign_grip", 320, y + 16)
        if H - y >= 44:
            s.touch("Minus: %d" % i, 0, y, 52, min(ROW, H - y), "tap: the Delete button comes in")
            if i != 1:
                s.touch("Grip: %d" % i, 308, y, 52, min(ROW, H - y), "drag: move the row")
    s.bar("Evening Walk")
    s.under_bar()


# --- now playing ---------------------------------------------------------------------------------------------------
AMBER = ("Copper & Pine", "Amber Hour", "Amber Hour")
NIGHT = ("Night Ferry", "Cranes", "Harbour Lights")


def np_art(s, song):
    if ("np", song) not in s.covers:
        cov = s.art["cover_312"] if song == "none" else mock_covers.cover(song, NP_N, s.bold, s.regular)
        s.covers["np", song] = song_art(cov)
    s.art.update(s.covers["np", song])


def np_base(s, song="amber_hour", lines=AMBER, vol=.55, paused=False, dark=False):
    np_art(s, song)
    s.pic("np_back", 0, 32)
    if dark:
        s.pic("np_dark", 0, NP_Y)
    s.text(lines[1], 180, 52, "np_title", "c", maxw=328)
    s.text(" – ".join(filter(None, (lines[0], lines[2]))), 180, 70, "np_sub", "c", maxw=328)
    for n, x in (("previous", 60), ("play" if paused else "pause", 180), ("next", 300)):
        s.pic("sym_" + n, x - 28, 385)
    s.touch("Previous", 0, 388, 120, 48, "tap: start of the song, again: song before; hold: rewind")
    s.touch("Play or pause", 120, 388, 120, 48, "tap")
    s.touch("Next", 240, 388, 120, 48, "tap: next song; hold: fast forward")
    s.pic("sym_speaker_0", 8, 442)
    s.pic("sym_speaker_3", 320, 442)
    x0, w = 48, 264
    s.nine("track_dark", x0, 452, w, 12)
    k = int(round(x0 + 15 + (w - 30) * vol))
    s.nine("track_fill_white", x0, 452, k - x0 + 4, 12)
    s.pic("knob", k - 19, 440)
    s.touch("Volume", 0, 436, W, 44, "drag: volume. A tap on the line does not jump")


@screen
def now_playing(s):
    np_base(s)
    s.bar(dark=True)
    s.touch("Cover", 0, 76, W, 312, "tap: controls; swipe right: back")


@screen
def now_playing_night(s):
    np_base(s, "harbour", NIGHT)
    s.bar(dark=True)


@screen
def now_playing_controls(s, song="amber_hour", lines=AMBER):
    with s.part_of("everything from now_playing"):
        np_base(s, song, lines)
    s.pic("np_overlay", 0, 76)
    s.tile("bar_shadow", 0, 200, W, 6)
    s.text("1 of 11", 180, 96, "np_time", "c")
    s.text("1:12", 58, 128, "np_time", "r", maxw=46)
    s.text("-3:00", 302, 128, "np_time", "l", maxw=50)
    s.nine("track_dark", 66, 117, 228, 12)
    k = 66 + int(228 * .29)
    s.nine("track_fill", 66, 117, k - 66 + 4, 12)
    s.pic("knob_small", k - 13, 110)
    for i, n in enumerate(("repeat", "shuffle_on", "heart_on", "lyrics", "list")):
        s.pic("sym_" + n, 36 + 72 * i - 20, 152)
        s.touch(("Repeat", "Shuffle", "Favourite", "Lyrics", "Queue")[i], 72 * i, 148, 72, 52, ("tap: off, all, one", "tap: on or off", "tap: on or off", "tap: words over the cover", "tap: queue slides in")[i])
    s.touch("Scrubber", 0, 102, W, 46, "drag the knob; finger lower: finer steps")
    s.touch("Cover", 0, 200, W, 188, "tap: hide the controls")
    s.bar(dark=True)


@screen
def now_playing_bright(s):
    """A hard black and white cover and a title that is too long: the words must still read."""
    now_playing_controls(s, "undertow", ("Odd Weather", "The Long Way Round the Lighthouse and Back", "Undertow"))


@screen
def now_playing_no_cover(s):
    np_base(s, "none", ("Unknown Artist", "Track 07", ""), paused=True)
    s.bar(dark=True, play=False)
    s.touch("Cover", 0, 76, W, 312, "as now_playing")


@screen
def lyrics(s):
    with s.part_of("everything from now_playing, then np_dark over the cover"):
        np_base(s, "harbour", NIGHT, dark=True)
    words = ("The cranes are asleep", "and the tide has gone grey", "I counted the harbour lights", "all along the bay", "One for the sailors", "two for the rain", "three for the last boat home")
    s._log("picture", "np_dark", 0, NP_Y, W, NP_N)
    for i, t in enumerate(words):
        s.quiet, s.note = i not in (0, 2), "the line being sung" if i == 2 else "each line, +42 px"
        s.text(t, 180, 113 + 42 * i, "lyric_on" if i == 2 else "lyric", "c", maxw=328)
    s.quiet, s.note = False, ""
    s.bar(dark=True)
    s.touch("Words", 0, 76, W, 312, "drag: scroll; tap: the controls come back")


@screen
def queue(s):
    np_art(s, "harbour")
    rows = [("harbour", "Cranes", "Night Ferry", "4:12"), ("harbour", "Last Boat Home", "Night Ferry", "5:04"), ("low_tide", "Bright Water", "Juno Vale", "3:20"),
            ("glass_gardens", "Aerial Lines", "Ivory Static", "3:34"), ("paper_birds", "Folded Wings", "Marlow Finch", "2:58"), ("slow_train", "Window Seat", "The Lanterns", "4:41"), ("tin_roof", "Rain Song", "Odd Weather", "3:09")]
    for i in s.rows(7):
        c, t, d, m = rows[i]
        y = 76 + i * ROW
        s.tile("row_dark", 0, y, W, ROW)
        s.cover(c, 0, y, 64)
        s.rect(0, y + 63, 64, 1, "0B0C0D")
        if H - y < 30:                                      # only its first rows are in sight
            continue
        s.text(t, 76, y + 27, "row_dark", maxw=192 if i == 0 else 216)
        s.text(d, 76, y + 50, "sub_dark", maxw=216)
        s.text(m, 348, y + 39, "dur_dark", "r", maxw=48)
        if i == 0:
            s.pic("mark_playing_dark", 272, y + 20)
        s.touch("Row: " + t, 0, y, W, ROW, "tap: jump to this song; hold 0.5 s: row menu")
    s.crop("np_back", 0, 32, 0, 0, W, 44, "the title panel of Now Playing")
    s.text("Queue", 180, 52, "np_title", "c")
    s.text("7 songs, 26 min", 180, 70, "np_sub", "c")
    s.tile("bar_shadow", 0, 76, W, 6)
    s.touch("Queue head", 80, 44, 200, 32, "nothing; pull the list down: Edit and Clear")
    s.bar(dark=True)


def behind(s, fn, name):
    fn(s)
    del s.log[:], s.hits[:]
    s._log("part", "the page that was open (here: %s)" % name, 0, 0, W, 0)


@screen
def volume(s):
    behind(s, albums, "albums")
    s.pic("volume_panel", 82, 142)
    s.pic("big_speaker_2", 134, 172)
    s.nine("track_dark", 107, 284, 146, 12)
    s.nine("track_fill_white", 107, 284, 88, 12)
    s.touch("Panel", 98, 158, 164, 164, "none: gone 2 s after the last press of a volume key")


@screen
def toast(s):
    behind(s, song_list, "songs")
    w = 40 + s.width("Added to queue", "button")
    x = 180 - w // 2
    s.nine("toast", 56, 388, 248, 80)
    s.pic("toast_check", x - 4, 412)
    s.text("Added to queue", x + 36, 434, "button", maxw=170)
    s.touch("Toast", 72, 404, 216, 48, "none: gone after 2 s, the list below stays usable")


# --- sheets that come from the bottom ------------------------------------------------------------------------------------
def sheet(s, title, rows, pick=None, off=()):
    y = H - 64 - 56 * len(rows) - 44
    s.dim(.395)
    s.grad(0, y, W, 44, "4A4D52", "26282B")
    s.rect(0, y, W, 1, "FFFFFF", .30)
    s.text(title, 180, y + 28, "button", "c", maxw=320)
    for i in s.rows(len(rows), 56):
        yy = y + 44 + 56 * i
        s.tile("sheet_row", 0, yy, W, 56)
        gone = i in off
        s.text(rows[i], 20, yy + 35, "row_off" if gone else "row_blue" if i == pick else "row", maxw=270)
        if i == pick:
            s.pic("check_blue", 322, yy + 16)
        s.touch("Row: " + rows[i], 0, yy, W, 56, "tap" if not gone else "nothing: not plugged in")
    s.grad(0, H - 64, W, 64, "2C2E31", "0E0F10")
    s.button("btn_black", 16, H - 56, 328, "Cancel")
    s.touch("Cancel", 0, H - 64, W, 64, "tap, or a tap above the sheet: closes")


@screen
def row_menu(s):
    behind(s, song_list, "songs")
    sheet(s, "All the Small Hours", ("Play Next", "Add to Queue", "Add to Playlist", "Favourite", "Go to Album", "Song Info"))


@screen
def output_sheet(s):
    behind(s, now_playing, "now_playing")
    sheet(s, "Play On", ("Headphones", "Balanced 2.5 mm", "Line Out", "USB DAC", "Night Drive"), pick=0, off=(1, 3))


# --- settings ------------------------------------------------------------------------------------------------------------------
def setting(s, y, t, d, end="chevron", last=False, st="row", on=True, does=None):
    room = {"chevron": 318, "switch": 268, "check": 312, "go": 300, "": 340, "net": 252}[end] - 20
    s.text(t, 20, y + (27 if d else 39), st, maxw=room)
    if d:
        s.text(d, 20, y + 50, "sub", maxw=room)
    if end == "chevron":
        s.pic("row_arrow", 328, y + 22)
    elif end == "switch":
        s.pic("switch_on" if on else "switch_off", 280, y + 14)
        s.text("ON" if on else "OFF", 300 if on else 321, y + 36, "switch_on" if on else "switch_off", "c", maxw=40)
    elif end == "check":
        s.pic("check_blue", 318, y + 20)
    elif end == "go":
        s.pic("go_blue", 308, y + 14)
    if not last:
        s.card_line(y)
    s.touch("Row: " + t, 8, y, 344 if end != "go" else 288, ROW, does or {"switch": "tap: turn on or off", "chevron": "tap: open", "": "nothing"}.get(end, "tap: choose"))


def group(s, y, rows):
    """A card of rows: (title, second line, end, ...)."""
    s.card(y, len(rows))
    for i in s.rows(len(rows)):
        r = rows[i]
        setting(s, y + i * ROW, r[0], r[1], r[2] if len(r) > 2 else "chevron", last=i == len(rows) - 1, **(r[3] if len(r) > 3 else {}))


@screen
def settings(s):
    s.tile("page_stripes", 0, BAR, W, 448)
    group(s, 40, [("Bluetooth", "Night Drive"), ("Wi-Fi", "Off")])
    group(s, 179, [("Sound", ""), ("Screen and Sleep", ""), ("Library", "412 songs, 38 GB free"), ("General", "")])
    s.card(446, 1)
    s.text("Switch Off", 180, 446 + 27, "row", "c")
    s.touch("Switch off", 8, 446, 344, 34, "tap: asks first; the rest of the 64 px row is below the edge")
    s.bar("Settings")
    s.under_bar()


@screen
def sound(s):
    """Template: link rows and switch rows."""
    s.tile("page_stripes", 0, BAR, W, 448)
    group(s, 40, [("Equalizer", "Custom"), ("Digital Filter", "Slow, low latency"), ("Gain", "Low")])
    group(s, 243, [("Volume Limit", "70 %"), ("Balance", "Middle"), ("Gapless", "", "switch")])
    s.card(446, 1)
    s.text("Replay Gain", 20, 446 + 27, "row", maxw=298)
    s.touch("Replay gain", 8, 446, 344, 34, "tap: open; the rest of the row is below the edge")
    s.bar("Sound")
    s.under_bar()


@screen
def choice_page(s):
    """Template: one of several."""
    s.tile("page_stripes", 0, BAR, W, 448)
    it = [("Fast, low latency", "check", "row_blue"), ("Fast, phase corrected", "", "row"), ("Slow, low latency", "", "row"), ("Slow, phase corrected", "", "row")]
    group(s, 40, [(t, "", e, dict(st=st, does="tap: takes effect at once, the page stays")) for t, e, st in it])
    foot(s, ("Changes how the converter rounds off sharp", "sounds. Most people hear no difference."), 324)
    s.bar("Digital Filter")
    s.under_bar()


@screen
def slider_page(s):
    """Template: a value on a line."""
    s.tile("page_stripes", 0, BAR, W, 448)
    s.head("Brightness", 62)
    s.card(73, 1)
    s.pic("sign_sun_small", 16, 89)
    s.pic("sign_sun_big", 312, 89)
    s.nine("track_light", 56, 99, 248, 12)
    k = 56 + 15 + int(218 * .7)
    s.nine("track_fill", 56, 99, k - 56 + 4, 12)
    s.pic("knob", k - 19, 87)
    s.touch("Slider", 8, 73, 344, 64, "drag: moves the knob. A tap does not jump")
    s.head("When nobody touches it", 166)
    group(s, 177, [("Screen Off", "After 30 seconds"), ("Player Off", "After 5 minutes idle")])
    group(s, 316, [("Sleep Timer", "Off")])
    s.bar("Screen and Sleep")
    s.under_bar()


@screen
def info_page(s):
    """Template: facts to read, label with its value below."""
    s.tile("page_stripes", 0, BAR, W, 448)
    s.head("Memory card", 62)
    s.card(73, 3)
    s.nine("meter", 20, 97, 320, 16)
    s.nine("meter_fill", 20, 97, 226, 16)
    s.card_line(73)
    group_lines = [("Free", "38 GB of 128 GB"), ("Music", "412 songs, 86 GB")]
    for i in s.rows(2):
        setting(s, 137 + i * ROW, group_lines[i][0], group_lines[i][1], "", last=i == 1)
    group(s, 276, [("Automatic Scan", "", "switch")])
    s.button("btn_slate", 8, 352, 168, "Scan Now")
    s.button("btn_slate", 184, 352, 168, "Eject Card")
    s.touch("Scan now", 4, 346, 176, 60, "tap: scan")
    s.touch("Eject", 180, 346, 176, 60, "tap: stops music from the card, then ejects it")
    foot(s, ("Last scan: today, 9:12",), 426)
    s.bar("Library")
    s.under_bar()


@screen
def dialog_switch_off(s):
    behind(s, settings, "settings")
    s.dim(.395)
    s.nine("dialog", 22, 141, 316, 200)
    s.text("Switch off?", 180, 205, "dialog", "c", maxw=256)
    s.text("The music stops and the", 180, 230, "dialog_s", "c", maxw=256)
    s.text("player turns off.", 180, 249, "dialog_s", "c", maxw=256)
    s.button("btn_navy", 46, 269, 130, "Cancel")
    s.button("btn_red", 184, 269, 130, "Switch Off")
    s.touch("Cancel", 38, 263, 142, 60, "tap: closes with a fade")
    s.touch("Switch off", 180, 263, 142, 60, "tap: off. A tap outside the box does nothing")


@screen
def battery_low(s):
    behind(s, albums, "albums")
    s.dim(.395)
    s.nine("dialog", 22, 150, 316, 184)
    s.text("10 % battery left", 180, 214, "dialog", "c", maxw=256)
    s.text("Please charge the player soon.", 180, 239, "dialog_s", "c", maxw=256)
    s.button("btn_navy", 46, 262, 268, "OK")
    s.touch("OK", 38, 256, 284, 60, "tap, any key, or 8 s: closes")


EQ = [("31", 5), ("62", 4), ("125", 2), ("250", 0), ("500", -2), ("1k", -1), ("2k", 1), ("4k", 3), ("8k", 4), ("16k", 3)]


def equalizer_page(s, drag=None):
    s.tile("page_cloth", 0, BAR, W, 448)
    s.nine("card_dark", 0, 34, 360, 80)
    s.text("Equalizer", 22, 69, "row_dark", maxw=240)
    if drag is None:
        s.text("Custom", 22, 92, "sub_dark", maxw=240)
    else:
        hz = EQ[drag][0].replace("k", " k") + ("Hz" if "k" in EQ[drag][0] else " Hz")
        s.text("%s   %+.1f dB" % (hz, EQ[drag][1] + .5), 22, 93, "row_dark", maxw=240)
    s.pic("switch_on", 278, 56)
    s.text("ON", 298, 78, "switch_on", "c", maxw=40)
    s.touch("Equalizer", 8, 44, 344, 62, "tap: on or off")
    s.nine("well", 6, 116, 348, 292)
    top, mid = 146, 258                                      # +12 dB at 146, 0 at 258, -12 at 370
    for db in (12, 6, 0, -6, -12):
        y = int(mid - db * 112 / 12)
        s.rect(42, y, 306, 1, "FFFFFF", .22 if db == 0 else .09)
        if db % 12 == 0:
            s.text("%+d" % db if db else "0", 38, y + 5, "scale", "r", maxw=30)
    for i in s.rows(10, 31):
        s.note = "pitch 31 px to the right"
        cx = 56 + 31 * i
        hz, db = EQ[i]
        db += .5 * (drag == i)
        s.nine("vtrack_dark", cx - 6, top - 8, 12, 240)
        y = int(round(mid - db * 112 / 12))
        if abs(db) > 1:                                      # a shorter light hides behind the knob
            a, b = min(y, mid), max(y, mid)
            s.nine("vtrack_fill", cx - 6, a - 3, 12, max(b - a + 6, 20))
        s.pic("knob_small", cx - 13, y - 12)
        s.text(hz, cx, 398, "scale", "c", maxw=32)
        s.touch("Band " + hz, cx - 15, 118, 31, 288, "drag up or down: 0.5 dB steps; tap twice: 0")
    s.button("btn_black", 8, 420, 168, "Presets")
    s.button("btn_black", 184, 420, 168, "Flat")
    s.touch("Presets", 4, 414, 176, 60, "tap: list of presets")
    s.touch("Flat", 180, 414, 176, 60, "tap: all bands to 0")
    s.bar("Equalizer", dark=True)


@screen
def equalizer(s):
    equalizer_page(s)


@screen
def equalizer_drag(s):
    equalizer_page(s, 2)


def foot(s, lines, y):
    for i, t in enumerate(lines):
        s.text(t, 180, y + 19 * i, "note", "c", maxw=336)


@screen
def usb_mode(s):
    """Template: a choice that must be confirmed."""
    s.tile("page_stripes", 0, 84, W, 396)
    s.tile("strip_tool", 0, BAR, W, 52)
    s.button("tool_slate", 8, 39, 100, "Cancel", h=40)
    s.button("tool_blue", 252, 39, 100, "Set", h=40)
    s.touch("Cancel", 0, 44, 120, 48, "tap: back, nothing changed")
    s.touch("Set", 240, 44, 120, 48, "tap: use the mode; stops the music first when it must")
    s.head("When plugged into a computer", 110)
    it = [("Storage", "Copy songs to the card", "check", "row_blue"), ("USB DAC", "Play the computer's sound", "", "row"), ("Charge Only", "Music keeps playing", "", "row")]
    group(s, 121, [(t, d, e, dict(st=st, does="tap: choose")) for t, d, e, st in it])
    foot(s, ("Storage and USB DAC stop the music.", "Eject on the computer before you unplug."), 340)
    s.bar("USB Mode")


@screen
def bluetooth(s):
    s.tile("page_stripes", 0, BAR, W, 448)
    group(s, 40, [("Bluetooth", "", "switch")])
    s.head("Devices", 132)
    s.pic("busy_0", 84, 115)
    it = [("Night Drive", "Connected, LDAC", "row_blue"), ("Kitchen Speaker", "Not connected", "row"), ("Studio Buds", "Not connected", "row")]
    group(s, 143, [(t, d, "go", dict(st=st)) for t, d, st in it])
    for i in range(3):
        s.touch("Arrow", 296, 143 + i * ROW, 56, ROW, "tap: page of this device (codec, forget)")
    group(s, 346, [("Sound Quality", "LDAC, best quality")])
    foot(s, ("Visible as HiBy R3 Pro",), 434)
    s.bar("Bluetooth")
    s.under_bar()


@screen
def wifi(s):
    s.tile("page_stripes", 0, BAR, W, 448)
    group(s, 40, [("Wi-Fi", "", "switch")])
    s.head("Networks", 132)
    s.pic("busy_0", 92, 115)
    it = [("Attic", "Connected", "row_blue", 3, True), ("Corner Cafe", "", "row", 2, False), ("Third Floor", "", "row", 1, True)]
    s.card(143, 3)
    for i in s.rows(3):
        t, d, st, bars, lock = it[i]
        y = 143 + i * ROW
        setting(s, y, t, d, "net", last=i == 2, st=st, does="tap: connect; with a password: the keyboard")
        if lock:
            s.pic("sign_lock", 282, y + 20)
        s.pic("sign_wifi_%d" % bars, 314, y + 20)
    group(s, 346, [("AirPlay", "", "switch", dict(on=False)), ("DLNA", "", "switch", dict(on=False))])
    s.bar("Wi-Fi")
    s.under_bar()


# --- search ----------------------------------------------------------------------------------------------------------------------
@screen
def search(s):
    """Template: keyboard. Also names playlists and takes Wi-Fi passwords."""
    hits = [("Harbour Lights", "Song, Night Ferry"), ("Harbour Lights", "Album, Night Ferry"), ("Hard Rain", "Song, Odd Weather")]
    for i in s.rows(3):
        y = 84 + i * ROW
        s.white_row(y)
        s.text(hits[i][0], 16, y + 27, "row", maxw=300)
        s.text(hits[i][1], 16, y + 50, "sub", maxw=300)
        s.pic("row_arrow", 334, y + 22)
        s.touch("Row: %d" % i, 0, y, W, ROW, "tap: play or open; a drag hides the keyboard")
    s.tile("strip_tool", 0, BAR, W, 52)
    s.nine("field", 6, 37, 250, 42)
    s.pic("sign_find", 16, 45)
    x = s.text("har", 46, 65, "row", maxw=196)
    s.rect(x + 2, 48, 2, 20, "2466BE")
    s.button("tool_slate", 262, 39, 92, "Cancel", h=40)
    s.touch("Field", 0, 32, 256, 52, "nothing; the keyboard is already there")
    s.touch("Cancel", 256, 32, 104, 52, "tap: back")
    s.grad(0, 276, W, 204, "B9C2CE", "8F9BAB")
    s.rect(0, 276, W, 1, "5E6A7A")
    s.rect(0, 277, W, 1, "FFFFFF", .55)
    rows = ("QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM")
    for r, t in enumerate(rows):
        for i, c in enumerate(t):
            s.quiet = bool(r or i)
            s.note = "keys: 36 px apart; rows at y 280, 330, 380; first key at x 1, 19, 55"
            x, y = (1, 19, 55)[r] + 36 * i, 280 + 50 * r
            s.nine("key_paper", x, y, 34, 46)
            s.text(c, x + 17, y + 29, "key", "c", maxw=34)
            s.touch("Key " + c, x - 1, y - 2, 36, 50, "finger down: blue key and a tile above it; lift: letter")
    s.quiet, s.note = False, ""
    for x, y, w, n, t in ((1, 380, 50, "key_shift", ""), (309, 380, 50, "key_erase", ""), (1, 430, 70, "", "123"), (267, 430, 92, "", "Done")):
        s.nine("key_slate", x, y, w, 46)
        if n:
            s.pic(n, x + w // 2 - 14, y + 8)
        else:
            s.text(t, x + w // 2, y + 28, "button", "c", maxw=w)
        s.touch({"key_shift": "Shift", "key_erase": "Delete"}.get(n, t), x - 1, y - 2, w + 2, 50 if y < 430 else 52, "tap")
    s.nine("key_paper", 73, 430, 192, 46)
    s.text("space", 169, 458, "button_dark", "c")
    s.touch("Space", 72, 428, 194, 52, "tap")
    s.bar("Search")


# --- whole-page states --------------------------------------------------------------------------------------------------------
def disc_page(s, level, red=False):
    """Glass disc that fills from below. Top of the disc y 100, 200 px high."""
    s.pic("wall_graphite", 0, 0)
    s.pic("charge_empty", 52, 84)
    if level:
        y = 300 - int(round(200 * level))
        s.crop("charge_full", 52, y, 0, y - 84, 256, 300 - y, "cut at y = 300 - 200 * level")
        half = int((100 ** 2 - (y - 200) ** 2) ** .5) - 2
        s.rect(180 - half, y, 2 * half, 2, "E6FFD0", .55)


@screen
def charging(s):
    disc_page(s, .78)
    s.text("78 %", 180, 242, "huge", "c")
    s.text("Charging", 180, 356, "np_title", "c")
    s.text("Music keeps playing", 180, 380, "np_sub", "c")
    s.bar(dark=True, back=False, charge=True, fill=False)
    s.touch("Page", 0, 44, W, 436, "tap or any key: last screen")


@screen
def battery_empty(s):
    disc_page(s, 0)
    s.text("Empty", 180, 250, "np_title", "c", maxw=160)
    s.text("Switching off", 180, 356, "np_title", "c")
    s.text("Your place in the song is kept", 180, 380, "np_sub", "c")
    s.touch("Page", 0, 0, W, H, "nothing")


def empty(s, art, x, y, title, lines):
    s.tile("page_empty", 0, 32, W, 448)
    s.pic(art, x, y)
    s.text(title, 180, 312, "empty", "c")
    for i, t in enumerate(lines):
        s.text(t, 180, 336 + 19 * i, "empty_s", "c")


@screen
def empty_library(s):
    empty(s, "press_note", 78, 58, "No Music", ("Copy songs to the memory card,", "then scan it."))
    s.button("btn_slate", 80, 392, 200, "Scan Now")
    s.touch("Scan now", 72, 386, 216, 60, "tap: page empty_scanning")
    s.bar("Music", play=False, bt=False)
    s.under_bar()


@screen
def empty_scanning(s):
    empty(s, "press_note", 78, 58, "Scanning", ("1,240 songs found",))
    s.nine("meter", 60, 352, 240, 16)
    s.nine("meter_fill", 60, 352, 150, 16)
    s.button("btn_slate", 80, 392, 200, "Cancel")
    s.touch("Cancel", 72, 386, 216, 60, "tap: stops; songs found so far stay")
    s.bar("Music", play=False, bt=False)
    s.under_bar()


@screen
def empty_no_card(s):
    empty(s, "press_card", 92, 74, "No Memory Card", ("Put in a card with music.", "It is read by itself."))
    s.bar("Music", play=False, bt=False)
    s.under_bar()


@screen
def lock_screen(s):
    """Optional, not in the first version."""
    np_art(s, "amber_hour")
    dark = s.covers["np", "amber_hour"]["np_dark"]
    s._put(np.concatenate([dark[:1].repeat(76, 0), dark, dark[-1:].repeat(92, 0)]), 0, 0)
    s.also("np_dark, its first and last row repeated to fill the page")
    s.text("9:41", 180, 92, "clock", "c", maxw=300)
    s.nine("cover_shadow", 46, 114, 268, 268)
    s.cover("amber_hour", 60, 128, 240)
    s.text("Amber Hour", 180, 400, "np_title", "c", maxw=336)
    s.text("Copper & Pine", 180, 422, "np_sub", "c", maxw=336)
    s.text("Swipe to open", 180, 462, "np_time", "c")
    s.pic("battery_dark_80", 324, 8)
    s.touch("Page", 0, 0, W, H, "swipe right, or press the power key again: last screen")
