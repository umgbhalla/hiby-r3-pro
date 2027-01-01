# UI2 compact art tool + original sample set (Round 7, item 3)

Role: `halo-ui2-assets` (opencode subagent). Base: `main` @ `1c1cca3`. Date: 2027-01-02.

Owned paths only (no commit/push):

```
app/halo/port/tools/ui2_assets.py           26,976 B  PNG -> compact span compiler
app/halo/port/tools/ui2_art_src.py          18,937 B  original procedural art -> PNG
app/halo/port/tools/verify_ui2_art.cpp       8,432 B  independent host decode/layout check
app/halo/port/tools/check_ui2_art.sh         2,236 B  reproducible regeneration + checks
app/halo/port/ui/ui2_art_src/*.png         117,419 B  12 original RGBA8 source PNGs
app/halo/port/ui/ui2_art.h                   2,417 B  generated header (format + externs)
app/halo/port/ui/ui2_art.cpp             3,028,707 B  generated C arrays (compact rodata)
```

`assets/ui2`, vendor/, UI logic, hosttest, build.sh, core: untouched. No device/adb/emulator.
The Apple nano captures/pictures were never opened or copied; all art here is original and
procedural (see Provenance). `assets/ui2` did not exist during this work; the tool accepts any
`--src` directory read-only if the workflow later wants its own originals compiled.

## Format (version 1, `app/halo/port/ui/ui2_art.h`)

Self-contained C header (`stdint.h` only, `extern "C"` guards). All art bytes live in three
arrays: `ui2_art_sprites[]`, `ui2_art_spans[]`, `ui2_art_data[]`; named macros `ui2_<stem>`,
e.g. `ui2_glass_music`, `ui2_panel_glass`, `ui2_shadow_panel`, `ui2_wall`.

```c
#define UI2_ART_BUDGET (2u * 1024u * 1024u)   // 2,097,152 B
#define UI2_SPRITE_MONO 0x01u                 // RGB=0 everywhere, alpha only

enum Ui2SpanKind {
  UI2_SPAN_CLEAR = 0,        // reserved; never emitted (gaps between spans are clear)
  UI2_SPAN_OPAQUE_SOLID = 1, // len px RGB565 colour in data low 16 bits, alpha 255
  UI2_SPAN_OPAQUE_RAW = 2,   // len uint16 RGB565 LE at data, alpha 255
  UI2_SPAN_OPAQUE_WORD = 3,  // as RAW, x even, len even, data 4-aligned: 32-bit pair stores
  UI2_SPAN_ALPHA_RAW = 4,    // len RGB565 at data (4-aligned) + len A8 at data+((2*len+3)&~3)
  UI2_SPAN_ALPHA_CONST = 5   // alpha=aux; non-mono RGB565 len at data; MONO no payload
};

typedef struct {             // 28 bytes on host and 32-bit MIPS (static_assert)
  uint16_t w, h;
  uint8_t flags, reserved;   // flags bit0 UI2_SPRITE_MONO
  uint32_t span_off, span_count;
  uint32_t data_off, data_len;
  uint32_t hash;             // FNV-1a 32 of decoded straight RGBA8 (565 expanded)
} Ui2Sprite;

typedef struct {             // 12 bytes (static_assert)
  uint16_t x, y, len;
  uint8_t kind, aux;         // aux = alpha for ALPHA_CONST
  uint32_t data;             // byte offset in ui2_art_data, or RGB565 for OPAQUE_SOLID
} Ui2Span;
```

- Colour is **straight (unassociated) RGB565**, alpha is **straight A8**. RGB8 -> 565 rounds
  `(c*max+127)/255`; verification expands 565 as `(v<<shift)|(v>>(bits-shift))`.
- Spans are sorted by `(y, x)`, never overlap and cover every non-clear pixel; pixels not
  covered are clear (alpha 0). This is the RLE-alpha representation: clear runs cost nothing,
  opaque constant runs cost a span, varied opaque runs are raw or whole-word hinted, partial
  alpha runs are either a constant-alpha span or `RGB565[] + A8[]`.
- `OPAQUE_WORD` guarantees x even, len even and payload 4-byte aligned, so a draw helper may
  cast to `uint32_t*`/write pixel pairs when the destination is word aligned.
- `MONO` sprites carry no RGB (black soft shadows): `ALPHA_RAW` stores only A8, `ALPHA_CONST`
  has no payload, `OPAQUE_SOLID` is black with `data=0`.
- Every payload start is 4-byte aligned (zero padding), so `data_offset` can be used with
  16/32-bit loads safely. `data_off/data_len` bound each sprite's payload slice.
- Budget enforcement is threefold: the compiler exits rc=2 if total >= budget, `ui2_art.cpp`
  has `static_assert(sizeof(ui2_art_sprites)+sizeof(ui2_art_spans)+sizeof(ui2_art_data) <=
  UI2_ART_BUDGET)`, and `verify_ui2_art.cpp` checks layout/ranges/hashes/size at runtime.
  `ui2_art_total_bytes`, `ui2_art_data_size`, `ui2_art_span_count`, `ui2_art_sprite_count`
  are exported for tests.

### Coordination with halo-ui2-draw / hosttest

Posted the proposed format on trochia (#669, #673, #677, #678) with the exact struct/fields,
sample names and 9-slice numbers; `halo-ui2-draw` asked (#667) for header name/format for its
`Ui2Pic` and meanwhile wrote its own `ui2_draw.h` with `Ui2Pic {row_off, runs, px, alpha}`
and `Ui2Run {x,len,px,a}` plus `ui2_pic_build()`. My `ui2_art.h` uses `Ui2Sprite`/`Ui2Span`
(12 B spans with RGB565+A8, MONO and OPAQUE_WORD hints) so the two are semantically
compatible (straight RGB565+A8, clear skipped, opaque/alpha runs, word hints) but not
field-identical. I offered draw three routes: (1) a ~40-line `ui2_pic_from_sprite()` adapter
that maps my spans into its `Ui2Arena` once at setup (no extra flash; MONO => RGB 0), (2) an
additional generated static `Ui2Pic`-shaped table next to the spans (~+0.5 MB, still <2 MB),
or (3) regenerate directly in draw's exact `Ui2Pic` shape, and sent 9-slice alignment numbers
(face 64x64 slice 20; shadow_panel 96x96 drawn at face-pad=24 with slice 28; shadow_icon
112x112 at icon-(8,8)). No reply/choice had arrived when this report was written; `ui2_draw.*`
is draw-owned and was not edited. Hosttest can compile the generated `ui/ui2_art.cpp`
(build.sh already collects it, 15 sources instead of 14) and assert
`ui2_art_total_bytes < UI2_ART_BUDGET`, `ui2_art_data_size`, span hashes and the sizes table
above. No vendor edits were needed.

## Original sample art (all original, procedural)

Generated by `tools/ui2_art_src.py` (pure standard library; no PIL/numpy, no downloaded
images, no Apple captures). Visual design: rounded glass tiles with original gradient fills,
glossy top sheen, rim light and original white glyphs (music note, list, broadcast waves,
cog, disc, heart); light/glass 9-slice panels; black-alpha soft shadows; 360x480 abstract
dusk gradient wallpaper with ordered Bayer 4x4 dither baked directly in RGB565 (exact
expandable RGB8); tileable procedural sparkle texture. Preview checked visually at
`/private/tmp/ui2-preview.png` (composite over wall; temp only).

| sprite | source PNG | size | spans | data B | notes |
|---|---|---:|---:|---:|---|
| `glass_music` | glass_music.png | 96x96 | 246 | 17,548 | blue glass tile, note glyph |
| `glass_list` | glass_list.png | 96x96 | 165 | 16,480 | orange, three-line list |
| `glass_radio` | glass_radio.png | 96x96 | 339 | 17,800 | violet, dot + arcs |
| `glass_gear` | glass_gear.png | 96x96 | 366 | 17,472 | teal, 8-tooth cog |
| `glass_disc` | glass_disc.png | 96x96 | 499 | 18,012 | pink, disc rings |
| `glass_heart` | glass_heart.png | 96x96 | 196 | 14,908 | coral, heart |
| `panel_light` | panel_light.png | 64x64 | 246 | 936 | opaque light 9-slice, slice 20 |
| `panel_glass` | panel_glass.png | 64x64 | 60 | 10,544 | dark translucent 9-slice, slice 20 |
| `shadow_panel` | shadow_panel.png | 96x96 | 94 | 7,744 | MONO soft shadow, slice 28 |
| `shadow_icon` | shadow_icon.png | 112x112 | 106 | 10,488 | MONO soft shadow under 80px tile |
| `sparkle` | sparkle.png | 64x64 | 204 | 4,400 | tileable translucent specks |
| `wall` | wall.png | 360x480 | 774 | 341,188 | opaque dithered RGB565 wallpaper |

Sprites tables: 12 * 28 = 336 B; spans 3,295 * 12 = 39,540 B; payload `ui2_art_data` =
477,520 B; **total 517,396 B (505.3 KiB)**, budget 2,097,152 B, headroom 1,579,756 B.
`ui2_art.cpp` decodes to **262,144 pixels**, 181,125 opaque, 54,487 partial alpha,
248 `OPAQUE_SOLID` spans, 1,043 `OPAQUE_WORD` spans. Source PNGs total 117,419 B.
Tool over-budget check: `--max-bytes 1000` prints
`ui2_assets: art size 517396 bytes >= budget 1000` and exits rc=2.

## Commands run and exact outputs

Regenerate original source PNGs (deterministic, ~1 s, Mac host):

```sh
python3 -I app/halo/port/tools/ui2_art_src.py --out app/halo/port/ui/ui2_art_src
# wrote 12 PNGs 96x96..360x480, total 117,419 B
```

Compile to C (stdlib-only under `python3 -I`, deterministic; output sha256 below):

```sh
python3 -I app/halo/port/tools/ui2_assets.py \
  --src app/halo/port/ui/ui2_art_src --out app/halo/port/ui --list
# ui2_assets: 12 sprites, 3295 spans, payload 477520 B, tables 336+39540 B,
#   total 517396 B (505.3 KiB) / budget 2097152 B (2048 KiB)
#   ... per-sprite table as above ...
# sha256 ui2_art.h   d1c2344d28cef8b5e2dc34a3ae725ca045c9added5d2fc40eb614c328dc807e8
# sha256 ui2_art.cpp 3f4a5115b45d217fb87d1666724472baca592e2df2b1860861ecd224c9bc310c
```

Reproducible check (on Hyperion via `third_party/remote/run nice -n 10
./app/halo/port/tools/check_ui2_art.sh`; rc=0):

```
== generate (python3 -I, deterministic) ==
ui2_assets: 12 sprites, 3295 spans, payload 477520 B, tables 336+39540 B, total 517396 B (505.3 KiB) / budget 2097152 B (2048 KiB)
== compare with checked-in files ==
ui2_art.h and ui2_art.cpp match the generator output (sha256):
d1c2344d28cef8b5e2dc34a3ae725ca045c9added5d2fc40eb614c328dc807e8  .../ui/ui2_art.h
3f4a5115b45d217fb87d1666724472baca592e2df2b1860861ecd224c9bc310c  .../ui/ui2_art.cpp
== host verify (strict C++17) ==
verify_ui2_art: sprites=12 spans=3295 data=477520 B sprites_tbl=336 B spans_tbl=39540 B total=517396 B (budget 2097152 B, headroom 1579756 B)
verify_ui2_art: pixels=262144 opaque_px=181125 alpha_px=54487 solid_spans=248 word_spans=1043
RESULT: PASS
== host verify (ASan + UBSan) ==
... RESULT: PASS
== mipsel compile-only (device ABI) ==
ui2_art_mipsel.o size=521336 bytes
RESULT: PASS (host + sanitizers + mips compile)
```

The check script also compiles with `-Wall -Wextra -Werror` and runs ASan+UBSan; it
regenerates into a temp dir and byte-compares with checked-in files (deterministic).
`verify_ui2_art.cpp` independently decodes every span, verifies ordering/bounds/overlap,
4-byte alignment, kind constraints, MONO RGB=0, and FNV-1a sprite hashes.

Full port builds on Hyperion (`nice -n 10`, HIBY_BUILD_DIR in scratch), current tree with
`ui/ui2_art.cpp` auto-collected by build.sh:

```sh
third_party/remote/run nice -n 10 env HIBY_BUILD_DIR=.../hibybuild-assets \
  sh -c './app/halo/port/build.sh host && ./app/halo/port/build.sh mips'
# build.sh: compiled 15 sources for host  -> linked .../host/halo_host (1,303,464 B)
# build.sh: compiled 15 sources for mips  -> linked .../mips/hibyui (5,967,876 B, -g)
# only pre-existing HALO_INLINE macro-redefined warning
```

## What was and was not run

- Ran: `python3 -I` generator/compiler on Mac, `check_ui2_art.sh` on Mac and Hyperion
  (host + ASan/UBSan + mipsel compile only), full `build.sh host` and `build.sh mips`
  on Hyperion, over-budget failure test, visual review of `/private/tmp/ui2-preview.png`.
- Not run: no device, adb, emulator, flash or audio; no UI rendering integration (owned by
  `halo-ui2-draw`); hosttest pixel compare is left for `halo-ui2-hosttest`.
- No git commit/push; no modifications outside owned paths. `__pycache__` from a temporary
  preview import was removed.

## Tool usage notes

- `ui2_assets.py --src DIR --out DIR [--bin PACK] [--max-bytes N] [--list]` accepts sorted
  `*.png` (8-bit RGBA or RGB, non-interlaced) using only `zlib`/`struct`, works with
  `python3 -I`, sprite stem must be `[A-Za-z_][A-Za-z0-9_]*`. `--bin` writes a deterministic
  little-endian pack (`UI2A` magic, version, counts, sprites, spans, payload) for tests.
- If new originals are added later under `assets/ui2` (read-only) or elsewhere, point
  `--src` at them without touching the source directory; the 2 MB check stays enforced.
- `ui2_art.h` is checked in generated; regenerate instead of hand-editing.
