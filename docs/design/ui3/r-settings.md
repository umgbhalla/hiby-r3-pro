# ui3 research: the settings system

Research only. No code was changed and nothing was run on the player.

Marks: **[pic]** seen in a picture or video frame, **[man]** read in a manual,
**[src]** observed in our source, **[inf]** inferred, **(proposed)** our idea.

## Sources

| Id | What |
|---|---|
| G7 | [iPod nano 7th gen user guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf), pages 11-12, 25-26, 43, 49-53 |
| V7 | [MacMost video of a real nano 7](https://www.youtube.com/watch?v=SC8sBagdASc), Settings walk at about 4:40 to 5:25 |
| T6 | [iPod touch guide, iOS 6.1](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1657_ipod_touch_ios6_user_guide.pdf), chapter 32 |
| P6 | [Macworld, hands on with iOS 6 Settings](https://www.macworld.com/article/219275/hands-on-with-ios-6-settings.html), 8 screenshots |
| N6 | [copy of an older nano guide](https://ipod-nano.helpnox.com/en-us/ipod-nano-user-guide/chapter-3-basics/setting-preferences) (looks like 6th gen) |
| C5 | [click-wheel nano video, volume limit](https://www.youtube.com/watch?v=R6byc-EhjNw) and [EQ](https://www.youtube.com/watch?v=XBBx5vwVg00) (4th or 5th gen) |

## 1. The whole nano 7 Settings tree

```text
Settings
  Bluetooth            (value under the label: "Off")        own group
  ------------------
  General
  Music
  Video
  Radio
  Photos
  ------------------
  Reset Settings       button card, centred text, last
```

Seen in V7 **[pic]**. It matches "Reset Settings is the last item" in G7
**[man]**. There is no search, no Wi-Fi, no battery row, and no switch-off row.

### General

```text
General
  About                                  group 1
  Brightness / Wallpaper / Date & Time   group 2
  Language / Accessibility               group 3
```

Seen in V7 **[pic]**: chevron rows, no values, no second lines.

| Row | Type | Contents | Mark |
|---|---|---|---|
| About | info page | capacity and free space; number of songs, photos, videos; serial, model, software version; Bluetooth address; copyright, regulatory, legal (Regulatory is a sub-page) | [man] G7 |
| Brightness | slider | one slider, "lower uses less battery" | [man] |
| Wallpaper | picture grid | two columns of tall thumbnails, current one has a light frame; patterns in the case colour. Tap shows it on screen, then Cancel or Set | [pic] V7, [man] |
| Date & Time | sub-page, below | | |
| Language | check list | Cancel at top left, Done at top right; nothing changes until Done | [man] G7 p.58 |
| Accessibility | sub-page, below | | |

### Date & Time

| Row (as on the device) | Type | Shown as | Mark |
|---|---|---|---|
| Date | link | two lines, "10/15/12" | [pic] |
| Time | link | two lines, "9:26 AM" | [pic] |
| Time Zone | link | two lines, a city name ("Denver") | [pic] |
| 24 Hour Clock | switch | seen off | [pic] |
| Time On Wake | switch | shows the clock face when it wakes | [pic] [man] |
| Clock Face | link | choose, then Set | [pic] edge, [man] |
| World Clock | link | only when the world clock face is chosen | [man] |

### Accessibility

| Row | Type | Mark |
|---|---|---|
| VoiceOver | link to a page: help text, switch "Speak Hints", header "Speaking Rate", slider with a turtle and a hare, "Language" link | [man], [pic] G7 p.49 |
| Mono Audio | switch | [man] |
| Invert Colors | switch | [man] |
| Triple-click Home | choice | [man] |

### Music

| Row | Type | Second line / state seen | Default | Mark |
|---|---|---|---|---|
| Shake to Shuffle | switch | ON | on | [pic], default [man] |
| Sound Check | switch | OFF | not stated | [pic] |
| EQ | link | "Off" | Off [inf] | [pic] |
| Volume Limit | link | "Off" | off | [pic] |
| Audio Crossfade | switch | OFF | not stated | [pic] |
| Group Compilations | switch | OFF | not stated | [pic] |
| EU Volume Limit | switch, own section | some countries only | | [man] |

Notes:
- Long labels are cut with a fade, not three dots: "Audio Crossfad" **[pic]**.
- **Volume Limit page**: a slider card (quiet and loud speaker signs), then a
  button card "Lock Volume Limit" **[pic]** G7 p.25. Lock asks for a 4 digit
  code twice; a locked slider needs "Unlock Volume Limit" first. Dragging fully
  right removes the limit **[man]**.
- **Audiobooks**: no settings row on the nano 7. Speed is a "1X" button on the
  Now Playing overlay **[pic]** G7, **[man]**. On click-wheel nanos it was a
  settings row "Audiobooks: Normal" **[pic]** C5.
- **EQ list**: Off first, then names. Seen on a click-wheel nano: Acoustic, Bass
  Booster, Bass Reducer, Classical, Dance, Deep, Electronic, Flat, Hip Hop,
  Jazz, Latin, Loudness **[pic]** C5. The list goes on in alphabetical order
  (Lounge ... Vocal Booster) **[inf]**.

### Video, Radio, Photos (we have none; shown for the row types)

| Page | Rows | Mark |
|---|---|---|
| Video | Start Playing ("Where Left Off"), Alternate Audio OFF, Captions OFF, Subtitles OFF | [pic] |
| Radio | Radio Regions ("Americas"), Live Pause ON | [pic] |
| Photos | Time Per Slide ("5 Seconds"), Repeat OFF, Shuffle Photos OFF | [pic] |

### Bluetooth

Switch card "Bluetooth"; header "Devices" with a spinner while searching; list
rows with the name and "Not Paired" or "Connected" below; centred grey footnote
"Now Discoverable" **[pic]** G7 p.53. A button at the right of a paired row opens
"Forget this Device" **[man]**. A 6 digit code with "Pair" may appear **[man]**.

### Things kept outside Settings

| Thing | Where on the nano | Mark |
|---|---|---|
| Output choice (speaker, headphones, car) | sheet from a sign next to the volume slider: rows with a check, black Cancel | [pic] G7 p.55 |
| Sleep timer | Clock app, Timer, "When Timer Ends: Sleep iPod" | [pic] G7 p.45, [man] |
| Repeat, shuffle, speed | Now Playing overlay | [man] |

### What older nanos had and the 7 dropped

| Row | Gen | Idea for us | Mark |
|---|---|---|---|
| Sleep/Wake Button: double click = pause or next | 6 | power key double press (proposed) | [man] N6 |
| Home Screen: remove icons, large or small icons | 6 | choose Home icons (proposed) | [man] N6 |
| Energy Saver | 4/5 | not needed | [pic] C5 |

## 2. How the nano lays out a settings page

- Striped blue-grey page, white rounded groups, 58 px row pitch on 240 width.
  Real-unit frames agree: 69 video px at 1.2 px per screen px = 57.5 **[pic]**.
- A value goes **under** the label in grey (two-line row). It is never at the
  right edge, because the screen is too narrow **[pic]**.
- Link rows with a value keep the chevron, centred on the whole row **[pic]**.
- Groups are small and unnamed: 1, then 3, then 2 rows in General **[pic]**.
- Our 64 px row and value-under-label already follow this. Keep it.

## 3. How iOS 6 does it (the richer grammar)

All **[pic]** from P6, an iPhone 320 x 480 screen shrunk to 188 px. Scaled to
360 width; good to about 2 px. Colours are from small PNGs.

| Element | At 360 px wide | Look |
|---|---|---|
| Nav bar | 50 high | blue-grey glass, centred white bold title |
| Back button | in the bar, left | arrow shape, named after the parent page |
| Page | | stripes, about D4D9E3 |
| Group card | margin 10 each side | fill F7F7F7, edge about C5C8CC |
| Row | 50 high | 1 px line DFDFDF |
| First group | 11 below the bar | |
| Between groups | about 26 | |
| Row title | x 22, about 19 px | bold black |
| Value at right | just before the chevron | regular, blue |
| Switch | about 87 x 31 | blue "ON", white "OFF" |
| Section header | x 21, above group | bold, slate, dark with white shadow |
| Footnote | centred, about 21 px lines | grey 15 pt, under its group |

We need row 64 for fingers, not 50.

Rules worth copying, all seen in P6 unless marked:

1. **First page shows state**: Wi-Fi "Off", Bluetooth "On", VPN "Not
   Connected", so you need not open them.
2. A **switch can sit on the top page** (Airplane Mode, Do Not Disturb).
3. **A footnote explains one group**, directly under it: "Erase all data ...
   after 10 failed passcode attempts." Never a footnote per row.
4. A **lone switch + footnote** is a whole page (Guided Access).
5. A **check list** uses blue text and a blue tick. A choice that cannot be used
   is grey but keeps its place.
6. A **button** is its own card with centred bold text ("Set Passcode").
7. A header can be a sentence: "Allow Access When Locked:".
8. Reset is a sub-page with several narrow choices (all settings, network,
   layout, erase all) **[man]** T6.
9. **No search inside Settings** in iOS 6: the guide's "Spotlight Search" row
   only sets what Home search looks through **[man]** T6. No search field is in
   any of the 8 screenshots. So we do not need one **[inf]**.

Music page on iOS 6 **[man]** T6: Shake to Shuffle, Sound Check, EQ, Volume
Limit (locking it lives under Restrictions), Lyrics and podcast info, Group by
album artist, and "Late Night" (makes loud parts quieter and quiet parts
louder).

## 4. What we have now

From `ui2_screens_settings.cpp` and `halo_ui_data_core.cpp` **[src]**.

```text
Settings
  Bluetooth, Wi-Fi                      (AirPlay and DLNA sit inside Wi-Fi)
  Sound             12 rows
  Screen and Sleep  Brightness, Screen Off, Player Off, Sleep Timer,
                    Charging Light
  Library           card meter, Free, Music, Automatic Scan,
                    Scan Now, Eject Card
  General           USB Mode, Language, Keys with Screen Off, Headset Keys,
                    Pause on Unplug, Next Folder, Resume, Time, About,
                    Diagnostics, Reset Settings, Restart
  Switch Off
```

The output choice (Headphones, Balanced 2.5 mm, Line Out) is only a sheet on Now
Playing (`ui2_screens_now.cpp`).

### We lack

| Missing | nano / iOS has | Worth it? (proposed) |
|---|---|---|
| Wallpaper choice | grid, Cancel/Set | yes, cheap, high joy |
| Clock face + Time On Wake switch | Date & Time | yes, with the ui3 clock work |
| Lock screen on/off and its style | iOS wallpaper for lock | yes, page exists, no row |
| Mono Audio switch | Accessibility | yes: it is Stereo Width 0 |
| Crossfade | Music | later, needs core work |
| Volume limit lock with code | Volume Limit page | yes, cheap (number pad) |
| Night mode (squeeze loud and quiet) | iOS "Late Night" | later, core work |
| Sound Check by that name | Music | no, our Replay Gain is it |
| Cancel/Done for language | Language | only when a language works |
| Network reset, library reset | iOS Reset page | yes |
| Invert, VoiceOver | Accessibility | no |

### Worded badly

| Now | Problem | Better (proposed) |
|---|---|---|
| Language list of 7 + "UI text is English only" | offers choices that do nothing | hide the row until text is translated |
| "Next Folder" | reads like a button | "Play Next Folder", footnote "When an album or folder ends" |
| "Resume": Off / Track / Track and position | resume what? | "At Start Up": Do Nothing / Last Song / Where I Stopped |
| "Keys with Screen Off" | which keys | "Buttons When Screen Is Off" |
| "Headset Keys" | | "Headset Buttons" |
| "Player Off" next to "Screen Off" | sounds like power now | "Switch Off When Idle" |
| header "When nobody touches it" | long | "When Idle" |
| "Time" (row and page title) | page also sets the date | "Date & Time" |
| "24-Hour Time" | fine (iOS) | keep; nano says "24 Hour Clock" |
| "Max volume" in data, "Volume Limit" on the row | two names | "Volume Limit" everywhere |
| "DSD mode", "Replay gain", "Digital filter" in data | mixed capitals | title case like the rows |
| "DoP and native DSD unavailable" | two of three choices dead | hide the DSD page; say "DSD plays as PCM" in About |
| Gain subtitles "6 dB quieter" / "Louder" | repeat the names | "Low" / "High", one footnote |
| "Ready as R3PRO" but "Visible as HiBy R3 Pro" | two device names | one name in both |
| "Unavailable on this hardware", "Unsupported" | engineer talk | hide the row |
| "Preview data (fake provider)" | developer text | host builds only |
| "0 B free" with no card | reads as a full card | "No Card" |
| "Off keeps the player on until its battery ends." | odd | "Off: stays on until the battery is empty." |
| "Applied to the clock and the Time page." | says nothing | drop it |
| "Tap twice to reset to 0." | | "Double-tap to centre." |
| "Listening Sliders" + Temperature, Female ... -200..200 | unclear what moves | "Tone", footnote per group, show -10..+10 |
| "Speed" | of what | "Playback Speed" |
| "Fade on Skip" | fine | keep |
| About "Licences: Inter (OFL 1.1), Halo" | truncates as it grows | "Legal" sub-page |

### In the wrong place

| Item | Now | Should be (proposed) | Why |
|---|---|---|---|
| AirPlay, DLNA | under the Wi-Fi list | own page "Play From" | people look for the feature, not the radio |
| Output jack | only Now Playing sheet | also Sound, first row | gain and volume depend on it |
| Gapless, Speed, Fade, Replay Gain | Sound | Playback | they are how songs follow each other |
| Resume, Next Folder, Pause on Unplug | General | Playback | same |
| Headset and screen-off keys | General, loose | General > Buttons | one subject |
| Switch Off / Restart | top page / General | both at end of General | one place; power key exists |
| Diagnostics | General | General > About > Diagnostics | rarely used |
| USB Mode | first row of General | General > USB, and ask when plugged in | it is greyed by default in the catalogue [src] |
| Sleep Timer | 4th row of a sleep page | also in the quick controls panel | nano keeps it in Clock, not Settings |
| Charging Light | Screen and Sleep | General | not the screen |
| Digital Filter | second row of Sound | last group of Sound | few people change it |

## 5. Proposed tree

```text
Settings
  Wi-Fi            Home
  Bluetooth        Nova Buds
  Play From        AirPlay                 (AirPlay, DLNA, USB DAC)
  --
  Sound            Headphones
  Playback
  Display          Clock, wallpaper
  --
  Library          1204 songs
  General
```
(example values illustrative)

```text
Sound      Output           3.5 mm | 2.5 mm balanced | Line Out
           Gain             Low | High
           Volume Limit     slider, Lock button
           --
           Equalizer        Off / preset name / Custom
           Tone             ten sliders
           Balance          L ... R
           Stereo Width     0 % = mono
           Mono Audio       switch (width 0)
           --
           Digital Filter   4 choices
           DSD              only when DoP or native work

Playback   Gapless          switch
           Fade on Skip     Off ... 3 s
           Replay Gain      Off | Track | Album
           Playback Speed   50 ... 200 %
           --
           At Start Up      3 choices
           Play Next Folder switch
           Pause on Unplug  switch

Display    Brightness       slider card on the page itself
           Wallpaper        grid, Cancel / Set
           Lock Screen      switch, style
           Clock Face       grid, Set
           Time On Wake     switch
           --
           Screen Off       15 s ... 5 min

Library    card meter, Free, Songs
           Automatic Scan   switch
           ( Scan Now )  ( Eject Card )
           USB disk, Internal storage

General    About            > Legal, Diagnostics
           Date & Time
           Buttons          screen-off keys, headset keys, power double press
           USB              Storage | DAC | Charge only
           Switch Off When Idle, Charging Light, Sleep Timer
           --
           Reset            settings | network | library
           ( Restart )  ( Switch Off )
```

Footnotes, one per group (proposed):

| Group | Text |
|---|---|
| Gain | High is louder and can damage your hearing. |
| Output | Changing the jack lowers the volume first. |
| Volume Limit | Above 70 % asks first. |
| Play From | Both need Wi-Fi. This player appears as "HiBy R3 Pro". |
| Replay Gain | Plays songs at a similar loudness. |
| Digital Filter | Changes how sharp sounds are rounded. Most people hear no difference. |
| USB | Storage and USB DAC stop the music. Eject before you unplug. |

The Output footnote is a promise the engine must keep: a port change can reset
volume to the loudest, so stop, switch, set volume, play.

## 6. Cost on our renderer

All **[inf]**, not timed.

| Change | Drawing | Work |
|---|---|---|
| Move rows, rename | same cards | UI only, but host tests tap fixed y values |
| Section header + footnote on any group | two text draws | small: a shared page description would replace the fixed y positions |
| Value under label | already have | none |
| Wallpaper grid | 4 to 6 thumbnails made once | small plus art |
| Lock code pad | 12 buttons | small, plus a stored code |
| Crossfade, Late Night | none | audio engine, ask before first sound |

## 7. Not found or not checked

- nano 7 About, Brightness, Language, Accessibility, EQ and Volume Limit pages
  were not seen on a nano 7 video. About and Accessibility rows are from G7.
- Factory defaults for Sound Check, Crossfade and Group Compilations are not
  stated. The states in V7 are one demo unit.
- The iOS 6 guide has no Settings screenshots; the pictures are iPhone, not
  iPod touch.
- Whether "USB modes unavailable" shows on the real device was not checked.
- The settings source was read in parts (row titles, notes, page builders), not
  line by line.
