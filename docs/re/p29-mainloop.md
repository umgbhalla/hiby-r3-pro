# p29-mainloop: hiby_player startup, main loop, event dispatch, timers, threads, signals and shutdown

Role: `p29-mainloop`. Date: 2027-01-01. Static analysis only; nothing was executed and the device was not used.

Artifact: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (ELF32 LSB MIPS32r2 o32, non-PIE, stripped, 7,236,200 bytes, build string `Feb  7 2023 14:17:26`). Addresses below are virtual addresses in that binary. Labels are **observed** (instruction/string inspected), **inferred** (my reading), **unknown**. Function names are descriptive labels I assigned, not symbols from the binary; the binary is stripped.

Method: ELF headers/sections parsed with `python3 -I`; MIPS disassembly with `rizin 0.9.1`; PLT/GOT import names resolved from `.rel.plt` + `.dynsym`; string and global references found with a `lui`/`addiu` scanner and a `jal` caller index. A Ghidra headless import was started in my private scratch project but did not finish in time and was not used for any claim.

## 1. Bottom line

- `main` is tiny: log `lg_system_main in`, call `0x476e20`, log `lg_system_main out`, return 0 (observed).
- `0x476e20` is a single ~0x520-byte function: about 60 one-shot init calls, then the outer main loop at `0x4770a8`/`0x4770bc` (observed).
- Most of the "event loop" is **not** in `0x476e20`. `0x476e20` calls `0x475c40`, which runs the activity manager `0x43d6e0`; activity callbacks, rendering and the software timer tick all live there and run on the main thread.
- Three persistent workers are started from the main init path: the libsystem/sys_server manager thread (`0x702d00` via `0x6fd568`), the "message" thread (`0x47ae20`, named `lg_message_thread` via `prctl(PR_SET_NAME)`), and the "system_lister" thread (`0x477700`, named `system_lister`) (observed).
- Software timers are a fixed pool of 9 (`lg_timer`, tick `0x474b80`, API `0x474ce0`..`0x475040`), advanced from the UI/activity frame path (`0x43ce38`, `0x43d19c`), not from a timer thread or POSIX timer (observed).
- Signals: a crash handler `0x716300` is installed through `0x716440` during libsystem init (`0x47afc0` -> `0x6fd5e0`). It prints a backtrace, optionally `cat /proc/<pid>/maps`, then `exit(-1)`; it does not re-raise. SIGPIPE is ignored (observed).
- Orderly shutdown runs `system("poweroff")` at `0x468900` (called from the cleanup path), then frees resources, runs `system("killall hiby_player.sh &>/dev/null")`, and returns from `main` (observed). Reboot is a separate `system("reboot")` in `system_if_reboot_machine` `0x469fc0` (observed). Suspend is `system("echo mem > /sys/power/state")` in `0x46be80`, reached from the system_lister thread's power-save path (observed).

## 2. Process entry and constructors

| Item | Evidence | Confidence |
|---|---|---|
| ELF entry `0x41f910` loads `gp`, then calls `__libc_start_main` (PLT `0xa6f4e0`) with `a0 = 0x41f5a0` (main), `a1 = sp` (argv), `a2 = &sp[4]` (envp) | `0x41f91c-0x41f958`; PLT map `.rel.plt` | observed |
| 5 `.ctors` entries at `0xa711f0..0xa71200`: `0x41f5e0`, `0x41f620`, `0x41f650`, `0x41f6f4`, `0x41f7fc`; `.dtors` empty and `.fini` at `0x92a200` | `.ctors` bytes `[0xffffffff, 5 ptrs, 0]` | observed (functions not identified; likely C++/libstdc++ static inits) |
| `main` at `0x41f5a0`: `printf("lg_system_main in\n")`; `jal 0x476e20`; `printf("lg_system_main out\n")`; return 0 | `0x41f5a0-0x41f5d4`; strings `0x92a404`, `0x92a418` | observed |

## 3. `lg_system_main` (`0x476e20`) initialization order

The function allocates a 0x48-byte system context with `0x467fe0(0x48)`, zeroes it (`memset` PLT `0xa6f930`), and stores the pointer in BSS global `0x11938fc` (also reloaded after late init at `0x47709c`). It also stores a 0x104-byte buffer pointer in `ctx+0xc` (`0x476fe4`), activity/message handles in `ctx+0x20/+0x28/+0x3c`, a scene/display handle in `ctx+0x00`, and flags in `ctx+0x04` / `ctx+0x38`.

Early context layout observed directly: `ctx+0x00` = `0x8b08e0` result; `ctx+0x04` = exit/shutdown path flag (0 or 1); `ctx+0x0c` = 0x104-byte buffer allocated by `0x461960`; `ctx+0x14` set inside `0x476ac0` from `0x451c40/0x4512a0`; `ctx+0x20`/`ctx+0x28` passed to `0x514fc0`; `ctx+0x38` = 1 if `/mnt/sd_0/get_cover_switch` was absent; `ctx+0x3c` = return of `0x47afc0` (message-thread handle).

Init calls in address order (from `0x476e34` to `0x4770a0`). Subsystem labels are inferred from strings referenced inside/next to the callee; the call address itself is observed.

| # | Call site | Target | Evidence / inferred role |
|---|---|---|---|
| 0 | `0x476e34` | `0x468680` | early platform/heap/log setup; nearby strings `lg_heap_init success.`, `lg platform init.`, `Failed to get sysinfo`, `x1000` (exact split between this and `0x468840` inferred) |
| 1 | `0x476e40` | `0x468240("system_main_thread")` | `prctl(15, name)`; PLT `0xa6f8c0` = `prctl`; string `0x9389cc` |
| 2 | `0x476e4c` | `0x467fe0(0x48)` | custom allocator (malloc(size+0x10), stores size at `-4`, returns `+4`; global accounting at `0xb922b4..c`); result = system `ctx` |
| 3 | `0x476e70` | `0x468580` | GUI log `build time: Feb  7 2023 14:17:26.` (format `0x9389ec`, date `0x92aab0`, time `0x938a00`) |
| 4 | `0x476e8c` | `0x6fc6c0(3)` | manager init; strings `(MGR:D/I/E)` from this area; exact purpose unknown |
| 5 | `0x476e98` | store `ctx` at `0x11938fc` | observed |
| 6 | `0x476e94` | `0x46e4e0` | `system_if` init: `find /sys/devices/platform -name dac_choice > /tmp/dac_choice.txt`, chooses `/usr/resource/ot_devices_0.json` (`es9218`) or `ot_devices_1.json` (`cs43131`), reads `/sys/class/power_supply/usb/online`, `/sys/class/android_usb/android0/state` (strings `0x936c00..0x936d48`) |
| 7 | `0x476e9c` | `0x46e2e0` | RTC/headset init: `date 2018-07-01`, `hwclock -w --utc`, `/sys/class/switch/headset/state` (nearby strings; exact boundary inferred) |
| 8 | `0x476ea4` | `0x469da0(1)` | backlight/LED init: `/sys/class/backlight/pwm-backlight.0/brightness`, `/sys/bus/i2c/devices/i2c-2/2-0030/led_pattern`, `system_if_set_led`, `system_if_reboot_machine`, `Discard backlight on/off` |
| 9 | `0x476eb4` | `access("/mnt/sd_0/get_cover_switch", F_OK)` | if absent (returns -1): `mkdir /mnt/sd_0/plane_cover`, `mkdir /mnt/sd_0/list_cover`, `ctx+0x38=1` (`0x4772a8-0x4772cc`) |
| 10 | `0x476ec4` | `0x474680()` | framebuffer init: `/dev/fb0`, `GET_EMPTY_BUF`/`START_DMA`, logs `fb_buffers %d`, `fb_bpp=%d`, `fb is ready`; on failure logs `Access fb failed.` and retries via `0x474880` + `0x474060` (`0x4772d0`) |
| 11 | `0x476ed4-0x476f08` | `0x8b3620`, `0x8b0780("main_scene")`, `0x8b08e0`, `0x8b0960(...,"render_all",1)` | LiteGUI scene setup; stores result in `ctx+0x00`; strings `main_scene`, `render_all` |
| 12 | `0x476f0c` | `0x474060(0)` | input/touch init `hgl_ts`; opens timerfd and logs `(hgl_ts: I) ts is ready`; negative return logs `event init fail` at `0x4772f8` but code continues to `0x476f1c` (non-fatal) |
| 13 | `0x476f1c` | `0x441080` | image/bitmap init (`lg_image_bitmap`, `open image file %s fail`) |
| 14 | `0x476f24` | `0x468840` | platform/sysinfo init (nearby `lg platform init.`, `SDCARD0/1`, `/dev/input`, `/sys/class/sysinfo`) |
| 15 | `0x476f2c` | `0x457160` | HTTP/message manager init (`create player mutex`, `create messager`) |
| 16 | `0x476f34` | `0x456f00` | OTA/update init (`http://ota.hiby.com:8080/hiby_ota/app/ota/getOtaInfo`, `R3PRO`, `/mnt/sd_0/r3pro.upt`) |
| 17 | `0x476f44` | log `lg_platform_init\n` | string `0x938a98` |
| 18 | `0x476f4c` | `0x458fc0(0)` | boot animation init/start (`boot_animation`, `shutdown_animation` strings at `0x93276c/0x9327b0/0x932818`; 0x28-byte global at `0xb921d0`; arg stored at `+0x18`) |
| 19 | `0x476f54` | `0x4590e0()` | animation teardown/lock+free function for the `0xb921d0` object (called after both `0x458fc0(0)` and `0x458fc0(1)`) |
| 20 | `0x476f60` | `0x437940("a")` | path/filesystem helper; later `0x437940` references `../app/explorer/lg_explorer.c`; exact role of the literal `"a"` (`"a:"` volume?) unknown |
| 21 | `0x476f68` | `0x47afc0()` -> `ctx+0x3c` | libsystem/message subsystem init: zeroes 0x25c bytes at `0x1193908`, creates mutexes, starts `lg_message_thread` `0x47ae20`, calls `0x6fd5e0(0x4789c0, 2)` which installs signals and starts libsystem |
| 22 | `0x476f70` | `0x4445a0` | device/config init referencing `HiBy R3PRO`, `hm001`, `123456789`, `v0.1Beta` |
| 23 | `0x476f78` | `0x46a440` | `system_if` bluetooth init (`/proc/sys/kernel/random/uuid`, scan/connect/disconnect/turn on/off function names) |
| 24 | `0x476f80` | `0x46c540` | `system_if` recovery/USB helper init: `sync`, `echo recovery > /proc/jz/reset/reset`, `hcitool -i hci0 ...`, `echo recovery_all > /data/recovery_all`, `reboot` |
| 25 | `0x476f88` | `0x423fe0` | `system_set.c` settings init (`/data/mseb_list`, `line: %d malloc fail!`) |
| 26 | `0x476f90` | `0x46ed20` | `malloc(0xa0)` stored at global `0xb92620` |
| 27 | `0x476f98` | `0x421a00` | app/common/cover helper init (`../app/system_set.c`, `cover type param error`) |
| 28 | `0x476fa0` | `0x46e380` | `system_if`/device config init (same `dac_choice`/JSON strings as `0x46e4e0`) |
| 29 | `0x476fa8` | `0x4229a0` | settings/language init (`/data/usrlocal_media.db`, `/usr/resource/region`, `lang=%s`) |
| 30 | `0x476fc0` | `0x6efe60("/data/usrlocal_media.db", 0x400, "MEMORY")` | SQLite media DB init (`PRAGMA synchronous=OFF`, `journal_mode=OFF`, `cache_size=8000`, `page_size=1024`; `lg_music_db_init`) |
| 31 | `0x476fcc` | `0x511b40("/data/radio.db")` | radio DB/table init (`cp /usr/resource/radio.txt`, `lg_radio_create_table`) |
| 32 | `0x476fd4` | `0x42b940` | `lg_music_player` init (`lg_music_player`, `create player mutex`) |
| 33 | `0x476fdc` | `0x424ea0` | `lg_context` init |
| 34 | `0x476fe4` | `0x461960()` -> `ctx+0x0c` | `lg_textview` init (`lg_textview`, `lg_textview_list=%08x`) |
| 35 | `0x476fec` | `0x476ac0(ctx)` | GUI init: calls `0x45a920`, `0x424660`, `0x4217c0`, `0x4508e0`, `0x4502e0`, `0x450e20`, `0x4e2800`, `0x51fb20`, `0x476600`, `0x45c1a0`, `0x45cb40`, `0x462540`, `0x45c6a0`, `0x45ff60`, `0x467dc0`, `0x463dc0`, `0x463000`, `0x4631a0`, `0x4641c0`, `0x45c240`, `0x428640`, `0x49d640`; logs `lg_topbar_init`, `lg_activity_mng_init`, `lg_ial_init`; calls `0x43d380` (activity registry init) and `0x451c40(0x80)` -> `0x4512a0`, sets `ctx+0x14` and global `0x1192b78` |
| 36 | `0x476ff4` | `0x478900()` | system_lister init (`0x4782e0`): allocates 0xdc-byte handle at global `0x1193900`, 3 mutexes, starts worker thread `0x477700`; registers callback `0x477320` with `0x70ce80(..., 0x477320)` |
| 37 | `0x476ffc` | `0x422a60` | language/region/settings init again (`/usr/resource/region`, `lang=%s`) |
| 38 | `0x47700c` | log `lg_gui_init\n` | string `0x938ab4` |
| 39 | `0x477014-0x4770a0` | `0x47d640`, `0x4236c0`, `0x47e220`, `0x46e3a0`, `0x8bc958(2, ctx+0x28)`, `0x514fc0(ctx+0x20, ctx+0x28)`, `0x441360`, `0x43d6a0`, `0x449320`, `0x4f8c40`, `0x4ae140` x3, `0x6eb3a0(0x17)`, `0x434b40` | late UI/service inits: Tidal (`z:\tat`, `/data/tidal_info` in `0x514fc0`), theme no-skin list (`0x441360`), activity start (`0x43d6a0`: registers `"player"`/`0xc` and posts `lg_activity_main`), bluetooth_hiby init (`0x449320`), airplay UI (`0x4f8c40`), DB table helper `0x6eb3a0`, etc. `0x8bc958` address range has Tidal strings nearby; exact split unknown |
| 40 | `0x47709c` | store `ctx` at `0x11938fc` | observed |

Notes:
- All init is on the main thread. No init call is in a worker thread.
- The first 0x11938fc store at `0x476e98` is overwritten by the second store at `0x47709c`; workers that need the context (system_lister, message thread) receive their own pointer/parameter rather than reading this global.
- `0x474060(0)` failure (touch/event init) is logged and ignored (`0x476f14` -> `0x4772f8` -> `0x476f1c`), observed.
- `0x458fc0(0)` followed immediately by `0x4590e0()` at boot, and `0x458fc0(1)` followed by `0x4590e0()` after activity exit, is consistent with "run boot animation (0) / shutdown animation (1), then tear object down" (inferred from string presence at `0x458d80-0x458e30`; the fact that `0x458fc0` zeroes the same 0x28-byte global each time is observed).

## 4. Outer main loop (`0x476e20`)

Entry after init branches from `0x4770a0` to `0x4770bc`, skipping the top block once (`b 0x4770bc`). The loop body is `0x4770a8`..`0x4771bc` plus two exit/cleanup tails.

Pseudo-code reconstructed from disassembly:

```c
// loop_top
L_top:                                   // 0x4770a8
    music_player_tick();                 // 0x42bbe0  (refs lg_music_player, av_play start/end, playing)
    post_activity_msg("lg_activity_charge"); // 0x43d540(s2, s2), s2=0x92d300
L_after_post:                            // 0x4770bc (also first entry from init)
    system_lister_set_param(3, 0);       // 0x478940(3,0) -> handle+0x44 = 0
    system_lister_get_param(12, &v);     // 0x478960(12,&v): refresh battery flags, v = handle+0x5c
    run_activity_manager(ctx);           // 0x475c40(ctx) -> 0x43d6e0(ctx), blocks while activity runs
    system_lister_get_param(11, &v);     // 0x478960(11,&v): v = cached handle+0x5c (1 iff battery "Charging")
    if (v == 0) goto L_exit;             // 0x4770f0 -> 0x47727c

    avapi_old_shutdown_hook();           // 0x432880 ("old_avapi", 0x64b430(0x203,0,0))
    boot_or_shutdown_anim(1);            // 0x458fc0(1)
    anim_teardown();                     // 0x4590e0()

    if (event_bit1(11) == 1) {           // 0x478ee0(1,0xb)
        system_if_bluetooth_turn_off();  // 0x46a5e0: sets event 12 pending, sends bt off
        for (i=0x1f; i && event_bit0(12); --i) usleep_ms(100); // 0x477184-0x4771b8
    }
    if (event_bit1(0) != 1) goto L_top;  // 0x478ee0(1,0)
    system_if_wifi_turn_off();           // 0x46b300: sets event 1 pending, sends wifi off
    for (i=0x1f; i && event_bit0(1); --i) usleep_ms(100);    // 0x477144-0x47717c
    goto L_top;

L_exit:                                  // 0x47727c
    boot_or_shutdown_anim(1);
    anim_teardown();
    global_app_cleanup();                // 0x449a60
    ctx->flags4 = 0;                     // 0x477294
    gui_deinit(ctx);                     // 0x476d80
    goto L_cleanup;                      // 0x4771dc

L_abnormal_exit:                         // 0x4771c0 (only if 0x475c40 returned non-zero)
    global_app_cleanup();                // 0x449a60
    ctx->flags4 = 1;                     // 0x4771cc
    gui_deinit(ctx);                     // 0x476d80
L_cleanup:                               // 0x4771dc
    release_thread(ctx->h3c);            // 0x437b40(ctx+0x3c)
    free_global_a0buf();                 // 0x46ed60 (buffer from 0x46ed20)
    scene_exit(0);                       // 0x8b3660(0)
    display_close_a();                   // 0x474880
    display_close_b();                   // 0x474160
    ui_misc_close();                     // 0x4446c0
    message_subsystem_stop();            // 0x47b120
    system("poweroff");                  // 0x468900 -> 0x469720, 0x43dc60, system("poweroff")
    http_close_a(); http_close_b();      // 0x457080, 0x457360
    image_close_a(); image_close_b();    // 0x441660, 0x4410a0
    system("killall hiby_player.sh &>/dev/null"); // 0x477240
    scene_free(ctx->h0);                 // 0x8b0860(ctx[0])
    lg_free(ctx);                        // 0x468080(ctx)
    lg_heap_cleanup();                   // 0x467f80
    return;
```

Evidence notes:
- Exact main-loop instruction addresses and calls: `0x4770a8-0x4772a4`, disassembled in full.
- `s2 = 0x92d300` = ASCII `"lg_activity_charge"`; `0x43d540(a0,a1)` builds `{1,a0,a1}` and calls `0x43d420` (observed). `0x43d6a0` posts `"lg_activity_main"` and registers `"player"`/id `0xc` (`0x424fe0(0xc,"player")`), observed.
- `system_lister_get_param(11)` returns `handle+0x5c`; `get_param(12)` calls `0x46a040(&handle+0x5c,&handle+0x60)` then returns `handle+0x5c` (observed, jump table at `0x938be0`, handlers `0x47872c`/`0x478738`). `0x46a040` calls `0x6ff920()`; `0x6ff920` caches the return of `0x6ff6a0`, which reads `/sys/class/power_supply/<battery>/status` and returns 1 for text `Charging`, 4 for `Full`, other/0 otherwise; `0x46a040` sets `+0x5c=1` iff return==1 and `+0x60=1` iff return==4 (observed strings `0x9b7a1c` `/sys/.../status`, `0x9b798c` `Charging`, `0x9b7998` `Full`; string compares at `0x6ff6e4-0x6ff850`).
- Interpretation: `handle+0x5c == 1` means "battery status is Charging". When the activity manager finally returns, the outer loop shows shutdown animation, turns off BT/WiFi if the corresponding events/conditions say so, and either loops back to the "lg_activity_charge" path (on charger) or runs `poweroff` cleanup (off charger) — this charging-screen/power-off interpretation is **inferred**; the branch conditions and calls are observed.
- `0x477144-0x47717c` and `0x477184-0x4771b8` are wait loops: `usleep_ms(100)` at `0x468420(100)` (0x468420 computes `a0*1000` microseconds and calls `usleep` PLT `0xa6f200`), up to 0x1f iterations, while `0x478ee0(0, event)` is non-zero. Note the instruction scheduling puts `a0=100` in the branch delay slot (`0x477178`, `0x4771b4`), observed.
- `0x43d6e0` returns 0 on both of its return paths (`0x43d7d0`, `0x43d81c`), so the `bnez v0, 0x4771c0` at `0x4770dc` is currently unreachable by straight-line static flow (observed; unless some indirect caller/self-modification, not seen). `L_abnormal_exit` is still described because it exists in the code and differs only by `ctx+4=1`.

## 5. Activity manager / UI dispatcher (`0x475c40`, `0x43d6e0`, `0x43d380`, `0x43d420`, `0x43d540`)

- `0x475c40(ctx)` sets global `0x1192b7c = 1`, calls `0x43d6e0(ctx)`, clears `0x1192b7c = 0`, returns `0x43d6e0`'s result (`0x475c40-0x475c6c`). It is called only from the main loop (`0x4770d4`).
- `0x43d6e0(ctx)` is the activity-manager run loop:
  - Looks up activities from global array at `0xaf...`/table `0xa95058`; clears two state pointers, initializes current-activity/quit globals.
  - If no current activity: logs via `0x468580` with tag string `0x92d4cc` (`lg_activity_mng`) and sleeps 10 ms (`0x468420(10)` at `0x43d790`), then checks the quit flag.
  - When a current activity exists: stores `ctx` at `activity+0x20` (`0x43d748`), calls the activity's callback function pointer at `activity->[0]` via `jalr t9` with `(activity, 0, 0)` (`0x43d754-0x43d764`), checks its return value and a quit flag. If either is non-zero (exit), logs `lg_activity_mng_running exit` (string `0x92d55c`), calls `0x4499e0` (which sets a flag and waits up to 31*100 ms for a global to clear), and returns 0.
- Activity registration: `0x43d380()` (called from GUI init `0x476b94`) registers entries using `0x43db00` and logs/iterates the table at `0xa95058`; `0x43d420(msg)` looks up an activity by name (`strcmp` over 8-byte entries at `0xa95058`, string at `msg+8`), copies the 16-byte message to `activity+0x14c`, and sets global current/active pointers; `0x43d540(a0,a1)` builds the `{type=1, a0, a1}` request on the stack and calls `0x43d420`.
- Activity start helper `0x43d6a0`: `0x424fe0(0xc, "player")` (string `0x92d528`), then `0x43d540("lg_activity_main","lg_activity_main")` (`0x92d530`). Called from main init at `0x477050`; also called from seven other UI sites (`0x4af794`, `0x4afef8`, `0x4b0474`, `0x4b04b0`, `0x4c722c`, `0x4c9618`), observed.
- GUI initialization `0x476ac0(ctx)` logs `lg_topbar_init`, `lg_activity_mng_init`, `lg_ial_init`, initializes topbar/activity manager/IAL and calls `0x43d380`; GUI teardown `0x476d80(ctx)` calls `0x46e3c0`, `0x47e260`, `0x475c00`, `0x46a300`, `0x475b40(1)`, `0x478980`, `0x42bc40`, `0x475c80(ctx)`, `0x461a20`, `0x6f04e0`, `0x422b20`, `0x421b20`, `0x424f40(ctx+0xc)` (observed).
- `0x475c00()` returns global `0xa96904`, which `0x475b40(state)` writes after calling `0x4759a0(code)`; `0x475b40` maps state 0/1/2 to codes `0x112/0x111/0x113` (observed). Used by system_lister checks (`0x47749c`, `0x477f54`) and GUI deinit (`0x476d9c`).

## 6. system_lister: params, battery state, sleep/power-save worker

`0x478900` calls `0x4782e0`, which allocates the 0xdc-byte `system_lister` context (via `0x467fe0(0xdc)`) and stores it in global `0x1193900`.

- Init details (`0x4782e0`): zeroed; three mutexes created with `0x468360` stored at `+0x08/+0x0c/+0x14`; `0x46a040(&+0x5c,&+0x60)` called at `0x4783dc` (initial battery flags); calls `0x46a0c0` at `0x478400`; sets defaults `+0x78=7`, `+0x98=0x3c`, `+0xb4=3`, `+0xc4=0x1e`, `+0xa8=+0xd0=-1`, `+0x38=+0xa0=+0xa4=1`, `+0xb8=0`, `+0xac` etc.; calls `0x4681a0(0x477700, ctx, ..., 0x42)` to create the worker thread (returned thread id stored at `+0x00`); calls `0x70ce80(..., 0x477320)` to register `system_lister_set_state` callback; sets fields (`0x478488-0x4784f0`). Observed.
- Param API:
  - `0x478940(id, val)` -> `0x4787c0(handle,id,val)`, 22 switches (`sltiu id,0x16`), logs `system_lister_set_param` / `system_lister` on invalid id. Observed field writes: 1->0x38, 2->0x40 (clears 0x44), 3->0x44, 4->0x1c (clears 0x20,0x9c), 5->0x20 (clears 0x9c), 6->0x24 (clears 0x20,0x9c), 7->0x2c (clears 0x30), 8->0x30, 10->0x34, 16->0x98, 17->0x9c, 18->0xa0 (clears 0x9c), 19->0xa4, 20->0xb8, 21->0xac; ids 0,9,11-15 invalid/error path (`0x4787fc`).
  - `0x478960(id, *out)` -> `0x478620(handle,id,out)`, 20 switches (`sltiu id,0x14`), logs `system_lister_get_param`. Observed reads: 1->0x38, 2->0x40, 4->0x1c, 5->0x20, 6->0x24, 7->0x2c, 8->0x30, 9->0x2c-0x30, 10->0x34, 11->0x5c, 12->refresh(0x46a040) then 0x5c, 13->(0x2c>0), 14->0x70, 15->0x74, 16->0x98, 17->0x9c, 18->0xa0, 19->0xa4; ids 0,3 invalid.
  - Main loop uses `set_param(3,0)`, `get_param(12,&v)`, `get_param(11,&v)` (observed).
- State setter `0x477320(state)`: if handle exists, logs with tag `system_lister`, updates `handle+0xb0` if changed, and calls `0x4f8c80(state)` (observed).
- Sleep timeout `0x4773a0(handle)`: reads `+0x2c` timeout and `+0x34` enable; if `+0x34` set, computes elapsed from `0x4687e0` ms timestamps against `+0x28`, accumulates into `+0x30`; when `>= +0x2c`, logs `system_lister_sleeping` (string `0x938b0c`) and returns 2; otherwise returns 0 (observed).
- Power-save/idle timeout `0x477440(handle)`: reads `+0x1c` timeout and `+0x24` enable; first checks idle guards `0x475c00()`, `0x42be20()`, `0x4dedc0()`, `0x478d60()` (event flags 0..7), `0x478da0()` (event flags 8..18), `0x47b600()`, `0x449280(0)`, `0x4447e0()`, `handle+0xb8 != 1`, `0x457100()`; if all idle, accumulates elapsed since `+0x18` into `+0x20`; when `>= +0x1c` logs `system_lister_power_saving` (string `0x938b24`) and returns 1, else 0 (observed).
- Worker thread `0x477700(handle)`:
  - Named `system_lister` via `0x468240` (`0x47773c`, string `0x938ae8`), locks mutexes `+0x0c`/`+0x08`.
  - Main 10 ms loop (`0x468420(10)` at `0x477aec`): calls `0x46a040(&+0x5c,&+0x60)` every iteration (battery status refresh), reads `0x4687e0` timestamps, calls `0x4773a0` and `0x477440`; combines return values (`fp = ret440 | ret3a0`): if 1 or 2 calls `0x475900(0x104, 1/2, 0)`, and on power-save invokes suspend path `0x46be80` (when conditions allow, `0x477e3c`/`0x477b68`); if neither sleeps 10 ms. On exit, locks/unlocks and returns.
  - Also responds to global `0xa96904` state (`0x475c00`) and calls `0x46be80`/`0x46afa0`/`0x476ee?` helpers in its state machine.
- Battery state helper `0x46a040(&charging,&full)`: `0x6ff920()` returns cached value of `0x6ff6a0` (`/sys/class/power_supply/<battery>/status`); return 1 (`Charging`) sets `*charging=1,*full=0`; return 4 (`Full`) sets `*charging=0,*full=1`; else both 0 (observed).

## 7. Message/event subsystem (`0x47afc0`, `0x47ae20`, `0x478b60`..`0x478f40`)

Global context at `0x1193908` (0x25c bytes zeroed in `0x47afc0`); millisecond time helper `0x467f60()` uses `gettimeofday`.

- `0x47afc0()` init (`0x47afc0-0x47b114`): zeroes context; creates 3 mutexes stored `+0x08/+0x0c/+0x10`; calls `0x47b1e0` (registers 25 event callbacks/args, see below); calls `0x4588c0(8,0x2a8,8)` (creates a queue/lock structure, stored at `+0x258`); allocates 0x104-byte buffer at `+0x24`; starts `lg_message_thread` via `0x4681a0(0x47ae20, 0, 0xc, 0x41)` and stores its thread id at `0x1193908+0x00`; calls `0x6fd5e0(0x4789c0, 2)` (libsystem/sys_server client init; also installs signals).
- Sys_server/message callback `0x4789c0(msg)`: locks `ctx+0x10`, logs `lg_message_thread`, copies up to 0x104 bytes from `msg` into `ctx+0x24`, sets wake flag `ctx+0x20=1`, unlocks. Registered with libsystem via `0x6fd5e0`.
- `lg_message_thread` `0x47ae20`:
  - Names itself `lg_message_thread` via `0x468240` (`0x47ae68`, string `0x938cb8`), locks mutexes `+0x0c`/`+0x08`.
  - Outer loop until `ctx+0x04` stop flag set: if `ctx+0x20 == 1`, calls `0x4798e0` (dispatch/parse queued command buffer) and clears `ctx+0x20`; then iterates the 25-slot async event table at `0x1193b68`; for each slot `i` with bit0 set, compares current 64-bit ms timestamp with stored timestamp at `0x1193bd0+8*i`; if elapsed >= `0x15f91` (90,001 ms), clears bit0 and calls callback `callback[i]` at `0x1193958+4*i` with argument `arg[i]` at `0x1193a0c+4*i`; sleeps 10 ms (observed).
  - Exit: sets `ctx+0x18=1`, sleeps 10 ms (`0x468420(10)`), unlocks `+0x0c`, returns (`0x47af44-0x47af88`).
- Stop/cleanup `0x47b120`: sets `ctx+0x04=1` (stop), sleeps 20 ms (`0x468420(20)`), locks/deletes mutexes, frees `ctx+0x24`, calls `0x47b240`, releases `+0x258` via `0x458b00`, resets `+0x18/+0x1c` and `+0x258` (observed). Called in main cleanup at `0x47720c`.
- Async event slots (25 entries, index 0..24):
  - State word `A[idx]` at `0x1193b68 + 4*idx`; timestamp `T[idx]` at `0x1193bd0 + 8*idx`; timeout callback `CB[idx]` at `0x1193958 + 4*idx`; callback arg `ARG[idx]` at `0x1193a0c + 4*idx` (observed addressing in `0x478e60`, `0x478ee0`, `0x47ae20`).
  - `0x478e60(idx)`: if idx<25, sets `A[idx] |= 1` (pending) and stores current time at `T[idx]`; called by system_if async request helpers (wifi/bt/etc). Observed callers include `0x46a5e0` with idx 12 (BT off), `0x46b300` with idx 1 (WiFi off), plus 16 other system_if call sites.
  - `0x478ee0(sel, idx)`: if `sel==0` returns `A[idx]&1` (pending); else returns `(A[idx]>>1)&1` (bit1 "complete/OK"). Main loop uses `(1,11)`, `(1,0)`, `(0,12)`, `(0,1)`.
  - `0x478b60(idx, buf)`: response parser: finds last `':'` (`strrchr` PLT `0xa6f410`), checks `"OK"` prefix (`'O','K'`) vs `"ERR"` (`'E','R','R'`) and sets `A[idx]=2` on OK or `0` on error; called from message dispatcher `0x4798e0` branch handlers (observed 21 call sites in `0x479xxx`).
  - `0x478d60()` scans `A[0..7]` (`0x1193b68..0x1193b94`) for bit0 pending and returns 1 if any; `0x478da0()` scans `A[8..18]` (`0x1193b94..0x1193bb4`) similarly; used as idle guards by `0x477440`.
  - `0x478de0(a0,a1,a2)` / `0x478e20(a0)`: write/clear three extra arrays at `0x1193908 + (idx+0x64)*4`, `+ (idx+0xa)*4`, `+ (idx+0x36)*4`; used by network/Tidal/Qobuz handlers (`0x49dxxx`, `0x4a0xxx`, `0x52fxxx`). Not main-loop state.
  - `0x478f40()` clears offsets of the `0x1193908` context (`+0x1e4,+0x7c,+0x130,...`), called from `0x4de988`.
- The dispatcher `0x4798e0` and the large `0x479xxx` region handle message strings/commands; it dominates the code with repeated `lg_message_thread` log calls and message-name strings (`SD_INSERT_MSG`, `SD_REMOVE_MSG`, `USB_INSERT_MSG`, `WIFI_ON_MSG`, `BLUETOOTH_OFF_MSG`, etc. at `0x938d38..0x938f60`). Exact handler mapping belongs to the network/message area; only the entry/dispatch mechanism is claimed here.

## 8. Software timers (`lg_timer`)

All state is in BSS:
- `0x1192a80`: minimum period (gcd of active timer periods);
- `0x1192a84`: timer count (max 9; `sltiu count,9` at `0x474f00`);
- `0x1192a88`: 9 entries of 0x18 bytes each.
- `0x1192a7c`: last tick timestamp (ms).

Entry layout (observed from `0x474ee0`/`0x474b80`):
| Offset | Meaning |
|---|---|
| +0x00 | timer id (`a0` to `0x474ee0`) |
| +0x04 | period ms (`a1`) |
| +0x08 | elapsed ms |
| +0x0c | processed-this-tick flag |
| +0x10 | callback argument (`a3`) |
| +0x14 | callback function pointer (`a2`) |

API:
| Address | Role | Evidence |
|---|---|---|
| `0x474ee0(id, period_ms, cb, arg)` | create/update timer; sets fields, elapsed=0, processed=1; recomputes min period; if count>=9 logs `no enough timer to used` (`0x9386e0`); tag string `lg_timer` (`0x9386a4`) | observed |
| `0x475040(id)` | delete timer by id; memmoves later entries, zeroes last, recomputes min period; called from 30+ sites | observed |
| `0x474d40(id)` | reset elapsed (`+0x08=0`); logs `not find timer %d.` (`0x9386cc`) | observed |
| `0x474de0(id, period)` | change period (`+0x04=a1`, `+0x08=0`) and recompute gcd | observed |
| `0x474ce0(id)` | exists query; returns 1/0 by linear scan | observed |
| `0x474b20(a,b)` | gcd helper used for min period | observed |
| `0x474b80()` | tick: takes `0x467f60()` ms time; if elapsed since `0x1192a7c` < min period returns; else updates last time, clears `+0x0c` on all entries, walks entries and for each with `+0x0c==0`: sets `+0x0c=1`, adds min period to elapsed; if elapsed >= period: elapsed=0 and calls callback with `(id, arg)`; reloads count after callback, and if count changed logs `timer set or kill by self.` (`0x9386b0`). | observed |

Timer tick is **not** called in `0x476e20`. Its two direct callers are `0x43ce38` and `0x43d19c`, both inside the UI activity/rendering frame functions around `0x43cd20`/`0x43d160` (observed). So software timers run on the main/UI thread with the activity frame cadence; the API is not thread-safe in the observed code (no mutex around the table).

Touch/input also has a POSIX `timerfd`: `0x474060` creates it (`timerfd_create` PLT at `0x4740b0`), sets `it_value`/`it_interval` both to 32,000,000 ns = 32 ms via `timerfd_settime` (`0x4740e8`); this is separate from `lg_timer` and is used by `hgl_ts` input polling (observed; exact poll loop belongs to touch role).

Note: the string `lg_timer` at `0x9386a4` is used as log tag; the literal `0x9386b0`/`0x9386cc`/`0x9386e0` strings are the timer error messages.

## 9. Threads

Thread creation helpers:
- `0x4681a0(func, arg)`: `pthread_attr_init`, `pthread_attr_setdetachstate(&attr,1)`, `pthread_attr_setstacksize(&attr,0x20000)` (128 KiB), `pthread_create(&tid,&attr,func,arg)`, `pthread_attr_destroy`; logs `pthread_attr_setstacksize err %d` / `lg_begin_thread status:%d`. Name setter is `0x468240(name)` = `prctl(PR_SET_NAME=15, name)`. Observed (PLT `0xa6f680` pthread_create, `0xa6f270` setstacksize, `0xa6fba0` setdetachstate, `0xa6f8c0` prctl).
- `0x4700e0(func,arg)`: `sa_thread_begin`, no custom stack size (uses attr init/detach + pthread_create), logs `sa_thread_begin status:%d` at `0x9378c8`. Observed.
- `0x6fd4e0(callback)`: libsystem init: creates `manager` thread `0x702d00` at `0x6fd568` with stack 0x20000 (`lui a1,2`), then calls `0x6fe4e0`, `0x702ba0`, `0x702c80`; strings `/var/run/sys_server`, `/var/run/sys_client`, `Libsystem Build %s %s %s`, `manager` (observed).

Threads created in the main area (observed `pthread_create` call sites; role from nearby strings):
| Creator / call site | Thread func | Stack | Purpose/name |
|---|---|---|---|
| `0x47b0d0` -> `0x4681a0(0x47ae20,...)` | `0x47ae20` | 0x20000 | `lg_message_thread`: message/sys_server + 25-event timeout loop (section 7) |
| `0x478464` -> `0x4681a0(0x477700,...)` | `0x477700` | 0x20000 | `system_lister`: battery/sleep/power-save monitor (section 6) |
| `0x47b0e4` -> `0x6fd5e0(0x4789c0,2)` | `0x702d00` via `0x6fd568` | 0x20000 | libsystem/sys_server `manager` thread; callback `0x4789c0`; also installs signal handlers and uevent manager |
| `0x6fe588` | uevent thread (func from arg/local) | 0x20000 | `uevent_manager` |
| `0x701b20` | network/ip monitor thread | ? | nearby strings `ip out`, `ip ok`, `action:%s`, `path:%s` |
| `0x704250`, `0x7042fc` | USB DAC stream in/out threads | ? | strings `wait uac sa device`, `dev access ok`, `usb dac already inited`, `open uac error`, `uac`, `usb_dac_done` |
| `0x70555c`, `0x7055e0` | Radio stream threads (2) | one custom stack | strings `Radio`, `Failed to startup stream`, `Failed to create pthread2` |
| `0x706e40` | BT sink/a2dp thread | ? | `bt_sink_init begin/end`, `a2dp`, `connected` |
| `0x70bd50` | `LDB` / gains loader thread | ? | `LDB`, `Imported %d SW gains.` |
| `0x711850` | `sa_adb` read thread | ? | `sa_adb_init`, `sa_adb`, `wait adb read thread time out, kill`; uses `pthread_kill` at `0x7119a0` |
| `0x713900` | UAT SPP sink thread | ? | `[UAT_SPP] ...`, `bt_uat_spp_sink_init` |
| `0x715ba8` | `airplay_service` thread | custom? | `airplay_service`, `open server error`, `status %d` |
| `0x7162a0` | `airplay_meta_service` thread | custom? | `airplay_meta_service`, `airplay_set_callback` |
| `0x58ec34` | libcurl async resolver thread (in generic libcurl code) | ? | no HiBy strings nearby; `pthread_create` inside libcurl TLS/resolver path |

Notes:
- Main thread is named `system_main_thread` right after `0x468680` (`0x476e40`).
- `lg_message_thread` and `system_lister` each lock their own mutex before entering loop; `system_lister` uses mutex locks around its context fields (`0x4683a0/0x4683c0`). `0x47b120` sets the message-thread stop flag then sleeps 20 ms before destroying mutexes; there is no `pthread_join` in the observed main exit path (threads are detached via `setdetachstate(1)`); `pthread_join` PLT calls occur only in libcurl (`0x583cd8`) and `0x706f34` (radio/bt cleanup), observed.
- `pthread_exit` PLT is called at `0x705348`, `0x705ef8`, `0x7063a8` (radio/BT worker exits).
- `pthread_kill` is called at `0x7119a0` (sa_adb timeout path).
- `0x7000e0`-style `sa_thread_begin` is used by many streaming/network components (`0x704xxx` etc.); thread stack sizes for those calls were not all decoded; `lg_begin_thread` always uses 128 KiB.

## 10. Signals

- Signal setup `0x716440(a0)` (called only from `0x6fd5f4`, inside `0x6fd5e0(callback, mode)`):
  - If `a0 == 1`: `signal(0x10, 0x716300)` and `signal(0x11, 0x716300)` (MIPS signal 16=SIGUSR1, 17=SIGUSR2; numbers observed as immediates `0x24040010/0x24040011`).
  - Always: `signal(2,0x716300)` (SIGINT), `signal(15,0x716300)` (SIGTERM), `signal(10,0x716300)` (SIGBUS), `signal(11,0x716300)` (SIGSEGV), `signal(6,0x716300)` (SIGABRT), then `signal(13, 1)` (SIGPIPE ignored; immediate 1 = SIG_IGN). Observed PLT `a6f550` = `signal`.
  - `0x47afc0` calls `0x6fd5e0(0x4789c0, 2)`, so the boot path installs INT/TERM/BUS/SEGV/ABRT handlers and ignores SIGPIPE, but does **not** install SIGUSR1/SIGUSR2 handlers (mode != 1). Observed.
- Crash handler `0x716300(sig)`:
  - Uses signal-name table at `0x9bb404` (entries 0..30: `SIGHUP`, `SIGINT`, ...; table order is x86 numbering, so on MIPS signal 10 SIGBUS is printed with the name at index 10 = `SIGUSR1`, etc.; observed mismatch).
  - `printf("\n\nHiBy Player crashed by signal %s.\n", name)` (string `0x9bb118`), `printf("Call Trace:\n")` (`0x9bb140`), calls `backtrace()` and `backtrace_symbols()`, prints frames or `\tNot Found\n\n` (`0x9bb158`).
  - For signal in `{SIGBUS(10), SIGSEGV(11), SIGTRAP(5), SIGABRT(6)}`: `getpid()`, `sprintf("cat /proc/%d/maps", pid)`, `printf("Process maps:\n")`, `system(cmd)`; then `printf("\n\n")` (`0x966388`) and `exit(-1)` (`0xa6f7e0`). For other signals it skips the maps dump and calls `printf("\n\n")` + `exit(-1)`. It does not re-raise the signal. Observed.
- Other signal-related calls:
  - `sigaction` PLT call sites at `0x812e68`, `0x812f38` are inside OpenSSL `ui_openssl.c` code (source string `0x... ui_openssl.c`), not the HiBy event loop (observed).
  - `setitimer` PLT calls at `0x708b1c`, `0x708d0c` are in the `ot_device` shutdown timer code (`ot_device`, `shut_timer` strings near `0x708b24/0x708b28`), separate from `lg_timer` (observed).
  - `pthread_kill` at `0x7119a0` in `sa_adb` timeout path (observed).

## 11. Shutdown, reboot, suspend, wrapper interaction

- Orderly power-off from the outer loop cleanup (`0x4771dc-0x477258`) is listed in section 4. The hardware action is `system("poweroff")` at `0x468900` (function `0x468900` calls `0x469720`, `0x43dc60`, then `system` PLT `0xa6fb90` with string `0x9356a8` = `poweroff`; observed).
- The same cleanup runs `system("killall hiby_player.sh &>/dev/null")` at `0x477240` (string `0x938ac4`) **before** freeing the rest and returning. It is a `system()` call (fork/exec `/bin/sh`), observed. This means on a normal player-initiated shutdown the `hiby_player.sh` wrapper that started it is killed and cannot execute its `sleep 1; reboot` fallback; if `hiby_player` instead crashes/exits abnormally without this cleanup, the wrapper's `reboot` remains armed. This refines the wrapper note in `docs/research/firmware.md` (observed in the binary; shell wrapper behavior from rootfs).
- Reboot path: `system_if_reboot_machine` `0x469fc0`: calls `0x422b80(0x3c,1)`, logs, calls `0x469f20`, then `system("reboot")` (string `0x935e44`); observed. Other `reboot` string refs: `0x46c7e0`, `0x46c7ec`, `0x46c808`, `0x46c814` are in the recovery/USB helper `0x46c540` area (`echo recovery_all > /data/recovery_all`, `echo recovery_data > /data/recovery_all`, `sync`, `reboot`); `0x4c5f4c` is a UI/shutdown dialog reference (not traced further).
- Recovery reboot: `echo recovery > /proc/jz/reset/reset` at `0x46c5c0` (string `0x936594`) inside `0x46c540`/system_if recovery helper (observed; aligns with firmware research).
- Suspend: `0x46be80` logs, locks/touches `ot_device` state (`0x46bc20`), runs `system("echo mem > /sys/power/state")` (string `0x936294` at `0x46bee0-0x46bee4`), logs wake/state (`before/after ...`), calls `0x478240`; reached from the `system_lister` idle/power-save path (`0x477e3c`, `0x477b68`; observed call graph, exact timeout values are fields set via `system_lister_set_param`).
- `0x476d80` GUI teardown and `0x449a60` global app cleanup run before `system("poweroff")`; the cleanup order after `poweroff` still frees memory/scene objects (observed; whether `system("poweroff")` returns before kernel poweroff was not proven statically).
- `0x4499e0` (called by activity manager when an activity callback signals exit): sets a flag (`+0x298=1` on global `0xb9...`) and waits up to 31*100 ms for another global to clear; it does not itself call `reboot`/`poweroff` (observed). So the activity manager only signals "exit"; the outer main loop decides poweroff vs charging loop.

## 12. Observed vs inferred and confidence summary

High-confidence observed facts:
- entry/main and `lg_system_main` init call order; `system_main_thread` naming via `prctl(15,...)`.
- `0x474060` input init uses `timerfd_create`/`timerfd_settime` with 32 ms interval; its failure is non-fatal.
- `0x43d540`/`0x43d420` activity message posting; `0x475c40` -> `0x43d6e0` activity run loop with 10 ms idle sleep; activity callback signature `(activity,0,0)`; `0x43d6e0` returns 0.
- `lg_message_thread` `0x47ae20`: 10 ms loop, 25 slots at `0x1193b68`, timestamps at `0x1193bd0`, 90,001 ms timeout, callbacks at `0x1193958`, args at `0x1193a0c`, stop flag `ctx+0x04`, wake flag `ctx+0x20`.
- `system_lister` `0x478940`/`0x478960` param tables, field offsets, battery status `0x6ff920` -> `Charging=1`/`Full=4`, `0x477700` worker named `system_lister`, sleep/power-save countdown functions `0x4773a0`/`0x477440`.
- `lg_timer` pool of 9, entry layout, gcd min period, tick callers `0x43ce38`/`0x43d19c`, timer set/kill/reset/period/exists.
- threads created at the listed `pthread_create` sites; 128 KiB stack in `0x4681a0` and `0x6fd4e0`; `lg_message_thread`/`system_lister` names.
- signal setup `0x716440` and crash handler `0x716300` with `backtrace`, `backtrace_symbols`, `cat /proc/<pid>/maps`, `exit(-1)`; SIGPIPE ignored; 6fd5e0->716440 call chain.
- cleanup order including `system("poweroff")` at `0x468900`, `system("killall hiby_player.sh &>/dev/null")` at `0x477240`, `system("reboot")` at `0x469fc0`, `echo recovery > /proc/jz/reset/reset` at `0x46c5c0`, `echo mem > /sys/power/state` at `0x46be80`.

Inferred / lower confidence:
- Subsystem labels for init targets where only neighbouring strings were available (`0x468680`, `0x468840`, `0x46e2e0`, `0x46f...`, `0x4445a0`, `0x4ae140` strings, `0x6eb3a0` arg `0x17`, `0x8bc958`, `0x437940("a")`).
- "Charging/power-off loop" meaning of the `get_param(11)` branch (control flow observed; semantic intent inferred).
- `0x458fc0` arg 0=boot animation vs 1=shutdown animation (string layout/sites inferred; arg storage observed).
- Exact timeout/idle policy of system_lister (fields are set by callers not fully traced).
- Whether `0x43d6e0` can return non-zero through any indirect path (no static path found; `0x4771c0` path treated as present-but-unreached).

## 13. Open questions

1. Which exact code sets system_lister fields `+0x1c`, `+0x24`, `+0x2c`, `+0x34` (sleep/idle timeouts and enables) and `+0x78`/`+0x98`/`+0xb4`/`+0xc4`? Callers of `0x478940` are partly in settings/UI (`0x42xxxx`, `0x50xxxx`, `0x51xxxx`) and not traced here.
2. What do `0x432880` (`old_avapi` / `SA_CLOSE: close a file.`, calls `0x64b430(0x203,0,0)`) and the three `0x4ae140` calls in late init do? They are shutdown/init hooks whose callee semantics sit in the playback/UI areas.
3. Identity of the five `.ctors` functions `0x41f5e0`, `0x41f620`, `0x41f650`, `0x41f6f4`, `0x41f7fc`.
4. Exact purpose of `0x6fc6c0(3)` and `0x468680` vs `0x468840` (platform/heap/sysinfo split).
5. Which code sets `A[11]` and `A[0]` bit1 before the main loop's shutdown branch (system_if async callbacks), and whether `0x46a5e0`/`0x46b300` guards are "BT/WiFi currently on" flags or completion flags.
6. Whether any other caller passes `1` to `0x6fd5e0` (installing SIGUSR1/SIGUSR2 handlers); only `0x47afc0` with `2` was found by direct `jal` scan.
7. Does `system("poweroff")` in `0x468900` return in practice, allowing the remaining cleanup calls to run? Static code suggests it does not check or wait; runtime would show whether the post-poweroff frees are reached.
8. The exact activity callback registry contents (`0xa95058` entries and names) and the `.view/.dlg` dispatch touched by `0x4798e0` belong to p30/p41; this report stops at the dispatcher boundary.
