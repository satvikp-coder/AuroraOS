# MediaTek MT6765 MSDC0 eMMC Host Controller Driver Design

**Status**: Host-tested pure-logic + MMIO-abstracted driver (`kernel/include/msdc0.h`, `kernel/drivers/msdc0.c`). Physical SM-E045F bring-up remains `NO-GO` per Issue #15 policy.

---

## 1. Hardware Identity & Interrupt Routing

- **SoC**: MediaTek MT6765V/CB (`mt6765`, Helio P35) on Samsung Galaxy F04 (`SM-E045F`).
- **DT Node**: `soc/11230000.mmc` (`mmcblk0`, eMMC 5.1).
- **MMIO Base**: `0x11230000` (`MSDC0_DEFAULT_BASE`).
- **Interrupt**: `GIC_SPI 79` -> GIC INTID `111` (`32 + 79`, `MSDC0_IRQ`).

---

## 2. Register Map (`kernel/include/msdc0.h`)

| Offset | Register | Purpose |
|---|---|---|
| `0x00` | `MSDC_CFG` | Controller mode (`MODE`), clock power-down (`CKPDN`), soft reset (`RST`), PIO/DMA select (`PIO`), clock divider/stability |
| `0x04` | `MSDC_IOCON` | I/O sampling edge and delay configuration |
| `0x08` | `MSDC_PS` | Pin status (`CDSTS`, `DAT0` busy level) |
| `0x0c` | `MSDC_INT` | Interrupt status (W1C: `CMDRDY`, `CMDTMO`, `RSPCRCERR`, `XFER_COMPL`, `DATTMO`, `DATCRCERR`) |
| `0x10` | `MSDC_INTEN` | Interrupt enable mask (kept `0` in polling PIO mode) |
| `0x14` | `MSDC_FIFOCS` | 128-byte FIFO counts (`RXCNT` `[7:0]`, `TXCNT` `[23:16]`) and FIFO clear (`CLR` bit 31) |
| `0x18` | `MSDC_TXDATA` | 32-bit PIO TX FIFO write port |
| `0x1c` | `MSDC_RXDATA` | 32-bit PIO RX FIFO read port |
| `0x30` | `SDC_CFG` | SD/eMMC bus width (`BUSWIDTH` 1/4/8-bit) and data timeout counter (`DTOC`) |
| `0x34` | `SDC_CMD` | Command opcode `[5:0]`, response type `[9:7]`, data type `[12:11]`, `RW` `[13]`, `STOP` `[14]`, `BLKLEN` `[27:16]` |
| `0x38` | `SDC_ARG` | 32-bit command argument (LBA for high-capacity eMMC sector addressing) |
| `0x3c` | `SDC_STS` | Controller busy flags (`SDCBUSY` bit 0, `CMDBUSY` bit 1) |
| `0x40..0x4c` | `SDC_RESP0..3` | 128-bit / 32-bit command response words |
| `0x50` | `SDC_BLK_NUM` | Block count for single/multi-block transfers |
| `0x90` | `MSDC_DMA_SA` | DMA start address (reserved for future descriptor/basic DMA mode) |
| `0x98` | `MSDC_DMA_CTRL` | DMA start/stop/burst control |
| `0x9c` | `MSDC_DMA_CFG` | DMA descriptor mode & checksum configuration |

---

## 3. Driver Architecture & MMIO Abstraction

All register accesses in `kernel/drivers/msdc0.c` go through `struct msdc0_bus_ops`:

```c
struct msdc0_bus_ops {
    uint32_t (*read32)(void *ctx, uint32_t offset);
    void     (*write32)(void *ctx, uint32_t offset, uint32_t val);
};
```

- **Host testing**: `tests/kernel-host/msdc0_test.c` provides a simulated register bank + eMMC sector array via `msdc0_bus_ops`, exercising reset, command issue, PIO FIFO transfers, and error injection without touching hardware.
- **Hardware binding**: `msdc0_mmio_ops()` binds directly to volatile 32-bit MMIO reads/writes at `(void *)(uintptr_t)0x11230000` once virtual MMIO mapping and platform prerequisites are satisfied.
- **Error handling**: Every wait loop is bounded by `dev->poll_limit` (default `MSDC0_DEFAULT_POLL_MAX = 100000`). Hardware status bits `CMDTMO`, `RSPCRCERR`, `DATTMO`, and `DATCRCERR` map deterministically to `MSDC0_E_CMDTMO`, `MSDC0_E_RSPCRC`, `MSDC0_E_DATTMO`, and `MSDC0_E_DATCRC`.
- **PIO transfers**: `msdc0_read_blocks()` uses `CMD17` (single) or `CMD18` + `CMD12` (multi-block) draining `MSDC_RXDATA` according to `MSDC_FIFOCS.RXCNT`. `msdc0_write_blocks()` uses `CMD24` (single) or `CMD25` + `CMD12` (multi-block) filling `MSDC_TXDATA` while `TXCNT <= 124`.

---

## 4. Clock, Power, and Reset Dependencies (Unverified on Physical F04)

Before `msdc0_init()` can run on physical MT6765 / SM-E045F hardware, the following SoC/board dependencies must be verified against board-specific device tree and vendor clock/PMIC documentation (**currently unverified on physical F04**):

1. **Clock gates & source mux (`topckgen` / `infracfg_ao`)**: MSDC0 HCLK, source clock (`msdc50_0_clk` / `msdc50_0_hclk`), and `MSDC_CFG.CKDIV`/`CKMOD` ratios for 400 kHz identification vs. HS200/HS400 data rates.
2. **PMIC supply rails**: `VEMC` (3.0 V / 3.3 V core) and `VIO18` (1.8 V I/O) power sequencing and `MSDC_CFG.BV18SDT` / `BV18PSS` voltage switch handoff.
3. **Pinmux (`pinctrl-mtk-mt6765`)**: `MSDC0_CLK`, `MSDC0_CMD`, `MSDC0_DAT0..7`, `MSDC0_DSL`, and `MSDC0_RSTB` drive strength and pull-up/pull-down configuration.
4. **Bootloader handoff state**: Whether MediaTek `lk` leaves MSDC0 clocked/powered or gated prior to kernel entry.

---

## 5. GPT & `blk_part` Layering

AuroraOS separates raw controller I/O from partition addressing:

```
AuroraFS / Model Store
        │
        ▼
   blk_part (offset + sector_count clamp)
        │
        ▼
  gpt_find_partition()  [kernel/include/gpt.h — read-only discovery]
        │
        ▼
  msdc0_read_blocks() / msdc0_write_blocks()  [kernel/drivers/msdc0.c]
        │
        ▼
  MT6765 MSDC0 MMIO (0x11230000) / Simulated Host Bus Ops
```

- `msdc0` operates strictly on 512-byte sectors (`MSDC0_SECTOR_SIZE`) and has no knowledge of filesystems or GPT tables.
- `gpt.h` (`gpt_find_partition`) performs bounded, read-only GPT header/entry CRC32 validation and rejects protected partitions (`efs`, `sec_efs`, `nvram`, `nvcfg`, `nvdata`, `proinfo`, `persist`, `lk`, `boot`, `vbmeta`, `super`, `userdata`, etc.) with `GPT_E_PROTECTED`.

---

## 6. Safety Boundaries

1. **Read-only guard**: Initializing with `readonly = 1` sets `dev->readonly = 1`, causing `msdc0_write_blocks()` to fail immediately with `MSDC0_E_RO` before any MMIO register is written.
2. **Capacity bounds**: When `dev->total_sectors > 0`, reads and writes beyond `total_sectors` (or overflowing `lba + nblocks` or 32-bit `SDC_ARG`) are rejected with `MSDC0_E_RANGE`.
3. **Bounded polling**: No unbounded `while (1)` hardware spin loops; stalled controllers return `MSDC0_E_TIMEOUT`.
4. **No physical flashing**: Consistent with Issue #15 (`NO-GO` for physical F04 bring-up), this driver is validated exclusively in host simulation.
