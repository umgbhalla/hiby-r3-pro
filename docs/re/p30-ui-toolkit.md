# p30 — UI toolkit (`hgl_view`/`lg_view`, `.view`/`.dlg`, widgets, screen stack, navigation, redraw)

Date: 2027-01-01. Static analysis only (no device, no execution of firmware binaries, no adb/USB/network).
Inputs: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (stripped, 7,236,200 bytes,
ELF32 LSB MIPS32r2 o32, glibc 2.16) and its `usr/resource/` tree. Prior context: `docs/research/display.md`
(framebuffer contract/ioctls), `docs/research/synth.md`.

Method: rizin 0.9.1 disassembly, a small `python3 -I` ELF/string/xref scanner (vaddr = file offset +
0x400000 for both LOAD segments of this non-PIE executable), and resource statistics over
`usr/resource/layout/` with `python3 -I`. A Ghidra project was started in the private scratchpad but did
not finish decompilation in the time budget; no Ghidra result is used below. Function names in this report
are *inferred labels*, not symbols (the binary is stripped; only imported/exported C library and cJSON
symbols are named).

Labels: **observed** = read directly from bytes/disassembly/resource files; **inferred** = reasoning from
those observations; **unknown** = not established.

---

## 1. Answer in one page

1. The HiBy UI toolkit is a custom, statically linked C/C++ GUI stack inside `usr/bin/hiby_player`. Its
   source paths in the binary (`../litegui/activity/lg_activity.c`, `../litegui/layout/layout.c`,
   `../litegui/dialog/lg_dialog_create.c`, `../litegui/listview/...`, `../litegui/font/...`) show two
   cooperating layers: **litegui ("lg")** (views/widgets/activities/fonts/dialogs) and **hgl**
   (hardware layer: `hgl_fb`, `hgl_ts`, `hgl_hw_fb_*`, `hgl_scene_render`, `hgl_view` container).
   *Observed.* (strings at 0x92d178 `lg_activity`, 0x92b4dc `lg_view`, 0x92d16c `hgl_view`,
   0x92d260 `../litegui/activity/lg_activity.c`; 0x938340/0x938428/0x93867c `hgl_ts`/`hgl_fb` logs.)
2. All screens, dialogs, list items, and even `main.json` are **JSON files** parsed with the bundled
   **cJSON**. `.view` = page/screen layout, `.dlg` = dialog layout, `.listview` = list-row template +
   scrollable list layout. There are **two fixed themes** (`theme1`, `theme2`), no theme3+ in this image.
   *Observed.* (0x48ac20 calls cJSON parse then layout walker 0x486b40; 184-entry dialog table 0xa96908;
   `usr/resource/layout/theme1` = 70 `.view` + 165 `.dlg` + 63 `.listview` + 3 `.json`, `theme2` =
   68 `.view` + 162 `.dlg` + 63 `.listview` + 1 `.json`.)
3. **Duplicate JSON object keys are load-bearing.** `.view`/`.dlg` files contain repeated `"viewgroup"`
   (and occasionally other) keys; the loader walks cJSON's ordered child linked list rather than using
   key/value lookup, so repeated keys are distinct children. Measured over 298 theme1 layout files:
   1049 duplicate keys, zero JSON parse errors. *Observed* in files; *inferred* that cJSON's linked child
   list is the mechanism (0x486b40 iterates `child`, `next`; 0x48ac20 walks `root->child`).
4. Every layout file has exactly **one root `hgl_view`** (`"type":"hgl_view"`), which is a clipped,
   positioned, optionally scrolling viewport with its own off-screen **canvas** (`canvas_<name>`, 32-bit
   buffer, width×height×4) and dirty/refresh machinery. Children are **`lg_view`** viewgroups
   (`"type":"lg_view"`), plus leaf widgets `textview`, `imageview`, `progress_bar`, `numview`
   (`lg_imagebutton` and `lg_dialog` exist as classes). *Observed* in resources and factory code
   (0x43db00 class instantiate; 0x45c380 `lg_dialog` base; type strings compared at 0x45b900/0x439454/
   0x488b3c).
5. **Screen stack**: there is no arbitrary activity stack. The activity manager pre-creates exactly two
   named activities, `lg_activity_main` and `lg_activity_charge` (table 0xa95058). Only one is current
   (`0xae8318`), with a single pending/next slot (`0xae831c`) and a quit flag (`0xae8324`). Navigation is
   `lg_activity_mng_switch` (0x43d420 / wrapper 0x43d540) which sets the next activity and copies a
   16-byte parameter block into it. Overlay screens inside one activity are the **hglview layer list**
   (activity+0x34) and **dialogs** (184-entry dialog table 0xa96908, dialog list 0xb92234). *Observed.*
6. **Redraw**: per-view dirty flags (`+0x104`, `+0x10c`), a per-activity dirty-hglview list (`+0x128`),
   per-hglview canvas cache (`canvas_<name>` at activity+0x50), a software 2D blitter/fill path
   (0x47c800/0x47c8e0), and a surface-invalidation layer (0x8b3960) feeding the scene renderer
   (`hgl_scene_render`, 0x453ff4). The actual LCD handoff is the `hgl_fb` code at 0x4741e8/0x474680/
   0x474960/0x474a60 (already covered in `docs/research/display.md`; call sites match: GET_EMPTY_BUF
   0x47422c, START_DMA 0x474264, SET_SLEEP 0x4749a4/0x474aa4). *Observed.*

---

## 2. Inputs, resources, themes

| Claim | Address / file | Evidence | Confidence / type |
|---|---|---|---|
| Binary layout mapping vaddr = file offset + 0x400000 | ELF program headers | LOAD 0 off 0 vaddr 0x400000 filesz 0x66fc70; LOAD 1 off 0x670000 vaddr 0xa70000 filesz 0x7631c | High / observed |
| `hiby_player` built with cJSON exported ($T symbols) | `nm -D` cJSON_* at 0x7172a0..0x71dce0; cJSON_ParseWithOpts exported 0x718fac | 17 exported cJSON symbols; layout parser uses cJSON node type codes 0x40=object, 0x10=string, 0x08=number, 0x02=true, and `child/next` linked list | High / observed |
| Layout resource root | `/usr/resource/layout/` local tree; strings `z:\layout\theme%d\...` at 0x92aae4, `z:\layout\theme%d\main.json` at 0x9572d8 | `theme1` 73 files (70 .view, 3 .json) + 165 `dialog/*.dlg` + 63 `listview/*.listview`; `theme2` 69 (68 .view, 1 .json) + 162 .dlg + 63 .listview | High / observed |
| Theme directories are two skins, not fallbacks | `usr/resource/layout/theme1` vs `theme2`; `litegui/theme1`, `litegui/theme2` images | Same filenames mostly; geometry/colours/alignment tokens differ (e.g. `dialog/settings_play_mode.dlg`: theme1 item 220×40, h_left; theme2 266×36, `roll|left|top`) | High / observed |
| Theme selection | `0x423920(4)` returns theme index; callers add 1 and format `z:\layout\theme%d\...` | 0x4e1f9c `jal 0x468360` delay holds v0 from 0x423920(4); 0x4e1fd4 `addiu a2,s1,1` then `sprintf(...,0x9572d8)` | High / observed (index range 0/1 inferred from only theme1/2 present) |
| Resource path aliases `z:\`, `v0:\`, `a:\` | strings 0x92a4c4 `z:\`, 0x92a680 `v0:\`, 0x92a4a8 `z:\str\...`; path helpers 0x4215a0/0x421700/0x4217c0; 0x4245c0 formats `z:\layout\theme%d\%s` | `z:` = stock resource tree; `v0:` = user/SD override (`v0:\layout`, `v0:\theme`, `v0:\font`); `a:` = cache/config (`a:\.hiby\...`, `a:\font\...`) | Medium-High / observed prefixes; host mapping inferred (`/usr/resource`, `/mnt/sd_0`, `/data` likely) |
| Layout files embed absolute Windows-style paths in binary | rodata 0xaa68e8..0xabf... (`z:\layout\theme1\listview\*.listview`, `...\*.view`) | e.g. 0xaa68e8 `z:\layout\theme1\listview\vg_listview_all.listview`; generated path/name tables | High / observed |
| `usr/resource/coordinate/*.ini` are old/other-theme coordinate tables | `coordinate/{de_vol,dialog,list,topbar}.ini`, UTF-16LE with `<key>x</key>` XML fragments | Strings `de_vol.ini`, `dialog.ini`, `list.ini`, `topbar.ini` do **not** appear in `hiby_player`; the active UI uses `*.view` JSON for layout | Medium / observed (absence) |

---

## 3. Layer names and what `hgl_view` / `lg_view` mean

| Claim | Address / symbol | Evidence | Confidence / type |
|---|---|---|---|
| "lg" = litegui app/widget foundation | source strings `../litegui/activity/lg_activity.c` 0x92d260, `../litegui/layout/layout.c` 0x943df8, `../litegui/dialog/lg_dialog_create.c` 0x9439a4, `../litegui/listview/*`, `../litegui/listthread/*`, `../litegui/font/*` | class names `lg_textview` 0x92d2f4, `lg_imageview` 0x933004, `lg_viewgroup` 0x932d1c, `lg_progress_bar` 0x93333c, `lg_numview` 0x933984, `lg_imagebutton` 0x932fe0, `lg_dialog` 0x932f08, `lg_scrollbar`, `lg_view_a_z` | High / observed |
| "hgl" = hardware/graphics layer + view container | strings `hgl_view` 0x92d16c, `hgl_scene_render begin/end` 0x9313e0/0x9313f8, `hgl_fb` logs 0x938428..0x93867c, `hgl_ts` logs 0x938340..0x93840c | `hgl_ts` = touchscreen init/poll; `hgl_fb` = /dev/fb0 open/mmap/ioctls; `hgl_scene_render` composites; `hgl_view` is the root viewport type | High / observed |
| `type` string on a viewgroup is "hgl_view" for file roots, "lg_view" for child groups | Layout parser 0x486b40: compares parsed type value against 0x92d16c/0x92b4dc at 0x488b3c and 0x4877f0; writes it to view+0x60 via strcpy | theme1: 298 root `hgl_view` vs 345 child `lg_view`; all 298 files have exactly one `hgl_view` root; viewgroup types checked at 0x439454, 0x439d30, 0x43a3b4, 0x43a524, 0x45b740, 0x45b900, 0x45b07c | High / observed |
| `hgl_view` is a positioned clipped viewport (scrollable layer) with offscreen canvas; `lg_view` is an ordinary child container | Root keys `hglview_x/y/w/h`, `content_x/y/w/h`, `scroll_min/max_x/y`, `flag:"v_scroll"`, `zorder`, `part`; canvas keyed by views at 0x47c020; per-hglview refresh 0x43afe0/0x4395e0 | e.g. `volume.dlg`: window 360×480 at (0,0), content 360×825, scroll range 0..335, v_scroll; `settings_play_mode.dlg`: root window 260×250 at (50,110); child lg_view groups x=0..220 y=0..245; `listview_add_m3u.listview`: viewport y=68 h=412, content h=608, scroll_min_y=-120, zorder=300 | High / observed |
| Child `lg_view` groups can carry focus/background styling (`focus_color`, `bg_focus_color`, `bg_color`, `img_path`, `background_path`) | strings 0x943ac4..0x943ae8; setters 0x45b060 (bg color,+0xec), 0x45b0a0 (focus color,+0xf0), 0x45b0e0 (background,+0xf4) | Called from parser at 0x4877fc..0x4878e8; errors `lg_view_set_bg_color param error` 0x932cd4, `lg_view_set_background param error` 0x932cf8 | High / observed |

---

## 4. `.view` / `.dlg` / `.listview` / `.json` format

### 4.1 Shape

All four are JSON objects; the loader expects one or more top-level children and recurses.

`main.json` (both themes identical except `main_only_topbar.json` only in theme1):

```json
{ "layout": { "name":"layout_main",
              "hgl_view":[ {"hglview":"category_edit_icon.view"} ],
              "x":0,"y":0,"w":360,"h":480, "layout":true } }
```

- `layout` marker (bool true) creates `layout_main` (`lg_viewgroup`, class id 5); `hgl_view` array lists extra
  `.view` files to include (`0x48ace0` iterates the include list at ctx+0x6698 and recursively parses them
  in the same context; because `category_edit_icon.view` contains the root `vg_edit_down` hgl_view, main's
  screen starts with that view).
- `theme1/main_only_topbar.json` includes only `topbar.view` (used for reduced/alternate UI path).

`.view` (example: `theme1/topbar.view`, `hiby_settings.view`, `category_edit_icon.view`):

```json
{ "viewgroup": {
    "imageview": { "name":"iv_x", "img_path":"...", "x":..,"y":.., "imageview":true },
    "textview":  { "name":"tv_x", "size":16, "color":"0xececec", "type":"static|h_left",
                   "ini":"settings.ini", "text":"music_update", "x":..,"y":..,"w":..,"h":..,
                   "textview":true },
    "viewgroup": { ... children ...,
      "name":"vg_settings_hiby", "type":"hgl_view",
      "x":0,"y":0,"w":220,"h":480,
      "hglview_x":0,"hglview_y":110,"hglview_w":220,"hglview_h":370,
      "content_x":0,"content_y":0,"content_w":220,"content_h":370,
      "scroll_max_x":0,"scroll_min_x":0,"scroll_max_y":50,"scroll_min_y":-100,
      "flag":"v_scroll", "zorder":-3, "img_path":"touch_set\\bg.png",
      "viewgroup":true, "add_layout":true } } }
```

`.dlg` (example: `theme1/dialog/settings_play_mode.dlg`): same JSON, root `viewgroup` has
`"type":"hgl_view"`, `"hglview_x/y/w/h"`, `"flag":"dirty"`, `"color":"0x3a3535"`, `"add_layout":true`,
often `"zorder"`; children are `lg_view` rows with `"type":"lg_view"`, `"focus_color":"0x33ffffff"`,
`"img_path":"touch_settings\\dialog_item_bg.png"`. `.dlg` is not stored **inside** the JSON: the `.dlg`
filename maps to a compiled descriptor table entry (section 7.3).

`.listview` (example: `theme1/listview/vg_listview_add_m3u.listview`): outer root hgl_view is the
scrolling list container (`"hglview_y":68,"hglview_h":412,"content_h":608,"flag":"v_scroll",
"scroll_min_y":-120,"scroll_max_y":120,"zorder":300,"part":8,"add_layout":true`), with one child
`lg_view` row template (`"name":"vg_listview_item_add_m3u","part":8,”visible":"hide","color":"0x000001"`)
containing the row's image/text widgets. At runtime row widgets are cloned/updated by listview code
(`0x48e720`, `0x48e960`, `0x48ec60`, `0x48fce0`..`0x491xxx`).

### 4.2 Key reference (observed from resources + parser code)

Parser code that reads these keys: 0x481c20 (string properties; string constants 0x943a14..0x943d40),
0x486b40 (object/array/bool/number walker; key references at 0x486c..0x48a...), geometry setters
0x45b260/0x45b2e0/0x45b320/0x45b3a0.

**Viewgroup / layout keys**

| Key | Meaning (observed / inferred from resource use and code) | Evidence |
|---|---|---|
| `name` | unique view name; stored in view object name buffer (+0x20) and registry nodes (e.g. +0xc4/+0x90/+0x8a8 per type); used by `0x4852e0`/`0x485b20` name+type lookup | 0x481d3c/0x481e10; 0x45b900 compares +0x20 to "layout_main"; 0x4852e0 strcmp offsets |
| `type` | for viewgroup: `hgl_view` or `lg_view`; for textview: `<scroll>|<align>` mode string (see textview) | 0x488b3c, 0x4877f0, 0x48249c |
| `viewgroup:true`, `textview:true`, `imageview:true`, `progress_bar:true`, `numview:true`, `layout:true`, `add_layout:true` | marker booleans that create the corresponding widget/descriptor; `layout` = root layout_main; `add_layout` closes/finalizes the object. (Internal type strings also handled by the same dispatcher: `layout_view`, `viewroot`, `hgl_view`/`lg_view` for the `type` value.) | 0x486b40 branches at 0x486c70..0x4891f0; marker strings 0x92b0f8, 0x92c9f0, 0x92ce74, 0x943a30/40/48, 0x943bd8, 0x943d40; layout_view 0x943a14 as internal/type string |
| `x,y,w,h` | local layout rect / content size for a viewgroup | 0x45b320; e.g. root w=360 h=825 vs viewport h=480 in volume.dlg |
| `hglview_x/y/w/h` | screen position/size of an hgl_view viewport | parsed via 0x4896d8..0x489d54; examples volume.dlg, settings_play_mode.dlg, listview |
| `content_x/y/w/h` | content coordinate rectangle (scroll content) | 0x489e44..0x489f7c; 110/112 occurrences theme1 |
| `scroll_min_x/max_x/min_y/max_y` | scroll limits (sign convention: min often negative, e.g. -120 or -100; max +50/+120/+335) | 0x489fe4..0x48a180; resources |
| `bd_min_x/bd_max_x` | additional bounds/limits (used in parser refs; semantics inferred) | 0x48a184/0x48a1ec; not present in theme1 resources (dead/other theme support inferred) |
| `touch_x/y/w/h` | touch/hit sub-rectangle override | 0x488ccc..0x488f..; 116 occurrences theme1 |
| `zorder` | layering order (values include -4..-1, 0, 2, 3, 7, 10, 12, 300) | parser ref 0x489ddc; comparator 0x47f7a0 compares node+0xc; exact sort call site unknown (open question) |
| `flag` | `dirty` (164), `v_scroll` (69), `scroll` (43), `static` (11), `v_scroll\|h_scroll` (5) | parser refs 0x482a34/0x482b08 (flag string), 0x943b50/0x943b5c; resource counts |
| `part` | partition/tile count; observed 8 (49), 13 (9), 14 (2), 32 (1), 11 (1) | 0x48a3f4; used by render tile loop (max 8 in one loop, 0x4398d8-0x4398e4) and listview `part` |
| `visible` | `hide` (467) / `true` (2); hidden views still created but flagged | 0x482cd4; setter 0x45b440/+0x110 at 0x4878e0 |
| `color` | background/content colour (0xRRGGBB or 0xAARRGGBB) | 0x482f70/0x48316c; examples |
| `background_path`, `img_path`, `img_focus_path`, `bg_color`, `bg_focus_color`, `focus_color` | background image/focus image/colours; set via 0x45b060/0x45b0a0/0x45b0e0; `img_focus_path` preloaded with fallback via 0x484520 | 0x483104..0x4835c8; 0x943acc..0x943b08 |
| `dither`, `measure`, `move_cb`, `not_create`, `align_type`, `style` (`horizon`,`vertical`), `circle` | misc flags/styles parsed by layout code | refs 0x48a454 (`not_create`), 0x48aab4 (`measure`), 0x489b70 (`move_cb`), 0x482ebc (`align_type`), 0x483838 (`style`, `circle`), 0x48a2xx (`dither`) |
| `add_layout` | always true on file roots (298); closes the layout object and runs type finalization (`0x488ef0`) | key 0x943d40; resource count 298 |
| `hglview` (array item in main.json) | include another `.view` relative to the current layout directory | `0x48ace0`; `main.json` |

**Widget keys**

| Widget / key | Meaning | Evidence |
|---|---|---|
| `textview`: `size` | font size (6..32 observed; 16 common) | 0x482...; resources |
| `type` | `static\|<align>` (non-scrolling) or `roll\|<align>` (scrolling ticker); align tokens `h_left,h_center,h_right,v_center,left,center,right,top,bottom` (both old `h_*` and theme2 `left|top` forms) | distinct values counted theme1: static|h_left 145, roll|h_center 239, roll|h_left 111, static|h_center 93, static|left 83, static|h_right 58, roll|v_center 27, etc.; parser ref 0x48249c / 0x482ebc |
| `color`, `focus_color`, `bg_color`, `bg_focus_color` | text/background colours in hex string | 0x482f70..0x4835c8 |
| `ini`, `text` | `text` is a lookup key inside `/usr/resource/str/<language>/<ini>`; if missing/unknown falls back to `unknow_text` | strings `exception.ini` 0x92a42c, `unknow_text` 0x92a43c; `lg_get_text_from_ini` 0x92a630; refs 0x481f68, 0x482968 |
| `text_0..text_3` | alternate text strings (probably states; 32 uses in theme1) | resource key stats |
| `measure` | flag (82 uses) | 0x48aab4 |
| `img_path` (textview) | background image path | 0x481da8 etc |
| `imageview`: `img_path` + `img_focus_path`, numbered `img_path_0..7`, `img_focus_path_0..3`, `img_path0..7`, `img_focus_path0..2` | normal/focus image; numbered variants select image by state/count (e.g. topbar output icon `img_path_0..6` = po/lo/balance/spdif/usb/a2dp/adb) | parser refs 0x481da8/0x4827c8; topbar.view; stats: img_path_1 76, img_path_0 70, img_path 523 |
| `progress_bar`: `img_path_0/1/2`, `img_focus_path_0..3`, `img_repeater_path_left/right`, `img_repeater_focus_path_*`, `style`, `move_cb`, `color` | track/fill/knob images, repeater caps, orientation (`horizon`/`vertical`), drag callback flag; style values observed `horizon` 23, `vertical` 2 (plus `circle` supported by class strings) | strings 0x93333c `lg_progress_bar`, 0x93334c `wrong style param.`, 0x933360..0x9333a0 `iv_repeater_left/right`,`iv_begin`,`iv_progress`; 25 progress_bar in theme1 |
| `numview`: `img_path`, `align_type`, `w`,`h` | bitmap-digit widget; image dir has `0..9.png`, `L.png`,`R.png`,`colon.png`,`slash.png`,`-.png`,`percent.png`; align `h_center`/`v_center` | strings 0x933984 `lg_numview`, 0x933990..0x933a20 image names (with `number\0.png` legacy variants); parser refs 0x48239c..; 4 numviews |
| `touch_x/y/w/h` on imageview/progress_bar | hit/visual pad sub-rect | 83 imageview uses, 25 progress_bar uses |

### 4.3 Duplicate keys and file statistics

| Metric | Value | Evidence |
|---|---|---|
| theme1 layout files | 298 non-json (70 .view, 165 .dlg, 63 .listview), plus 3 .json | counted `usr/resource/layout/theme1` |
| theme2 layout files | 293 non-json (68 .view, 162 .dlg, 63 .listview), plus 1 .json | counted `theme2` |
| Duplicate keys in theme1 | 1049 (e.g. multiple `"viewgroup"` children per object) | object_pairs_hook count; cJSON supports duplicates |
| Marker counts theme1 | viewgroup 643 (298 hgl_view root + 345 lg_view children), imageview 645, textview 821, progress_bar 25, numview 4 | recursive scan |
| Alignment tokens | `roll|h_center`, `static|h_left`, `roll|h_left`, `static|h_center`, `static|left`, `static|h_right`, `roll|v_center`, `roll|left`, `roll|center`, `roll|h_right`, `center`, `roll|left|top`, `roll|right`, `static|center`, `static|right`, `roll|v_left`, `static|top|left`, `roll|top|center`, `left`, `static` | counted from theme1 |

---

## 5. Layout loading pipeline (addresses)

| Step | Address (inferred name) | Behaviour / evidence | Confidence |
|---|---|---|---|
| Activity init | 0x4e1f60 (`lg_activity_main` init), 0x51fa40 (`lg_activity_charge` init) | format `z:\layout\theme%d\main.json` with theme index from 0x423920(4)+1; call 0x43ab40 | High / observed |
| Common activity init | 0x43ab40 | allocate UI ctx (`0x467fe0(0xc324)` at +0x24), set activity vtable ptrs +0x268..+0x284 (0x438cc0..0x438da0 lock/unlock wrappers), init +0x34 list head, call 0x43a960 (dirty list), 0x458ae0(0x10,0x10) list at +0x12c, 0x48b000(ctx, main.json path, theme), 0x47c220, 0x43a220, 0x48dfa0 list thread | High / observed |
| Load file | 0x48b000 | memset ctx 0xc324; create 10 mutexes and ~10 doubly-linked list heads (offsets 0x65f8..0xb0ac etc, see §6); init hook function pointers; copy path to ctx+0xc200; `0x4845c0` read file; `0x48ac20` parse; `0x48ace0` includes; failures print `layout parse fail`/`view parse fail` and execute `sw zero,(zero)` (deliberate crash) | High / observed |
| Path resolve/read | 0x4845c0 (returns malloc'd file text), 0x484520 (theme/fallback remap), 0x4245c0 (formats `z:\layout\theme%d\%s`) | 0x4845c0: optional `v0:\layout` override if global at ctx+0xfc310 (`0x10000-0x3cf0`); else open; on fail truncate/retry `theme2` then `theme1` by overwriting char after substring "theme"; logs `no find theme 3/2/1 %s` (0x943be0/0x943bf4/0x92e1ec); 0x484520 remaps paths containing `theme2\` to `z:\litegui\theme%d\%s` | High / observed (override path concatenation partly inferred) |
| Parse JSON | 0x48ac20 → 0x41bd90 (thunk to 0x719268) | parse file text; root child (`*(root+8)`); iterate siblings calling 0x486b40(ctx, child); frees cJSON tree via 0x41bd00 → cJSON_Delete 0x7172a0; on parse failure prints `%s JSON parse error.`? (string 0x962d54 is jt_json; layout path logs via 0x48aca0/0x48acb0) | High / observed |
| Include files | 0x48ace0 | iterate lg_list at ctx+0x6698 (hglview includes): for each string, copy ctx+0xc200 filename, cut after last `\` (0x5c, strrchr), append include name, `0x4845c0` read, `0x48ac20` parse, free | High / observed |
| Walk JSON | 0x486b40 | recursive walker; depth counter ctx+0xc1f0; cJSON type dispatch: object 0x40 → 0x486e4c; string 0x10 → 0x481c20; number 0x08 → 0x486c70; true 0x02 → 0x486f68; else children/array; creates marker descriptors (0x68 bytes, type name at +0x48), and instantiates widget objects from class factory | High / observed |
| Property apply | 0x481c20 | string-property dispatcher keyed by parent marker type; handles name/img_path/img_focus_path/ini/text/color/visible/type/align/style/... and loads images via hook 0x4427a0 (or 0x4429a0) and fallback 0x484520; logs `load fail img_path=%s`, `load fail img_focus_path=%s`, `load fail img_repeater_path=%s`, `load fail img_repeater_focus_path=%s` | High / observed |
| Widget factory | 0x43d920 lookup + 0x43db00 instantiate | lookup keyed by numeric class id and optional name in global class registry; allocate `size` from class descriptor, copy 0x20-byte template, call vtable+0x18 ctor, bump refcount at +0x10; failure returns 0 | High / observed (class ids partially mapped) |
| Finalize per type | 0x483ac0/0x483c00/0x483d60/0x483ec0/0x484020/0x484180; invoked from 0x488ef0..0x4891e0 | iterate pending descriptor list at ctx+0x6708; per-type finalization also uses per-type registries/lists (e.g. imageview list ctx+0x7d84, textview ctx+0x7258, viewgroup ctx+0x6770, numview ctx+0xb0ac, progress ctx+0x8ed4) | Medium-High / observed |

Other layout-context data seen while loading:
- `ctx+0x6698` = `lg_list_create(0x10,0x40,0x10)` (include file list, §4.1).
- `ctx+0xfc31c` / `ctx+0xfc320` (via ctx+0x10000 − 0x3ce4 / −0x3ce0) = pointer pairs to functions
  0x480c40 / 0x480660, which lock/unlock **per-type mutexes** after checking a type string
  (viewgroup/layout/imageview/textview/numview/progress_bar/layout_view). Observed.
- `ctx+0xc200` = 0x104-byte current layout path buffer.
- 10 mutex wrappers allocated at ctx+0x6c,0x70,0x74,0x78,0x7c,0x80,0x84,0x88,0x8c,0x90 (0x468360 =
  malloc(0x18)+pthread_mutex_init); matching list heads include ctx+0x65f8,0x6648,0x669c,0x6708,0x6770,
  0x7258,0x7d84,0x8ed4,0xb0ac etc. Observed in 0x48b000 init disassembly.

---

## 6. Runtime view objects, per-type registries, and widgets

### 6.1 View object fields (from setter/getter functions)

The "view" object passed to the setters is the object created by the class factory for the group/widget
(type string at +0x60, name at +0x20). Fields seen in disassembly:

| Offset | Meaning | Source |
|---|---|---|
| +0x00 | vtable ptr (virtual dispatch `lw t9,0(a0); jalr t9` in tree traversal/hit-test/refresh) | 0x4391f0, 0x4396d4, 0x43964c |
| +0x20..? | name buffer (compared to `"layout_main"` at 0x45b9bc; strcpy from parser) | 0x45b900, 0x45b560, 0x4877d4 |
| +0x60..? | type string (`lg_view`/`hgl_view`; checked at 0x439454/0x45b740/0x439d30) | 0x4391a8, 0x45b6c0 |
| +0x80,+0x84,+0x88,+0x8c | rect: x,y,w,h (set by 0x45b320; used by hit-test/refresh) | 0x45b260/0x45b320 |
| +0x90,+0x94,+0x98,+0x9c | second rect (set by 0x45b3a0 together with +0xa0..; used in hit-test clipping at 0x439384..0x4393e0 and refresh 0x439638) | 0x45b3a0 |
| +0xa0,+0xa4,+0xa8,+0xac | third rect (set by 0x45b3a0) | 0x45b3a0 |
| +0xb0,+0xb4,+0xb8,+0xbc | fourth rect (set by 0x45b2e0; hit-test uses 0xb0/0xb4/0xb8/0xbc) | 0x45b2e0, 0x439350..0x4393a8 |
| +0xc0 (byte) | flag bits: two state bits set/get by 0x45ad40 / 0x45ad80 (a1=1 bit0, a1=2 bit1); used in hit-test early-out and visibility/state checks | 0x45ad40, 0x45ad80, 0x4391a8 |
| +0xc4.. | 0x40-byte attribute block copied into descriptor by 0x43a360 | 0x43a3d4/0x43a3e0 |
| +0xec, +0xf0, +0xf4 | bg colour, focus colour, background pointer (set by 0x45b060/0x45b0a0/0x45b0e0; +0xf4 resets +0x118) | 0x45b060..0x45b0e0 |
| +0xf8 | linked-list next pointer (used to walk sibling descriptors in 0x4391a8/0x45b900 and 0x485f60) | 0x43920c, 0x45b94c |
| +0xfc | child container pointer (virtual get(index)/count at +0x2c/+0x30; 0x43924c, 0x45b5dc) | 0x4391a8, 0x45b560 |
| +0x104 | dirty/layout flag set to 1 by 0x45b900 and 0x45ade0 | 0x45b9e8, 0x45ade8 |
| +0x10c | dirty flag set to 1 when geometry/colour/state changes (0x45b260/0x45b320/0x45b440/0x45adc0/0x45ade0) | setters |
| +0x110 (byte) | visibility/flag set by 0x45b440 (compared before/after; marks dirty) | 0x45b440; parser calls with 1 for `visible:"hide"` at 0x4878e0 |
| +0x114 (byte) | secondary flag set by 0x45b480 | 0x45b480 |
| +0x118 | scroll/offset state reset by 0x45b0e0; used in refresh at 0x439ad4 (if >0 enters scroll modulo path) | 0x45b0f8, 0x439ad4 |
| +0x12c, +0x134, +0x138, +0x13c, +0x148, +0x154 | callback/hook pointers or app fields (e.g. +0x154 called as `on_refresh` in 0x4396d4; +0x148 called in 0x439b0c with (view, owner, rect)) | 0x4395e0 |
| +0x160.. | scroll/range state (e.g. +0x164,+0x168,+0x168..+0x174 set by 0x43c198 from list descriptor) | 0x43c1ec..0x43c278 |

Caution: these offsets were read from functions that operate on the instantiated `lg_viewgroup`/widget
object at a particular layer. Some fields may belong to a derived class (e.g. listview) rather than the
base class; treat individual offsets as **inferred** unless listed with a setter/getter pair above.

### 6.2 Per-type registries and instance slots

`0x48b000` prepares the per-activity UI context (0xc324 bytes). Observed layout:

- Fixed arrays of **8 descriptor slots × 0x104 bytes** for widget types, e.g.:
  - textview slots at ctx+0x11e4 (slot fields incl. +0x88 path marker, +0x68 loaded image, +0x14f?)
  - imageview slots at ctx+0x3ee8
  - progress_bar slots at ctx+0x1d10
  - etc. (0x486b40 & 0x487b1c/0x487f2c loops `fp=0..7`, stride 0x104)
- Per-type linked lists (sentinels) and matching mutexes. Example live list heads: `viewgroup` ctx+0x6770
  (name at node+0xc4, view at node+0xb0), `textview` ctx+0x7258 (name +0x8a8), `imageview` ctx+0x7d84
  (name +0x90), `progress_bar` ctx+0x10000-0x712c=ctx+0x8ed4 (name +0xd8), `numview` ctx+0xb0ac;
  `layout_view`/marker descriptors at ctx+0x6708, `object` at ctx+0x6648, `layout` at ctx+0x8ed4? (see
  0x4852e0 branches for exact per-type constants; see 0x485b20 return field mapping:
  textview→node+0x48, imageview→node+0x24, progress_bar→node+0x20, viewgroup→node+0xb0,
  numview→node+0xb0? checked at 0x485e5c/0x485e70 etc).
- Lookup API: `0x4852e0(ctx, name, type_string)` locks the type mutex, linear-searches that type's list
  by name, unlocks, returns node (or 0). `0x485b20(ctx, name, type)` wraps it and returns the widget
  pointer field appropriate to the type. The type names are the binary strings: `textview`, `imageview`,
  `progress_bar`, `numview`, `viewgroup`, `layout`, `layout_view`; variant names `lg_textview` etc appear
  as class names for factory 0x43db00.
- `0x485f60(ctx, "tmp_object")` returns current parse/attribute target (used during JSON recursion).

### 6.3 Widget classes / factory names

| Class name string | Address | Evidence |
|---|---|---|
| `lg_viewgroup` | 0x932d1c | parser branch 0x487250/0x488b10 calls `0x43db00(5,"lg_viewgroup")` |
| `lg_textview` | 0x92d2f4 | parser branch 0x487b20 calls `0x43db00(5,"lg_textview")`; 0x485b20 type `textview` |
| `lg_imageview` | 0x933004 | parser refs; 0x45c3f8 also creates one for dialog base |
| `lg_progress_bar` | 0x93333c | parser branch; style check string 0x93334c |
| `lg_numview` | 0x933984 | parser branch; image digit strings 0x933990.. |
| `lg_imagebutton` | 0x932fe0 | class string; used by dialog/other UI code |
| `lg_dialog` | 0x932f08 | base dialog class; 0x45c240/0x45c380 |
| `lg_list` / `lg_listview` / `lg_list_instance` / `lg_list_thread` | 0x9324ec / 0x94dbe4 / 0x943ec4 / 0x94bf10 | generic dynamic list + listview/listthread modules |
| `lg_power_save_shutdown_timer_dialog`, `lg_output_select_dialog`, `lg_equalizer_create`, `lg_eq_menu_dialog`, `lg_lock_screen`, `lg_playing_plane_create`, `lg_bt_input_create`, `lg_smb_login_create`, `lg_scrollbar_create`, `lg_view_a_z` | rodata 0x954... / 0x953... | app widget source-path/tag strings |

Generic dynamic list implementation `0x4588c0` (create), `0x458b00` (destroy), methods at offsets
+0x18 add, +0x1c remove?, +0x2c get, +0x30 count, +0x34 foreach; mutexes from 0x468360 (pthread mutex
wrapper). `0x467fe0`/`0x468080` are a guarded malloc/free wrapper (16-byte header; frees with
0x468080). Observed.

---

## 7. Screen stack, hglview layer list, dialogs, navigation

### 7.1 Activity manager (only two activities, single current)

| Item | Address / value | Evidence | Confidence |
|---|---|---|---|
| Activity table | 0xa95058, 8-byte entries `{activity_obj, name_ptr}`; entries: `lg_activity_main` 0x92d530, `lg_activity_charge` 0x92d300 | read from `.data` at 0xa95058; 0x43d380 loops it | High / observed |
| Create activity objects | 0x43d380 (called from `lg_gui_init` 0x476ac0) | for each name: `0x43db00(4, name)`; stores object into table entry; logs `create %s fail` (0x92d4dc) / tag `lg_activity_mng` 0x92d4cc; clears globals | High / observed |
| Destroy activity objects | 0x43d840 (called from `lg_guimain_done` 0x475c80; logs `lg_activity_mng_done`) | loops table calling 0x43dbc0 destructor; zeros current/next/quit | High / observed |
| Globals | current = 0xae8318; next = 0xae831c; last/aux = 0xae8320; quit = 0xae8324 (BSS, zero-init) | 0x43d6e0, 0x43d428, 0x43d900 | High / observed |
| Get current activity | 0x43d900 returns `*(0xae8318)` (used by ~50 UI helpers) | disassembly 0x43d900 | High / observed |
| Switch request | 0x43d540(param, activity_name) builds `{mode=1, param, name}` on stack and calls 0x43d420 | wrapper 0x43d540; 0x43d420 checks `mode==1`, searches table by name; on match stores target in 0xae831c and `memcpy(target+0x14c, req, 16)` (target gets +0x14c=1, +0x150=param, +0x154=name) | High / observed |
| Shutdown / null request | 0x43d420 with req null or mode!=1 sets current+0x134=1; null request also sets 0xae8324=1 (quit) | 0x43d420 paths 0x43d4f4/0x43d454 | High / observed |
| Activity manager loop | 0x43d6e0 (`lg_activity_mng_running`), called from `lg_guimain` thread 0x475c40 | sets current=next; while current: sets current->+0x20=arg, calls vtable +0x25c (main step); on return swaps current=next, clears next; sleeps 10 ms (`0x468420(10)`) when idle; exits on nonzero return or quit flag; logs `running activity %s` 0x92d544 | High / observed |
| Initial main activity launch | `0x43d6a4` calls `0x43d540(..., "lg_activity_main")`; `0x43d580` checks `/mnt/sd_0/...ota`? (`%sota`, `/mnt/sd_0/` at 0x92d4ec/0x92d4f4) and logs `lg_test_program start`; `0x43d600` does `lg_power_off` shutdown sequence | 0x43d6a4/0x43d580/0x43d600 disasm; entry refs 0x43d540 | Medium-High / observed; which caller triggers 0x43d6a4 not found via direct JAL (open question) |
| Switch examples | USB-insert handler 0x4532c0 → `0x43d540("usb_insert", "lg_activity_main")` at 0x4533c8; mount/tf paths call 0x43d540 too (0x453790/0x453884) | 0x4533bc `lui a0,0x93; addiu a0,0x12f4` = "usb_insert"; `a1=0x92d530` "lg_activity_main" | High / observed |

Activity object core layout (observed from 0x43ab40 and 0x43d6e0/0x43ab40):

| Offset | Meaning |
|---|---|
| +0x20 | manager's back-pointer (`sw s1,0x20(v0)` in manager loop) |
| +0x24 | UI context pointer (malloc 0xc324; layout/widgets/canvas lists) |
| +0x34,+0x38 | doubly-linked list head/prev = **hglview layer list** (sentinel initialized 0x43ab40; nodes 0x1c bytes from 0x439df0; tail insert) |
| +0x50 | **canvas cache list head** (0x47c220 called from 0x43ab40; each item 0x70 bytes from 0x47c020 keyed `"canvas_%s"`) |
| +0x128 | **dirty hglview list** (created by 0x43a960: `lg_list_create(0x40,0x20)`, error log `create hglview_dirty_list error` 0x92d23c) |
| +0x12c | extra list (`lg_list_create(0x10,0x10)`) |
| +0x134 | "end/leave current activity" flag checked in manager loop |
| +0x14c..+0x15b | 16-byte parameter block written by switch (mode/param/name) |
| +0x1fc..+0x23c | input/timer state (0x43b1e0: codes 4/6/0x64; e.g. +0x208 enables timer calls, +0x214/+0x218 drag state, +0x224/+0x228 timestamps) |
| +0x268..+0x284 | function-pointer vector set by 0x43ab40 to 0x438cc0..0x438da0 (0x438cc0 lock, 0x438ce0?, 0x438d00, 0x438d20, 0x438d40, 0x438d60, 0x438d80, 0x438da0 — wrapping pthread mutex lock/unlock; called as +0x270/+0x274 around scene/render ops) |
| +0x25c | activity main-step callback called by manager loop each iteration |
| +0x2a0,+0x2a4 | per-activity callbacks set by 0x4e1f60 (0x4e1c60/0x4e1c20); +0x294 list head |
| +0x154 | activity name string (e.g. `lg_activity_main`); 0x43b8c8 checks `strcmp(..., "lg_activity_charge")` to suppress input on charging screen |

### 7.2 Hglview layer list (in-activity overlays/screens)

| Item | Address | Evidence | Confidence |
|---|---|---|---|
| Add layer | 0x439df0 (called from 0x43a360/0x43a4c0) | logs `create hglview=%s` 0x92d1f4; alloc node 0x1c; copies 5 words from descriptor (surface/layer, callbacks etc) into node+8; appends at activity+0x34 tail (via +0x38) | High / observed |
| Open/construct layer | 0x43a360 (no name arg?) and 0x43a4c0 (name arg) | 0x43a360 checks viewgroup type string at view+0x144? contains `hgl_view`; copies 0x40-byte view node+0xc4; sets callback fields +0x44=0x43afe0 (refresh), +0x48=0x43b8c0 (input), +0x4c=activity, +0x50=surface from `0x8b3800` (layer create); calls 0x439de0, 0x51b9e0, 0x51f500, 0x439140 | Medium-High / observed (some field offsets inferred) |
| Remove layer by name | 0x43a890 | logs `LINE= %d,remove hglview=%s` 0x92d220; locks +0x270; walks list +0x34; strcmp node payload name; calls 0x43a7c0 and frees layer via 0x8afe40; unlocks +0x274 | High / observed |
| Find layer by name | 0x43b560 → returns node payload +0? (node+8); 0x43b6c0 → returns node+8+0x10?; 0x43b640/0x43b680 get/set field +0x38 of found descriptor; 0x43b6c8.. etc | 0x43b560 loops list +0x34, strcmp with descriptor name; logs *no*; 0x43b680 writes +0x38 | High / observed |
| Find root "layout_main" | 0x45b900 (caller helper with 651 callers) walks via +0xf8 until name `layout_main`, then calls 0x45b560(previous, arg0, &pt, view) and marks view+0x104=1; 0x45b6c0 (1 caller 0x461670) searches tree for type `hgl_view` + name `layout_main`, calls 0x45b560 and sets +0x104=1 | `layout_main` 0x92d3dc; `hgl_view` 0x92d16c; 0x45b560 recursively walks child container (+0xfc, virtual count +0x30/get +0x2c) accumulating x/y from view+0x80/0x84, then calls 0x45b500 → 0x8b3960(surface, rect, 0) to invalidate | High / observed (exact argument roles partly inferred) |
| Global view lookup | 0x4852e0 / 0x485b20 (name+type) used by app code ~hundreds of call sites | type dispatch list; 0x485b20 returns widget handle fields; errors/param null handled | High / observed |

### 7.3 Dialogs

| Item | Address / value | Evidence | Confidence |
|---|---|---|---|
| Compiled dialog descriptor table | 0xa96908 (file off 0x696908), 184 entries × 0x164 bytes | entry layout: `char filename[0x104]` (e.g. `no_tf.dlg`), `char viewgroup_name[...]` at +0x104 (always `vg_dialog_<base>`), callback ptr at +0x14c (66 entries = 0x47f3e0 default, 117 = 0, 1 = 0x5037c0), rest zero/padding | High / observed |
| Lookup helper | 0x47f600(name, out) | formats base `z:\layout\theme%d\` + `dialog\` via 0x4245c0, strcats table entry filename, `strstr(".dlg")` and truncates to compare against requested dialog name (without `.dlg`); on match copies 0x104 filename/path + 0x60 metadata to out | High / observed |
| Table usage | 0x47e9a0, 0x47ec00, 0x47ee60, 0x47f0a0 call 0x47f600 | 0x47ec00 allocates 0x7c dialog object, pthread mutex at +0x10, sets +0x34=0x190, copies options, calls 0x47f600, then finalize/load path: `0x48ae60(ctx, pathbuf, 0)` loads/parses `.dlg` file; looks up root `viewgroup` via 0x485b20; creates/attaches layer/canvas etc | Medium-High / observed (source arg details inferred) |
| Dialog list | global `0xb92234` (`.bss`, zero) | 0x45c240 creates `lg_list_create(0xa,4)` (10 pointers) at 0xb92234; error `create dialog list failed` 0x932f14; 0x45c2a0 destroys; 0x45c2e0 stub; 0x45c320 frees views | High / observed |
| Dialog base init | 0x45c380 | sets function pointers +0x12c/+0x134/+0x13c/+0x138, creates list (2,4) at +0xfc, sets +0x180/+0x184/+0x188 hooks, creates `lg_imageview` 0x933004 and `lg_textview` 0x92d2f4 via `0x43db00(5, name)`, adds both via 0x45bf40, stores at +0x178/+0x17c; error `create viewgroup fail` 0x932f54 / `add dialog to dialog list fail` 0x932f6c / `lg_dialog_init param error failed` 0x932f30 / `set view param error` 0x932f8c / `set view window is empty` 0x932fa4 | High / observed |
| Default dialog callback | 0x47f3e0 | `0x45b000` then `0x47e8c0(obj,1)` (close/dismiss path); 66 entries reference it | Medium / observed |
| Dialog strings in binary | `.dlg` filenames list at 0x696908.. (184 entries) plus names at 0x969xxx; single string `.dlg` 0x943a00, directory `dialog\` 0x9439f8 | rodata | High / observed |
| File example | `theme1/dialog/settings_play_mode.dlg` root `vg_dialog_settings_play_mode` (260×250 at 50,110), children rows with `img_path`/`focus_color` | resource | High / observed |

Other dialog-related UI code creates dialogs directly (e.g. `lg_output_select_dialog` at 0x556418,
`lg_lock_screen` 0x556e3c, `lg_eq_menu_dialog` 0x556d74) and several use `lg_dialog_create` strings at
0x939990/0x9399a4. The 184-entry table is the **declarative** dialog set; 117 entries have a null
callback and are likely opened by matching app code rather than a generic default handler (inferred).

---

## 8. Rendering, canvases, and redraw invalidation

### 8.1 Canvas cache per hglview/viewgroup

| Function | Address | Behaviour | Confidence |
|---|---|---|---|
| canvas list init | 0x47c220 | sets list head/prev at a0+0x50 (activity object) | High / observed |
| canvas create | 0x47c020 (called from wrappers 0x47c270, 0x47c2f0) | args (activity, view-name, ???); `0x485b20(*(activity+0x24), *name, "viewgroup")` to get viewgroup; w=view+0x88, h=view+0x8c; alloc 0x70 item; `sprintf(item+8, "canvas_%s", name)` (0x92d198); alloc `w*h*4` zeroed buffer at item+0x48; item+0x64=w,+0x68=h,+0x54=w; item+0x58=a2; item+0x6c=from 0x476d20(); add to activity+0x50 list; returns item | High / observed |
| canvas destroy by name | 0x47c360 | format `canvas_%s`; lock +0x278; find list item by strcmp(name,item+8); unlink; memset/free item+0x48 buffer (w*h*4); free item; unlock +0x27c | High / observed |
| canvas lookup/draw target | 0x47c480 | lock; find canvas by name, check y range (item+0x58..+0x68) vs request; if item+0x4c == 1 special path; else allocate 0x476d20 object/call +0x48 with name; returns pointer via out arg; error returns | Medium / observed (semantic name inferred) |
| rect copy | 0x47c800 | blits rectangle: src rect a1, dst rect a2, pitch at surface+0x34, row loop memcpy (0xa6f110); handles 32-bit pixels | High / observed |
| rect fill | 0x47c8e0 | fills rectangle a1 with colour a3 on surface a0 (fast row loop; also 0x47ca00 variant with clipping/pattern) | High / observed |
| 2D rect helpers | 0x8b2900 intersect/subtract rect; 0x8b03e0 alloc node; 0x8b3800 create layer/surface; 0x8b3960 surface invalidate; 0x8afe40 destroy/free layer | 0x8b3960: reads surface+0x44 (if 0 returns); alloc 0x10 rect node; sets flag 0x40000000; intersects with surface+0x40 clip; calls 0x8b33a0(list at surface+0x34, rect) ; then 0x8afdc0 merges/subs dirty rects | Medium-High / observed |

The canvas buffer is 32-bit (w*h*4) matching the app XRGB8888 framebuffer; actual LCD output goes
through `hgl_fb` (0x4741e8/0x474680/0x474960/0x474a60) using the ioctl contract documented in
`docs/research/display.md`. Observed call sites: 0x47422c GET_EMPTY_BUF, 0x474264 START_DMA,
0x4749a4/0x474aa4 SET_SLEEP.

### 8.2 Scene render and dirty flow

| Step | Address | Evidence | Confidence |
|---|---|---|---|
| Refresh callback per hglview descriptor | 0x43afe0 (stored at descriptor +0x44 by 0x43a430/0x43a5e8) | args (owner, ???); gets activity `*(a0+0x50)`; gets ctx `*(activity+0x24)`; looks up named `viewgroup` via 0x485b20; calls 0x43af40(view, view+0x20); looks up node via 0x4852e0; reads node+0x18 (canvas?); if node+0xac nonnull takes its first word; builds 16-byte rect struct on stack; calls 0x4395e0(a0, a1, &rect, a3=a1 arg); returns -1 on null/missing/global 0xa95054==0 | Medium-High / observed |
| Per-hglview draw/scroll/tile | 0x4395e0 (called from 0x43afe0 at 0x43b0b0) | logs `line=%d no redraw` 0x92d184 on null s3/arg; computes clip rect intersection from view fields +0x88/+0x8c/+0x98/+0x9c; for scrolling (`view+0x118 > 0`) uses modulo by view height and up to 8 tiles (0x24-byte tile entries) calling 0x47c260 and 0x47c480/0x47c800/0x47c8e0; calls view+0x148 hook if present else logs `no on_refresh function` 0x92d1a4; calls view+0x154 callback; uses `canvas_%s` (0x92d198) name with `(s0)` view name | Medium-High / observed |
| Scene renderer | 0x453ff4 (`hgl_scene_render` begin/end logs 0x9313e0/0x9313f8) | logs begin (`0x468580`); calls vtable+0x270 (lock); walks list at scene+0x34 (node->+8 payload; reads payload fields +0xc/+0x10/+0x18); calls 0x8b3960(payload, &rect, 0) for each; calls vtable+0x274 (unlock); calls 0x469ea0 (likely present/flip on fb); logs end; returns 0 | Medium-High / observed; entry uses no direct JAL xref found (may be called via pointer/table) |
| Per-view dirty flags | view+0x104, +0x10c | setters: 0x45b260/0x45b320 geometry change sets +0x10c=1; 0x45b440 colour/visible change sets +0x10c=1; 0x45adc0 sets +0x10c; 0x45ade0 sets +0x104 and +0x10c; 0x45b900/0x45b9ec sets view+0x104=1. No central invalidation queue observed in setter itself | High / observed |
| Dirty hglview list | activity+0x128 (0x43a960 creates lg_list 0x40×0x20; error string 0x92d23c) | No direct callers found to add/iterate dirty list outside 0x43a960/0x43ab40; likely used by 0x43afe0/0x4395e0 scheduling (open question) | Medium / observed list creation; usage inferred |
| Notice/periodic layout refresh | 0x43b1e0 handles event codes 4 (motion/drag?), 6 (timer tick: uses `abs`/clock via 0xa6f130, activity+0x120 elapsed; if state==1 walks hglview list +0x34), 0x64 (touch up/fling? clears +0xd4,+0x100..+0x10c, timer state) | Called from input dispatcher 0x43b8c8 at 0x43baac/0x43bacc/0x43bbbc | Medium / observed |

**Practical reading**: the toolkit does not use a single global framebuffer "dirty rectangle list" exposed
to widgets. Widgets set local dirty bits; app/UI code calls refresh helpers (`0x43afe0` via stored
callback, or explicit `0x4395e0`/scene invalidate). The hglview canvas/cache and surface dirty-rect lists
are the mechanism that turns changed areas into blits. Exact polling cadence and who walks
activity+0x128 remain open (see §12).

---

## 9. Input, touch, hit-testing (toolkit side; see p33 for full input RE)

| Function | Address | Behaviour (observed) |
|---|---|---|
| Activity input dispatch | 0x43b8c8 | gets activity from `*(a0+0x50)`; ignores touch when `activity+0x154 == "lg_activity_charge"` (0x92d300); event type from `*(a1)`: values seen 1,4,5,6,7,10,0x64. Type 4 updates activity+0x110/+0x114/+0x118 from event and calls 0x43b1e0(...,4); type 5 updates +0x100..+0x10c; type 6/0x64 call 0x43b1e0 if +0x208 enabled; iterates hglview layer list at activity+0x34, matching event target name (strcmp with node+0x3c name), then dispatches: type 7 -> checks node+0x64 etc, type 4 -> calls 0x4391a0(activity?, layer node, view, event), other -> `0x4391a0`. Logs `touch down-- hglview:%s` (0x92d314), `touch up-- hglview:%s` (0x92d330), `fling-- hglview:%s` (0x92d348) when debug global 0xae8300 nonzero |
| View-tree hit-test/touch recursion | 0x4391a8 (and wrapper/thunk 0x4391a0) | args (a0,a1, view a2, event a3); first tests event type 4 special block; invokes view virtual method at vtable+0; iterates child container at view+0xfc (virtual +0x30 count, +0x2c get) and recurses; checks view type at +0x60 == `hgl_view` (0x92d16c) for special scroll/coordinate handling using rects at +0x80..0xbc; calls 0x45ad40(view,0/1) (flag reset/set) and 0x45ad80(view,1/2) (flag test) |
| App touch callbacks | strings `%s %d  on_touch  %d  (%d,%d)` 0x955e.. (in app dialog code), `*_on_touch` names (cancel/sure/voice/metal/pop..., 0x95b...) | App dialogs/widgets register touch callbacks; toolkit passes events to those callbacks. Observed app usage, not framework dispatch table |
| Touchscreen backend | 0x473da8/0x474060/0x4741e8 logs `hgl_ts` (`Found %s`, `Capture the time changes`, `ts is ready`, event0/1 init fail) | Hardware input; covered by display.md/k13-touch; toolkit uses `hgl_ts` polling |

---

## 10. Confidence summary / what is solid vs inferred

**Solid (high confidence, directly observed in code/resources):**
- JSON format, duplicate-key reliance, theme1/2 counts, marker keys and types, `hgl_view` vs `lg_view`
  split.
- Main load chain addresses 0x43ab40 → 0x48b000 → 0x4845c0 / 0x48ac20 → 0x486b40; includes 0x48ace0.
- Class factory 0x43db00 and key class names (`lg_viewgroup`, `lg_textview`, `lg_imageview`,
  `lg_progress_bar`, `lg_numview`, `lg_dialog`, `lg_imagebutton`).
- Activity table 0xa95058 with exactly 2 activities, globals 0xae8318/1c/24, switch 0x43d540/0x43d420,
  manager loop 0x43d6e0.
- Hglview layer list add/find/remove (0x439df0/0x43b560/0x43a890), canvas create/destroy/fill/copy
  (0x47c020/0x47c360/0x47c800/0x47c8e0), diff rect invalidate 0x8b3960, scene render 0x453ff4.
- 184-entry dialog descriptor table 0xa96908 and lookup 0x47f600.

**Medium / inferred:**
- Exact semantics of some view rect fields (+0x90..0xbc) and flags (+0xc0, +0x104, +0x10c, +0x110,
  +0x114) beyond "geometry/colour/visibility dirty/state."
- How `zorder` sorting happens and whether the hglview list is re-sorted at draw time.
- Exact dismiss/timeout behavior of dialog objects (+0x34=0x190), and which of the 4 dialog create
  functions maps to which app call.
- Path alias mapping `z:`/`v0:`/`a:` to real mounts (`/usr/resource`, `/mnt/sd_0`, `/data`).
- Value ranges for `part`, `bd_min_x/max_x`, `measure`, `move_cb`.

**Not established (open questions):**
1. Exact ordering/scheduling of redraw: who traverses activity+0x128 dirty hglview list, and the tick
   rate of the timer path (0x43b1e0 code 6 uses elapsed milliseconds but no cadence constant found).
2. What `hgl_view` flag bit meanings are (`+0xc0` bits 1/2; `flag` keywords stored where?) — need
   cross-check with parser number/bool branch (0x486c70) field offsets.
3. `zorder` comparator confirmed at 0x47f7a0 (`*(a0+0xc)-*(a1+0xc)`) but no caller found; whether used
   for canvas/layer/child order is unverified.
4. How touch focus/selection works at framework level (app code seems to implement focus per widget
   with callbacks and `focus_color`/`img_focus_path`); no global focus manager string/table found.
5. Meaning of `part` (8/13/14/32/11) and scrollbar/listview template cloning bounds (belongs partly to
   p34/p45).
6. `0x453ff4` (hgl_scene_render) has no direct JAL xref found; its caller (function pointer/layer
   callback) is unknown.
7. Whether `lg_view` vs `hgl_view` affects hit-testing only or also allocation/canvas creation; canvas
   create requires a `viewgroup` by name and is invoked per refresh; exact number of canvases in use at
   runtime unknown.
8. All runtime behavior remains unverified on device (static analysis only).

---

## 11. Address index (quick lookup)

| Address | Inferred name / role |
|---|---|
| 0x423920 | system config getter (id 4 = theme index; 0x51 = external theme flag/string) |
| 0x4245c0 | format resource path `z:\layout\theme%d\%s` |
| 0x438cc0..0x438da0 | small mutex/scene method stubs installed in activity +0x268..+0x284 |
| 0x4391a0/0x4391a8 | view-tree touch/hit-test recursion |
| 0x4395e0 | hglview draw/scroll/tile refresh routine |
| 0x439d00 | helper (searches `hgl_view` type string at +0x144; parses `##N`) |
| 0x439df0 | add hglview layer node to activity+0x34 (`create hglview=%s`) |
| 0x43a360 / 0x43a4c0 | open/construct hglview layer (calls 0x8b3800, 0x439de0) |
| 0x43a890 | remove hglview layer by name |
| 0x43a960 | create dirty hglview list at activity+0x128 |
| 0x43ab40 | common activity init (ctx, main.json load, lists) |
| 0x43afe0 | per-hglview refresh callback (stored +0x44) → 0x4395e0 |
| 0x43b1e0 | input/timer event handler (codes 4/6/0x64) |
| 0x43b560 / 0x43b6c0 / 0x43b640 / 0x43b680 | hglview layer lookup/get/set |
| 0x43b8c8 | activity touch/input dispatch |
| 0x43d380 | create activity objects from table 0xa95058 |
| 0x43d420 / 0x43d540 | activity switch request / wrapper(param, activityName) |
| 0x43d6a4 / 0x43d6e0 | launch main / activity manager loop |
| 0x43d840 | destroy activity objects |
| 0x43d900 | get current activity (0xae8318) |
| 0x43db00 / 0x43dbc0 | instantiate class (id,name) / destroy object |
| 0x45b000/0x45ad40/0x45ad80/0x45b060/0x45b0a0/0x45b0e0/0x45b260/0x45b2e0/0x45b320/0x45b3a0/0x45b440/0x45b480 | view object property setters/getters |
| 0x45b560 / 0x45b900 / 0x45b6c0 | absolute-rect traversal / find layout_main / find hgl_view layout_main |
| 0x453ff4 | hgl_scene_render (begin/end logs) |
| 0x4588c0/0x458ae0/0x458b00 | lg_list create/wrapper/destroy |
| 0x45c240/0x45c380 | dialog list init / dialog base class init |
| 0x4741e8/0x474680/0x474960/0x474a60 | hgl_fb present/init/suspend/resume (ioctl contract in display.md) |
| 0x47c020/0x47c220/0x47c270/0x47c2f0/0x47c360 | canvas create/list init/create wrappers/destroy |
| 0x47c480/0x47c800/0x47c8e0 | canvas find+measure / rect blit / rect fill |
| 0x47e9a0/0x47ec00/0x47ee60/0x47f0a0 | dialog create paths using table lookup 0x47f600 |
| 0x47f3e0 | default dialog callback (66 table entries) |
| 0x47f600 | dialog descriptor table lookup by name |
| 0x481c20 | string-property applier for layout parser |
| 0x483ac0/0x483c00/0x483d60/0x483ec0/0x484020/0x484180 | per-type descriptor finalization helpers |
| 0x484520/0x4845c0 | theme path fallback / read layout file |
| 0x486b40 | recursive JSON layout walker |
| 0x4852e0/0x485b20/0x485f60 | find registry node by name+type / return widget handle / current object |
| 0x48ac20/0x48ace0/0x48ae60 | parse JSON into ctx / load includes / load named layout |
| 0x48b000/0x48b288 | layout context load / layout context destroy |
| 0x8b2900/0x8b3800/0x8b3960/0x8afdc0 | rect intersect / layer surface create / surface invalidate / dirty-rect merge |
| 0x48dfa0 | list/background thread start (per activity) |
| 0x4e1f60 / 0x51fa40 | lg_activity_main / lg_activity_charge init (main.json format) |
| 0x475c40 / 0x475c80 / 0x476ac0 | lg_guimain thread / teardown / init sequence |
| 0xa95058 | activity table (2 entries) |
| 0xa96908 | dialog descriptor table (184 × 0x164) |
| 0x92d16c / 0x92d178 / 0x92b4dc | strings `hgl_view`, `lg_activity`, `lg_view` |
| 0x92d2f4 / 0x932d1c / 0x933004 / 0x93333c / 0x933984 | class names lg_textview / lg_viewgroup / lg_imageview / lg_progress_bar / lg_numview |

---

## 12. Reuse hints for a forward player (brief)

- If re-implementing layouts: parse JSON **preserving duplicate keys** and ordered child list (cJSON
  does this); treat `.view` root as viewport+content with its own offscreen layer, child `lg_view` as
  relative layout group; resolve `text` via language `str/*.ini`.
- The stock UI already has a complete `.dlg` asset set (165 files theme1) with compiled geometry/name
  table; a compatible renderer can reuse `.dlg` names/descriptors (`vg_dialog_<name>`) and JSON directly.
- For drawing, the stock toolkit is a software 2D blitter on a 32-bit surface (0x47c800/0x47c8e0), not
  a GPU; the hglview canvas model (`canvas_<viewname>`, w*h*4) is a straightforward dirty-rect cache.
  LVGL (display.md §5) would replace this layer, but the JSON/theme resources are a good source of screen
  layouts and strings.
