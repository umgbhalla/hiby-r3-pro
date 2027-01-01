# k21-dma — Ingenic jz DMA engine driver (static RE)

Date: 2027-01-01. Scope: static analysis of stock v2.2 kernel
(`/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`,
base `0x80010000`, 21,998 text symbols) and stock rootfs/dumps. Nothing was run on
a device; no firmware was executed.

Labels: **observed** = read from the stock ELF / data / boot log. **inferred** =
reasoning from that evidence. **source-ref** = matches the Ingenic X1000 SDK-style
headers/sources present under `third_party/audio/kernel-hx/` and
`third_party/recovery/rockbox/` (the stock `jzdma.c` source itself is not in any
supplied tree, so the driver body below is reconstructed from disassembly; the
struct/register headers are source-ref).

Addresses are kernel virtual addresses in the v2.2 image. The driver is a
dmaengine provider (`JZ SoC DMA`, platform device `jz-dma`), not a char/ioctl
driver.

## 1. Answer / quick facts

| Item | Finding | Label |
|---|---|---|
| Driver | Ingenic X1000 `jzdma` dmaengine provider (`jz-dma` platform driver); `jzdma_probe` 0x806f8fa8, `jzdma_module_init` 0x806f8f80 | observed |
| Physical channels | 8 (`NR_DMA_CHANNELS=8`), 0xc8-byte channel object at `master+0xe8+id*0xc8`; HW regs base `0x13420000 + id*0x20` | observed + source-ref |
| Register window | `0x13420000–0x1342ffff` MEM resource; mapped with `__ioremap(...,0x400)` (uncached; KSEG1 alias `0xb3420000`, matching Rockbox reg headers) | observed/inferred |
| Channels list | probe inserts each channel at the head of `dma_device.channels`; filter picks the highest-numbered matching physical channel (explains boot log phy3 before phy2, phy5 before phy4) | observed |
| Descriptors | 32-byte `dma_desc`, 128-entry ring (4096 B) allocated coherently per channel; DOA in `DTC[31:24]`, count in `DTC[23:0]` | observed + source-ref |
| DMA caps | `DMA_MEMCPY|DMA_SLAVE|DMA_CYCLIC` (cap bits 1, 0x400, 0x800 at `dma_device+0x18`) | observed |
| User API | **no ioctl / /dev node / proc**; only sysfs `dma_regs` (write-only mode 0222) on `/sys/devices/platform/jz-dma/dma_regs`, plus dmaengine `/sys/class/dma/dma0chanN*` attrs | observed |
| Kernel API | dmaengine: `dma_request_channel`/`__dma_request_channel` with filter, `device_control` cmd 3 (slave_config) and cmd 0 (terminate), `device_prep_memcpy/slave_sg/cyclic`, `tx_status`, `get_current_trans_addr` vendor op | observed |
| Real users on R3 Pro | **audio only**: platform driver `jz-asoc-dma` for `jz-asoc-aic-dma` (type 0x06 = I2S0_TX, 2 channels) and `jz-asoc-pcm-dma` (type 0x20 = PCM0_TX, 2 channels); boot log allocates phy id 3 and 5 | observed |
| Not users | UART (no IORESOURCE_DMA on `jz-uart` pdevs), NAND/SFC (PIO, no dmaengine), SLCD/LCDC (`jz-fb` uses LCDC own descriptor DMA, no IORESOURCE_DMA), SPI (`jz-ssi` not registered in board device table and type 0x16 absent from map) | observed |
| Cache/coherency | no `dma_map/sync` in jzdma; descriptor rings and PCM buffers are coherent allocations (`mips_dma_alloc_coherent`: `__get_free_pages` + cache flush, then uncached KSEG1 alias `+0x20000000` when `coherentio`=0, which boot log `desc a2190000` confirms) | observed/inferred |

## 2. Identity and evidence base

Stock files/symbols used:

- vmlinux.elf symbols/strings:
  - driver core: `build_one_desc` 0x80231a80, `jzdma_prep_memcpy` 0x80231ae4,
    `jzdma_prep_dma_cyclic` 0x80231be0, `jzdma_tx_status` 0x80231e08,
    `jzdma_link_int_handler` 0x80231f04, `jzdma_free_chan_resources` 0x80231fd0,
    `pdmam_*` stubs 0x8023202c–0x80232044, `jzdma_suspend/resume` 0x8023204c/54,
    `dump_dma_desc` 0x8023205c, `dump_dma` 0x802321e0, `jzdma_add_desc` 0x802322d8,
    `jzdma_prep_slave_sg` 0x80232614, `jzdma_control` 0x80232898,
    `jzdma_tx_submit` 0x80232b6c, `jzdma_alloc_chan_resources` 0x80232bf8,
    `jzdma_chan_tasklet` 0x80232cc8, `jz_regs_store` 0x80232da4,
    `jzdma_int_handler` 0x80232e24, `jzdma_get_current_trans_addr` 0x80232f20,
    `jzdma_issue_pending` 0x80232fd8, `jzdma_dump` 0x80233094,
    `jzdma_module_init` 0x806f8f80, `jzdma_probe` 0x806f8fa8.
  - driver strings: `"jz-dma"` 0x80614ebc, `"pdmam"` 0x80614ef0, `"mcu"` 0x80614ef8,
    `"irq_desc"` 0x80614efc, `"irq"` 0x8066c0c0, `"pdma"` (clock name) 0x80614a44,
    `"pdma_desc"` (IRQ/dev name) 0x8063cc08, `"JZ SoC DMA initialized\n"` 0x8063cc40,
    `"No Memory! ch %d\n"` 0x8063cc74, `"Channel %d have been requested..."` 0x8063cc88,
    `"dma_regs"` 0x8063cd14, `"dma%dchan%d"` 0x8063c9cc, `"memcpy_count"`/`"bytes_transferred"`/`"in_use"` 0x8063ca44/54/68.
- `third_party/audio/kernel-hx/arch/mips/xburst/soc-x1000/include/mach/jzdma.h`
  and `jzdma_v13.h`: exact `struct jzdma_channel`, `struct jzdma_master`,
  `struct dma_desc`, register offsets and request-type enum. The stock driver has
  the v13 features (`DESIRQP` 0x1010, `DIC` 0x1014, `link_int_handler`), so
  `jzdma_v13.h` is the correct header match (source-ref).
- `third_party/audio/kernel-hx/arch/mips/xburst/soc-x1000/common/platform.c`:
  SDK reference platform device/resources/pdata; stock board data differs (below).
- `third_party/audio/kernel-hx/sound/soc/ingenic/asoc-v13/asoc-dma-v13.c` +
  `asoc-dma-v13.h`: audio dmaengine client (source-ref; matches stock disassembly).
- `third_party/recovery/rockbox/.../ingenic_x1000/x1000/dma_chn.h`, `dma.h`,
  `dma-ingenic.c`, `utils/regtools/desc/regs-x1000.xml`: independent register/bit
  reference for X1000 PDMA.
- `third_party/hw/rockbox/boot_log.txt`: runtime evidence lines 111 (`jz-dma
  jz-dma: JZ SoC DMA initialized`) and 314/316 (two channel requests).

## 3. Platform device, resources, platform data (observed)

Platform device `jz-dma` is static data at `0x8069be98` (`name` pointer at +0 =
0x80614ebc `"jz-dma"`, id = -1) and is registered by `board_base_init`
(0x806ea5e0) from the 27-entry board device table at `0x8071ef10` (entry 16 at
`0x8071efd0`). `pdev->dev.platform_data` (pdev+0x68) = `0x8069c558`.

- Resource array at `0x8069c580` (5 entries, pdev+0x198=5, pdev+0x19c pointer):

| idx | start | end | name | flags | Meaning |
|---|---|---|---|---|---|
| 0 | 0x13420000 | 0x1342ffff | — | 0x200 MEM | PDMA register window |
| 1 | 18 (0x12) | 0 | `irq` | 0x400 IRQ | `IRQ_PDMA` -> `jzdma_int_handler` |
| 2 | 69 (0x45) | 0 | `pdmam` | 0x400 IRQ | `IRQ_PDMAM` (stored, see below) |
| 3 | 232 (0xe8) | 0 | `mcu` | 0x400 IRQ | `IRQ_MCU` (looked up, return dropped) |
| 4 | 19 (0x13) | 0 | `irq_desc` | 0x400 IRQ | `IRQ_PDMAD` -> `jzdma_link_int_handler` |

IRQ numbers match `soc-x1000/include/soc/irq.h` (`IRQ_PDMA=18`, `IRQ_PDMAD=19`,
`IRQ_PDMAM=69`, `IRQ_MCU=232`). High confidence.

- Platform data at `0x8069c558`:
  - +0: `irq_base` = 0xe8 (232), +4: `irq_end` = 0xec (236).
  - +8: `map[8]` (u32) = `{8, 8, 6, 6, 0x20, 0x20, 0x2e, 0}`. Stock `map[7]=0`
    is replaced at runtime by type 8 (AUTO) in probe. Values vs `jzdma_v13.h`
    enum: 8=`AUTO_TXRX`, 6=`I2S0_TX`, 0x20=`PCM0_TX`, 0x2e=`DES_TX` (DES not
    otherwise identified on R3 Pro; open question). SDK map is
    `{I2S1(4),AUTO(8),I2S0(6),I2S0(6),SSI0(0x16),SSI0, PCM0(0x20),PCM0}`; stock
    R3 Pro map is different and deliberately lacks UART/SSI types.

### Probe (`jzdma_probe` 0x806f8fa8)

Observed sequence:

1. `kmem_cache_alloc` of a zeroed `struct jzdma_master` (size derived 0x728;
   cache pointer loaded from a kmalloc cache slot at 0x8076920c, flags 0x80d0 =
   GFP_KERNEL|__GFP_ZERO).
2. pdata non-NULL; stores `map` pointer at master+0x88; fills embedded
   `irq_chip` at master+0x8c with name `"pdmam"` and stubs
   `pdmam_startup_irq/irq_dummy/set_type/set_wake`, installs it with
   `handle_level_irq` on IRQs `pdata->irq_base .. irq_end` (232..236).
3. `platform_get_resource(MEM)` + `__request_region`; `clk_get("pdma")` +
   `clk_enable`; `__ioremap(phys, 0x10000, 0x400)` (uncached).
4. `platform_get_irq_byname` calls for `"irq"`(18), `"irq_desc"`(19),
   `"mcu"`(232), `"pdmam"`(69). Result of `"mcu"` is not retained (observed dead
   lookup); master->irq = 18, master->irq_pdmam = 69. `request_threaded_irq`
   with `thread_fn=NULL`, flags 0x20 (IRQF_DISABLED in 3.10), devname
   `"pdma_desc"` (0x8063cc08), dev_id = master:
   IRQ 18 -> `jzdma_int_handler`, IRQ 19 -> `jzdma_link_int_handler`.
5. Initializes `dma_device` at master+0x14:
   - cap_mask at +0x18: bits 0x1,0x400,0x800 = MEMCPY|SLAVE|CYCLIC;
   - dev pointer at +0x28 = `&pdev->dev`;
   - ops: +0x2c `jzdma_alloc_chan_resources`, +0x30 `jzdma_free_chan_resources`,
     +0x34 `jzdma_add_desc` (vendor/custom), +0x38
     `jzdma_get_current_trans_addr` (vendor/custom), +0x3c `jzdma_prep_memcpy`,
     +0x5c `jzdma_prep_slave_sg`, +0x60 `jzdma_prep_dma_cyclic`,
     +0x68 `jzdma_control`, +0x6c `jzdma_tx_status`, +0x70
     `jzdma_issue_pending`.
   - Writes `DMAC` (base+0x1000) = 0x40 (bit6; meaning not in supplied headers —
     open question); clears +0x101c (DMACP) to 0; `dma_async_device_register`.
6. Channel init loop for id 0..7: channel B = master+0xe8+id*0xc8; B+0=id;
   B+8=chan.device=&dma_device; `chan->private` (C+0x28 = B+0x30) = full
   map[id] word (or 8 if map[id] low16==0); B+0x34 (`type`) = low16 map[id]
   (or 8); B+0xc0 (`iomem`) = base+id*0x20; B+0xc4 = master; list_add at head
   of `dma_device.channels`; spinlock at B+0x84 initialized; tasklet at B+0x5c
   initialized with `jzdma_chan_tasklet`, data=B.
7. `device_create_file(&pdev->dev, &dev_attr_dma_regs)` -> sysfs `dma_regs`;
   `dev_info` `"JZ SoC DMA initialized\n"`.

`jzdma_suspend`/`jzdma_resume` (0x8023204c/54) are `return 0` stubs (observed).
`jzdma_module_init` only calls `platform_driver_probe(driver@0x806b6ad0,
jzdma_probe)`; driver name pointer at 0x806b6ae4 = `"jz-dma"`.

## 4. Channel object, state machine, descriptor format

Header `jzdma_v13.h` matches observed offsets (C = &chan->chan = B+8, B =
&jzdma_channel, stride 0xc8):

| offset (B) | field | evidence |
|---|---|---|
| 0x00 | `id` (physical 0..7) | probe, probe message |
| 0x04 | `residue` (-1 default, set by terminate) | tx_submit, control cmd0 |
| 0x08 | `struct dma_chan chan` (0x2c bytes; chan->device C+0, cookie C+4, chan_id C+0xc, chan->dev C+0x10, device_node C+0x14, private C+0x28) | probe/alloc/tx_submit/filter |
| 0x34 | `type` (u32 request type low16) | probe, prep_slave_sg/cyclic DRT |
| 0x38 | `tx_desc` (cookie +0, flags +4, tx_submit +0x10, callback +0x14, callback_param +0x18) | alloc_chan_resources, tx_submit, audio trigger |
| 0x54 | `last_completed` | tx_status |
| 0x58 | `last_good` | tasklet |
| 0x5c | `tasklet` | probe, int_handler |
| 0x70 | `link_tasklet` (header; not initialized/used in stock) | inferred from absent refs |
| 0x84 | `lock` (spinlock) | probe/control/tasklet |
| 0x94 | `flags` (bit0 CHFLG_SLAVE) | control cmd3, prep_slave_sg |
| 0x96 | `status` (0 STOPED,1 SUBED,2 PREPED,3 RUNNING) | many |
| 0x98 | `dcs_saved` | int_handler/tasklet |
| 0x9c | `desc` pointer (ring) | alloc/build/issue |
| 0xa0 | `desc_phys` (DMA handle) | alloc/issue |
| 0xa4 | `desc_nr` (u16) | build/prep/issue |
| 0xa6 | `desc_max` (u16 = 0x80) | alloc |
| 0xa8 | `sgl` | prep_slave_sg |
| 0xac | `sg_len` | prep_slave_sg |
| 0xb0 | `last_sg` (u16) | prep_slave_sg |
| 0xb2 | `cyclic` (signed; bit14 POSSIBLE 0x4000, bit15 ACTIVE 0x8000) | prep_cyclic/issue/link/control/tasklet |
| 0xb4 | `tx_dcm_def` | control cmd3, prep_slave/cyclic |
| 0xb8 | `rx_dcm_def` | control cmd3, prep_slave/cyclic |
| 0xbc | `config` pointer (0x24-byte copy of dma_slave_config) | control cmd3, prep_slave/cyclic |
| 0xc0 | `iomem` (per-channel reg base) | probe/issue/dump |
| 0xc4 | `master` | probe |

All offsets observed in disassembly and match `jzdma_v13.h` (source-ref).

### `struct dma_desc` (32 bytes, 8 words)

Source header: `dcm 0x00, dsa 0x04, dta 0x08, dtc 0x0c, sd 0x10, drt 0x14,
reserved[2] 0x18/0x1c`. Ring = 4096 bytes = 128 descriptors
(`desc_max = 0x80`).

`build_one_desc` (0x80231a80): if `desc_nr < desc_max`, fills word at
`desc + desc_nr*0x20`:
- `dcm = a3`; `dsa = a1`; `dta = a2`;
- `dtc = (((next_desc_va >> 4) & 0xff) << 24) | count` — high byte is DOA
  (16-byte units inside the 4KB ring; ring page-aligned); count is low 24 bits;
- `drt = stack_arg` (8 = AUTO for memcpy, or `chan->type [+1]` for slave);
- `sd` word is not written by build_one_desc (left from zeroed ring; dma_alloc
  zeroes pages).
- increments `desc_nr`.

### Request types / `DRT`

`jzdma_v13.h` enum (source-ref; matches regs-x1000.xml enum): TX even, RX odd:
0x04/05 I2S1, 0x06/07 I2S0, 0x08 AUTO, 0x09 SADC_RX, 0x0c..0x15 UART4..UART0,
0x16/17 SSI0, 0x18/19 SSI1, 0x1a..0x1f MSC0-2, 0x20/21 PCM0, 0x22/23 PCM1,
0x24..0x2d I2C0-4, 0x2e/0x2f DES. TX value is stored in `chan->type`; slave
prep adds 1 for capture direction (`jzdma_prep_slave_sg` 0x80232788,
`jzdma_prep_dma_cyclic` 0x80231d54-58).

### Transfer-size (TSZ) selection

Alignment exponent `e=min(ctz(src|dst|len),6)` selects DCM TSZ from byte table
at `0x805992b8` = `{1,2,0,0,3,4,5, 0}` (DCM TSZ field = bits 8..10):
e=0->1 (8-bit, unit 1), e=1->2 (16-bit, unit 2), e=2->0 (32-bit, unit 4),
e=3->0 (32-bit, unit 4), e=4->3 (16-byte, unit 16), e=5->4 (32-byte, unit 32),
e=6->5 (64-byte, unit 64). Count = len/unit. Observed in
prep_memcpy/prep_slave_sg/prep_cyclic and control cmd0 residue decode.

## 5. dmaengine operations and state machine

### alloc/free (`jzdma_alloc_chan_resources` 0x80232bf8, `jzdma_free_chan_resources` 0x80231fd0)

- alloc: `dma_async_tx_descriptor_init(&chan->tx_desc, chan)`; tx_submit =
  jzdma_tx_submit; tx_desc.flags = 2 (DMA_CTRL_ACK); coherent allocation
  `dma_alloc_attrs(chan2dev, 0x1000, &desc_phys, GFP_KERNEL, 0)`; on failure
  `dev_info("No Memory! ch %d")` returns -ENOMEM; sets `desc_max=0x80`, logs
  `"Channel %d have been requested.(phy id %d,type 0x%02x desc %p)"`
  (args: chan_id, physical id, type, virtual desc pointer), returns 0.
- free: clears config pointer (C+0xb4; **no kfree of a previously allocated
  0x24-byte config copy observed** — potential small leak), flags=0, status=0,
  frees coherent ring `dma_free_attrs(chan2dev, 0x1000, desc, desc_phys, 0)`.

### `jzdma_tx_submit` (0x80232b6c)

Requires status == PREPED(2), else returns -EINVAL (-0x16). Lock; cookie =
chan->cookie+1 (wraps negative to 1); status=SUBED(1); chan->cookie =
tx_desc.cookie = cookie; residue = -1; unlock; returns cookie.

### `jzdma_issue_pending` (0x80232fd8)

If status != SUBED(1), returns. Sets status=RUNNING(3). Takes
`desc[desc_nr-1]`, clears DCM.LINK(bit0) and sets DCM.TIE(bit1). If
`cyclic & CYCLIC_POSSIBLE` then `cyclic = tx_desc.callback ? 0x8000 (ACTIVE) :
0`. For physical id != 1: writes `CH_DA = desc_phys` (base reg +0x18) and
enables channel bit in `DDRS` (+0x100c) = `1<<id`. Then sets `CH_CS |= 1`
(bit0 CTE) via LL/SC at regs+0x10 to start. For id == 1 it skips the CH_DA /
DDRS writes (special case; see §7).

### `jzdma_prep_memcpy` (0x80231ae4)

Valid only in STOPED(0) or PREPED(2). Computes TSZ alignment from
src|dst|len, builds one descriptor with
`dcm = 0x00c00003 | (tsz<<8)` (SAI|DAI|TIE|LINK; 0x00c00000 = DCM_SAI|DAI),
`dsa=src(a2)`, `dta=dst(a1)`, `drt=8` (AUTO), count=len/unit; sets
tx_desc.flags &= ~DMA_CTRL_ACK, status=PREPED(2), cyclic=0; returns
`&tx_desc`. No slave config required.

### `jzdma_prep_slave_sg` (0x80232614)

Requires status==STOPED(0) and flags&CHFLG_SLAVE (else BUG trap via `tne`).
Saves sgl/sg_len; clamps sg_len to desc_max. DCM base:
direction==1 (MEM_TO_DEV) -> `tx_dcm_def | 0x00800000(SAI)` else
`rx_dcm_def | 0x00400000(DAI)`; ORs TIE; ORs LINK unless physical id==1.
Per sg element:
- dir==1: `dsa = sg_dma_address` (`sgl+0xc`), `dta = config->dst_addr (+8)`,
  `drt = chan->type`; dir!=1: `dsa = config->src_addr (+4)`,
  `dta = sg_dma_address`, `drt = chan->type + 1`.
- length = `sg_dma_len` (`sgl+8`); id==1: TSZ=AUTO (0x700), count=len bytes
  unscaled; others: alignment from addr|len|`config->dst_maxburst (+0x18)`,
  TSZ table, count=len/unit.
- `build_one_desc`; `sg_next`; loops.
- For physical id==1: after loop preloads CH_DSA/DTA/DTC/DSD/DCM from
  desc[0] fields and sets CH_DRT=8 (observed; special path).
- After loop writes `CH_CS = 0x4000` (observed; likely CDOA field/init, not in
  SDK header constants), sets tx_desc.flags |= DMA_CTRL_ACK, status=PREPED(2),
  cyclic=0; returns &tx_desc.

### `jzdma_prep_dma_cyclic` (0x80231be0)

Reads `config` at C+0xb4 (must be set by control cmd3). `period_cnt =
buf_len/period_len`; if `period_cnt >= desc_max` returns NULL. Builds a
descriptor per period (see anomaly below), using DCM base
`(tx_dcm_def|SAI) or (rx_dcm_def|DAI) | 0x3 (TIE|LINK) | tsz<<8`.
- dir==1: `dsa = buf_addr + i*period_len`, `dta = config->dst_addr`,
  `drt = type`; dir!=1: `dsa = config->src_addr`, `dta = buf_addr +
  i*period_len`, `drt = type+1`.
- TSZ alignment uses `config->dst_maxburst (+0x18)` for dir1 or
  `src_maxburst (+0x14)` for dir!=1, plus period_len/buf address; count =
  period_len/unit.
- For descriptor index `period_cnt-1` (the EOS compare is against
  `period_cnt-1`) the DTC DOA field points back to the ring base (wrap).
- End: writes `CH_CS = 0x4000`, clears tx_desc DMA_CTRL_ACK, `cyclic = 0x4000
  (CYCLIC_POSSIBLE)`, status=PREPED(2), returns &tx_desc.

Anomaly (observed in code, inferred consequence): the loop test at
`0x80231db0` is `sltu v0,a2,v1; beql v0,zero,body` with `v1` starting 0 and
`v1++` after each body, i.e. the body runs for `v1=0..period_cnt` inclusive,
so `desc_nr` ends as `period_cnt+1` and one extra descriptor is built at index
`period_cnt`; the wrap-to-base pointer is placed on index `period_cnt-1`.
`issue_pending` then modifies the last descriptor by `desc_nr` (the extra,
unreachable one) while descriptor `period_cnt-1` keeps LINK=1 and wraps to
desc 0 — which is consistent with the ring cycling through the wanted
period_cnt descriptors. Needs hardware/source confirmation; untested.

### `jzdma_control` (0x80232898)

Only commands 0 and 3 are accepted; unsupported returns -0x59 (-89 literal).

- **cmd 0** (used by `dmaengine_terminate_all` in audio):
  - if `cyclic` signed < 0 (ACTIVE): clear DCM.LINK in `CH_DCM` via LL/SC,
    set `cyclic=0`, return -EBUSY (-0x20).
  - else lock_irqsave: status=STOPED, desc_nr=0; read `CH_DTC` and
    `CH_DCM.TSZ`; find first table index whose TSZ byte matches; residue =
    DTC * (1<<index) stored at B+4; write `CH_CS=0`; unlock; return 0.
- **cmd 3** (DMA_SLAVE_CONFIG):
  - validates src/dst addr width, src/dst maxburst, and at least one address
    (missing -> `dev_warn("Bad DMA control argument !")`, return -EINVAL).
  - sets `tx_dcm_def` from `dst_addr_width (+0x10)` and `rx_dcm_def` from
    `src_addr_width (+0x0c)` via jump tables at 0x80599270/0x80599294:
    width 1 -> 0x5000 (SP=DP=8-bit), width 2 -> 0xa000 (SP=DP=16-bit),
    width 4 (8-byte) -> clears SP/DP mask (`& 0xffff0fff`), width 3/5..7 ->
    no write; width 0 or >=9 -> warning.
  - physical id==1 special: if tx dst_addr (or rx src_addr) lies in
    `[0x16000000,0x1c000000)` (tx check `<0x06000000`, rx `<0x06000001` after
    adding 0xea000000) ORs `0x900` into the corresponding dcm_def.
  - flags |= CHFLG_SLAVE; if config pointer absent allocates 0x24 bytes from
    kmalloc cache slot 0x807691fc (GFP 0x80d0), then copies the 0x24-byte
    config from caller (`memcpy`, cache 0x8076920c is used by probe for the
    master object); returns 0.

### `jzdma_tx_status` (0x80231e08)

Reads `last_completed` (B+0x54), chan cookie (C+4), and optional dma_tx_state:
writes `state->last`, `state->used`, and residue. If B+4 residue == -1, derives
it from live `CH_DTC * bytes_per_TSZ` (same table scan). Returns dma_status
0..3 based on cookie ordering and last_good/current descriptor.

### `jzdma_get_current_trans_addr` (0x80232f20)

Vendor op used by audio (`dma_chan->device->get_current_trans_addr` at
dma_device+0x38). Returns 0 if status STOPED/PREPED. For direction 1
(MEM_TO_DEV) returns `CH_DSA` (and optionally writes CH_DSA/CH_DTA to out
args); for direction 2 (DEV_TO_MEM) returns `CH_DTA`; for direction 0 returns
0. This yields the current buffer DMA pointer used by `jz_asoc_dma_callback`
(0x80405f3c) to compute PCM position.

### `jzdma_add_desc` (0x802322d8)

Custom vendor op registered at `dma_device+0x34` (before
`device_prep_dma_memcpy` at +0x3c). Signs of a 6-argument descriptor-append
helper using channel state/desc ring/config-DCM (uses stack args 0x38/0x3c,
checks cyclic status, alignment/TSZ, id==1 path, updates desc ring). No callers
to dma_device+0x34 were found in the stock image (audio/serial/SPI use
memcpy/slave_sg/cyclic/control/get_current_trans_addr only); likely dead or
used only by out-of-tree modules. Confidence: observed body/registration,
inferred purpose.

## 6. Interrupt handling, tasklets, dump/register interface

- `jzdma_int_handler` (IRQ 18 PDMA, hard IRQ, dev_id=master): reads `DIRQP`
  (+0x1004); for each set bit ch 0..7: B=master+0xe8+ch*0xc8, reads `CH_CS` to
  B+0x98 (`dcs_saved`), writes `CH_CS=0`; if status==RUNNING schedules tasklet
  B+0x5c once. After loop clears DMAC bits 2,3 (AR|HALT) and writes `DIRQP=0`;
  returns IRQ_HANDLED (1).
- `jzdma_link_int_handler` (IRQ 19 PDMAD): reads `DESIRQP` (0x1010, Rockbox
  DIP); for each pending channel with status==RUNNING and `cyclic` signed <0
  calls `tx_desc.callback(tx_desc.callback_param)` directly; writes
  `DIC (0x1014) = DIC & ~pending`; returns 1.
- `jzdma_chan_tasklet`: reads dcs_saved; if bit4 (AR) logs `dev_notice("Addr
  Error: DCS%d=%lx", chan_id, cs)`; if bit2 (HLT) logs `"DMA Halt:
  DCS%d=%lx"`; locks; if bit3 (TT) copies tx_desc.cookie (B+0x38) to
  last_good (B+0x58); if cyclic signed <0 clears cyclic and desc_nr; unlocks;
  if tx_desc.callback non-null tail-jumps callback(callback_param).
- `jzdma_dump(struct dma_chan*)` (0x80233094, exported T): calls
  `dump_dma_desc(chan-8)` and `dump_dma(master)`. No in-image callers found.
- `dump_dma_desc` prints `dmac->desc_nr`, each descriptor (DSA, DTA, DCM, DTC,
  DRT) and channel registers (`CH_DSA..CH_DSD`, strings at 0x8063ca70..0x8063cb40).
- `dump_dma` prints global regs DMAC, DIRQP, DDR, DDRS, DMACP, DSIRQP,
  DSIRQM, DCIRQP, DCIRQM (0x1000,1004,1008,100c,101c,1020,1024,1028,102c;
  strings 0x8063cb54..0x8063cbf4).

### Userspace API (only sysfs; no ioctl)

- `dev_attr_dma_regs` at 0x806b6ac0: `{name="dma_regs" (0x8063cd14), mode=0x92
  (0222 write-only), show=NULL, store=jz_regs_store (0x80232da4)}`. Created on
  the platform device at probe -> `/sys/devices/platform/jz-dma/dma_regs`.
- `jz_regs_store(dev, attr, buf, count)`: gets master via dev_get_drvdata;
  parses decimal `simple_strtoul(buf,...,10)`; logs `"dma channel %ld
  register:\n"`; calls dump_dma_desc(master+0xe8+ch*0xc8) and dump_dma(master);
  returns count. **No bounds check on channel number**; writing a large number
  indexes past `channel[8]` and dereferences fields in dev_info (dedicated
  kernel-log dump, no user memory write, but potential crash; mode 0222 is
  world-writable). Observed, inferred impact.
- dmaengine core also creates `/sys/class/dma/dma0chan<N>/` with
  `memcpy_count`, `bytes_transferred`, `in_use` (strings 0x8063ca44..,
  `dma_async_device_register` 0x80230d80; show helpers 0x80230190/208/284).
  Boot log shows device names `dma0chan4` and `dma0chan2`.
- `dma_request_slave_channel` (0x80230a74) is a stub returning NULL; clients
  use `__dma_request_channel(mask, filter, param)` (0x80230878) with a filter
  callback matching `chan->private` against their platform request type.

## 7. Users on the HiBy R3 Pro (v2.2)

### Audio — the only active jzdma clients (observed)

AsoC platform driver `jz-asoc-dma` (platform_driver at 0x806d0920, driver name
0x806d0934 -> string 0x8067969c; probe `jz_pcm_platform_probe` 0x80405b5c)
binds to two board devices registered in `board_base_init`:

| Platform device | pdev / resource | IORESOURCE_DMA start | type meaning | jzdma channels |
|---|---|---|---|---|
| `jz-asoc-aic-dma` | 0x8069b4a8 / 0x8069c36c | 0x06 | JZDMA_REQ_I2S0_TX | map[2],map[3] (phys 2,3) |
| `jz-asoc-pcm-dma` | 0x8069b158 / 0x8069c318 | 0x20 | JZDMA_REQ_PCM0_TX | map[4],map[5] (phys 4,5) |

`jz_pcm_platform_probe` reads resource start low16 into `jz_pcm->dma_type`;
`jz_pcm_new` (0x80405dc8) for each substream builds mask
DMA_SLAVE|DMA_CYCLIC (0x400|0x800) and calls `__dma_request_channel(mask,
filter=0x80405ad0, jz_pcm)`; filter compares `chan->private` (full map value)
with `dma_type`. It preallocates PCM pages with
`snd_pcm_lib_preallocate_pages(substream, SNDRV_DMA_TYPE_DEV,
chan->device->dev, 0x200000, 0x200000)` (observed immediate 2 MiB, differs
from SDK's 32 KiB). `jz_pcm_free` releases channels.

Runtime path (stock disassembly):
- `jz_pcm_hw_params` 0x80406464 builds 0x24-byte `dma_slave_config` on stack
  (direction 1/2, dma_addr, buswidth, maxburst) and calls device_control
  (+0x68) cmd 3 at 0x80406550; calls `snd_pcm_lib_malloc_pages`.
- `jz_pcm_trigger` 0x804060bc calls device_prep_dma_cyclic (+0x60) at
  0x8040621c, sets desc->callback=0x80405f3c and callback_param=substream,
  calls tx_submit (desc+0x10) at 0x80406268, then device_issue_pending (+0x70)
  at 0x8040627c; stop calls device_control cmd 0 at 0x80406354.
- `jz_asoc_dma_callback` 0x80405f3c calls get_current_trans_addr (+0x38) at
  0x80405f70 to get the live buffer address, computes position, calls
  snd_pcm_period_elapsed; on stopped_pending calls control cmd 0.

Boot log evidence (`third_party/hw/rockbox/boot_log.txt`):
- line 111: `jz-dma jz-dma: JZ SoC DMA initialized`
- line 314: `dma dma0chan4: Channel 4 have been requested.(phy id 3,type
  0x06 desc a2190000)` (AIC I2S0, physical channel 3; list is reverse order so
  id 3 is hit before id 2)
- line 316: `dma dma0chan2: Channel 2 have been requested.(phy id 5,type
  0x20 desc a2192000)` (PCM0, physical channel 5)
`desc a2190000/a2192000` are page-aligned KSEG1 uncached virtual addresses of
the 4 KB coherent rings (physical handles differ in high bits).

Card1 `sa_spdif` ("spdif dump dai <-> jz-asoc-aic-spdif mapping ok", boot log
line 319) does not allocate a jzdma channel in the boot log (no third
"Channel ... requested" line); no jzdma use observed.

### UART — DMA code present, **not enabled** (observed)

`serial_jz47xx_probe` 0x8025961c:
- fetches IORESOURCE_MEM/IRQ then IORESOURCE_DMA (`platform_get_resource(...,
  0x800, 0)` at 0x80259760); only if present sets use_dma flag (s0+0xd4=1),
  reads request type from res->start (s0+0xe4), builds mask DMA_SLAVE (0x400),
  calls `__dma_request_channel(&mask, filter=0x80258524, port)` twice
  (rx/tx), allocates a coherent 0x800-byte buffer (dma_alloc_attrs at
  ~0x802597f0), initializes tasklets `jz47xx_dma_tx` (0x80259a94) /
  `jz47xx_dma_rx` (0x80259954). Filter compares `chan->private ==
  port->dma_type`.
- **Stock board devices `jz-uart.0` 0x8069a768 (resources 0x8069c25c) and
  `jz-uart.2` 0x8069a5c0 (0x8069c224) have only MEM+IRQ resources; no
  IORESOURCE_DMA.** So probe skips DMA setup and UART runs PIO/IRQ. In
  addition, stock jzdma map has no UART request types (only 8,6,0x20,0x2e), so
  even adding the resource would not match a channel.

### NAND / SFC — not a jzdma user (observed)

`jz-sfc` pdev 0x8069a270 resources 0x8069c174: MEM 0x13440000–0x1344ffff,
IRQ 15, third resource flags 0x1000 (not IORESOURCE_DMA). `jz_sfc_*`
(0x802a3540..) uses SFC FIFO/PIO (`jz_sfc_pio_txrx` 0x802a4138); no
`__dma_request_channel`/dmaengine calls in SFC/NAND code. Confirmed by caller
scan of `__dma_request_channel`/`__dma_request_slave_channel`.

### SLCD / LCDC — not a jzdma user (observed)

`jz-fb` pdev 0x8069a910 resources 0x8069c2a0: MEM 0x13050000–0x130517ff, IRQ
39; no IORESOURCE_DMA. jzfb uses LCDC's own SLCD descriptor DMA
(`jzfb->framedesc` fields/strings 0x8063c360.., platform data at 0x8069c888)
and does not call dmaengine. (Matches display.md findings.)

### Other compiled DMA clients not active on R3 Pro

- SPI (`jz_spi_probe` 0x806fd348): jz-ssi pdev 0x8069a418 has MEM 0x10043000,
  IRQ 16, DMA resource start 0x16 (SSI0); when use_dma flag is set it calls
  `__dma_request_channel` with filter 0x802b9578 comparing `chan->private` to
  spi->dma_type (resource start 0x16). But jz-ssi is **absent from the
  27-entry board device table** at 0x8071ef10, and stock map has no 0x16, so
  it is never probed/bound on this board. Its code paths use prep_slave_sg,
  issue_pending, control cmd3, and dma_map_sg (streaming; cache maintenance
  would apply if used).
- I2C pdevs 0x8069b9a0/0x8069b7f8/0x8069b650 carry IORESOURCE_DMA
  0x24/0x26/0x28, but no dmaengine request exists in I2C code and map lacks
  I2C types.
- Generic dmaengine memcpy (`dma_async_memcpy_buf_to_buf` 0x802313b4) calls
  `device_prep_dma_memcpy` (+0x3c); no R3 Pro caller found.

## 8. Cache / coherency

- **MMIO**: `__ioremap(0x13420000, 0x10000, 0x400)` at probe (0x806f9168).
  `__ioremap` 0x80025eb0 has a fast path for `flags==0x400` that maps low
  physical addresses directly into the uncached KSEG1 alias (`0xa0000000 |
  phys`), giving `0xb3420000` — exactly the base used in Rockbox's generated
  `dma_chn.h`/`dma.h`. Register accesses are therefore uncached (observed
  disasm + inferred path; high confidence).
- **Descriptor rings**: allocated per channel with `dma_alloc_attrs(dev, 0x1000,
  &desc_phys, GFP_KERNEL, 0)` (inlined via dma_ops->alloc at
  0x80232c28–0x80232c60) and freed with matching `dma_free_attrs` at
  0x80231ff0–0x80232020. On this kernel `mips_dma_alloc_coherent` 0x80023fc4
  does `__get_free_pages` + memset zero, sets DMA handle = virt+0x80000000
  (i.e. physical), then if the runtime `coherentio` flag (global 0x807527f4) is
  0 it calls a cache writeback/invalidate routine and, unless another arch flag
  (0x807527f0) is set, adds `0x20000000` to return the uncached KSEG1 alias
  (0x80024074–0x80024080). No cmdline `coherentio` option is in the boot log
  cmdline (line 91), so software-coherency path applies; boot log descriptor
  pointers `a2190000`/`a2192000` are KSEG1 uncached addresses, confirming this.
  The dmaengine driver and its clients do **no explicit dma_map_sync/dma_sync
  calls** on descriptor memory; CPU writes descriptors through the uncached
  alias and hardware consumes physical/DMA addresses.
- **Audio PCM buffers**: `snd_pcm_lib_preallocate_pages(..., SNDRV_DMA_TYPE_DEV,
  chan->device->dev, 0x200000, 0x200000)` -> `snd_dma_alloc_pages`
  (0x803dd800) type 2 branch uses dma_ops->alloc with the same coherent
  allocator (GFP 0x52d0), so PCM buffers are coherent (and on the observed
  path cached/cache-flushed or uncached alias depending the same arch flags).
  `runtime->dma_addr` is the DMA handle passed as `dsa/dta`.
- **UART/SPI if enabled**: serial uses a coherent 0x800 buffer + single-entry
  scatterlist (`sg_init_one`), no map/unmap; SPI uses dma_map_sg (streaming
  cache maintenance on software-coherent MIPS). Neither is active on R3 Pro.
- `dma_cache_sync` (0x800242dc) and `mips_dma_map_sg` (0x80023a18) exist in
  arch code but are not referenced by jzdma.

## 9. Confidence summary and open questions

High confidence (observed disassembly/data/boot log): platform device/resources/
pdata, probe ops/IRQ wiring, 8-channel layout, ring size/format, dmaengine op
offsets, audio clients and boot log channel allocation, UART/NAND/SLCD/SPI
status, sysfs `dma_regs` interface, coherent descriptor allocation and uncached
MMIO mapping.

Inferred / needing confirmation:
1. Meaning of DMAC bit6 (`0x40`) written at probe; not defined in supplied
   jzdma_v13.h/Rockbox headers. Also meaning of `DES_TX` (0x2e) in
   `pdata.map[6]` (no device/resource using 0x2e found).
2. `jzdma_add_desc` (dma_device+0x34) exact semantics and whether any stock
   module/client calls it; no caller found in the image.
3. Physical-channel-1 special cases (no LINK, TSZ AUTO, no CH_DA/DDRS write,
   preload of CH registers from desc0, DRT=8) — purpose unknown; audio uses
   channels 3 and 5, so not exercised.
4. Cyclic off-by-one descriptor loop (`period_cnt+1` descriptors, wrap at
   `period_cnt-1`) and hardware LINK/TIE behavior; inferred harmless because
   issue_pending modifies the unreachable extra descriptor, but needs source
   or hardware confirmation.
5. `config` 0x24-byte copy allocated in `jzdma_control` is not seen freed in
   `jzdma_free_chan_resources` (only pointer cleared) — possible leak; confirm
   with source.
6. Jz-asoc-dma preallocation constant observed as 0x200000 (2 MiB) vs SDK
   32 KiB; confirm whether stock player uses the full buffer/per-period sizing.
7. `sa_spdif` card path not fully traced; only confirmed no jzdma channel
   request at boot.
