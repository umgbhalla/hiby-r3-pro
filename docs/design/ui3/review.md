# Review of UI3-SPEC.md

Date 2027-01-02. I tried to prove the plan wrong. I read the plan, its research notes, the display and cost documents and
the code of the shell, input, display and Now Playing. Nothing ran on the player and no build was made.

Marks: **(source)** read in our code, with the line. **(calculated)** worked out here. **(read)** in Apple's guide.
**(inferred)** my conclusion. A fix without a mark is (proposed). Claims about our code are (source) as of commit 50dcb49 plus the
uncommitted round 12 files, so line numbers will move.

## Verdict

**Do not build it as written. The look and the order of work are good; ten points must be repaired first.** The two that hurt most:

- With Time On Wake on, nobody can get past the clock.
- "At rest: 0" is not reachable, because the shell repaints the whole page while music plays. Lock, clock and idle page would all
  pay for it.

| | Count |
|---|---|
| must, before the round that touches it | 10 |
| should | 17 |
| nice | 3 |

```text
 the trap (must 1)

 dark --Power--> CLOCK --10 s--> dark --Power--> CLOCK ...
                   |
                   +-- missing: sideways drag --> last page
```

| Round | Repair before it starts |
|---|---|
| 1 | 2, 3, 4, 5, 6, 9 |
| 2 | 7 |
| 3 | 1, 10 |
| 4 | 8 |

## Must

### 1. 2.1, 6.1, 1.3 clock on wake

**Wrong:** With Time On Wake on and music stopped, Power opens the clock. The clock has no slider, and no touch, key or timer that leads to the last page: after 10 s it goes dark, and Power shows the clock again. The person is locked out.

**Fix:** Add to 6.1: a sideways drag of 120 px or more, started anywhere on the clock, shows the last page in one frame. A tap does nothing. Power: dark. Add the arrow CLOCK -> last page to the 2.1 drawing and to the TLC check.

### 2. 2.1, 2.7 charging and Power

**Wrong:** Three rules fight. 2.1: Power with music stopped shows the clock or the last page. 2.7: Power while charging and stopped shows the charging page for 10 s. 2.1 also says Power on a lit screen always means dark, but 2.7 says Power on the charging page opens the last page. With the 10 s page there is no stated way on.

**Fix:** Delete the 2.7 row 'Power pressed while charging and stopped'. The charging page comes only from plugging the cable in while dark and stopped (5 s). Power on it runs the normal wake rule of 2.1 and shows lock, clock or last page. Write it as the one exception to 'Power on a lit screen = dark'.

### 3. 1.1, 2.5, 3.4, 6.1, 6.2 'at rest 0 / 1 band'

**Wrong:** Not reachable with today's shell. ui2_app_tick calls halo_damage_all() for every frame with a finger down, every event, every Bluetooth or scan change, and, while Now Playing is the top page, for every change of position_ms, which means nearly every frame of music (ui2_app.cpp 3112, 3201, 3226, 3460 to 3463). Lock, panel, clock and idle page would all repaint 30 bands. The idle page always sits on top of Now Playing, so it is the worst case. Few pixels are sent, but draw (2.6 to 8.4 ms) and compare (about 2 ms) are paid each time.

**Fix:** Write into 1.3 and as the first job of team A: while the shade state is not NONE, ui2_app_tick skips the page update, page dirty flags and its final halo_damage_all(). The shade keeps a list of what it shows (minute, whole pixel of the position line, battery step, song, knob x) and damages only the box that changed. HUI_EV_ART damages only the cover box. One full repaint on entering and one on leaving. Test: 300 frames with music playing and Now Playing below: at most 1 band per second.

### 4. 6.2, 2.1 keys on a dimmed screen

**Wrong:** 'Play, previous, next, volume act and do not leave it' is false today. A key press counts as activity, sets the light to full and marks the frame as a wake frame, and app_update then throws the key away (halo_hiby.cpp 421 to 448 and app_update). So the first Next on the idle page or on a dimmed lock page brightens the screen and skips nothing.

**Fix:** Add to 2.6 and 9: split touch activity from key activity in halo_hiby_frame_at. On a dimmed screen only a touch is eaten. A key is delivered. On IDLE a key neither changes the light nor ends the state; on other pages it lights the screen and acts.

### 5. 2.1, 2.3 lock timers 8 s and 10 s

**Wrong:** The only call that changes the timers, halo_system_set_idle(), saves four settings, each with a full file write and fsync (halo_system.cpp 736 to 749). Used for the lock page it writes flash on every wake and unlock, and a crash or battery pull while locked leaves the owner's Screen Off at 10 s for good.

**Fix:** Add a call that saves nothing, halo_system_idle_override(dim_ms, off_ms) with (0, 0) = back to the owner's values, and list it in 2.6. Set it on entering LOCK or CLOCK, clear it on leaving.

### 6. 2.2 lock background and cover

**Wrong:** The blurred field g_np_soft is private to Now Playing and is made only by ensure_np_cover(), which runs only while Now Playing or the Queue is the top page (ui2_screens_now.cpp 669, 2625, 2936, 3192, 3222). Start an album from a list, or let the next song come while dark, and the lock page shows the colours of an older album, or nothing. The 240 cover is not loaded either: Now Playing uses 312, and decoding takes 168 to 390 ms, so the first thing seen on waking is the record, then a jump.

**Fix:** Move the field into a small shared file with its own art number: ui2_soft_field(art). On HUI_EV_TRACK, also while dark, ask for the 240 cover and make the field from it. Draw field and cover only if their art number equals the current song, else the plain gradient. State to add in 2.3: 'cover not ready on waking: gradient and record, one swap'.

### 7. 3.2, 3.4, 1.3 panel with a dialog or sheet on top

**Wrong:** The panel opens an output sheet, a sleep sheet, a USB sheet and the High Gain question, and the '10 % battery' and volume limit dialogs can come by themselves. No state PANEL + SHEET exists, and the memory is taken: the dialog code fills UI2_KEEP_DARK (ui2_app.cpp 2854 to 2877), which is the picture of the dark page under the panel. The dialog would stand on the wrong background and the panel would close onto a doubly dark page. 3.4 'both keeps are free' is not true here.

**Fix:** Add one child to PANEL: NONE, SHEET or DIALOG. Its background is a dark copy of panel plus page in UI2_KEEP_B (free while no page moves). Cancel, tap outside and hold Previous go back to the panel. Power closes child and panel and goes dark. ensure_kept_dark() must use the slot it is given. Dialogs that come by themselves wait until the panel is at rest.

### 8. 5.6 loading Cover Flow covers

**Wrong:** 'Shrink once to A and B in slices under 3 ms' reads a pointer that is good only until the next pl_poll (player_api.h 126 to 129), and the app polls every frame. The second slice reads memory that may hold another cover. Also ui2_cover_get() has 12 places for 64 px covers and one for 240, and Cover Flow wants 15: with the normal cache they push each other out on every frame.

**Fix:** Write in 5.6: copy the 240 picture once into the existing 240 slot (115,200 bytes, under 1 ms) and slice from that copy. Copy each 64 px cover straight into its B place in the same tick it arrives. Cover Flow never calls ui2_cover_get(64) while drawing. Drop a slice job when its album leaves the window of 15.

### 9. 1.2, 5.5, 10 pass marks

**Wrong:** Three pass marks contradict each other. Design limit: 8 ms. Cover Flow may go on 'if a frame stays under 13 ms'. Round check: '0 late frames in 300'. The document's own table shows 10.5 ms is late 14 times in 100 and 11.8 ms 59 times in 477, so 13 ms cannot pass. And Songs is late 3 in 100 today, settings 14 in 100, so the new settings pages can never pass '0 late'.

**Fix:** One rule in section 10: new motion passes with at most 3 late frames in 300 while 24/96 FLAC plays. Old motion passes if it has no more late frames than the build before. Use the same mark for the Cover Flow loop instead of 13 ms. Settings pages count as old motion.

### 10. 4.4 wallpaper preview, 6.1 face chooser

**Wrong:** (calculated) The touch areas overlap: Cancel is x 40 to 181, Set is x 178 to 319, so 4 x 60 px belong to both. Section 12 claims no overlap. And 'swipe left or right changes the colour' collides with 'swipe right = back', which every page has unless it blocks it (back_gesture_update). Swiping to the previous colour leaves the page.

**Fix:** Cancel touch 36, 398, 144 x 60; Set touch 180, 398, 144 x 60. Add: preview and face chooser claim every sideways drag that starts between y 44 and 397; back is Cancel, hold Previous, or a sideways swipe in the bar area y 0 to 43.

## Should

### 11. 3.4 panel sliding cost and fallback

**Wrong:** 8.4 ms plus 1.6 ms for 24/96 is 10 ms, close to the 10.5 ms that misses 14 in 100. The fallback does not help: leaving the page bright removes only the first 11.5 ms frame. The 131,344 px per moving frame stay, because the panel picture itself moves.

**Fix:** Make this the fallback, or the default: the panel picture stands still and only its lower edge moves, like a blind. Per frame only the new rows and the 6 px shadow change: 30 px of movement = 10,800 px, about 0.5 ms to send (calculated), and no frame needs more than 3 ms. It also shows the tiles first. Keep the page bright until the panel rests, then darken the 88 rows below.

### 12. 3.5, 3.3, 5.3 hold Previous

**Wrong:** 'As Power and Previous have' is wrong. Previous sends its key when pressed (halo_input.cpp 423, ui2_app.cpp 3545); the hold is only noticed later. So 'hold Previous = back' in Cover Flow, and to close the panel, first jumps to the previous song or restarts this one. It does so on every page today.

**Fix:** Treat Previous like Play while the screen is lit: act on release if held less than 0.8 s, otherwise do only the hold action. Dark screen: on press, as today. Correct the sentence in 3.5 and give this to team A in round 2.

### 13. 4.5 volume limit code

**Wrong:** 'It stops a child' is not true if 'Reset Settings removes it after asking': the child taps Reset Settings and the limit is gone. The page also names no keys for erase and leaving.

**Fix:** Reset Settings asks for the code first when one is set. Forgotten code: only over adb, by removing that one key; say so in the help file, not on the page. Keys: 1 to 9, then erase, 0, Cancel. The guide: erasing all digits returns without a code. After 5 wrong tries wait 30 s.

### 14. 7.1 Now Playing volume line

**Wrong:** (calculated) The line runs x 15 to 307, its touch area ends at 299, and the Output touch starts at 300. At full volume the knob is 30 px wide and its right part lies in the Output area. Grabbing the knob at the loud end opens the output sheet. If the knob centre runs to the end of the line it reaches x 323 and covers the Output sign at 320.

**Fix:** Line x 15, width 276 (to 290). Knob centre travels x 30 to 276, so the knob ends at 291. Keep the touch areas. Keep today's rule that a drag from the Output sign still turns the volume and only a tap opens the sheet. With a fixed volume draw the line at 40 % and do not react.

### 15. 6.2, 8.1 idle page with the Screen Off setting

**Wrong:** The page starts at 15 s. Off after 15 s: the off test runs first, so it never shows. 30 s: 15 s of cover. Default 45 s: 30 s of cover at low light. 'Off' (an existing choice the spec leaves out): it stays lit until the battery is empty. The summary promises 'a large cover when you leave the player alone'. The charging clock needs 30 s untouched, so with 15 or 30 s it never shows, and with the default Idle Screen = Cover there is none.

**Fix:** Print this table in 6.2. Idle starts at the smaller of 15 s and half the Screen Off time. With Screen Off = Off on battery: idle page goes dark after 5 minutes. Charging clock: own row 'Clock While Charging', start 15 s after the last touch, stay lit at low light while the cable is in.

### 16. 2.2 lock time in 12-hour mode

**Wrong:** The clock text contains ' PM' in 12-hour mode (ui2_app.cpp 2994). '12:59 PM' at Regular 76 is about 325 px (calculated with Helvetica widths), the maximum is 300, so it is cut. The same text function invents a time when the clock was never set, so 'no time without a clock' needs its own test.

**Fix:** Lock: digits only, '12:59' (about 190 px), as iOS 6 did. Ask halo_system_clock_valid() before drawing time and date. Digital face: AM or PM on the date line.

### 17. 3.3 pull zone on lists and on Now Playing

**Wrong:** On lists the pull must start in y 0 to 31: 32 px high, 4.3 mm, under the spec's own 44 px rule. Touch reports come 30 ms apart, so a fast pull is often first seen below y 31 and scrolls the list instead. On Now Playing the zone y 0 to 97 overlaps the lyrics scroll, which today starts at y 76.

**Fix:** Zone y 0 to 43 on lists, settings and Cover Flow, the same height the bar has for taps. The list keeps drags from y 44. On Now Playing move the start of the lyrics scroll to y 98 and say that lyrics never claim a drag above it.

### 18. 6.3 wallpaper contrast

**Wrong:** (calculated) The darkened colours reach 4.5 to 5.2 only as plain ground. The Dots pattern makes each dot 14 % lighter (times 1.14): white on the dots falls to 3.6 or 3.7 for nine of the twelve colours and to 4.1 for CE216C. Only 3B3B3B and C70007 pass. The icon names of Home stand on them.

**Fix:** For Dots start from a ground darkened by another 13 % (multiply by 0.87), or make dots darker instead of lighter. Same test for the light rays and for From Cover: after making the picture the brightest pixel in the label rows must stay below luminance 0.183.

### 19. 2.2 words on the lock background

**Wrong:** The field is darkened by its 92 % value, not its brightest spot, so a dark cover with one bright corner keeps a light patch. At 62 % a white patch is 9E9E9E: white text 2.7 to 1, the artist line A9A9A9 1.1 to 1 (calculated, worst case; blur makes it milder). Most covers are fine.

**Fix:** Limit each colour of the field to 90 of 255 after the 62 % step. Then white has 6.9 or better and E2E5EA 5.5. Use E2E5EA for the artist line on this page in both fonts, not A9A9A9 (2.9).

### 20. 7.3 row 4 letter tile, 1.1

**Wrong:** Rule 1.1 says no list page gets a new blend. Row 4 adds one: 116 x 116 px at 84 % over the list. Cost is given as 'only when the letter changes', but the list moves under the tile while the finger runs along the letters, so the blend is paid on every frame.

**Fix:** Keep the old solid look while the list moves and show the see-through tile when it stands, or price it as 1.2 ms on every frame (Songs 6.1 + 1.2 = 7.3 ms) and name the exception in 1.1.

### 21. 3.1, 4.2 brightness can go to zero

**Wrong:** The slider of today writes 0 at its left end, which is light off on a lit screen (ui2_screens_settings.cpp 1541). The panel puts the same slider two gestures away from any page. The research note asked for a readable lowest step; the spec lost it.

**Fix:** Lowest value raw 13 of 255 (5 %, proposed) in one shared function for panel, settings and loading. Change it after looking at the panel in the dark. Save on lift.

### 22. 3.1, 3.3 lock tile

**Wrong:** The tile has a place, a touch area and a picture, but no line says what it does.

**Fix:** Add to 3.2: tap closes the panel and shows LOCK, still lit, 10 s. With Lock Screen off, or nothing playing: screen dark at once, as Power. No hold action.

### 23. 3.2, 3.4 panel opening pages

**Wrong:** ui2_nav_push returns -1 when 8 pages are open and nobody looks at it: the tile then does nothing. If the Bluetooth page is already open below, a second copy goes on the stack.

**Fix:** If the page is already in the stack, go back to it. If the stack is full, go Home first and then push. Same rule for the cover tile and Now Playing.

### 24. 1 and 6.1 'nano 7' marks

**Wrong:** Some marks promise more than the sources. White face: the unpacked nano art has 10 coloured number sets, not 12 (r-canvas 2). The guide says a wallpaper is tapped, then Cancel or Set; the colour swipe and the 12 dots are ours. 'The last page on waking' is inferred, the guide only says that Sleep/Wake turns the screen on. Coloured numbers on white reach only 1.7 to 2.9 to 1 for DAC5A6, BFBF00, ABABA1, 5BAD53 and F76A52.

**Fix:** Split the marks: 'grid, Cancel, Set: nano 7 guide p. 12. Swipe and dots: our own.' White face: numbers 3B3B3B, or only the seven colours with 3 to 1 or more (3B3B3B, 008A96, BF6D93, C70007, 898C80, CE216C, 4886D6). Digital face: use the 'Drawn' colours, because the words are white.

### 25. 4.6, 3.4 UI2_KEEP_A has two owners

**Wrong:** 4.6 wants the settings stripes stored in KEEP_A. The quick panel can be pulled over a settings page and writes its picture there, and every page change does too. The next scroll then copies a panel as background.

**Fix:** Name one owner at a time: a small function keep_take(slot, owner) that clears the old owner's 'valid' mark. Or store only one period of the stripes (360 x 16 px, 11,520 bytes) and use no kept page.

### 26. 10, 6.2 moving canvas

**Wrong:** The request names an artistic canvas and carousel. Everything that moves (Wall, Drift, Sparks) is 'later' without a round, so the result is a still cover for 30 s.

**Fix:** Put Wall into round 3 as a third Idle Screen choice, default off: 12 covers of 120 px, one turns every 4 s for 0.4 s. 14,400 px per moving frame, 0.7 ms to send (calculated), 10 % of the time. It needs 345,600 bytes for 12 covers; the cache has room for 4, so take them from the heap and give them back. Stop it below 20 % battery and after 5 minutes.

### 27. 4.2 Screen Off row

**Wrong:** The list '15 s to 5 min' drops the existing choice Off. And today the row says 'After 30 seconds' on a new player while the timer runs 45 s (choice 2 in ui2_screens_settings.cpp 350, 45,000 ms in halo_system.cpp 626).

**Fix:** Keep Never, 15 s, 30 s, 1 min, 5 min. Show the value from halo_system_get_idle(), and make 30 s or 45 s the one default in both places.

## Nice

### 28. 3.4 tile cost

**Wrong:** (calculated) A tile with its name covers y 38 to 126 or 130 to 218. That is 6 bands each, not 5.

**Fix:** Write 6 bands.

### 29. 2.2, 6.1 date format

**Wrong:** Lock: 'Saturday, 2 January'. Clock: 'Saturday, Jan 2'.

**Fix:** One format in both: 'Saturday, 2 January'.

### 30. 11 questions

**Wrong:** The short request can be read as 'settings like WhatsApp' or 'settings and wallpaper'. The spec picks the second without saying so.

**Fix:** Add question 8: 'Did you mean wallpapers, or a settings page like WhatsApp with coloured signs in front of the rows?' Default: wallpapers, nano style rows.

## What I checked and found right

| Claim | Result |
|---|---|
| Card places in Settings, Sound, Playback, Display, General | all ends and starts add up (calculated) |
| Memory sums: 2,630,472; 1,066,240; 3,696,712; 9,032 over the limit | right (calculated) |
| Output sheet: card top 196 with four rows, 92 with six | right |
| Cover Flow: outer side cover ends at x 0, letters end at x 344 | right |
| Panel: no two touch areas overlap, all 44 px or more, apart from the pull zone | right |
| Lock page: 5 bands per minute, 4 for the knob, 1 for the position line | right as areas, see must 3 for the repaint |
| Plain wallpaper colours reach 4.5 to 1 | right, 4.50 to 11.2 |
| 777777 on white is 4.48 | right |
| Choosing an output does nothing; "Night Drive" is invented | right (source) |
| keys_screen_off is stored and never used | right (source) |
| The idle screen-off can be woken by touch, a Power click cannot | right (source) |

Claims about the real nano, checked in the [nano 7 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf):

| Claim | Result |
|---|---|
| Dims after 20 s, goes off, Sleep/Wake turns it on | (read), chapter 3 |
| Time On Wake, off at first | the switch is (read), p. 43; "off at first" is (inferred) from "tap to turn it on" |
| Wallpaper: tap, look, Cancel or Set | (read), p. 12 |
| Clock face: tap it, then arrows; or Settings, then Set | (read), p. 43 |
| Volume limit with four digits, entered twice | (read), p. 25 |
| No Cover Flow, no lock page | neither word is in the guide, apart from "Lock Volume Limit" (by absence) |

## Not checked

- No time was measured. I used the prices of DRAW-BUDGET.md, good to about 20 %.
- I did not draw the pages again or look at the author's drawings, so "no word is cut" is checked only for the lock time.
- Free memory with a large library, battery drain with the lit screen, and dark greys on the panel stay open. Section 12 of
  the plan says so too.
- Round 13 (fonts, icons, three title lines) had not landed, so places that depend on it were taken from the plan.
