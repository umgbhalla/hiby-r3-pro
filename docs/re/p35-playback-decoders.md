# HiBy R3 Pro stock 2.2: playback pipeline and decoders (`hiby_player`)

Role: `p35-playback-decoders` (static RE). Scope: `usr/bin/hiby_player` and its codec
libraries in `firmware/firmware/v2.2-mirror-extracted/`. All addresses are virtual
addresses (player image base `0x400000`; `.rodata` VA = file offset + `0x400000`).
Nothing was executed on the device or in an emulator. Labels: **observed** = read from
the binary, **inferred** = interpretation, **confidence** high/medium/low.
Ghidra 12.2 was used in a private project under
`/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/p35-playback-decoders/`
only.

## 1. Summary of the pipeline

```
 lg_music_player UI / old_avapi (0x4327a0 etc.)
        |  message 0x200..0x214 (FUN_0064b430) or direct call av_open
        v
 HiBy Engine core (FUN_00649d2c; two pthreads)
   - HiBy_Main_Thread   0x64c440 : source open/close + decode/pull pump (module msg 0x300)
   - HiBy_Event_Thread  0x64b670 : 30 ms status/position/end notification tick (msg 0x209/0x208)
        |
        v
 source module (file/http/hls/smb) -> format/container layer -> demuxer -> parser ->
 decoder -> PP_reformat / PP_resample / DSD Converter -> COT stream/control unit
 (0x64e698 handler, 0x64fb00 stream handler) -> fixed unit graph (MSEB, Sound Field,
 graphic_equalizer, Balance_external, Format Adapter, ALSA) -> ALSA output module
        |
        v
 tinyalsa (bundled, /dev/snd/pcmC%uD%u%c) OR libasound (A2DP plugin) OR /dev/uac_sa
```

Key results:

1. **There is no dedicated decoder pthread.** The only engine threads are
   `HiBy_Main_Thread` (`0x64c440`) and `HiBy_Event_Thread` (`0x64b670`), created at
   `0x649ec4`/`0x649edc` via `FUN_004700e0` → `pthread_create` (`0x470118`). The main
   thread continuously calls module command **`0x300`** on the active handle
   (`0x64c674-0x64c680`); decoding/rendering is pulled synchronously through the
   message-driven module chain. **observed**, confidence high.
2. Decoders are a mix of **statically linked modules** (FLAC, ALAC, APE, DCA/DTS,
   WAV/AIFF/DSF/DFF/SACD demux, DSD converter adapter, AAC/DTS parsers) and **dlopen
   plugins** (`libvorbis.so`, `libmp3.so` (mpg123), `libwma.so`, `libaac.so` (FDK-AAC),
   `libopus.so`, `libdsd2pcm.so`). Plugin loader: `FUN_00471040` (`dlopen(path,2)` +
   `dlsym("HiByModule")`, strings "load lib: %s -->", "HiByModule"). **observed**.
3. `Pandora Decoder` (`0x9381b8`) is not a codec: it is the **dynamic decoder adapter**
   that picks one of the five plugin decoder libraries by format tag (`0x473180`).
   **observed**.
4. `DSD Converter` (`0x9382b0`) is also an adapter; implementation at `0x473520...`
   calls `FUN_00471040` to load `/usr/lib/libdsd2pcm.so` (`0x47384c`).
   **observed**.
5. **MQA** is statically compiled into `hiby_player` (C++ typeinfo/vtables
   `Mqa::IMqaListener`, `IAudioListener`, `IDecoder<NativeDecoder::Implementation>`,
   `IDecoderRenderer<NativeDecoderRenderer::Implementation>` at `0x989e48-0x989f20`);
   there is no `libmqa*.so` in the rootfs. **observed**.
6. Playback control is a small message protocol (`0x200..0x214`) between
   `old_avapi` (`0x4327a0..0x432c20`) and the engine/COT handler (`0x64e698`).
   **observed**.
7. **Gapless**: setting `gapless_play` → `av_set_gapless` (`0x432b20`) → message
   `0x20c` → COT state field at `+0x24` (`FUN_0064e698` case `0x20c`). The stream
   handler `0x64fb00` reads that field and forwards it as the last argument of
   upstream messages `0x407`/`0x408`, and propagates `0x20c` upstream after format
   configuration. **observed**; exact upstream handling is partly inferred.
8. **Playback speed** is a speed message `0x214` (percentage, default `0x64` = 100)
   handled by COT (`FUN_0064e698` case `0x214`). When speed != 100, the COT render
   path initialises a built-in resampler (`FUN_0067193c` allocates 0x70-byte object;
   `FUN_006722ac` dispatches 8/16/24/32-bit; `FUN_00671d5c` produces output) and
   applies it in `FUN_0064f164`. **observed**; semantic name "play speed" inferred from
   UI strings (`play_speed_menu_vg_005/075/100/125/150/200`, `speed_play`) and
   value 100. Observed COT restriction: only format short==1 (PCM) and 32–48 kHz
   enter this resampler path; otherwise speed is marked unsupported.
9. `/usr/lib/libmad.so.0` (libmad 0.15.1 beta) is present but **unreferenced** by
   `hiby_player` (no `libmad` string, no NEEDED, no `HiByModule` export). **observed**.

---

## 2. ELF dependencies and library inventory

### 2.1 `usr/bin/hiby_player` NEEDED

`librt.so.1`, `libdl.so.2`, `libasound.so.2`, `libdbus-1.so.3`, `libqrencode.so`,
`libm.so.6`, `libgcc_s.so.1`, `libpthread.so.0`, `libc.so.6`, `ld.so.1` (observed in
`.dynamic`; `objdump -p` / rizin). The codec libraries are **not** DT_NEEDED; they are
loaded at runtime via `dlopen`.

Bundled userspace libraries directly relevant to playback:

| Library file | Identity / evidence | NEEDED | Role |
|---|---|---|---|
| `/usr/lib/libaac.so` | FDK-AAC symbols (`CAacDecoder_*`, `aacDecoder_*`, `FDK*`); exports `HiByModule` at vaddr `0x6c570`, module name `"AAC Decoder"` (`0x56474`), impl ptr `0x6c7e0`, init/fini wrappers `0x40e64`/`0x40e80` | libc, ld | AAC decoder plugin |
| `/usr/lib/libmp3.so` | mpg123 (`mpg123_open`, `mpg123_read`, `mpg123_decode_frame`, `INT123_frame_gapless_*`); source path string `../source/unit/decoder/libmpg123/mpg123_frame.c`; `HiByModule` `0x351d8`, name `"MP3 Decoder"` | libc, ld | MPEG audio decoder plugin |
| `/usr/lib/libwma.so` | WMAMS decoder (`audec*`, `WMAProRawDec*`, `prv*`, `freqex*`); `HiByModule` `0xb442c`, name `"WMAMS Decoder"` | libc, ld | WMA/WMA Pro decoder plugin |
| `/usr/lib/libvorbis.so` | Xiph `libVorbis I 20140122`; `HiByModule` `0x3f150`, name `"Vorbis Decoder"` | libc, ld | Vorbis decoder plugin |
| `/usr/lib/libopus.so` | `opus_decode*`, `silk_*`, `celt_*`; `HiByModule` `0x45014`, name `"Opus Decoder"` | libc, ld | Opus decoder plugin |
| `/usr/lib/libdsd2pcm.so` | C++ `dsdpcm_converter_t`, `dsdpcm_converter_i`, FIR tables, `set_gain`, `convert`; `HiByModule` `0x275c0`, name `"DSD Converter"` | libm, libgcc_s, libc, ld | DSD→PCM converter plugin |
| `/usr/lib/libmad.so.0` | libmad 0.15.1 beta; no `HiByModule` | libc | unused legacy MP3 decoder |
| `/usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so` | ALSA PCM Bluetooth plugin | — | A2DP output via libasound plugin |
| `/usr/lib/alsa-lib/libasound_module_ctl_bluetooth.so` | ALSA ctl Bluetooth plugin | — | A2DP control |

**Decoder plugin selection.** `Pandora Decoder` impl descriptor `0x938220` (wrapper
`0x9381b8`, name string `"Pandora Decoder"` at `0x938140`, typo log tag
`"Pandora Deocder"` at `0x938130`) function `0x473180`:
1. sends `0x40a` to its upstream module and reads a 16-bit format tag (`lhu` at
   `0x4731d4`);
2. maps the tag via table at `0x9381c8` (pairs `{plugin_id, tag}`) or special
   `0x566f → id 0`;
3. computes `slot = 0xa96894 + id*12` (`0x473248-0x47325c`); the path string is at
   `slot+8`: id0 → `0x938150` `/usr/lib/libvorbis.so`, id1 → `0x938168` `libmp3.so`,
   id2 → `0x93817c` `libwma.so`, id3 → `0x938190` `libaac.so`, id4 → `0x9381a4`
   `libopus.so`;
4. if not already cached (`slot+4 != 0`), calls `FUN_00471040` to dlopen and store the
   `HiByModule` pointer; then `FUN_0064902c` creates an instance and links it
   (`0x473288-0x4732dc`).

The DSD converter adapter at `0x473740-0x473900` repeats this for
`/usr/lib/libdsd2pcm.so` (`0x938298`, referenced at data `0xa968ec`), using
`FUN_00471040` at `0x47384c`. **observed**, confidence high.

**Local FDK-AAC copy in `hiby_player`.** `hiby_player` also exports an entire FDK-core
symbol set from its own `.text`: `CAacDecoder_Open` `0x655770`, `CAacDecoder_Init`
`0x6558f4`, `CAacDecoder_DecodeFrame` `0x655fcc`, `CAacDecoder_Close` `0x655634`,
`aacDecoder_drc*`, `CBlock_*`, etc. No direct caller from the static `AAC Parser`
module (`0x603000-0x606000`) to `0x650000-0x6b0000` was found by direct `jal` scan.
Whether this static copy is actually used (e.g. via indirect function tables or a
different AAC path) or is dead/duplicated is an **open question**; the AAC decoder
plugin still exists as `libaac.so`. **observed** (symbols), unused/used uncertain.

**MQA static code.** Type info strings at `0x989e48-0x989f20`:
`N3Mqa12IMqaListenerE`, `N3Mqa14IAudioListenerE`,
`N3Mqa8IDecoderINS_13NativeDecoder14ImplementationEE9IListenerE`,
`20mqa_decoder_listener`, `N3Mqa16IDecoderRendererINS_21NativeDecoderRenderer14ImplementationEE9IListenerE`,
`28mqa_decoderrenderer_listener`. Vtable-like table at `0x989d80-0x989e44`
references functions `0x64dab0`, `0x64db1c`, `0x64dc..`, `0x64dd..`; wrapper/process
functions around `0x64dde4` (`NativeDecoder` listener), `0x64e0d4`, `0x64e17c`
(input PCM 16/24/32-bit conversion into internal processing at `0x66f85c`/`0x666e24`/
`0x66d024...`). The MQA processing core appears around `0x66c000-0x672fff` (no strings,
C++/static). Exact MQA enable conditions and message path are **open**; confidence
medium for code boundaries, high for presence/typeinfo.

---

## 3. Static module registry and module ABI

`FUN_0064997c` is the module registration entry (called 35 times from `0x470d50`
`FUN_00470d20`; when `a0==0` it registers a statically linked `HiByModule`). A
`HiByModule` is 16 bytes:

```
+0x00  char *wrapper_name        (e.g. "Flac Decoder", "file_stdio")
+0x04  void **impl_slot          (writable pointer slot; *slot = impl descriptor)
+0x08  fn  (observed trivial: clears module-active global; e.g. 0x612bb8)
+0x0c  fn  (observed trivial: returns module-active status; e.g. 0x612bc8)
```

The implementation descriptor (`*impl_slot`) starts with:

```
+0x00  char *impl_name           (name used by lookup, e.g. "file" vs wrapper "file_stdio")
+0x04  uint32 category           (observed values: 3 demux, 5 decoder, 6 effect,
                                  7 file source, 8 ALSA, 0xf Format Adapter/dsp_chain,
                                  0x10 postprocessor, 0x11 parser, 0xe unit_misc)
+0x08  uint32 state_size/context bytes
+0x0c  void *state_pointer        (global/BSS state for the module)
+0x10... function-pointer table / ops (init, deinit, message handler, etc.)
```

Module lookup is `FUN_00649168(name)`: hashes the impl name, walks a hash table, and
returns `FUN_0064902c(impl_descriptor)` (an instance). `FUN_006498f8` links/binds two
module instances (adds a 2-way link at `+0x10`); `FUN_0064993c` unlinks;
`FUN_00649298` releases an instance. **observed**; layout inferred from call sites.

### 3.1 Modules registered by `FUN_00470d50` (`0x470d50-0x470fe8`)

Wrapper addresses are the `HiByModule` argument at `0x470d64..0x470f84`; impl name is
the actual lookup key.

| Wrapper addr | `HiByModule` name | impl name (= lookup) | cat | impl descriptor |
|---|---|---|---|---|
| `0x975d00` | `unit_misc` | `SW_SPDT` | 0xe | `0x975d10` |
| `0x937bc0` | `file_stdio` | **`file`** | 7 | `0x937bd0` |
| `0x9b8f58` | `ALSA` | `ALSA` | 8 | `0x9b8f68` |
| `0x987154` | `TS Demux` | `TS Demux` | 3 | `0x987198` |
| `0x987200` | `Wav Demux` | `Wav Demux` | 3 | `0x987230` |
| `0x988000` | `Ape Demux` | `Ape Demux` | 3 | `0x988010` |
| `0x987790` | `Flac Demux` | `Flac Demux` | 3 | `0x9878e0` |
| `0x987390` | `MP3 Demux` | `MP3 Demux` | 3 | `0x987654` |
| `0x987b48` | `ASF Demux` | `ASF Demux` | 3 | `0x987f38` |
| `0x987700` | `M4A Demux` | `M4A Demux` | 3 | `0x987710` |
| `0x987300` | `OGG Demux` | `OGG Demux` | 3 | `0x987310` |
| `0x988090` | `AIF Demux` | `AIF Demux` | 3 | `0x9880a0` |
| `0x987960` | `DSF Demux` | `DSF Demux` | 3 | `0x987970` |
| `0x9879f0` | `DFF Demux` | `DFF Demux` | 3 | `0x987a00` |
| `0x986ee0` | `AAC Demux` | `AAC Demux` | 3 | `0x986f24` |
| `0x986e40` | `SACD Demux` | `SACD Demux` | 3 | `0x986e50` |
| `0x986db0` | `Ape Decoder` | `Ape Decoder` | 5 | `0x986dc0` |
| `0x986b84` | `Flac Decoder` | `Flac Decoder` | 5 | `0x986d34` |
| `0x9765d0` | `ALAC Decoder` | `ALAC Decoder` | 5 | `0x9765e0` |
| `0x976660` | `DCA Decoder` | `DCA Decoder` | 5 | `0x976670` |
| `0x975870` | `DTS Parser` | `DTS Parser` | 0x11 | `0x975880` |
| `0x9381b8` | `Pandora Decoder` | `Pandora Decoder` | 5 | `0x938220` |
| `0x976520` | `PP_reformat` | `PP_reformat` | 0x10 | `0x976530` |
| `0x9763e0` | `PP_resample` | `PP_resample` | 0x10 | `0x97640c` |
| `0x937c5c` | `graphic_equalizer` | `graphic_equalizer` | 0x10 | `0x937c6c` |
| `0x9382b0` | `DSD Converter` | `DSD Converter` | 0x10 | `0x9382d0` |
| `0x975f64` | `mod_dsp_chain` | `dsp_chain` | 0xf | `0x975f74` |
| `0x9380ac` | `Balance_external` | `Balance_external` | 6 | `0x9380bc` |
| `0x9751c8` | `file_samba` | **`smb`** | 7 | `0x9751ec` |
| `0x9755d8` | `file_http` | **`http`** | 7 | `0x9755fc` |
| `0x974b48` | `file_hls` | **`hls`** | 7 | `0x974b58` |
| `0x9a40b0` | `MSEB` | `MSEB` | 0x10 | `0x9a412c` |
| `0xa71218` | `Sound Field` | `Sound Field` | 6 | `0xa71228` |
| `0x9757d0` | `AAC Parser` | `AAC Parser` | 0x11 | `0x9757e0` |
| `0x974f44` | `sony_select` | `sony_select` | 4 | `0x974f54` |

Additional engine/internal implementation descriptors referenced from the table at
`0xabb0c0..`: `SW_SPDT` `0x975d10`, `SW_DPST` `0x975d78`, `Tee` `0x975de0`, `Bridge`
`0x975e48`, **`Format Adapter` `0x975eb0`** (name `0x937a40`, category `0xf`,
functions `0x6081ec`, `0x60879c`, `0x6082c0`, `0x608274`, `0x6081f8`), `dsp_chain`
`0x975f74`. `Format Adapter` is looked up by name in engine open (`0x64aaa0`) even
though the 35-module init list does not list its wrapper; the table at `0xabb0c0`
appears to be an engine-internal descriptor list. **observed**; exact registration
path for the internal descriptors not traced.

### 3.2 Module message protocol (observed message IDs)

The module instances expose a message callback (the `Fn` at descriptor+0x30 / module
vtable in wrappers; called e.g. `(**(code **)(mod+0x30))(...)`). Important IDs seen:

| Message | Where seen | Meaning (observed/inferred) |
|---|---|---|
| `0x300` | main thread `0x64c674-0x64c680` to active handle | **decode/play pump tick** (loop; return `-0x12` = EAGAIN/output full; `-0xe` = EOS) |
| `0x400` | COT stream handler `0x64fb00`; upstream call `0x64fb20` | deliver/process PCM buffer (`param_3` points to buffer descriptor; pointer field +6 size) |
| `0x402` | `0x64eb2c`/`F_64fb20` | stream format/start-related query/ack |
| `0x406` | engine open `0x64b9ec` | 8-byte info query (used to compute buffer size from duration) |
| `0x407` | COT `0x64fb00` case; forwards upstream with gapless arg | start/track-boundary operation; handled if gapless |
| `0x408` | COT `0x64fb00` case; forwards upstream with gapless arg | end-of-track / EOS path; returns `-0xe` when gapless |
| `0x409`, `0x414` | `0x64fb00` forwards | seek/flush-related (inferred; branches at `0x64fb54-0x64fb64`) |
| `0x40a` | Pandora loader `0x4731b4`, Format Adapter `0x64aa` etc. | get format info struct (pointer); first short is format tag |
| `0x40b` | `0x64c4c4` on close path | stop/reset |
| `0x40c` | many (`0x64a558`, `0x64fb`, `0x64a8...`) | configure/open with format descriptor (16 words) |
| `0x40d` | `0x608200` | query/capability flag |
| `0x410`, `0x411` | `FUN_0064eb2c` | start/ack around track EOS/fade |
| `0x20c` | stream handler `0x64fb00` sends upstream | propagate gapless setting |
| `0x20e` | COT `0x64fb00`/`FUN_0064f164` | query current playback clock / pts (4-byte output) |
| `0x500`, `0x503`..`0x50d` | engine/COT callbacks | app notify/status events (e.g. `0x500` position/status tick) |

**observed** (branches and calls), semantics for `0x407/0x408/0x414/0x410` partly
inferred.

---

## 4. Control API (`old_avapi`) and COT state machine

### 4.1 `old_avapi` wrappers (all log tag `"old_avapi"`, `0x92c564`)

`0x4327a0` is the open entry called by `lg_music_player`:

```
av_open(path, scheme, opts, &handle)  -> FUN_0064b9ec(scheme, path, opts, &handle)
```

`0x4327a0` rearranges args (`a0=scheme`, `a1=path`, `a2=opts`), then `0x64b9ec`.
`lg_music_player` calls it with scheme `"file"` (`0x42e078`, string `0x96bee0`),
`"http"` (`0x42df5c`, string `0x9348d4`), `"hls"` (`0x42e044`, string `0x9345cc`),
and `sony` handling nearby. `0x634404` also calls `0x64b9ec("file", ...)` from
another helper. **observed**.

| Function | Log string | Sends message (`FUN_0064b430`) |
|---|---|---|
| `0x4327a0` | (open, via `0x64b9ec`) | direct engine call |
| `0x432880` | `SA_CLOSE: close a file.` (`0x92c5a0`) | `0x203` |
| `0x4328c0` | `sa_seek` (`0x92c5bc`) | `0x205`, arg = pts |
| `0x432920` | `sa_play` (`0x92c5c8`) | `0x202` |
| `0x432960` | `sa_pause type=%d` (`0x92c5e0`) | `0x204`, arg = 1 or 0 |
| `0x4329e0` | — | `0x209` with out-ptrs; returns state |
| `0x432a20` | `av_set_notify` (`0x92c5f4`) | `0x200`, arg1=callback, arg2=ctx |
| `0x432a80` | `sa_equalizer_off` (`0x92c604`) | direct callback `FUN_004711e0` |
| `0x432b20` | `av_set_gapless = %d` (`0x92c630`) | `0x20c`, arg = 0/1 |
| `0x432b80` | `seek_fade = %d track_fade = %d` (`0x92c648`) | `0x211`, `0x212`, then `0x213` or `0x12c` |

Also `FUN_0064b430(0x214, speed_percent, 0)`: senders at `0x423234` (100 default),
`0x42d44c`/`0x42d88c`, `0x4edf50` (play-speed table `0x9584c4`); `0x64e698`
case `0x214` stores speed/100 and enables the resampler state. **observed**.

### 4.2 Message dispatcher and listeners

`FUN_0064b430` (`0x64b430`) is the engine message dispatch:
- `0x200` stores global notify callback (`DAT_011dcee4`) and context
  (`DAT_011dcee8`); returns 0.
- All other IDs are forwarded synchronously to **two listener objects**
  `DAT_011dceec` and `DAT_011dcef4` (each has `+4` → handler object whose `+0x18` is
  called as `handler(obj, id, arg2, arg1)`). `0x202` is sent in reverse order
  (`iVar4` then `iVar3`); `0x304/0x305/0x306` are special internal property setters.
  **observed**.

The COT listener handler is **`FUN_0064e698`** (`0x64e698`); it gets COT state via
`param_1+100` (`0x64`). COT state is allocated 0x140 bytes by `FUN_00650be4`
(`0x650be4`, called at engine init `0x649e44`). `FUN_00650a60` (`0x650a60`) (re)wires
a listener object's `+0x18` to `FUN_0064e698` and its sub-listener's `+0x18` to
`0x64fb00`; the same hookup is also installed in `FUN_00650be4`. **observed**.

COT state field offsets (derived from `FUN_0064e698`/`0x64fb00`/`0x64eb2c`):

| Offset | Meaning (observed) |
|---|---|
| `+0x00` | play state (0/1/2; `0x64edd0` state machine; 1 = playing, 2 = paused/ended) |
| `+0x08` | current/next track pointer or status structure |
| `+0x0c` | audio sample rate (Hz) |
| `+0x10` | track duration (ms) (`Set duration = %d`) |
| `+0x14/+0x15` | 64-bit current pts |
| `+0x18` | seek target (`-1` none); case `0x208` uses it |
| `+0x1c` | fade/enable field set by `0x212` |
| `+0x24` | **gapless flag** (set by `0x20c`, read in `0x64fb00`) |
| `+0x28/+0x2e/+0x34` | fade durations / endpoints |
| `+0x30` | last computed duration / samples |
| `+0x3a` | playback-speed active flag (set by `0x214` if speed != 100) |
| `+0x3c` | playback-speed ratio (speed/100.0) |
| `+0x3d` | resampler/quality parameter |
| `+0x40` | format-configured flag |
| `+0x45` | resampler temp buffer pointer |
| `+0x46` | resampler temp buffer size (0x800/0x1000/0x2000) |
| `+0x49` | end-fade/stop threshold flag |
| `+0x4a/+0x4b` | 64-bit threshold samples/ms |
| `+0x4d` | upstream/engine callback context |
| `+0x4e` | callback to downstream/stream path |
| `+0x4f` | listener/upstream callback (`handler` at `+0x18` interface) |
| `+0x54` | MQA/special mode flag? (used in `FUN_0064e17c`) |
| `+0x58` | state overriding gapless (if nonzero gapless forced 0 in `0x64fb00`) |

COT `FUN_0064e698` command cases (observed):
- `0x202` (play): if state? resets field+4; returns 0.
- `0x203` (close/stop): sets field+4=0, field+0xc? (decompiler float artifacts; actual
  `pfVar6[1]=...` are integer 0 / flags).
- `0x204` (pause/resume): checks fade fields; when resuming sets fade ramp fields;
  when paused sets field+4=1; logs `Track too short` on error.
- `0x205` (seek): waits for prior seek to finish (`usleep(10)` loop up to 100?), sets
  target/position fields and starts seek.
- `0x206`/`0x207`: relay to upstream (`*(code*)(COT+0x13c)` = `handler(COT+0x4d,
  0x206/0x207)`); used by main/event threads for status.
- `0x208` (get position): computes elapsed from bytes/samples; calls upstream `0x20e`
  to get current playback clock; returns position in out ptr.
- `0x209` (get state): returns `*COT` (play state) in out ptr.
- `0x20a`: sets field+8 (source/channel info?).
- `0x20b`: sets field+7 from float (`av volume/gain`; decompiled as float).
- `0x20c`: **gapless** → `COT+0x24`.
- `0x20f`: sets end threshold; computes 64-bit `COT+0x4a = value*sample_rate/10`.
- `0x210`: `Set duration = %d` → `COT+0x10`.
- `0x211`: `Set track fade = %d` → `COT+0x16/0x22/0x28` (enabled, target, start).
- `0x212`: `COT+0x1c`.
- `0x213`: `Set pause fade = %d` → `COT+0x2e/0x34`.
- `0x214`: playback speed: `COT+0x3a = (value != 100)`, `COT+0x3c = value/100.0`.
- default: forwards to upstream callback at `COT+0x4f`.

### 4.3 Engine threads and handoff

`FUN_00649d2c` (`0x649d2c`, engine init):
- allocates engine state at `0x11dcec0` (0x74 bytes), 0x434-byte table and 0x400-byte
  array;
- creates mutex/semaphores (names `tsa.mutex` `0x989b04`, `tsa.sem_next_get`
  `0x989b10`, `tsa.sem_next_put` `0x989b24`, `tsa.mutex_next` `0x989b38`) — observed
  strings at those addresses; functions `FUN_00470200` = mutex wrapper,
  `FUN_00470260`/`0x4702a0` lock/unlock, `FUN_004702c0` destroy;
- calls `FUN_00470d20` (static module registration);
- creates threads via `FUN_004700e0`:
  - `0x64c440` (`HiBy_Main_Thread`) with stack 0x14/0x19? args: a3=0x14/0x19
    (pthread_attr_setstacksize values observed 0x14/0x19? actually `0x4700e0` passes
    a3 as stack size; 0x14 = 20? Hmm decompile shows 0x14/0x19 likely flags; note
    `pthread_attr_setstacksize` called with 0 in helper? not claim values)
  - `0x64b670` (`HiBy_Event_Thread`).

**Main thread `0x64c440`** (`main_thread_manual` decompile): maintains current open
handle (`param_1+0x2c`/`+0x34`) and pending next handle
(`DAT_011dcf04`, filled by `FUN_0064b89c`); loops:
- wait/acquire pending next handle (`sem_next_get`/`sem_next_put` handoff),
- close previous handle via `FUN_0064aaa0` etc.;
- if active handle `iVar8` exists and no cancellation, calls module handler
  `(**(code **)(iVar6+0x18))(iVar6,0x300,0,2)` where `iVar6=*(iVar8+4)`; this is the
  **decode/play pump**; return `-0x12` (EAGAIN) causes wait/sleep; `-0xe` EOS handled
  by `FUN_0064edd0` (switch state) and callback `0x505/0x506` etc.
- on close/EOF invokes `FUN_0064a4a0` and callback at engine `+0x24` with codes
  `0x505`, `0x506`, `0x504` etc.

**Event thread `0x64b670`**: every iteration calls `prctl(15, "HiBy_Event_Thread")`
(`0x470180` = prctl), then `usleep(30)` (`0x1e`); if a listener is active and state
not idle, sends `0x209` to get state; sends `0x208` to read position; invokes app
notification callback with `0x500` and argument. It does not decode. **observed**.

No other pthread exists in the player engine except:
- generic UI/worker wrapper `0x4681a0` (21 callers, UI/explorer/cover/download/HLS
  threads) and `0x58eb60` (one caller `0x590178`, likely UI/render helper);
- source-module threads: `0x5fb37c` (hls), `0x600758` (http), `0x60296c` (smb);
- system/device threads: `0x6fd568` (uevent/manager `0x6fd300`), `0x6fe588`
  (`uevent_manager` `0x6fde60`), `0x701b20` (`0x7019e0`), `0x704250`/`0x7042fc`
  (USB DAC `uac_sa` stream in/out `0x703020`/`0x703b80`), `0x70555c`/`0x7055e0`
  (FM radio `0x7051a0`/`0x705c80`), `0x706e40` (BT sink `0x706120`), `0x70bd50`
  (`ot device` manager `0x708f60`), `0x711850` (`ot_sa_adb` `0x711340`),
  `0x713900` (`UAT_SPP` `0x712b60`), `0x715ba8`/`0x7162a0` (USB audio/`uac`
  `0x715820`/`0x715ce0`).

**observed**; roles of some device threads inferred from surrounding strings.

---

## 5. Open/source/format/probing path

`FUN_0064b9ec` (`0x64b9ec`, called by `av_open` wrapper) is the engine-side open:
1. allocates a 0x34-byte av handle (`piVar25`), `piVar25[0]=0x34`;
2. looks up the source module by scheme name via `FUN_00649168`:
   `"file"` → `file_stdio` wrapper (`file:file`), `"http"` → `file_http`,
   `"hls"` → `file_hls`, `"smb"`/`"samba"` → `file_samba`, `"sony"` → `sony_select`;
3. calls module `0x40*` methods; when option bit 0x800 set it reads option list from
   `param_3[6]` (key/value pairs, looking for `"format"`?); passes
   `"source"`/`"format"`/`"index"`/`"cookie"`/`"cookie_ex"`/`"seekable"`/
   `"content_type"`/`"cache_size"` properties (strings at `0x937bac` etc.);
4. reads `"duration"` (`0x958a58`) via source method `0x1c` and info query `0x406`, and
   sets source `"cache_size"` (`0x96c134`) to at least **0x80000 (512 KiB)**
   (`0x64bf0c`: `duration/2`, floor 0x80000; exact units depend on the `0x406` result);
5. probes/opens the format stack using helpers at `0x6071fc`, `0x606c48`,
   `0x60729c`, `0x606930`, `0x606c48(...,0xb)`; these return a format/parser instance
   (`piVar36`, `piVar29`), which is linked to the source (`FUN_006498f8`);
6. queries the format info struct via `0x40a`, copies 16 bytes into `piVar25[4..0xb]`
   (first short = format tag; bytes include channels/bits/sample rate used later by
   COT); sets `piVar25[2]=...`, `piVar25[3]=param_3[5]` if flag 0x80; registers handle
   with `FUN_0064b89c` (puts it into the main-thread work slot) and returns.

At engine handle activation (`FUN_0064aaa0`, `0x64aaa0`), the main thread takes the
handle, asks the source module for format info via `0x40a`, then:
- looks up **`Format Adapter`** (`FUN_00649168("Format Adapter")` at `0x64aa...`);
- if present: links source/demux module `iVar14` to Format Adapter (`FUN_006498f8`),
  links Format Adapter output to the fixed graph, and configures it with
  `0x40c` + format struct (`0x64aa...`);
- if absent: direct `FUN_0064a558(iVar16,&format,0)` fallback.

`FUN_0064a558` (`0x64a558`) is the **format adaptation / postprocessor insertion**:
- sends `0x40c` to the module; on `-0xb` (needs resampling?) looks up
  `PP_resample` (`0x976304`) / `PP_reformat` (`0x976510`), links them into the chain
  and retries `0x40c` (loop at `0x64a5f0-0x64a8a0`);
- on format marker `0xd5d0` (DSD-related) or `-9`, looks up `DSD Converter`
  (`0x938288`) and links it in;
- configures the selected postprocessor with `0x40c` + same format struct, then passes
  the updated format back to the source/upstream module. **observed**; exact conditions
  for each branch partly inferred.

Format/container probe helpers in `0x606000-0x609500` contain recognisers for WAV/AIFF/
MP4/ASF/etc and metadata tags; e.g. strings `Wav Demux` xrefs at `0x60477c`,
`0x605ad8`; `"AAC Parser module init"` at `0x975674` referenced from `0x604?`;
`iTunSMPB` at `0x9876e4` referenced in M4A demux code at `0x622558` (and
`0x63ab68`); adjacent strings `priming_samples` (`0x9876c0`) and `remainder_samples`
(`0x9876d0`) are in the M4A demux region. These are the container-level parser
routines. **observed**; exact demuxer matching algorithm not fully traced (open).

### 5.1 Fixed unit graph (`FUN_0064ce34` called from module init `0x470f98`)

Names list at `0xa96860`: `MSEB`, `graphic_equalizer`, `Balance_external`,
`Format Adapter`, `ALSA`, `Sound Field` (6 units, indices 0..5). Connection table
`0x937ab8` (4 signed bytes per record):
```
header: [255,255,0,0]  -> root = unit 0 (MSEB) port 0
[0,1,5,0]  MSEB.port1         <-> Sound Field.port0
[5,1,1,0]  Sound Field.port1  <-> graphic_equalizer.port0
[1,1,2,0]  graphic_equalizer.port1 <-> Balance_external.port0
[2,1,3,0]  Balance_external.port1  <-> Format Adapter.port0
[3,1,4,0]  Format Adapter.port1    <-> ALSA.port0
[255,255,255,255] terminator
```
`FUN_0064ce34` allocates a 0x10c-byte graph object, instances each unit via
`FUN_00649168`, and links ports with `FUN_006498f8`. The observed graph order is
`MSEB ↔ Sound Field ↔ graphic_equalizer ↔ Balance_external ↔ Format Adapter ↔ ALSA`.
Direction is not encoded in the table; the audio data path is inferred to be
`Format Adapter -> Balance -> EQ -> Sound Field -> MSEB -> ALSA` or reverse. **observed
links**, direction **inferred**. Note `MSEB` and `graphic_equalizer` both include
EQ/DSP; `ALSA` is the output unit (descriptor `0x9b8f58`, functions `0x707d60...`).

---

## 6. Decoders and format coverage

### 6.1 Container/demux modules

All are statically linked in `hiby_player`; wrapper/impl addresses from `0x470d50`:

- **WAV** (`Wav Demux` `0x987200`, functions `0x61ab10` etc), **AIFF** (`AIF Demux`
  `0x988090`, `0x630a98`...), **MP3** (`MP3 Demux` `0x987390`, `0x61e938`...),
  **FLAC** (`Flac Demux` `0x987790`, `0x625454`...), **OGG** (`OGG Demux` `0x987300`,
  `0x61c2b0`...), **M4A/MP4** (`M4A Demux` `0x987700`, `0x620c50`...), **ASF**
  (`ASF Demux` `0x987b48`, `0x62aa40`...), **APE** (`Ape Demux` `0x988000`,
  `0x62f640`...), **DSF** (`DSF Demux` `0x987960`, `0x6273e0`...), **DFF**
  (`DFF Demux` `0x9879f0`, `0x628be8`...), **SACD** (`SACD Demux` `0x986e40`,
  `0x615864`...), **TS** (`TS Demux` `0x987154`, `0x617450`...), **AAC**
  (`AAC Demux` `0x986ee0`, `0x6161f0`...).
- Parsers: **AAC Parser** `0x9757d0` (`0x9757e0`, functions `0x603f90`, `0x604b40`,
  `0x604708`, `0x605190`, ...), **DTS Parser** `0x975870` (`0x975880`, functions
  `0x605808`, `0x605a68`, `0x605b24`, ...).
- **SACD Demux** handles `.iso`/DSD container; strings in SQL media queries
  `where path like '%.iso' or path like '%.dsd' or path like '%.dsf'` (`0x9b5c8c`).

### 6.2 Codec/decoder modules

| Format | Decoder module / impl | Address | Evidence / details |
|---|---|---|---|
| FLAC | `Flac Decoder` (static) | wrapper `0x986b84`, impl `0x986d34` | no libFLAC in rootfs; init `0x612a3c`, deinit `0x612e28`, handler `0x612bdc`, functions `0x612dc0`/`0x612aa4`/`0x614b14`; checks `0xf1ac`?/format, allocates per-channel buffer (`0x612c38` `sll a0,ch,16`, 64 KiB per channel, high confidence observed). |
| ALAC | `ALAC Decoder` (static) | wrapper `0x9765d0`, impl `0x9765e0` | functions `0x60c9a0`, `0x60cc38`, `0x60cc94`, `0x60ca88`, `0x60c9c0`; M4A demux supplies ALAC frames. |
| APE | `Ape Decoder` (static) + `Ape Demux` | `0x986db0` impl `0x986dc0`; demux `0x988000` | functions `0x614c1c`, `0x614c24`, `0x614f34`, `0x614d4c`; own APE parser/decoder. |
| DTS/DCA | `DCA Decoder` (static) + `DTS Parser` | `0x976660`; parser `0x975870` | DCA = DTS Coherent Acoustics decoder; functions `0x60d098`, `0x60d06c`, `0x60ce28`, `0x60d0c8`, `0x60cf4c`, `0x60ce40`. |
| MP3/MPEG | `MP3 Demux` + `Pandora Decoder` → `/usr/lib/libmp3.so` | demux `0x987390`; plugin loader `0x473180` | mpg123; gapless helpers in libmp3 (`INT123_frame_gapless_init` etc). |
| AAC | `AAC Demux` + `AAC Parser` + `Pandora`/`libaac.so` | demux `0x986ee0`, parser `0x9757d0`, plugin path `0x938190` | FDK-AAC plugin; also static FDK exports in player (see §2 open question). |
| WMA | `ASF Demux` + `Pandora`/`libwma.so` | demux `0x987b48`, plugin path `0x93817c` | WMAMS/WMA Pro decoder plugin. |
| Vorbis | `OGG Demux` + `Pandora`/`libvorbis.so` | demux `0x987300`, plugin path `0x938150` | Xiph libVorbis 20140122. |
| Opus | `OGG Demux` + `Pandora`/`libopus.so` | demux `0x987300`, plugin path `0x9381a4` | Opus/SILK/CELT plugin. |
| DSD | `DSF Demux`/`DFF Demux`/`SACD Demux` + `DSD Converter` adapter + `/usr/lib/libdsd2pcm.so` | wrappers `0x987960`/`0x9879f0`/`0x986e40`; adapter `0x9382b0`; plugin `0x938298` | DSD modes: D2P/DOP/Native (`AnalogDsdD2p`, `AnalogDsdDop`, `AnalogDsdNative`, strings `0x9ba4bc-0x9ba4dc`); `DSDGain` (`0x9b94c0`). |
| MQA | static in player (no `.so`) | typeinfo/vtables `0x989d80-0x989e48`; wrappers `0x64dde4`, `0x64e0d4`, `0x64e17c`; core `0x66c000-0x672fff` | `NativeDecoder` and `NativeDecoderRenderer` implementations; exact MQA decode integration open. |

### 6.3 FLAC decoder detail (example of static codec code)

`Flac Decoder` impl descriptor `0x986d34` (name `0x975720`, category 5, state
global `0x11997c0`):
- `0x612a3c` initializes a fixed 0x60000+ state area and channel pointers at
  `+0x100/+0x104/+0x108/+0x10c/+0x110/+0x114` (5/6 channel support, observed);
- `0x612e28` frees buffers;
- `0x612bdc`/`0x612ac4` message handlers: `0x612a3c`... `0x612bdc` reads a format
  descriptor byte 2 as channels (`slti 7`), allocates `ch << 16` bytes per channel
  (`0x612c38`), copies format fields (channels, bits, sample rate) into state;
- `0x612dc0`/`0x614b14` processing paths; `0x612aa4` checks data (`lhu`, xor 0xf1ac).
- Decoder is self-contained (no external FLAC symbols or `fLaC` parser library
  references; strings only `"FLAC"`, `"Flac"`). **observed**; codec internals not
  fully audited.

### 6.4 DSD2PCM library detail

`/usr/lib/libdsd2pcm.so` exports C++ classes and data:
- `dsdpcm_converter_t::{init(int,int,int,conv_type_t,double*,int,bool), conversion,
  set_gain, get_delay, degibbs, done}`, `dsdpcm_converter_i::{init, preinit, convert,
  set_ctables, fracmul, ...}`, `dsdpcm_fir_i::{init, run, get_delay}`, `pcmpcm_fir_i`.
- FIR coefficient/table objects: `DSDFIR1_64_COEFS` (`0x1394c`), `DSDFIR1_16_COEFS_Q0`
  (`0x149e0`), `DSDFIR1_16_COEFS_Q2` (`0x14800`), `dsd_fir1_16_ctables_q0` (20480 B),
  `q2` (15360 B), `dsd_fir1_8_ctables` (10240 B), `dsd_fir1_32_ctables_q2` (15360 B),
  `dsd_fir1_64_ctables_q2` (23552 B).
- Player option string `0x9759ac`: `Options: [LINUX][OPT_JZ_MXU]
  [DSD2PCM_DSD64_Q=1][DSD2PCM_DSD128_Q=2][DSD2PCM_DSD256_Q=1][DSD2PCM_DSD512_Q=1]`.
  **observed**; this matches libdsp's 8/16/32/64 FIR modes and quality factors.
- `DSD Converter` adapter loads the library via `FUN_00471040` (`0x47384c`) and
  forwards data; `DSD Converter` itself is category `0x10`.

### 6.5 MP3/AAC/other plugin wrapper behaviors

Each plugin exports `HiByModule` and a shared wrapper pattern:
- `+0x04` points to the plugin's implementation descriptor in `.data` (e.g.
  `libaac` `0x6c7e0`, `libmp3` `0x353f0`, `libvorbis` `0x3f2b0`, `libopus` `0x452c0`,
  `libdsd2pcm` `0x27f50`, `libwma` `0xb4640`);
- `+0x08/+0x0c` are trivial module-active flag set/get functions (e.g. `libaac`
  `0x40e64`/`0x40e80`, `libmp3` `0x7644`/`0x75fc`, `libvorbis` `0x8210`/`0x822c`);
- actual wrapper message handlers start after the descriptor (e.g. `libaac` at
  `0x40ea0`, `libmp3` at `0x768c`, `libvorbis` at `0x824c`, `libopus` at `0x63dc`,
  `libdsd2pcm` at `0x6ff4`), call the codec functions and reply to engine `0x40c`/
  `0x400` messages. **observed**.

`libmp3.so` retains mpg123's own gapless state (`INT123_frame_gapless_init`,
`INT123_frame_gapless_update`, `INT123_frame_gapless_realinit`, `INT123_fill_frame`,
etc.); `libwma` retains `audecSetPlayerInfo`, `audecInput`, `audecDelete`;
`libaac` retains full FDK decoder and transport functions.

---

## 7. Gapless, fades, play speed, buffering

### 7.1 Gapless

1. Setting key `gapless_play` (`0x92e608`) with type string `hl_gapless_play_t`
   (`0x92e47c`), next to `fade` (`0x92e680`) / `hl_fade_t` (`0x92e490`) in
   `play_settings.ini`/`hl_play_set_a.json`. **observed**.
2. UI/old_avapi `av_set_gapless` (`0x432b20`) logs `av_set_gapless = %d`
   (`0x92c630`) and calls `FUN_0064b430(0x20c, value, 0)` (`0x432b44-0x432b50`).
   **observed**.
3. COT saves it in state+0x24 (`FUN_0064e698` case `0x20c`: `pfVar6[9] = param_4`).
   **observed**.
4. COT stream handler `0x64fb00` (`F_64fb00`, installed as sub-listener handler by
   `FUN_00650a60`/`FUN_00650be4`) reads `gapless = (COT+0x58==0 ? COT+0x24 : 0)` at
   entry (`0x64fb40-0x64fb4c`).
5. It passes `gapless` as 4th argument to upstream:
   - message `0x407` at `0x64fb...` (track/duration setup branch),
   - message `0x408` at `0x64fb...` (EOS/track end branch; if gapless nonzero returns
     `-0xe` immediately; otherwise runs end wait/fade via `FUN_0064edd0`/`-0xe`),
   - and after a `0x40c` format configuration it sends `0x20c,0,1` to the upstream
     module if `gapless != 0` (`0x6504c4-0x650518` region in `F_64fb00`).
   **observed**; meaning (seamless track transition without end-of-track gap) is
   **inferred** from name and control flow.
6. Container-level gapless metadata: M4A demux reads `iTunSMPB` (`0x9876e4`, xref
   `0x622558` and `0x63ab68`), with adjacent strings `priming_samples` (`0x9876c0`)
   and `remainder_samples` (`0x9876d0`); libmp3 contains mpg123 gapless support.
   **observed** (strings/xrefs/exports); exact arithmetic/consumption by the engine
   not fully traced.

### 7.2 Fades and end-of-track (COT)

- `FUN_0064f164` (COT render/fade engine) handles:
  - track length/target: if `COT+0x49` threshold set and current pts reaches
    `COT+0x4a/+0x4b`, it logs `END wait %d ms`, loops `usleep(10 ms)` waiting for
    upstream `0x20e` clock to exceed threshold, logs `END done.` and returns `-0xe`.
  - fades: fields `+0x58`/`+0x88`/`+0xa0` etc for track fade, `+0xb8`/`+0xd0` pause
    fade; `FUN_0064eb2c` computes fade start points from duration and fade lengths
    (uses `COT+0x70` track fade, `COT+0xe0` etc).
  - `FUN_0064e698` cases `0x210`/`0x211`/`0x213`/`0x20f` set duration/fades/end
    threshold.
- Fade status logs from strings: `Track too short[%d/%d]` (`0x989f44`), `Set duration
  = %d` (`0x989f5c`), `Set track fade = %d` (`0x989f70`), `Set pause fade = %d`
  (`0x989f84`), `END wait %d ms` (`0x989f98`), `END done.` (`0x989fa8`). **observed**.
- `0x64fb00` applies PCM gain ramp/volume in-place for 16/24/32-bit samples
  (`piVar22[7]` scale, fade multipliers) and emits silence when muted
  (`piVar22[8]`). **observed**.

### 7.3 Playback speed resampler

- Message `0x214` (percent; 100 = 1.0x) handled at `FUN_0064e698` case `0x214`
  (`0x64e7fc-0x64e830`):
  - `COT+0x3a` = `(value != 100)`
  - `COT+0x3c` = `(float)(value) / 100.0`
  - `COT+0x3f = 1`.
- Render function `FUN_0064f164` (`0x64f164`):
  - if `COT+0x3a == 0`, bypasses resampler;
  - else requires format short at `*param5 == 1` and sample rate in `[32000,48000]`
    (`0x64f2xx`); sets resampler buffer size `COT+0x46` = `0x800` for 32/44.1k,
    `0x1000` for 48k, `0x2000` for 88.2/96k (last unreachable given rate gate? code
    included; observed branches) and allocates `COT+0x45`;
  - creates converter via `FUN_0067193c(rate, bits, channels)` (`0x64fa88`), stores
    at `COT+0x3e`; sets parameters with `FUN_00671710(COT+0x3e, COT+0x3d)` and
    `FUN_00671700(COT+0x3e, COT+0x3c)`; processes/reads via `FUN_006722ac`
    (`0x64f75c`) and `FUN_00671d5c` (`0x64f7a4`).
  - Resampler object is 0x70 bytes (`FUN_0067193c` calls calloc(1,0x70)); functions
    `FUN_00671d5c`, `FUN_006722ac` dispatch per bit depth (`0x10/0x18/0x20`, 8-bit
    table too) at `0x6722ac` (`switch on 0x20(a0)`).
  - If the restriction fails (not PCM or rate outside 32–48k), `COT+0x3b` set to 1
    (unsupported), and render falls back to normal path. **observed**.
- UI strings for speed: `play_speed_menu_vg_05`/`075`/`100`/`125`/`150`/`200`
  (`0x6b0fb0..`), `playing_plane_iv_playspeed`, `speed_play`, `speed_start_not_supported.dlg`.
  `0x4edf50` in speed menu sends `0x214` with speed percent. **observed**.

### 7.4 Buffers / queue / memory

- **Engine work handoff**: engine state `0x11dcec0` has `tsa.mutex`,
  `tsa.sem_next_get`, `tsa.sem_next_put`, `tsa.mutex_next` (strings `0x989b04..`);
  `FUN_0064b89c` (`0x64b89c`) publishes a new av handle to global slot
  `DAT_011dcf04`; `FUN_0064b7e0` cancels/wakes; main thread consumes. This is a
  single-slot next-handle queue, not an audio ring buffer. **observed/inferred**.
- **Source buffer**: `cache_size` property set by `FUN_0064b9ec` on the source module;
  floor 0x80000 bytes (512 KiB), computed from track duration / 2 when duration is
  known. Network/file source threads (`http`, `hls`, `smb`) fill this cache
  asynchronously; `seekable`, `cookie`, `cookie_ex`, `content_type` properties are
  passed through. **observed** for sizes/properties; threading role inferred.
- **Module data messages**: PCM frames are passed as pointer+length through module
  messages `0x400`/`0x408`/`0x414`; COT stream state tracks a byte offset into a
  pending buffer (`COT+0x12` remaining), end/threshold (`+0x49..+0x4b`), fade state
  (`+0x1e`, `+0x24`, `+0x2a`, `+0x30`), and sample/byte conversion (`COT+0x0d` bits,
  `+0x0f` channels, `+0x0c` rate/100 etc). **observed**.
- **COT resampler scroll buffer**: size `COT+0x46` (0x800/0x1000/0x2000), pointer
  `COT+0x45`, state offsets `+0x47`/`+0x48`; allocated with `malloc` in
  `FUN_0064f164`. **observed**.
- **FLAC channel buffers**: `ch << 16` bytes (64 KiB per channel) allocated at
  `0x612c38`; stored at state+0x60000+0x118 (`0x612c40-0x612c4c`). **observed**.
- **ALSA output buffers**:
  - bundled tinyalsa `pcm_open` (`0x714580`) allocates a 0x520-byte `pcm` struct,
    builds `/dev/snd/pcmC%uD%u%c`, opens O_RDWR, issues `SNDRV_PCM_IOCTL_HW_REFINE`
    etc; strings `/dev/snd/pcmC%uD%u%c` (`0x9bab64`), `SNDRV_PCM_IOCTL_HW_REFINE
    error (%d)` (`0x9bab98`), `mmap status failed` (`0x9bac80`). Uses mmap status/control.
    **observed**.
  - libasound A2DP plugin (`pcm_alsa_plugin_init` `0x70f440` / `pcm_alsa_plugin_write`
    `0x70f180`): calls `snd_pcm_open`, sets access=3 (RW interleaved), format 2,
    channels 2, rate, period size, hw_params, computes period/bytes; `snd_pcm_writei`
    called at `0x70f06c`; `ready open pcm device,alsa_name = %s` (`0x9b9bd4`).
    **observed**.
  - USB DAC (`ot_usb_alsa`, `0x70f900...`) uses `/dev/uac_sa` and threads
    `0x703020`/`0x703b80`; sysfs
    `/sys/class/android_usb/f_uac_sa/dsd_native_enable` (`0x9b8684`) toggles native
    DSD reporting; `ot_sa_adb` (`0x711340`) / UAT threads unrelated to local playback
    decode. **observed**.
- **ot device config** (`/usr/resource/ot_devices_0.json`, `_1.json` for ES9218/ES9219
  vs CS43131): devices `analog` (DSDMode 1), `digital`, `a2dp`
  (SampleRate list 44100..192000), `usb`; WriteDelay/CloseDelay 30 ms for analog/
  digital/a2dp; ports priority `usb` 7, `a2dp` 6, `balance` 5, `headset` 2, `spdif` 1,
  default; volume tables (HW HDB/MDB etc). **observed**.
- DSD output controls/logs: `DSDGain` (`0x9b94c0`, xrefs `0x70c824`, `0x7124ec`),
  `dsd vol:%d`, `Analog d2p_mode dsd output:%d`, `Analog dop_mode dsd output:%d`,
  `Analog native_mode dsd output:%d`, `Digital card %d ,dsd2dop=%d,
  analog_dsd_dop=%d`, `DSDMode`, `AnalogDsdD2p/Dop/Native` strings in `0x9b92d0-
  0x9ba4dc`; `pcm_alsa_digital_init` (`0x70e640`), `ot_stream_open_tiny_alsa`
  (`0x70e080`), `ot_stream_open_digital_alsa` (`0x70eadc`), `pcm_tiny_alsa_init`
  (`0x70d34c`). **observed**.

---

## 8. ALSA output path used by `hiby_player`

- `ALSA` module (`wrapper 0x9b8f58 / impl 0x9b8f68`, cat 8, state `0x11c7adc`)
  functions `0x707d60`, `0x707d80`, `0x707da0`, `0x707e00`, `0x707e40`, `0x708140`.
- Output device implementations:
  - `ot_tiny_alsa` (`tag 0x9b9554`, `FUN_0070d2e0` open/close, `FUN_0070d2e0?`,
    `pcm_tiny_alsa_write` log at `0x70d900`) uses **bundled tinyalsa** `pcm_open`
    (`0x714580`) and mmap/ioctl path (no libasound for this path).
  - `ot_digital_alsa` (`tag 0x9b9564`, `FUN_0070e5e0`) also uses bundled tinyalsa
    `pcm_open` at `0x70e6fc`; handles sample rate switch choices
    (0x1f40/0x2b11/0x3e80/0x5622/0xac44/0xbb80/0x17700/0x15888/0xbb81 etc), DSD
    digital conversion (`ot_stream_open_digital_alsa` `0x70eadc`,
    `pcm_alsa_digital_init` `0x70e640`).
  - `ot_a2dp` (`tag 0x9b9580`, `FUN_0070f280`/`0x70f440`) uses libasound
    `snd_pcm_open`/`snd_pcm_writei` with ALSA bluetooth plugin; string
    `./usr/resource/bt_more_than_192k_fail` (`0x70f2ac`) and failed path.
  - `ot_usb_alsa` (`tag 0x9b9574`, `FUN_0070f900...`) uses USB gadget `/dev/uac_sa`
    and sysfs DSD enable; `pcm_usb_alsa_init` (`0x70fd10`).
  - `ot_alsa` (`tag 0x9b8ef8`, xrefs `0x708308`, `0x708444`) common ALSA device
    policy/mixer; `ot_device` manager thread `0x708f60` handles port switching and
    timers (`shut_timer`, `set_timer`, `ot_device_switch_port`, logs in `0x9b8fd0-
    0x9b9078`).
- `pcm_alsa_plugin_init` (`0x70f440`) opens the ALSA name from `ot` (string
  `ot_alsa`/`a2dp`), configures `SND_PCM_ACCESS_RW_INTERLEAVED` (=3),
  format `SND_PCM_FORMAT_S16_LE` (=2), 2 channels, period size from `0x10(a0)`,
  and logs `ready open pcm device,alsa_name = %s` (`0x9b9bd4`). **observed**.
- DSD native vs DoP:
  - Strings `Analog native_mode dsd output:%d`, `Analog dop_mode dsd output:%d`,
    `Analog d2p_mode dsd output:%d` (`0x9b9388`, `0x9b9368`, `0x9b9348`), new-style
    JSON keys `AnalogDsdD2p`/`AnalogDsdDop`/`AnalogDsdNative` (`0x9ba4bc-0x9ba4dc`),
    `DSDMode`, `DOP_EN` (`0x9b97c4`), `isDSD` (`0x9b9750`), `dsd native enable/
    disable` (`0x9b833c`/`0x9b8350`).
  - `ot_alsa` contains `DOP_MAX_VOLUME` (`0x9ba388`), `dsd set to max volume`
    (`0x9b9e14`), `set dop:%d` (`0x9b9548`), `dsd vol:%d` (`0x9b92d0`), `dop rate:%d`
    (`0x9b9e78`), `native rate:%d` (`0x9b9e9c`), `dsd rate error:%d` (`0x9b9e88`),
    `native dsd rate error:%d` (`0x9b9eac`), `DOP_RAW_CHANGE current_dsd_mode=%d`
    (`0x9b98ec`). This is consistent with: userspace sets output mode, scales DSD
    gain, maps native DSD to ALSA format 53 / DoP, and clamps/forces volume.
    **observed**; specific mapping between mode numbers and D2P/DoP/Native inferred
    from names.
- Kernel-side ALSA controls (`Output Port Switch`, `Left/Right Playback Volume`,
  `Digital Filter`, `DOP_EN`) are exercised by `hiby_player` through libasound
  (`snd_ctl`/amixer-style strings in `ot_alsa`), consistent with `docs/research/audio.md`.
  Video/display/UI not covered here.

---

## 9. Confidence summary and open questions

**High confidence (observed):**
- Two engine threads `0x64c440`/`0x64b670`; main thread drives module `0x300`; no
  separate decode pthread in `hiby_player`.
- Module registry layout, `HiByModule`/impl descriptor split, all static module
  names/categories and plugin libraries (paths, symbols, `HiByModule` names).
- Plugin loading via `dlopen`/`dlsym("HiByModule")`; `Pandora Decoder` = plugin codec
  selector; `DSD Converter` loader loads `libdsd2pcm.so`.
- `old_avapi` message map `0x200..0x214`; COT handler `0x64e698` state machine;
  gapless at `COT+0x24` propagated to upstream; playback speed `0x214` and COT
  resampler code.
- `libmad.so.0` is unreferenced; MQA is statically built (typeinfo/vtables).
- Output modules (`ot_tiny_alsa`/`ot_digital_alsa`/`ot_a2dp`/`ot_usb_alsa`), bundled
  tinyalsa `/dev/snd/pcmC%uD%u%c` open and mmap/ioctl, libasound plugin path, USB DAC
  `/dev/uac_sa` sysfs.

**Medium / inferred:**
- Exact semantics of module messages `0x407/0x408/0x409/0x410/0x411/0x414/0x400`.
- Format Adapter's demuxer/decoder selection algorithm and `0x606xxx` probe helpers
  (observed call sites/strings, not every branch).
- Direction of fixed unit graph (`MSEB ↔ Sound Field ↔ graphic_equalizer ↔
  Balance_external ↔ Format Adapter ↔ ALSA`); links observed, data direction inferred.
- Gapless cross-track behavior upstream of `0x64fb00`; container gapless metadata
  arithmetic (iTunSMPB/priming/remainder; mpg123 gapless) partly traced.
- MQA processing function boundaries/conditions (static core around `0x66c000-
  0x672fff`; wrapper classes/methods observed).
- Exact meaning of DSD mode numbers in `ot_devices_*.json` / `hl_dsd_*`.

**Open questions / follow-up:**
1. Why does `hiby_player` contain a full static FDK-AAC implementation
   (`CAacDecoder_*` at `0x655xxx`) while `libaac.so` also exists? Which path is used
   for AAC decode in stock? (static symbols exported; no direct call found from AAC
   Parser; possible indirect table or dead duplicate).
2. How does `Format Adapter` (`impl 0x975eb0`, functions `0x6081ec...`) pick the
   demuxer/decoder for a tag (e.g. `0x80...`?) — enumeration over category 3/5
   modules, capability message, or hard-coded table? Not fully traced.
3. Exact `0x40c` format struct layout beyond first short/bytes 2,3 and rate at +8;
   relation to `AVFormat`/`hl_...` enums and `0x500` UI events.
4. MQA decoder/renderer invocation: where `Mqa::IDecoder`/`IDecoderRenderer` objects
   (`0x64dde4`/`0x64e0d4`/`0x64e17c`) are created and how MQA metadata marks a track;
   MQA state flags in COT (`+0x54`, etc.) and interaction with sample-rate/resampler.
5. Whether `PP_resample`/`PP_reformat`/COT resampler overlap and which one handles
   normal non-100% play speed vs format conversion; exact conditions for `-0xb`/`-9`
   from module `0x40c`.
6. Source cache/read loop details in `file_http`/`file_hls`/`file_smb` (ring buffer
   size, fill/consume pointers, thread cancellation) — only `cache_size` floor and
   thread entries were traced.
7. Whether the static `DCA Decoder` is DTS-only or also DTS-HD; DTS parser support
   matrix; SACD ISO channel/DSD parsing details.
8. Any use of `libmad` in other binaries/libs (rootfs strings search found none).
9. `libdsd2pcm.so` actual SIMD use (OPT_JZ_MXU option string is in player; library
   itself disassembly not audited for MXU instructions).
10. `ot` DSD mode switch details: native DSD ALSA format on card0 vs uac_sa gadget;
    whether player uses device 1 / format 53 through libasound/tinyalsa or custom
    ioctl; interplay with kernel `Output Port Switch` power-down delay (audio.md says
    min 30 ms; userspace JSON also says WriteDelay/CloseDelay 30).

---

## 10. Evidence anchors (selected)

- `usr/bin/hiby_player` .dynamic NEEDED; `iE` exports (`HiByModule`, FDK symbols).
- Strings/addresses: `0x9759ac` Options, `0x975a18` HiBy Engine 72f8559, `0x92b900`
  seekable, `0x92c564` old_avapi, `0x92c5a0` SA_CLOSE, `0x92c630` av_set_gapless,
  `0x92e608` gapless_play, `0x92e47c` hl_gapless_play_t, `0x989f40` COT,
  `0x989b00` SAM, `0x989bd0` CORE, `0x975720` Flac Decoder, `0x975714` Wav Demux,
  `0x987780` Flac Demux, `0x987380` MP3 Demux, `0x9876f0` M4A Demux, `0x9872e8`
  OGG Demux, `0x987950` DSF Demux, `0x9879e0` DFF Demux, `0x986e30` SACD Demux,
  `0x938140` Pandora Decoder, `0x938288` DSD Converter, `0x938298` libdsd2pcm path,
  `0x9b9554` ot_tiny_alsa, `0x9b9564` ot_digital_alsa, `0x9b9574` ot_usb_alsa,
  `0x9b9580` ot_a2dp, `0x9b8ef8` ot_alsa, `0x9bab64` /dev/snd/pcmC%uD%u%c.
- Key functions: engine init `0x649d2c`; engine open `0x64b9ec`; module lookup
  `0x649168`; module instance `0x64902c`; module register `0x64997c`; link/unlink
  `0x6498f8`/`0x64993c`/`0x6492ec`/`0x649298`; engine msg `0x64b430`; COT state
  alloc `0x650be4`; COT handler `0x64e698`; COT stream handler `0x64fb00`; COT
  render/fade `0x64f164`; COT state machine `0x64edd0`; fade/seek planner `0x64eb2c`;
  main thread `0x64c440`; event thread `0x64b670`; fixed graph builder `0x64ce34`;
  format adaptation `0x64a558`/`0x64aaa0`; plugin loader `0x471040`; Pandora decoder
  `0x473180`; DSD adapter loader `0x47384c`; tinyalsa open `0x714580`; libasound
  plugin init/write `0x70f440`/`0x70f180`; old_avapi wrappers `0x4327a0..0x432c20`.
