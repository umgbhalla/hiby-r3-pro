# p32 — `hiby_player` framebuffer backend (static RE)

Role: `p32-fb-backend`. Date: 2027-01-01. Work is static only: no device, adb, USB, emulator or firmware execution; no files outside this report and my scratchpad were written.

Target: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`
- ELF32 MIPS32r2 LE, stripped, base `0x400000`, size 7,236,200 bytes, sha256 `d468ed2c281538469a6b28d33dcf545b7b79ec84dda906d462364814f8a5eb74`.
- Disassembly/discovery: Homebrew LLVM 23.1.7 `llvm-objdump -d` (the only local MIPS disassembler that handled the whole binary cleanly; rizin 0.7x was used only as a cross-check), custom `python3 -I` xref/string scanners in my scratchpad. Ghidra was not needed for the player (all cited code is small, direct MIPS); the kernel-side ioctl contract was not re-derived here and is cross-referenced to `docs/design/RE-FINDINGS.md` (Ghidra decompilation of the reconstructed kernel), `docs/research/display.md` and `docs/research/verify-a.md`.
- Labels used below: **observed** = in `hiby_player` bytes/disassembly; **inferred** = my interpretation from observed code/data; **cross-check** = taken from the existing kernel reports and not independently re-derived here. Names such as `hgl_fb_get_empty_buf` are descriptive labels, not symbols (the binary is stripped); addresses are authoritative.

Everything in this module is the player's own `hgl_fb` layer: the string prefix is literally `"(hgl_fb: ...)"` (all logs below). The module is linked statically into `hiby_player`; there is no separate hgl/libfb shared object in the rootfs.

---

## 1. Short answer / most important findings

| # | Finding | Confidence / status |
|---|---|---|
| 1 | The player FB backend occupies `0x4741c0`–`0x474b1c` (plus its state in `.bss` at `0x1192a18`–`0x1192a78`). Init is `0x474680`, deinit `0x474880`, rect blitter `0x4742a0`, acquire/commit wrapper `0x4741e0`. | observed, high |
| 2 | It opens `/dev/fb0` `O_RDWR`, calls `FBIOGET_FSCREENINFO` (`0x4602`) and `FBIOGET_VSCREENINFO` (`0x4600`), then `mmap64(NULL, smem_len, PROT_READ\|PROT_WRITE, MAP_SHARED, fd, 0)`. It never calls `FBIOPUT_VSCREENINFO` or `FBIOPAN_DISPLAY` during init. | observed, high |
| 3 | Buffer count is computed as `smem_len / (line_length * yres)` (integer division → 2 on stock geometry). Blitter buffer base is `mmap + ((smem_len / nbuffers) * idx & ~3)`. For stock values `smem_len=1,384,448`, `line_length=1440`, `yres=480`, `smem_len/2=692,224=0xa9000`. | observed formula + cross-check geometry, high |
| 4 | `fb_bpp` is derived from `varinfo.bits_per_pixel`: `< 17` ⇒ 16, else 32. Stock is 32. | observed, high |
| 5 | Exact FB ioctl call sites in the player: `GET_EMPTY_BUF 0x80044660` @ `0x474234`; `START_DMA 0x80044661` @ `0x47426c` (arg `NULL`, kernel ignores it); `SET_SLEEP 0x80044620` @ `0x4749a4` (resume, arg 0) and @ `0x474ab4` (suspend, arg 1); `FBIOPAN_DISPLAY 0x4606` @ `0x4749d0` (resume only, arg `&varinfo`); `FBIOGET_FSCREENINFO 0x4602` @ `0x474708`; `FBIOGET_VSCREENINFO 0x4600` @ `0x474720`. No `WAIT_IDLE 0x80044630`, no `FBIOBLANK`, no `FBIOPUT_VSCREENINFO`. | observed, high |
| 6 | Rotation argument is inverted relative to pixel movement: default setting `0` selects the **180° rotated** blit path (destination starts at `(xres-1-x, yres-1-y)` and walks backwards); setting `180` selects the direct, unrotated copy. Default setting is 0, so the stock player always writes the panel upside down relative to its own (x,y) coordinates unless the setting is changed to 180. | observed, high |
| 7 | The blitter copies 32 bpp XRGB8888 source words to the selected 32 bpp framebuffer buffer with an un-decoded Ingenic XBurst MXU load/store pair (`0x70600454` / `0x70800455` or `0x708ffc55`); it is *not* a SIMD vector blit, it is a word-copy loop using MXU memory ops with pointer update. It has no alpha blending and no clipping/bounds checks. | code observed, MXU semantics inferred, high on behavior |
| 8 | The 16 bpp path converts XRGB8888→RGB565 in scalar code and is unreachable on stock (kernel accepts only bpp 24/32 per `display.md`). It also advances the source pointer by `0xc` bytes per pixel and has a row adjustment inconsistent with a 4-byte-pixel stride; likely dead/buggy code. | observed quirk, high; dead code interpretation inferred |
| 9 | The backend itself has **no per-framebuffer damage table**. Double-buffer state is only `last_idx` (`0x1192a24`), written by `GET_EMPTY_BUF` and read by the blitter. Dirty-rectangle/object clipping lives in the upper graphics layer (`0x8b0b00` present path, `0x8b0420`/`0x8b0700` selector, `0x8b30e0` rect clipper/splitter, `0x8b3d40` per-object blitter); the blitter accepts an array of rects but both stock call sites pass `nrects=1`. | observed, high; upper-layer invariants partly inferred |
| 10 | No user-space vsync/TE wait. Pacing comes from blocking `GET_EMPTY_BUF` in the kernel (2 ms sleep poll) plus explicit `usleep(ms*1000)` calls: boot animation sleeps 50 ms/frame (`0x458cac`), one present wrapper sleeps 10 ms (`0x453498`), screen-on sleeps 100 ms after resume (`0x469ed4`). | observed (sleep unit) + cross-check GET behavior, high |
| 11 | Backlight is driven through sysfs `/sys/class/backlight/pwm-backlight.0/brightness` (rodata `0x935be0`), not ioctl. Brightness input is scaled `trunc(x/100*241)+14` (100 → 255, 0 → 14) and written as decimal text with a trailing NUL. Screen off explicitly writes `0` then suspends the LCD; screen on resumes, calls `FBIOPAN_DISPLAY`, sleeps 100 ms, then restores the cached brightness. | observed, high |
| 12 | The FB module also supplies a static 0x60000-byte BSS arena (`0xb92a18`, ending exactly at `0x1192a18`) to the graphics library's pool allocator via `0x4741c0`, called from `0x8b5160` during graphics init. | observed, high; role as gfx heap/arena inferred |

---

## 2. Module layout, state and static data

### 2.1 State globals (`.bss`, observed references)

All backend state is global (single-threaded assumptions; no lock in user space). Addresses are directly referenced from the functions listed.

| Address | Meaning | Writers / readers (observed) | Confidence |
|---|---|---|---|
| `0x1192a18` | `g_fb_ready` (u32; set 1 in init, 0 in deinit) | set at `0x4747e0`, cleared `0x474890`; checked `0x4741e4`, `0x4742a4`, `0x47468c`, `0x474974`, `0x474a74` | observed |
| `0x1192a1c` | `g_fb_buffers` = `smem_len / (line_length * yres)` (2 stock) | set `0x474790`, read `0x47421c` (GET guard), blitter `0x474318`/`0x4744c0` | observed |
| `0x1192a20` | `g_fb_fd` (`/dev/fb0` fd; also init return value) | set `0x4746f8`, read `0x474228`/`0x4746b0`/`0x474884`/`0x4749a0`/`0x474aa0` | observed |
| `0x1192a24` | `g_fb_last_idx` (index returned by last `GET_EMPTY_BUF`; init 0) | set `0x474250` (GET), cleared `0x4747d4`; read by blitter `0x474314`/`0x4744c8` | observed |
| `0x1192a28` | `g_fb_rotation_setting` (0 or 180; default 0) | set `0x4748f8`; read `0x4742bc`, `0x474948` | observed |
| `0x1192a2c` | `g_fb_bpp` (16 or 32, derived from `varinfo.bits_per_pixel`) | set `0x4747c4`, read blitter `0x47430c` | observed |
| `0x1192a30` | `g_fb_mmap` (mmap base of fb0) | set `0x474760`, read `0x474324`/`0x4744d0`, unmap `0x4748a8` | observed |
| `0x1192a34` | `g_fb_fixinfo` (`struct fb_fix_screeninfo`, 0x44 bytes through `0x1192a77`); `smem_len` at +0x14 = `0x1192a48`, `line_length` at +0x2c = `0x1192a60` | filled by `FBIOGET_FSCREENINFO` at `0x47470c`; read at `0x474730`, `0x474768`, blitter `0x474328`/`0x474348`/`0x4744d4`, unmap length `0x4748b8` | observed |
| `0x1192a78` | `g_fb_suspend` (u32 flag; doubles as user pointer passed to SET_SLEEP) | set to 1 before suspend ioctl `0x474ab8`, set to 0 before resume ioctl `0x4749b8`; read in log args | observed |
| `0xb92978` | `g_fb_varinfo` (`struct fb_var_screeninfo`, 0xa0 bytes, ends at `0xb92a18`); `xres` +0, `yres` +4, `bits_per_pixel` +0x18 | filled by `FBIOGET_VSCREENINFO` at `0x474724`; passed to `FBIOPAN_DISPLAY` at `0x4749d0`; read init `0x47476c`/`0x47479c`, blitter `0x47436c`/`0x474370`/`0x47451c` | observed |
| `0xb92a18` | static 0x60000-byte arena, ends exactly at `0x1192a18`; returned by `0x4741c0` | `0x4741c0` writes pointer into out args; `0x8b5160` initializes pool with it | observed pointer/size; purpose inferred |

### 2.2 Adjacent non-FB code (do not confuse)

- `0x474060` is `hgl_ts_init` (timerfd 32 ms, strings `(hgl_ts: ...)` at `0x9383cc`/`0x93840c`), called from main after FB init; `0x474160` is its deinit. `0x474050` is padding/nops before it.
- `0x474b20` is a small Euclidean GCD helper (callers `0x474e68`, `0x475018`, `0x475168`), and `0x474b80` is the timer/callback scheduler using state `0x1192a7c`+. These are immediately after the FB functions but are not FB backend code. FB state ends at `0x1192a78`; timer state starts at `0x1192a7c`/`0x1192a80`.

---

## 3. FB ioctl call-site audit

I scanned every `jal 0xa6fb60` (`ioctl` PLT entry) and every `lui $r,0x8004` in the whole player `.text` to avoid missing computed ioctl numbers. Results relevant to fb:

| Call site | Argument setup (`a0,a1,a2`) | Request constant | Observed behaviour | Confidence |
|---|---|---|---|---|
| `0x474708` in `hgl_fb_init` | `fd, 0x4602, &g_fb_fixinfo` | `FBIOGET_FSCREENINFO` (`0x4602`) | fills `0x1192a34`; on `<0` prints `0x9384b8` and closes fd, returns -2 | observed |
| `0x474720` in `hgl_fb_init` | `fd, 0x4600, &g_fb_varinfo` | `FBIOGET_VSCREENINFO` (`0x4600`) | fills `0xb92978`; on `<0` prints same generic string `0x9384b8`, closes fd, returns -3 | observed |
| `0x474234` in `0x4741e0` (cmd 1) | `g_fb_fd, 0x80044660, sp+0x18` | `GET_EMPTY_BUF` (`0x80044660`) | writes chosen buffer index into stack word; result stored to `0x1192a24` | observed |
| `0x47426c` in `0x4741e0` (cmd 2) | `g_fb_fd, 0x80044661, NULL` | `START_DMA` (`0x80044661`) | queues last-GET index; argument is `NULL` (kernel ignores it per `docs/design/RE-FINDINGS.md`/verify-a) | observed |
| `0x4749b4` in `0x474960` (resume) | `g_fb_fd, 0x80044620, &g_fb_suspend` (value pre-set to 0) | `SET_SLEEP` — the Linux `FBIO_WAITFORVSYNC` number on MIPS (`0x80044620`) | resumes LCD; on `<0` prints `0x9385b8`, returns error | observed |
| `0x4749d0` in `0x474960` (resume) | `g_fb_fd, 0x4606, &g_fb_varinfo` | `FBIOPAN_DISPLAY` (`0x4606`) | re-queues current buffer (kernel ignores yoffset per display/verify-a); on `<0` prints `0x9385e8`, returns error | observed |
| `0x474ab4` in `0x474a60` (suspend) | `g_fb_fd, 0x80044620, &g_fb_suspend` (value pre-set to 1) | `SET_SLEEP` | suspends LCD; on `<0` prints `0x9385b8`, returns error | observed |

Audit notes:
- No fb ioctl is issued anywhere else in the player. The other `lui $r,0x8004` sites are `0x714124` (`0x80044145`, type `'A'`) and `0x714ad8` (`0x80044103`, type `'A'`, used at `0x714b68`/`0x714d74` with `0x20004140` family) in an unrelated audio/decoder module; neither is an `'F'` (fb) request.
- The player passes `NULL` for `START_DMA` even though the ioctl declaration is `_IOW 4`; this is consistent with the kernel's START_DMA ignoring its argument (verify-a / RE-FINDINGS) and shows the stock implementation relies on the kernel's remembered "last got" index.
- `SET_SLEEP` is called with a pointer to the BSS word `g_fb_suspend` after writing 0 or 1 to it (`sw` in the call delay slot). The kernel copies a u32 from user space (verify-a). If the ioctl fails, the user-space flag has already been flipped and is not rolled back (observed; risk noted in §10).
- Kernel private FB ioctls not used by `hiby_player`: `0x80044630` WAIT_IDLE, `0x80044640` SWITCH_BUF, `0x80044650` GET_INFO, `0x80044702/3/4`, etc. (cross-check `docs/design/RE-FINDINGS.md` §1). The player prefers a blocking GET plus `msleep` polling rather than issuing WAIT_IDLE.

---

## 4. Init and deinit

### 4.1 `hgl_fb_init` at `0x474680` (observed)

Flow:
1. If `g_fb_ready != 0`, return `g_fb_fd` (idempotent; `0x47468c`–`0x4746d4`).
2. `open64("/dev/fb0", O_RDWR)` (`0x4746d8`; string at `0x93848c`; flags `a1=2`). On failure prints `"(hgl_fb: E) Access fb0 failed.\n"` (`0x938498`) and returns -1.
3. Store fd at `0x1192a20`.
4. `ioctl(fd, 0x4602, &fixinfo)` (`0x474708`). On failure prints `"(hgl_fb: E) failed to get fb0 info\n"` (`0x9384b8`), `close(fd)`, returns -2.
5. `ioctl(fd, 0x4600, &varinfo)` (`0x474720`). On failure prints the same string, `close(fd)`, returns -3. (Both ioctl failure paths share the same message.)
6. `mmap64(NULL, fixinfo.smem_len, 3, 1, fd, 0)` (`0x474748`–`0x474754`; note 64-bit offset argument is placed at `0x18/0x1c(sp)`, leaving `0x14(sp)` padding, matching o32 8-byte alignment). On failure (`MAP_FAILED = -1`) prints `"(hgl_fb: E) Map video memory failed.\n"` (`0x9384dc`), `close(fd)`, returns -4. On success store base at `0x1192a30`.
7. Compute `n = smem_len / (line_length * varinfo.yres)` (`0x474768`–`0x474790`), store at `0x1192a1c`; print `"(hgl_fb: I) fb_buffers %d\n"` (`0x938504`).
8. Compute `bpp = (varinfo.bits_per_pixel < 17) ? 16 : 32` (`0x47479c`–`0x4747ac`; `sltiu` then `movz`). Store at `0x1192a2c`; print `"--------fb_bpp=%d\n"` (`0x938520`). (Stock boot log prints `fb_bpp=32`, matching `display.md`.)
9. Set `last_idx = 0` (`0x4747d4`), `ready = 1` (`0x4747e0`), print `"(hgl_fb: I) fb is ready\n"` (`0x938534`), return fd (`0x4747e8`).

No `FBIOPUT_VSCREENINFO`/mode set is performed; the kernel's existing mode/varinfo is accepted as-is. No explicit `cacheflush` or signal masking is done by init. No `O_NONBLOCK`/`O_SYNC` flag.

### 4.2 `hgl_fb_deinit` at `0x474880` (observed)

- `g_fb_ready = 0` first (`0x474890`).
- If `g_fb_fd > 0`, `close(g_fb_fd)` (`0x47489c`).
- If `g_fb_mmap != NULL`, `munmap(g_fb_mmap, fixinfo.smem_len)` (`0x4748b4`–`0x4748b8`; length read from `0x1192a48`).
- Does **not** reset `g_fb_suspend` (`0x1192a78`), rotation, bpp, nbuffers, last_idx, mmap pointer or `fd` after closing. Re-init would overwrite them, but a re-init after a suspended state would inherit `g_fb_suspend=1`. (Minor robustness observation.)

### 4.3 Auxiliary arena getter at `0x4741c0` (observed)

`0x4741c0` ignores a0/a1, does:
- `*a2 = 0xb92a18`, `*a3 = 0xb92a18` (`sw $3,0($6)` / `sw $3,0($7)`), and returns `0x60000` (`lui $2,0x60`). Note it returns `0x60000` (393,216), not `0x60`.

Only caller: `0x8b517c` inside `0x8b5160` (graphics library init, called via `0x8b3620` from main at `0x476ed4` immediately after `0x474680`, with `a0 = fb_fd`). `0x8b5160` checks the returned size is ≥ `0x100`, stores it at `0x11d5628`, and calls `0x8aff60` with base `*(0x11d5620) = 0xb92a18`, size `0x60000`, alignment/flags `0x100`. `0x8aff60` initializes a block header with magic `0x46464646` and a 0x20-aligned pool. Therefore `0xb92a18..0x1192a18` is a static 384 KiB arena handed to the hgl graphics allocator; whether it is used as disposable image/surface scratch or another cache is inferred, not proven. It sits immediately after `fb_var_screeninfo` and immediately before FB state, which explains the tight address layout.

---

## 5. Buffer acquire / commit wrapper at `0x4741e0`

Signature observed from all four call sites (`0x458c68`, `0x458c8c`, `0x8b0b78`, `0x8b0c1c`): `int hgl_fb_buf_cmd(void *unused_a0, int cmd)`. a0 is never read; only a1 (`$5`) is tested.

```
0x4741e4: lw  g_fb_ready          ; if zero -> return 0
0x4741f8: if (cmd == 1) goto GET
0x474200: if (cmd == 2) goto START
          else return 0
GET:
0x47421c: lw  g_fb_buffers        ; if <= 0 -> return 0
0x474228: lw  fd = g_fb_fd
0x47422c: lui a1,0x8004 ; addiu 0x4660
0x474234: jal ioctl ; a2 = sp+0x18
0x47423c: bltz v0 -> 0x47428c (printf GET warning; then still stores stack word as last_idx)
0x474250: sw sp+0x18 -> g_fb_last_idx
START:
0x474260: lw  fd = g_fb_fd
0x474264: lui a1,0x8004 ; addiu 0x4661
0x47426c: jal ioctl ; a2 = 0
0x474274: bgez v0 -> return 0
0x47427c: printf START warning ; return 0
```

Key observed properties:
- The function always returns 0, both on success and on ioctl failure (no error propagation to callers).
- GET path checks `g_fb_buffers > 0`; START path does not re-check it, only `g_fb_ready`.
- On GET ioctl failure, the code logs `"(hgl_fb: W) failed to access ioctl GET_EMPTY_BUF\n"` (`0x938428`) and then falls into the common store `lw $3,0x18(sp); sw $3,0x2a24` (`0x474298`, `0x474250`). The stack word was never initialized in the failure path, so a failed GET writes stack garbage into `g_fb_last_idx`; the next blit would use that as a buffer index. (Observed; only reachable if ioctl fails while ready, e.g. invalid fd, but still a latent out-of-bounds read/write hazard.)
- On START ioctl failure, logs `"(hgl_fb: W) failed to access ioctl START_DMA\n"` (`0x93845c`), leaves `last_idx` unchanged, returns 0. The kernel buffer state for a failed START is not modelled here.
- The wrapper does not block signals between GET and START, does not flush caches, and does not clear/track damage. (Death between GET and START leaks the kernel buffer index; two leaks hang future GETs per verify-a/RE-FINDINGS.)

---

## 6. Blitter at `0x4742a0`

### 6.1 Signature and rectangle layout

`int hgl_fb_blit(void *unused_a0, int nrects, struct blit_rect *rects)`
- a0 is ignored (both callers pass 0 or a context pointer); `nrects` is a1 (`$5`); `rects` is a2 (`$6`). Returns 0 always, including when `g_fb_ready == 0` (`0x4742a4`→`0x474660`) or `nrects <= 0` (`0x4742d8`).

Each rectangle is **0x20 bytes**, advanced by 0x20 per iteration (`0x47441c`):

| Offset | Field | Evidence |
|---|---|---|
| `+0x00` | destination x (integer pixel, upright/player coordinates) | loaded `0x47438c`, `0x47444c`; built at `0x8b3efc`/`0x8b3f00` and `0x458c44`/`0x458c4c` |
| `+0x04` | destination y | loaded `0x474388`, `0x474448`; built at `0x8b3efc`/`0x458c48` |
| `+0x08` | width in pixels | loaded `0x474350`, `0x4744fc`, `0x47445c`; loop bound `0x4743e0`, `0x47448c`, `0x4745a0`, `0x474630`; caller2 sets at `0x8b3f04` from clipped rect field |
| `+0x0c` | height in pixels | loaded `0x4743ac`, `0x474450`, `0x4744d8`, `0x474578`; row loop bound `0x4743f4`, `0x4744a0`; caller2 sets at `0x8b3f08` |
| `+0x10` | source pointer (u32 XRGB8888 words in normal RAM) | loaded `0x47431c`, `0x4744c4`; caller1 sets from item `0x0` (`0x458c4c`); caller2 sets computed base+offset (`0x8b3f64`) |
| `+0x14` | not read by `0x4742a0`; callers leave uninitialised | no loads in disassembly; caller1/2 do not initialise |
| `+0x18` | source stride **in bytes** | loaded at `0x47434c` (bpp32) and `0x4744f4` (bpp16); caller1 writes width*4 (`0x458c60`-`0x458c6c`), caller2 writes surface stride (`0x8b3f68`) |
| `+0x1c` | not read by `0x4742a0`; callers leave uninitialised | no loads in disassembly |

The rectangle is an array; `nrects` can be >1, but both direct callers found (`0x458c78`, `0x8b3f6c`) pass `nrects=1`. There is no clipping, no alpha blending, no format flag, and no validation of x/y/w/h against the screen. The backend reads the source stride as bytes, computes word padding `(stride + 3) >> 2 - width` (`0x47435c`–`0x474374`, `0x4744f8`–`0x474520`), and does not require stride alignment beyond truncating to words (it uses arithmetic shift; a negative/odd stride is not handled safely).

### 6.2 Buffer selection and geometry inside the blitter (bpp 32 path)

Common per-rect setup (`0x47430c`–`0x474384`):
1. `bpp = g_fb_bpp`; if `bpp == 16` jump to `0x4744c0` (see §6.4). Otherwise bpp=32.
2. `idx = g_fb_last_idx` (`0x474314`).
3. `nbuf = g_fb_buffers`; `base = g_fb_mmap`; if `nbuf <= 0` skip the offset add (`beqz` delay-slot still loads `base` at `0x474324`).
4. `buf_size = fixinfo.smem_len / nbuf` (`divu` at `0x47432c`–`0x474334`); `buf_off = (buf_size * idx) & ~3` (`srl 2; sll 2` at `0x47433c`/`0x474340`); `buf_base = base + buf_off` (`0x474344`).
   - Stock: `smem_len=1,384,448`, `nbuf=2` ⇒ `buf_size=692,224=0xa9000`; `idx=0`→`mmap+0`, `idx=1`→`mmap+0xa9000` (matches `display.md`/verify-a “second buffer at 692,224, not 691,200”).
5. `src = rect->src` (`0x47431c`), `width = rect->width`, `stride = rect->stride`.
6. Width in pixels is derived from `fixinfo.line_length` and bpp: `width_px = (line_length / bpp) << 3` (`0x474348`–`0x47437c`). For stock `1440/32=45`, `45<<3=360`. This is computed with integer division first; if `line_length` is not an exact multiple of bpp it loses precision. (This is *not* `varinfo.xres_virtual`; it assumes `line_length` matches the active bpp, which is true for the stock 32 bpp mode.)
7. `pad_words = ((stride + 3) >> 2) - width` (`0x47435c`–`0x474374`; arithmetic `sra` after rounding trick).
8. `xres_var = varinfo.xres` (`0x47436c`), `yres_var = varinfo.yres` (`0x474370`), `xres_derived = width_px` (`0x47437c`), `rot_delta = width_px - width` (`0x474384`).
9. Rotation test: `$16 = (g_fb_rotation_setting < 1)` i.e. `1` only when setting == 0 (`sltiu $16,$16,1` at `0x4742dc`, executed in the delay slot of the `nrects <= 0` branch). At `0x474380`: `beqz $16, 0x474448`.
   - setting `0` ⇒ `$16=1` ⇒ fall through to `0x474388` = **rotated-180 path**.
   - setting `180` ⇒ `$16=0` ⇒ branch to `0x474448` = **direct path**.

#### Rotated-180 path (setting 0, `0x474388`–`0x474444`), bpp 32

Computed per rectangle:
- `dx0 = xres_var - 1 - x` (`0x474390`–`0x47439c`).
- `dy0 = yres_var - 1 - y` (`0x474394`–`0x474398`).
- `dst_linear = xres_derived * dy0 + dx0` (`0x4743a0`–`0x4743a8`; note the row multiplier is the derived width, the x term uses `varinfo.xres`; both 360 stock).
- `dst = buf_base + dst_linear*4 + 4` (`0x4743b0`–`0x4743bc`; the +4 is consumed by the MXU store addressing, see §6.3).
- `src = rect->src - 4` (`0x4743a4`).
- `row_dst_step = -(xres_derived - width)*4` (`0x4743c0`–`0x4743c4`).
- `row_src_step = ((stride+3)>>2 - width)*4 = stride_bytes - 4*width` (when stride is 4-aligned; `0x4743c8`).
- For each of `height` rows: for each of `width` columns, execute the two MXU instructions at `0x4743d8`/`0x4743dc`; then `src += row_src_step` (`0x4743fc`) and `dst += row_dst_step` (`0x474408`).

This maps source pixel `(i,j)` in the rectangle to framebuffer pixel `(xres-1-x-i, yres-1-y-j)`: a true **180° rotation about the screen center**, walking destination backwards/upwards. It assumes the rectangle is fully inside the screen; there is no clipping, so undefined/out-of-range writes are possible if a caller passes bad x/y/w/h.

#### Direct path (setting 180, `0x474448`–`0x4744bc`), bpp 32

- `dst_linear = xres_derived * y + x` (`0x474448`–`0x47445c`).
- `dst = buf_base + dst_linear*4 - 4` (`0x474460`–`0x47446c`).
- `src = rect->src - 4` (`0x474458`).
- `row_dst_step = +(xres_derived - width)*4` (`0x474470`).
- `row_src_step = ((stride+3)>>2 - width)*4` (`0x474474`).
- Inner loop uses the MXU pair at `0x474484`/`0x474488`; row advance `src += row_src_step` (`0x4744a8`), `dst += row_dst_step` (`0x4744b4`).

Direct linear left-to-right, top-to-bottom copy, with the same pointer-offset trick.

### 6.3 MXU instructions: exact words and inferred semantics

The two instructions in each bpp-32 inner loop are not decoded by LLVM `llvm-objdump` or rizin (they print `<unknown>`/`invalid`); they are Ingenic XBurst MXU opcodes under MIPS opcode `0x1c` (SPECIAL2), families with funct `0x14`/`0x15`. Exact words and fields:

| Site | Word (LE bytes) | Fields (`op,rs,rt,rd,sa,funct`) | Role in loop |
|---|---|---|---|
| `0x4743d8`, `0x474484` | `0x70600454` (`54 04 60 70`) | op=0x1c, rs=3 (`$3`=src), rt=0, rd=0, sa=0x11, funct=0x14 | load 32-bit word from source; pointer update +4 |
| `0x4743dc` | `0x708ffc55` (`55 fc 8f 70`) | op=0x1c, rs=4 (`$4`=dst), rt=15, rd=31, sa=0x11, funct=0x15 | store 32-bit word to destination, backwards; pointer update −4 |
| `0x474488` | `0x70800455` (`55 04 80 70`) | op=0x1c, rs=4 (`$4`=dst), rt=0, rd=0, sa=0x11, funct=0x15 | store 32-bit word to destination, forwards; pointer update +4 |

Evidence for the inferred load/store behaviour (confirmed arithmetically, not by mnemonic):
- Both loops initialise `src = rect->src - 4` and `dst = destination_first_pixel ± 4` (`+4` for rotated, `-4` for direct) and then do **no** pointer arithmetic inside the width loop (`0x4743e0`–`0x4743f0`, `0x47448c`–`0x47449c`); only the loop counter `$2` changes. Therefore the MXU pair itself must load from the effective address (`src + 4` for the load; `dst ± 4` for the store) and update its base register by `±4` per iteration.
- After `width` iterations, the row code adds `stride_bytes - 4*width` to source and `±(xres-width)*4` to destination. With the inferred per-pixel `±4` updates, the next row starts at exactly `source_row + stride` and the adjacent destination row (up or down according to rotation). Simulating both paths with `width=xres=360` yields exact row continuity at the row boundary; any other sign/step leaves an 8·width-byte drift, so this interpretation is solid.
- The `0x708ffc55` vs `0x70800455` difference is only in the rt/rd (10-bit immediate/selector) field `0` vs `0x1ff` (i.e. likely −1 word vs +1 word direction); this matches the rotated (backwards) vs direct (forwards) destination traversal.
- These are **not** SIMD vector multiple-pixel ops: one word is copied per pair, one loop iteration per pixel. The latency table in `third_party/hw/datasheets/X1000_PM.pdf` names the Ingenic load-with-update family (`LXW`/`S32LDD`/`S32LDI`/`S32LDI...`) and lists MXU 1.0/2.0, but the PDF text does not contain the opcode encoding table, so I did not assign a definitive mnemonic. Treat “MXU load/store with auto pointer update” as inferred semantics with high behavioural confidence; exact mnemonic remains open.

Other MXU-like words exist elsewhere in the player (`0x43efcc`–`0x43f334`, `0x44d8a4`–`0x44d8e8`), used by unrelated image/alpha routines; the FB blitter uses only the three words above. No MXU enable/initialisation is present in `hgl_fb_init`; whether the kernel enables MXU by default on this CPU was not checked here (open question).

### 6.4 16 bpp path (`0x4744c0`–`0x474658`) — dead on stock, with anomalies

Entered when `g_fb_bpp == 16`. It performs scalar XRGB8888→RGB565 conversion per pixel:
- Source word `v = *(u32*)src` (`0x474574`/`0x474604`).
- `red = (v & 0x00f80000) >> 8` (0x00f80000 loaded via `lui $8,0xf8` at `0x474308`; shift at `0x47458c`/`0x47461c`);
- `green = (v & 0xfc00) >> 5` (`0x474580`–`0x474590`);
- `blue = ext(v, 3, 5)` (bits 3..7, `0x474594`/`0x474624`);
- `rgb565 = red | green | blue`; `sh` halfword store (`0x47459c`/`0x47462c`).
- Geometry/path split mirrors bpp32: setting 0 (`$16=1`) → rotated path `0x47452c` (computes `xres/yres-1-x/y`, 16-bit byte offset `*2`, decrements destination halfword pointer); setting 180 (`$16=0`) → direct path `0x4745d0` (linear `*2`, increments destination). Row advance similarly uses `(xres_derived - width)*2` or `(stride_words - width)*4` etc.

**Anomaly (observed):** both halves advance the source pointer by **`0xc` bytes per pixel** (`addiu $2,$2,0xc` at `0x4745ac` and `0x47463c`), while the width loop counts one pixel per iteration and the source row adjustment adds `((stride+3)>>2 - width)<<2` (`0x474564`/`0x4745b8`, `0x4745f0`/`0x474648`). For a 4-byte-per-pixel source with `stride=width*4`, net source row advance would be `stride + 8*width`, which does not make sense for the caller-generated rects. Also the derived width uses `(line_length>>4)<<3` = `line_length/2`, which would be 720 if `fixinfo.line_length` stayed 1440 at 16 bpp (it would need to be 720 to give 360). This path is therefore either dead/unused on this product or contains a latent bug/assumes a source record layout not used by the two callers observed. Confidence: code bytes high; “dead on stock” inferred from `docs/research/display.md` saying `jzfb_check_var` accepts only platform 24/32 bpp (so `/dev/fb0` will report 32 and this path never executes). Open question: whether any other fb device/panel variant could make it live.

### 6.5 Blitter limitations observed

- No bounds/clipping: accepts arbitrary x/y/w/h; caller must clip (`0x8b30e0` does clipping at the UI layer).
- No destination overwrite protection/alpha: pure word copy.
- No cache maintenance; relies on the kernel mmap cache attributes (display.md says write-acceleration CCA 1; exact cost unverified).
- Reading back from the framebuffer is unsafe/avoided (stock code only writes; source pointers are RAM surfaces from the caller).
- Fractional coordinates/negative sizes are not validated (`blez width/height` skips rows/columns at best; negative x/y can still produce out-of-range addresses).

---

## 7. Callers, double buffering, damage tracking, pacing

### 7.1 Boot animation path `0x458be0` (observed)

Function `0x458be0` renders a sequence of full-rect images (rodata strings nearby: `0x93276c` = `"boot_animation"`, `0x93277c` = `"No enough memory!\n"`). Per frame (`0x458ca4`–`0x458cc0` loop):
- Iterates list count at `0x20($19)`; gets item via callback `0x2c($4)` (`0x458cc4`–`0x458cd0`) then calls `0x441340`/`0x467ec0` to get image data.
- Allocates a 0x20-byte rect with `0x467fe0(0x20)` (`0x458cf0`).
- Fills it at `0x458c40`–`0x458c6c`: `x=0` (`+0`), `y=0` (`+4`), `src=item[0]` (`+0x10`), `width=item[8]` (`+8`), `height=item[0xc]` (`+0xc`), `stride=item[8]*4` (`+0x18`, `sll 2`). `+0x14`/`+0x1c` untouched.
- Calls `0x4741e0(0, 1)` (GET_EMPTY_BUF) (`0x458c68`); `0x4742a0(0, 1, rect)` (`0x458c78`); `0x4741e0(0, 2)` (START_DMA) (`0x458c8c`).
- Logs each frame via `0x442980`/`0x467f40`, then `usleep(50*1000)` at `0x458cac`–`0x458cb0` (`0x468420(0x32)`; `0x468420` computes `arg*1000` bytes and calls `usleep` PLT `0xa6f200`, observed). So boot animation caps at ~20 fps plus GET blocking.
- On allocation failure logs `0x93277c`; at end sleeps 10 ms (`0x468420(0xa)` at `0x458d3c`).

This path is a straightforward one-buffer-per-frame, full-screen (or image-sized) present; no damage tracking.

### 7.2 Normal UI present path `0x8b0b00` and damage/clipping helpers (observed)

`0x8b0b00` is the graphics library's frame present (`hgl_surface_present`-style; called from `0x453490`, `0x8b0e04`, `0x8b0f98`; main at `0x476ed4` calls `0x8b3620` graphics init after FB init):
1. Checks surface/root, gets `root = *(ctx+0xc)` and `fd/context = *(ctx+4)`; stores root geometry into a local 16-byte rect at `sp+0x38` (`0x8b0b38`–`0x8b0b70`): `x = root+0x14 + root+0x4`, `y = root+0x18 + root+0x8`, `w = root+0x1c`, `h = root+0x20` (inferred fields; exact semantics of the two coordinate pairs are upper-layer details).
2. Calls `0x4741e0(*(ctx+4), 1)` (GET_EMPTY_BUF) at `0x8b0b78`. If return nonzero (function always 0 in current code) jumps out with -1 at `0x8b0b80`–`0x8b0b84`.
3. If `flags & 3 == 0` (`0x8b0b88`/`0x8b0b8c`): calls `0x8b0420(root, sp+0x38)`; else calls `0x8b0420(root, root+4)` (`0x8b0b94` / `0x8b0c6c`). `0x8b0420` stores the passed area pointer at `root+0x24` and invokes `0x8b3460(list_root=*(root+0x28), callback=0x8b0700, ...)`; callback `0x8b0700` tests a rect intersection via `0x8b2900` against `ctx+0x24` and appends nodes with `0x8b33a0`. This is a rectangle-filtered list of scene items/damage regions (exact merge algorithm not fully traced; see §10 and the UI-toolkit role).
4. Walks the returned linked list; for each node `0x8b0b94`–`0x8b0c08`: `item = node->0`, copies item fields `+0x10..+0x20` to a 16-byte rect on stack, sets bit `0x40000000` in `*(item+0x3c)` if `flags & 2` (`0x8b0be8`–`0x8b0bf0`), then calls `0x8b3d40(item, ?, node, rect)`. Next node at `+0xc`.
5. After the list, calls `0x4741e0(ctx, 2)` (START_DMA) at `0x8b0c1c` unconditionally (even if list empty). Also clears/flushes point `ctx+0x14..0x20`? (`0x8b0c30`–`0x8b0c40`) and frees node/list via `0x8b35e0`. Return 0.

`0x8b3d40` is the per-object compositor/rectangle emitter:
- Takes object pointer, two other args, and a rect at `$7`; reads object fields `+0x14/+0x18` (position), `+0x1c/+0x20` (size/clip), `+0x3c` flags, `+0x44` (source surface/substructure), `+0x34` (list of clip/extra rects).
- At `0x8b3eb4` calls `0x8b30e0(&array, &rect, obj+0x1c, obj+0x20)`; `0x8b30e0` (disassembled at `0x8b30e0`–`0x8b31d0`) splits the rect against two bounds into up to 4 16-byte subrects (return count 1..4). Each 16-byte entry is `{x,y,w,h}`.
- Loops over the returned entries at `0x8b3ecc`–`0x8b3f74`, converts each to the 32-byte blit rect at `sp+0x58`:
  - `x = entry.x - clip.x + root_offset.x` (`0x8b3ed4`–`0x8b3f00`), with wrap adjustment when `entry.x >= obj+0x20` (`0x8b3f14`–`0x8b3f2c`); same for `y` against `obj+0x1c` (`0x8b3f30`–`0x8b3f44`).
  - `w = entry.w`, `h = entry.h` (`0x8b3f04`/`0x8b3f08`).
  - `src = surface_base + stride*entry.y + entry.x*4` (`0x8b3f48`–`0x8b3f64`; fields `+0x34` stride, `+0x4` base; `0x8b3f50`/`0x8b3f54`).
  - `stride` stored at `+0x18` (`0x8b3f68`).
- Calls `0x4742a0($19, 1, rect)` (`0x8b3f6c`, `nrects=1`).

Damage-tracking interpretation (observed vs inferred):
- Observed: the backend has no buffer-indexed damage memory; only `last_idx` is stored. The upper UI layer does maintain a selection of objects/rects to redraw, clips/splits them into subrects, and presents them into whichever buffer `GET_EMPTY_BUF` returned. There is no code in `0x4741e0`/`0x4742a0` that copies pending damage into the other buffer or that tracks per-buffer staleness.
- Inferred risk: because the two kernel buffers are independent and GET may return either one, a partial-damage update drawn into only one buffer can leave the other buffer stale. The stock UI's exact invariant (whether it repaints the full dirty object set every frame, or whether `flags`/list mechanics always cover both old and new regions) is not fully traced here; `verify-a.md` already notes the union-of-two-frames approach is unsafe for the same reason. If building a new backend, track pending damage per returned buffer index (or keep an upright shadow and copy the union for that buffer), as `display.md`/`verify-a.md` recommend.
- The blitter's `nrects` parameter is not used with >1 by stock code; batching all dirty subrects into one `0x4742a0` call would be a safe optimization (the loop is per-rect and per-call `last_idx`/buffer base is fixed).

### 7.3 vsync/TE pacing (observed + cross-check)

- No player call waits for TE/vsync: `0x4741e0` only issues GET/START; no ioctl `0x80044630` (WAIT_IDLE), no `0x80044620` with 0/1 other than suspend/resume, no GPIO/irq/te device accesses in this module.
- Pacing:
  - `GET_EMPTY_BUF` is the blocking point: kernel marks the returned buffer state=1 (held); START_DMA marks it state=2 (queued); the frame-done irq frees it to state=0 (cross-check `docs/design/RE-FINDINGS.md` §1 / verify-a: 2 ms sleep polling, lowest free index). With two buffers, the first two presents can return immediately; later presents block until the display DMA completes. The player does not re-check whether the second buffer is stale.
  - Explicit `usleep` calls found: boot animation 50 ms/frame (`0x458cac`), a present wrapper at `0x453498` sleeps 10 ms after calling present/`0x43d600` (`0x468420(0xa)`), screen-on sleeps 100 ms after resume (`0x469ed4`). `0x468420` is `usleep(arg*1000)` (`mul` sequence → `sll 3` at `0x468420`–`0x46843c`, PLT `0xa6f200`). Other event-loop waits are outside this module.
  - The actual panel TE/frame rate remains unmeasured (display/verify-a); 60 Hz is plausible but not proven.

### 7.4 Rotation selection in the current player (observed)

- Setter `0x4748e0(angle)` accepts only `0` or `180` (`0xb4`): stores to `0x1192a28`, returns 0; any other prints `"(hgl_fb: W) fb not support rotation %d degree\n"` (`0x938550`) and returns -1 (`0x474904`–`0x474920`). Getter `0x474940` returns `0x1192a28`.
- Callers `0x455434` and `0x455468` in the settings handler: calls `0x423920(0x56)` (setting 0x56); if value == 1 → `set_rotation(180)`; if value == 2 → calls `0x46d940()` and uses 180 when it returns nonzero, else 0; other values → `set_rotation(0)` (`0x455400`–`0x455490`). Default state 0 (BSS) before any setter call gives the rotated path.
- Net effect: default setting 0 → blitter applies 180° rotation; setting 180 → blitter copies unrotated. This matches the observed stock-panel-upside-down/orientation convention in `display.md`/verify-a; do not refactor the parameter as “degrees to rotate” without preserving this inversion.

---

## 8. Suspend / resume and backlight

### 8.1 LCD suspend/resume inside fb backend (observed)

- Suspend `0x474a60` (logged name from its format string: `hgl_hw_fb_suspend`):
  1. Log `"(hgl_fb: I) hgl_hw_fb_suspend fb_ready=%d,fb_suspend=%d\n"` (`0x938640`) with `g_fb_ready` and `g_fb_suspend`.
  2. If `g_fb_ready == 0` → return -1 (`0x474b00`/`0x474b04`).
  3. If `g_fb_suspend != 0` → log `"(hgl_fb: W) fb has already suspended\n"` (`0x93867c`) → return -1 (`0x474b08`–`0x474b14`).
  4. Set `g_fb_suspend = 1` (`sw` in call delay slot `0x474ab8`), then `ioctl(fd, 0x80044620, &g_fb_suspend)`.
  5. If ioctl `<0`: print `"(hgl_fb: W) failed to access ioctl SET_SLEEP\n"` (`0x9385b8`), return ioctl error. Else return 0.
- Resume `0x474960` (`hgl_hw_fb_resume`):
  1. Log `"(hgl_fb: I) hgl_hw_fb_resume fb_ready=%d,fb_suspend=%d\n"` (`0x938580`).
  2. If `g_fb_ready == 0` → return -1 (`0x474a40`/`0x474a44`).
  3. If `g_fb_suspend == 0` → log `"(hgl_fb: W) fb has already resumed\n"` (`0x93861c`) → return -1 (`0x474a48`–`0x474a58`).
  4. Set `g_fb_suspend = 0` (`0x4749b8` delay slot), then `ioctl(fd, 0x80044620, &g_fb_suspend)`. On `<0` print SET_SLEEP warning, return error.
  5. Then `ioctl(fd, 0x4606, &g_fb_varinfo)` = `FBIOPAN_DISPLAY`. On `<0` print `"(hgl_fb: W) failed to access ioctl FBIOPAN_DISPLAY\n"` (`0x9385e8`), return error; else return 0.
- Wrappers `0x467ee0` (`hgl_hw_fb_suspend` thin call) and `0x467f00` (`hgl_hw_fb_resume` thin call) are used by the screen-power layer.

### 8.2 Backlight sysfs path and screen off/on sequencing (observed)

- Sysfs path string `/sys/class/backlight/pwm-backlight.0/brightness` at rodata `0x935be0` (file offset `0x535be0`). This matches the documented R3 path (display.md).
- Sysfs write helper `0x6fcb20(path, value)`: `sprintf(buf, "%d", value)` (format `0x95b284`), opens path `O_WRONLY` (open flags `a1=1`, `a2=0`, PLT `open`), `write(fd, buf, strlen(buf)+1)` (note includes trailing NUL), closes fd. `0x6fca80` is the generic path/string writer; `0x6fcb20` is the integer variant. Return 0 on success, -1 on error.
- Setter `0x469940(value)` (public alias tail-jump `0x469d80`; called from `0x469ee0` on wake, and from `0x422dbc`/`0x4236dc` via `0x469d80`):
  - Converts `value` via `trunc((float)value / 100.0f * 241.0f) + 14` (`0x469990`–`0x4699c0`; constants `0x933660` = 100.0f, `0x937884` = 241.0f). For the apparent 0..100 setting range this maps to 14..255 (0→14, 100→255); out-of-range inputs are not clamped and could exceed 255 or underflow.
  - Caches the last written value at `0xb924f8`; if unchanged, skips the sysfs write (`0x4699b0`–`0x4699c4`).
  - Copies the path string into a local stack buffer (0x30 bytes from `0x935be0` at `0x469964`–`0x46998c`) and calls `0x6fcb20(stackbuf, mapped_value)`.
- Screen off `0x469f20`:
  - Guard flag `*(u32*)0xb924ec` (`0xb924e8+4`): if already 1, return immediately (`0x469f30`/`0x469f3c`).
  - If global `*(u32*)0xa967f0` (image initial value 0; set elsewhere) is nonzero: log `"Discard backlight off message\n"` (`0x935e24`) and return without changing backlight or LCD (`0x469f44`–`0x469f4c`, `0x469f80`–`0x469f90`).
  - Else: `0x6fcb20(path, 0)` (writes brightness `0` directly; does **not** change cached `0xb924f8`), then calls `0x467ee0` → `0x474a60` (SET_SLEEP 1), then sets guard flag `0xb924ec = 1` (`0x469f68`).
- Screen on `0x469ea0`:
  - If `*(u32*)0xb924ec == 0`, return (`0x469eb0`).
  - If `0xa967f0 != 0`: log `"Discard backlight on message\n"` (`0x935e04`) and return (`0x469ec4`–`0x469efc`).
  - Else: call `0x467f00` → `0x474960` (SET_SLEEP 0 + FBIOPAN_DISPLAY), then `usleep(100 ms)` via `0x468420(0x64)` (`0x469ed4`), then call `0x469940(*(u32*)0xb924f8)` to restore the cached brightness (`0x469ee0`), then clear guard flag `0xb924ec = 0` (`0x469ee8`).
- `0xa967f0` is read by `0x469c20`, `0x469ec0`, `0x469f48` (and `0x469be0` key gating); it appears to be an external system-state lock (possibly deep-sleep/standby), but its writer was not identified in this pass (open question). It gates the screen on/off operations only; the low-level fb suspend/resume functions have no such check and can still be called directly.
- Failure handling: `0x469f20` and `0x469ea0` ignore return values from `0x6fcb20`, `0x467ee0`/`0x467f00` and `0x469940`; flag changes can persist even if sysfs/ioctl fail. (Observed.)

No backlight ioctl is used; all brightness/LCD enable is sysfs + FB `SET_SLEEP`/`FBIOPAN_DISPLAY` as above. Whether the kernel pwm-backlight driver clamps/remaps 14..255 is a kernel-side question (not re-checked here).

---

## 9. Address / string quick reference

| Address | Kind | Content / role |
|---|---|---|
| `0x4741c0` | code | arena getter: writes `0xb92a18` to `*a2,*a3`, returns `0x60000` |
| `0x4741e0` | code | GET/START wrapper (`cmd=1/2`; a0 ignored; always returns 0) |
| `0x4742a0` | code | rect-array blitter (bpp16/32 × rotation 0/180) |
| `0x474680` | code | `hgl_fb_init` (`/dev/fb0`, FSCREENINFO/VSCREENINFO, mmap) |
| `0x474880` | code | `hgl_fb_deinit` (`close`, `munmap`, ready=0) |
| `0x4748e0` | code | set rotation setting (0 or 180) |
| `0x474940` | code | get rotation setting |
| `0x474960` | code | `hgl_hw_fb_resume` (SET_SLEEP 0, then FBIOPAN_DISPLAY) |
| `0x474a60` | code | `hgl_hw_fb_suspend` (SET_SLEEP 1) |
| `0x474b20` | code | adjacent GCD helper (not FB) |
| `0x474b80` | code | adjacent timer/callback dispatcher (not FB) |
| `0x467ee0` / `0x467f00` | code | wrappers to suspend / resume |
| `0x467fe0` / `0x468080` | code | small alloc / free used by boot animation rects |
| `0x468420` | code | `usleep(ms*1000)` helper (`arg*1000` → usleep PLT) |
| `0x469940` / `0x469d80` | code | backlight sysfs brightness setter (scaled 0..100→14..255, cached at `0xb924f8`) |
| `0x469ea0` | code | screen-on sequence (resume + 100 ms + restore brightness) |
| `0x469f20` | code | screen-off sequence (sysfs 0 + suspend) |
| `0x6fca80` / `0x6fcb20` | code | sysfs writer (path/string; path/integer) |
| `0x8b0420` / `0x8b0700` | code | upper-layer dirty/list selection + intersection callback |
| `0x8b30e0` / `0x8b31e0` | code | 16-byte rect clipping/splitting helper / rect intersection + output-list builder |
| `0x8b3d40` | code | per-object clipped renderer that calls `0x4742a0` |
| `0x8b0b00` | code | UI present: GET_EMPTY_BUF → objects/clip → blit → START_DMA |
| `0x458be0` | code | boot animation present loop (rect from image, 20 fps sleep) |
| `0x453480` | code | present caller: `0x8b0b00(surface,0)`, usleep(10), `0x43d600` |
| `0x935be0` | rodata | `/sys/class/backlight/pwm-backlight.0/brightness` |
| `0x935e04` | rodata | `Discard backlight on message\n` |
| `0x935e24` | rodata | `Discard backlight off message\n` |
| `0x93848c` | rodata | `/dev/fb0` |
| `0x938498` | rodata | `(hgl_fb: E) Access fb0 failed.\n` |
| `0x9384b8` | rodata | `(hgl_fb: E) failed to get fb0 info\n` |
| `0x9384dc` | rodata | `(hgl_fb: E) Map video memory failed.\n` |
| `0x938428` | rodata | `(hgl_fb: W) failed to access ioctl GET_EMPTY_BUF\n` |
| `0x93845c` | rodata | `(hgl_fb: W) failed to access ioctl START_DMA\n` |
| `0x938504` | rodata | `(hgl_fb: I) fb_buffers %d\n` |
| `0x938520` | rodata | `--------fb_bpp=%d\n` |
| `0x938534` | rodata | `(hgl_fb: I) fb is ready\n` |
| `0x938550` | rodata | `(hgl_fb: W) fb not support rotation %d degree\n` |
| `0x938580` | rodata | `(hgl_fb: I) hgl_hw_fb_resume fb_ready=%d,fb_suspend=%d\n` |
| `0x9385b8` | rodata | `(hgl_fb: W) failed to access ioctl SET_SLEEP\n` |
| `0x9385e8` | rodata | `(hgl_fb: W) failed to access ioctl FBIOPAN_DISPLAY\n` |
| `0x93861c` | rodata | `(hgl_fb: W) fb has already resumed\n` |
| `0x938640` | rodata | `(hgl_fb: I) hgl_hw_fb_suspend fb_ready=%d,fb_suspend=%d\n` |
| `0x93867c` | rodata | `(hgl_fb: W) fb has already suspended\n` |
| `0x95b284` | rodata | `"%d"` format used by `0x6fcb20` |
| `0x93276c` / `0x93277c` | rodata | `boot_animation` / `No enough memory!\n` (boot animation path) |
| `0x1192a18`–`0x1192a78` | `.bss` | FB backend state (see §2.1) |
| `0xb92978` | `.bss` | `fb_var_screeninfo` (GET_VSCREENINFO, 0xa0 bytes) |
| `0xb92a18` | `.bss` | 0x60000-byte static arena (`0xb92a18..0x1192a18`) |

---

## 10. Open questions, risks and forward-design notes

1. **Damage per buffer (most important for a replacement backend).** The stock `hgl_fb` backend has no per-buffer damage state; `last_idx` is the only per-buffer datum. The upper layer chooses a set of clipped rects per present but does not (in this module) mirror them to the other kernel buffer. `verify-a.md`'s correction is confirmed by the code structure: after an idle period both kernel buffers are free and GET may return buffer 0, while buffer 1 may be many frames stale. A new backend must keep pending damage per returned buffer index (or copy from an upright shadow) rather than relying on the last two frames. Open: whether the stock UI ever avoids the stale-buffer problem by full-screen redraw on mode changes; not proven from the partial `0x8b0420`/`0x8b3d40` trace (UI-toolkit role owns the rest).
2. **GET failure corrupts `g_fb_last_idx`.** `0x4741e0` stores an uninitialised stack word on GET ioctl error; because `START_DMA`/blitter use `last_idx` without validation, an ioctl failure can make the next blit address use an out-of-range buffer offset. Probability low (requires fb ioctl error while ready), but a replacement should check ioctl return before updating state and validate `0 <= idx < nbuf`.
3. **SET_SLEEP flag not rolled back on failure.** Both suspend and resume write `g_fb_suspend` before ioctl; if ioctl fails, the flag disagrees with hardware and subsequent calls may early-return ("already suspended/resumed"). Also `deinit` does not clear `g_fb_suspend`; re-init after a failed/suspended session inherits it.
4. **Get-empty-buf blocking / signal behavior.** Kernel GET holds a mutex and sleeps 2 ms in a polling loop, and a process dying between GET and START leaks a buffer; two leaks hang forever (verify-a/RE-FINDINGS). The stock wrapper does not block signals between `0x4741e0` GET and START. A replacement should mask signals around the pair or add a recovery/timeout strategy; this is a kernel contract issue, not a player fix.
5. **MXU mnemonic / enable state.** Exact MXU mnemonics for `0x70600454`, `0x70800455`, `0x708ffc55` were not found in local docs (X1000 PM PDF lacks the encoding table). Behaviour is strongly inferred from pointer setup and row arithmetic. Also no MXU enable code exists in the FB module; whether the kernel sets any CP0/MXU enable bit for userspace is unverified (check kernel/CPU startup docs; if MXU causes a reserved-instruction trap on a mainline kernel without XBurst support, a replacement backend must not use these instructions).
6. **Unreachable 16 bpp path looks buggy.** `0xc` bytes/pixel source advance and derived-width assumptions conflict with the rect layout; do not port it without a fresh review/measurement. On stock `/dev/fb0` is 32 bpp so it is dead.
7. **No clipping/bounds checks in blitter.** Callers must clip subrects to the 360x480 screen; `0x8b30e0` only clips in the UI path. A replacement backend should defensively clip rectangles and reject negative/overflow coordinates.
8. **Actual frame pacing / TE rate.** Unmeasured on hardware (see `display.md`/verify-a). The code has no user-space vsync and GET blocking plus `usleep` only bounds rates loosely. Boot animation is capped near 20 fps by its 50 ms sleep; the normal UI present path has no explicit per-frame sleep except the 10 ms delay in one caller. Do not promise 60 fps without measuring GPIO51 TE and GET/START timing on the device.
9. **Backlight interaction/gating.** `0x469f20`/`0x469ea0` gate on `0xa967f0` (unknown writer; likely system standby/sleep state) and ignore errors from sysfs/ioctl. The brightness mapping (0..100→14..255) is inferred from the float constants and has no clamp; confirm whether the UI passes exactly 0..100 and whether the PWM driver expects 0..255. Screen-off writes `0` while leaving cached brightness untouched; screen-on resumes LCD, pans, waits 100 ms, then restores brightness. If a replacement controls backlight itself, preserve the ordering (backlight 0 before SET_SLEEP(1); SET_SLEEP(0) → FBIOPAN_DISPLAY → 100 ms → restore).
10. **FBIOPAN_DISPLAY argument.** Player passes `&g_fb_varinfo` (the GET-filled varinfo) at resume; kernel ignores yoffset and re-queues current buffer (verify-a/RE-FINDINGS). If a replacement uses standard fbdev, remember `0x80044620` is `FBIO_WAITFORVSYNC` in generic headers but is **SET_SLEEP** here; never use standard wait-for-vsync on this device.
