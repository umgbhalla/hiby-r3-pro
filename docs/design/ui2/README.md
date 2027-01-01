# The new look, on one page

We are giving the HiBy R3 Pro the feel of an iPod nano 7: glass buttons, soft shadows, white lists,
bold clear type. All pictures are drawn by our own programs. Nothing is copied from Apple.

**Status, 2 January 2027:** designed and drawn on a Mac, 41 example screens, all checks pass.
Not yet tried on the player. The times below are estimates, good to about 20 %.

## How it can look deep and still be fast

The player has one slow processor. It cannot work out light, blur or shadow while things move. So
we work them out once, before, and the player only copies finished pixels.

```text
on the Mac, once             on the player, once per song    60 times a second

light, gloss, shadow   ->    blur the cover,           ->    copy pixels
of every button, disc        darken it, add glass            to their place
and panel                    (about 24 ms, in the            (6 to 13 of the
(174 pictures, 2 MB)          background)                     16.7 ms we have)
```

- Dimming a page live would cost 15 to 17 ms, too much. So a dark copy is made and swapped in.
- On Home only the icons slide. Wallpaper, time and dots stand still, as on the nano.
- With a demanding 24-bit song playing, the tightest motion still has about 2 ms to spare.

## What is where

| File | What it tells |
|---|---|
| **UI2-SPEC.md** | the plan to build from: every screen, size, motion, and the order of work |
| NANO7-SPEC.md | the real nano 7, measured: light, colours, movement |
| NANO7-SCREENS.md | which nano screen each of our features borrows from |
| DRAW-BUDGET.md | what drawing costs on this player |
| ASSETS.md | how the font, signs and tools were chosen, with licences |
| `app/halo/port/assets/ui2/` | the programs that draw the pictures and example screens; NOTICE lists licences |

If two files disagree about our own sizes, UI2-SPEC.md is right.

## See it yourself

Get the variable font `InterVariable.ttf` from the Inter project (link in ASSETS.md), then:

```sh
cd app/halo/port/assets/ui2
mkdir -p /tmp/ui2/fonts
uv run --script cut_fonts.py InterVariable.ttf /tmp/ui2/fonts
uv run --script make_art.py /tmp/ui2/art
uv run --script mock.py /tmp/ui2/mock --art /tmp/ui2/art \
    --bold /tmp/ui2/fonts/Inter-Bold.ttf --regular /tmp/ui2/fonts/Inter-Regular.ttf
open /tmp/ui2/mock/sheet.png
```

Look at single screens at two times their size: the player's pixels are small.

## Waiting for the owner

1. Small back arrow in the bar: keep it, or is the swipe enough? One line of code either way.
2. Chinese, Japanese and Korean titles: draw them on the player, or ship a fixed set of letters?
3. One of the build tools has the licence MIT-CMU. It is not shipped. Is that fine?
