# Ideas for the player: what else would be great on a nano 7 sized device

Agent ui4-ideas-app, 2027-01-02. Research only. No code was written, nothing ran on the player.

## How to read this

- **measured**: a number from the device, taken from our own notes.
- **read**: seen in our source or in a web page. "snippet" means only a search result was seen.
- **proposed** / **guess**: my idea or estimate. Every CPU, memory and effort figure here is a guess.
- Effort: **S** under 300 lines, **M** 300 to 1000, **L** over 1000. Our own C/C++ lines, without tests.
- Code may be taken only under MIT, BSD, zlib, Apache or public domain. Rockbox and Tangara: ideas only (GPL).

Limits that shape everything: one 1 GHz MIPS core, no GPU, 64 MB RAM of which about 35 MB is for us
(read, CORE-SPEC 3; not measured). The app used 4.9 MB while playing AAC (measured, core/testkit.md).
About 9 MB is free on the root file system (read). Screen 360 x 480, full redraw at 59 fps works (measured).

## What we already have (read in source and specs)

Home with Music, Now Playing, Playlists, Folders, Equalizer, Settings, Favourites, Recent, Search,
Bluetooth, Wi-Fi, USB. Gapless, ReplayGain, EQ, speed 50-200% (up to 48 kHz), sleep timer, CUE, .lrc
lyrics, play counts (kept, not shown as lists), clock faces, idle page, wallpapers. Being built by other
agents now, so not listed again: Cover Flow, quick panel, crossfeed, DSD gain, parametric EQ files.

Found while looking: the core plays **internet radio** (`radio.m3u8`, plain HTTP, Mac-tested) but no UI
file uses `HUI_LIB_RADIO`, so the listener cannot reach it.

## What owners of other players love

| Wish | Where it was seen |
|---|---|
| Bookmarks, resume, sleep timer for audiobooks | reddit.com/r/audiobooks/comments/1scv686 (snippet), rockbox.org/forums topic 16084 (snippet) |
| Resume per book, audiobooks apart from music | reddit.com/r/rockbox/comments/1g8phaj, /27p65b (snippets) |
| Synced lyrics, games, database, themes | reddit.com/r/ipod/comments/1ad4q14 (read) |
| Scrobble log, upload later | audioscrobbler "Portable Player Logging" page, archived (read) |
| Podcasts, audiobooks, Cover Flow, games, file manager | Sonix, a custom player for the R3 Pro **II**: reddit.com/r/Hiby/comments/1wj1jh7 (read) |
| Internet radio from radio-browser, chapters | same author: reddit.com/r/Hiby/comments/1vy4y3f (read) |
| Browse by folder, kept queue | Tangara releases, codeberg.org/cool-tech-zone/tangara-fw (read) |

## The nano 7 extras: can this hardware do them?

| nano 7 | Here | Why |
|---|---|---|
| Photos | **Yes** | We already decode JPEG for covers. Decode once, scale, show. One 12 MP photo may take seconds (guess) and must fit the 6 MB decode limit or be shrunk by the Mac first |
| Videos | **No** | No hardware video decoder found: the X1000E data sheet summary lists only a JPEG *encoder* (snippet; full sheet not read). Software MJPEG at 360 x 480 would be perhaps 10 to 15 fps with the whole core (guess). Not worth it |
| Podcasts | **Yes** | It is files plus "remember where I was". Fetching can be done by the Mac |
| Voice Memos | **No** | No microphone is known on this board. The chip can record, but nothing found is wired to it (not proven) |
| Clock, Stopwatch, Timer | **Yes** | Faces exist. Stopwatch and timer are UI only. A timer that beeps is new sound: ask the owner first |
| Alarm | **Maybe** | The RTC has one alarm that can wake from sleep (read, k23). Real sleep is off and untried. Also wakes someone's ears: needs care |
| Genius Mixes | **Partly** | No audio analysis on the device (too slow, guess; bliss-rs is GPL-3). Mixes from tags, plays, favourites are easy |
| Shake to shuffle | **Maybe** | A KX126 motion sensor driver exists (read, k16). Whether the chip is fitted and answers: not checked |
| FM radio | **No** | No tuner identified (read, p41). Internet radio instead |

No pedometer and no ebook reader (owner does not want them).

## The ideas, one by one

### A. Audiobooks and long files
- You get: put books in `Audiobooks/`. Each one restarts where you left it, minus a few seconds.
  Buttons for back 15 s and forward 30 s, speed, bookmarks, sleep "at end of chapter".
- Have: `.m4b` is scanned and decoded (read, lib_scan.c, aac.c); speed exists. Only **one** resume place.
- Code: own. Positions go into the user data next to plays. M4B chapter marks: own MP4 reading; they
  could become virtual tracks like CUE does (proposed). No chapter code today.
- Cost: CPU none, memory under 100 KB. Effort M (places and buttons), plus M (chapters).
- Risk: a 10 hour m4b has a big index; whether our MP4 reader copes with RAM and seek time is not checked.
  Seeking in a long variable-rate MP3 is only about right (read).

### B. Podcasts
- You get: a Podcasts list, newest first, a dot for unplayed, resume per episode.
- Source: first the Mac tool (F) downloads episodes to `Podcasts/`. Later, on-device refresh over Wi-Fi.
- Code: yxml (MIT, about 6 KB, read) for feeds. Most feeds need HTTPS: see "HTTPS" below.
- Cost: CPU small, memory under 200 KB. Effort S on top of A and F; L for on-device download.
- Risk: feeds are outside input; big feeds need a size limit.

### C. Internet radio page
- You get: a station list, Now Playing with the station name and song title if the stream sends one.
- Code: core done. Needs one UI screen and a station file. radio-browser.info gives stations with no key,
  data public domain (read, api.radio-browser.info). The Mac tool can write `radio.m3u8` from it.
- Cost: as playing an MP3 or AAC file, plus Wi-Fi power. Effort S.
- Risk: HTTP only, no HLS (read). Wi-Fi has not been tried on the device (check W1).

### D. Synced lyrics
- Screen exists. The missing part is getting the files. The Mac tool asks LRCLIB (lrclib.net/docs, read:
  free, no key, wants a client name and project link) and writes `.lrc` beside each song.
- Cost on device: none. Effort S. Risk: sends artist and title to a third party, so off unless asked for.
  Lyrics keep their owners' copyright: never put them in this public repo.

### E. Scrobble log
- You get: your listening shows up on Last.fm or ListenBrainz after the next sync.
- Code: append to `.scrobbler.log` on the card, format AUDIOSCROBBLER/1.1 (read). Own, tiny. Upload from the Mac.
- Cost: nothing; write on track change only. Effort S (device), S (upload script).
- Risk: needs a right clock. If unsure, write `#TZ/UNKNOWN` or skip. The upload key stays on the Mac.

### F. Sync from the Mac (one script)
- You get: one command copies new music, shrinks big covers, adds lyrics, podcasts and stations,
  collects the scrobble log and exports playlists.
- Code: Python standard library; `sips` for covers (ships with macOS). Works on the mounted card first.
- Cost on device: a rescan. Effort M. Risk: it writes to the owner's card: never delete without asking.

### G. Wireless upload page
- You get: Settings, "Add music over Wi-Fi", a QR code and a PIN. Drag files into a browser.
- Code: own small server (upload and list only); QR from Nayuki's generator (MIT, read). CivetWeb (MIT)
  exists but is far more than needed.
- Cost: under 1 MB while open; Wi-Fi and card set the speed. Effort M.
- Risk: **highest here.** We run as root. Only while the page is open, PIN, fixed folder, no "..", size
  limit, fuzz the parser. The stock file manager was left out for being an open root service (read).

### H. Smart playlists, play counts, ratings
- You get: Most Played, Never Played, Top Rated, Not Heard Lately, "25 random favourites"; stars on Now Playing.
- Have: plays and last-played order are stored (read, lib_user.c). "Recently Added" exists.
- Code: own; one rating byte and a skip count per track, a few list kinds.
- Cost: sorting 20,000 ids, well under 0.1 s (guess). Effort S to M.
- Risk: the stored user data format changes; old files must still load.

### I. Mixes ("Genius" in a small way)
- You get: one button, "more like this": same artist, genre, years, weighted by plays and skips.
- Code: own, on top of H. Cost: small. Effort S. Risk: poor tags give poor mixes.

### J. Photos
- You get: swipe through pictures on the card; use one as wallpaper or idle page.
- Code: our JPEG path (TJpgDec, stb_image already in tree). Cost: 360 x 480 x 2 = 338 KB per picture,
  keep three. Effort M. Risk: huge or broken files; zoom needs two fingers, which we have not checked.

### K. Stopwatch and timer
- You get: the nano's Clock extras. Effort S, CPU near nothing. Risk: screen-off and sleep must not lose
  the time (count from the monotonic clock, which may stop in real sleep: not checked).

### L. Visualizer
- You get: spectrum bars or two needles on Now Playing.
- Code: kiss_fft (BSD-3, read) fixed point, 512 points 30 times a second; meters need no FFT.
- Cost: FFT under 2% CPU, drawing perhaps 10 to 20% of the screen time (guess). Effort M.
- Risk: must read a copy of the audio without ever making the audio thread wait. Off by default.

### M. Touch games
- You get: 2048, Minesweeper, a few logic puzzles for a queue or a bus ride.
- Code: own 2048 and Minesweeper (S each). Simon Tatham's Puzzles are MIT (read) with some forty games,
  but need a drawing back end (M) and small-screen care.
- Cost: CPU only on touch; puzzle generators may think for a few seconds (guess). Music must keep priority.
- Risk: drift from "a music player"; code size on a nearly full root file system.

### N. Small nice things
- Shake to shuffle (S, after checking the sensor). "Stop after this song" (S). Sleep timer that fades (have
  fade). A "what did I play today" page from the scrobble log (S).

## HTTPS, which several ideas touch

Our build has no TLS, and the stock root file system has no certificate list (read, p41). Choices:
BearSSL (MIT; small: site quotes about 20 KB code for a minimal server; a real client is bigger; TLS 1.2,
says beta) or Mbed TLS (Apache 2.0 option; has TLS 1.3; bigger). Either needs root certificates we ship and
update, and a right clock. **Proposed:** do not add it yet. Let the Mac do the internet work.

## Top 8

| # | Pick | Why it is here | Effort |
|---|---|---|---|
| 1 | Resume per file, Audiobooks and Podcasts folders, skip 15/30 s (A, B) | The loudest wish seen; one change serves two features; no new library | M |
| 2 | Internet radio page (C) | The hard part is already written and nobody can reach it | S |
| 3 | Mac sync script (F, with lyrics D) | Brings lyrics, podcasts, stations, covers with no TLS and no risk on the device | M |
| 4 | Smart playlists, stars, play counts (H) | Data already stored; makes a big card feel alive; pure UI and lists | S to M |
| 5 | Scrobble log (E) | Very cheap, and it must start early to have history | S |
| 6 | Stopwatch and timer (K) | True nano 7 feel, self-contained, safe to build in parallel | S |
| 7 | Photos (J) | Nano 7 feature, decoders already here, also feeds wallpapers | M |
| 8 | Wireless upload page (G) | No cable, which matters with a slow USB link; do last, with care | M |

Next in line: visualizer (L), 2048 and Minesweeper (M), "more like this" (I), M4B chapters.
Left out: videos, voice memos, FM, on-device HTTPS, streaming services (they need vendor keys).

Suggested order (proposed): 2, 5, 6 (small, independent), then 1, 4, 3, 7, 8.

## Not done, to check before building

- Nothing was run on the player or the host. No library was downloaded or built.
- Several web points are snippets only. Licences of yxml, kiss_fft, Nayuki QR, Tatham and mdns
  (public domain, for a `player.local` name) were read on 2027-01-02; check again at the exact commit.
- Ask the owner: send song names to LRCLIB? Last.fm or ListenBrainz account? Games wanted at all?
- Device checks needed: free RAM and flash (L5), Wi-Fi (W1), motion sensor, long m4b open and seek time.
