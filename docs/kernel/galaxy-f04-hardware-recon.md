# Samsung Galaxy F04 (`SM-E045F`) Read-Only Hardware Reconnaissance Report

**Status**: `NO-GO` for physical hardware flashing/boot bring-up (Issue #15 policy preserved); `GO` for hardware-informed QEMU & architecture adaptation.
**Collection Date**: 2026-12-02
**Methodology**: Authorized read-only ADB queries (`adb devices -l`, `adb shell getprop`, `uname -a`, `/proc/cpuinfo`, `/proc/meminfo`, `wm size`/`wm density`, `getevent -lp`, `/sys/devices/system/cpu/*/cpufreq`, `/sys/firmware`, `/dev/block/by-name`). No partitions were modified, no bootloader unlock was performed, no flashing tools were invoked, and no personal data or device serials are recorded.

---

## 1. Verified Device Identity
- **Manufacturer / Model**: `samsung` / `SM-E045F` (Galaxy F04)
- **Product / Board / Device**: `m04ins` / `m04` / `m04`
- **SoC / Platform**: `Mediatek` `MT6765V/CB` (`mt6765`, Helio P35)
- **Android / Build**: Android `14` (API `34`), `UP1A.231005.007.E045FXXSHEZH1`
- **Stock Linux Kernel**: `Linux 4.19.191-28581296-abE045FXXSHEZH1 #1 SMP PREEMPT aarch64`
- **Bootloader / Verified Boot State (read-only properties)**:
  - `ro.bootloader` / `ro.boot.bootloader`: `E045FXXSHEZH1`
  - `ro.boot.vbmeta.device_state`: `locked`
  - `ro.boot.flash.locked`: `1`
  - `ro.boot.verifiedbootstate`: `green`
  - `ro.boot.dynamic_partitions`: `true` (non-A/B; `ro.boot.slot_suffix` empty)

---

## 2. Hardware Inventory Relevant to AuroraOS

| Subsystem | Verified `SM-E045F` (`MT6765V/CB`) Hardware | AuroraOS QEMU `virt` Baseline | Gap / Adaptation Needed |
|---|---|---|---|
| **CPU Cores & ISA** | 8x ARMv8 Cortex-A53 (`0x41`/`0xd03`), `cpu0-3` @ `2.301 GHz`, `cpu4-7` @ `1.800 GHz`; `arm64-v8a`; ISA `fp asimd evtstrm aes pmull sha1 sha2 crc32 cpuid` (no `asimddp`) | 1x Cortex-A53 (`-smp 1`), ARMv8.0-A + NEON (`qwen3_el0_neon.h`) | ISA matches QEMU `cortex-a53`; AuroraOS currently runs single-core (`smp=1`), needs SMP bring-up (PSCI) + big/little cluster clock awareness later |
| **Memory (RAM)** | `MemTotal: 3,872,976 kB` (~3.69 GiB usable of 4 GiB LPDDR) | `256M` (`-m 256M`) | Abundant RAM for Qwen3-0.6B (`~615 MiB` volume + `~230 KiB` KV slab), provided `fdt_pmm` handles real MediaTek physical RAM map & reserved regions |
| **Firmware / Boot** | MediaTek `lk` (`mmcblk0p11`), `boot` (`mmcblk0p37`), `dtbo` (`mmcblk0p12`), `vbmeta*`, `/sys/firmware/devicetree` + `fdt` | Direct `-kernel kernel.bin` load at QEMU RAM base with QEMU FDT | Needs Android `boot.img` / `dtbo` packaging, EL2/EL1 entry verification, and MediaTek `lk` handoff compatibility (only after explicit future unlock decision) |
| **Interrupt Controller** | MediaTek `MT6765` SoC interrupt hierarchy (GICv3 + `mtk-cirq` typical on MT6765) | `kernel/include/gic.h` (GICv2 only; `fdt_pmm` explicitly rejects GICv3) | **Blocker**: GICv3 driver (`ICC_*` system registers + GICR redistributor) required |
| **Serial Console** | MediaTek `mtk-uart` (8250-compatible MMIO) | ARM PL011 UART | **Blocker**: 8250/MTK UART driver or earlycon/ramoops fallback required |
| **Display** | `720x1600` portrait (`300` dpi); `fb0` exposed; MediaTek DSI/DDP pipeline | `fw_cfg` + `ramfb` (`1024x768` landscape XRGB8888, `kernel/drivers/fwcfg.c`) | **Gap**: `720x1600` portrait layout support in `kernel/ui/shell.c` + MediaTek `lk` pre-initialized framebuffer or DSI driver |
| **Input** | `jadard-touchscreen` (`ABS_MT_POSITION_X 0..720`, `ABS_MT_POSITION_Y 0..1600`), `mtk-tpd`, `mtk-kpd`, `mtk-pmic-keys`, `mt-snd-card Headset Jack` | `virtio-keyboard-device` + `virtio-tablet-device` (`kernel/drivers/virtio_input.c`) | **Gap**: I2C/SPI `jadard-touchscreen` MT protocol driver + `mtk-kpd` GPIO/PMIC key driver |
| **Storage** | eMMC `soc/11230000.mmc` (`mmcblk0`, `mmcblk0boot0`, `mmcblk0boot1`, 50+ GPT partitions incl. `super`, `userdata`, `efs`, `sec_efs`) | `virtio-blk-device` (`kernel/drivers/virtio_blk.c`) | **Blocker**: MediaTek `MSDC0` eMMC host controller + GPT partition table parser (must never touch `efs`/`sec_efs`/`nvram`/`proinfo`) |
| **Audio / USB** | `mt-snd-card`, USB `VID_04E8&PID_6860` (`mtp,adb`, `COM3` serial) | `virtio-snd-device` (`kernel/drivers/virtio_snd.c`) | MediaTek AFE/codec driver needed for on-device audio/speech |

---

## 3. Boot Feasibility & Potential Blockers
1. **Locked Bootloader & Verified Boot (`green`)**: `ro.boot.vbmeta.device_state=locked`, `ro.boot.flash.locked=1`. By policy (Issue #15), no unlocking or flashing is performed.
2. **Primary Kernel Blockers**:
   - **GICv3 support**: AuroraOS `fdt` parser currently rejects GICv3 as unsupported (`version 3`).
   - **MediaTek `MSDC0` eMMC + GPT**: AuroraOS `virtio_blk` + raw `AuroraFS` has no eMMC/SDHCI driver or GPT partition offset layer.
   - **MediaTek UART / Early Console**: No PL011 on `MT6765`; needs 8250/MTK UART driver.
   - **Portrait `720x1600` Aurora Glass UI**: Currently tested at `1024x768`; portrait mobile geometry (`720x1600`, `300` dpi) can be developed and tested safely in QEMU `ramfb` before any hardware bring-up.

---

## 4. Safe Next Steps (QEMU-Testable, Zero Phone Modification)
1. **Portrait `720x1600` Aurora Glass Layout**: Add and verify `720x1600` portrait rendering and touch-target geometry in `shell.c` / `gfx.c` under QEMU.
2. **GICv3 QEMU Bring-Up**: Test AuroraOS on QEMU `virt,gic-version=3` to implement and verify GICv3 support safely in emulation before touching hardware.
3. **GPT Partition Offset Layer**: Add read-only/bounded GPT partition discovery over `blk.h` in host + QEMU tests so AuroraFS can live inside a dedicated partition rather than raw disk sector 0.

---

## 5. Subsystem Classification Matrix (`SM-E045F` / `MT6765V/CB`)

Status categories:
- **Implemented & tested**: Implemented in AuroraOS and verified in host tests (`tests/kernel-host/run.sh`) and/or QEMU `virt` emulation, though still **physically unverified on F04**.
- **Implemented, unverified on F04**: Kernel/driver logic exists and is source-verified or host/QEMU-tested on generic/emulated hardware, but MediaTek-specific quirks, registers, or handoff remain **physically unverified on F04**.
- **Missing**: No driver or subsystem implementation exists yet in AuroraOS.
- **Blocked**: Cannot be executed or verified on physical hardware due to `SM-E045F` policy/hardware constraints (locked bootloader, AVB `green`, Issue #15 `NO-GO`).

| Subsystem | Classification | Current AuroraOS State & Verification Basis | `SM-E045F` (`MT6765`) Gap / Notes |
|---|---|---|---|
| **Boot chain (locked / AVB `green`)** | **Blocked** | Source-verified against read-only ADB props (`ro.boot.flash.locked=1`, `ro.boot.vbmeta.device_state=locked`, `ro.boot.verifiedbootstate=green`) | MediaTek `lk` (`mmcblk0p11`) enforces AVB; flashing/unlocking is `NO-GO` per Issue #15; **physically unverified on F04**. |
| **DT / `reserved-memory`** | **Implemented & tested** | **Host-tested** & **QEMU-tested** (`kernel/mm/fdt.c`: `fdt_parse`, `fdt_platform_parse`, `fdt_console_parse`) | Supports `no-map`, `/reserved-memory`, GICv2/v3, PL011/8250/MTK UARTs; real `SM-E045F` DTB is **physically unverified on F04**. |
| **CPU / PSCI** | **Implemented, unverified on F04** | **QEMU-tested** single-core Cortex-A53 (`-smp 1`, ARMv8.0-A + NEON); **Missing** SMP/PSCI secondary-core bring-up | `SM-E045F` has 8x Cortex-A53 (`cpu0-3` @ 2.301 GHz, `cpu4-7` @ 1.800 GHz); PSCI `CPU_ON` and big/little cluster bring-up **physically unverified on F04**. |
| **Clocks / resets** | **Missing** | No MediaTek `topckgen`, `infracfg`, `pericfg`, or reset-controller driver | Relies on bootloader-initialized clocks if ever booted; dynamic clock gating/PLL setup is missing and **physically unverified on F04**. |
| **GICv3 (`0x0c000000`/`0x0c100000`) / CIRQ** | **Implemented, unverified on F04** | **Source-verified** & **QEMU-tested** GICv3 driver (`kernel/arch/aarch64/gicv3.c`, single-CPU `GICD` + `GICR` + `ICC_*_EL1`); `mtk-cirq` is **Missing** | `SM-E045F` uses MT6765 GICv3 (`0x0c000000` GICD / `0x0c100000` GICR) + `mtk-cirq` wakeup controller; both are **physically unverified on F04**. |
| **UART (`0x11002000`, `MTK_UART_HIGHS`)** | **Implemented, unverified on F04** | **Host-tested** (`uart_8250_test`, `fdt_pmm_test`): `kernel/console.c` (`CONSOLE_8250_32`) + `fdt_console_parse` (`mediatek,mt6765-uart`, `reg-shift = 2`) | Polling TX works against 32-bit 8250 MMIO in host tests; `MTK_UART_HIGHS` / baud divisor init and `0x11002000` RX/IRQ are **physically unverified on F04**. |
| **MSDC0 eMMC (`0x11230000`)** | **Missing** (GPT **Implemented & tested**) | GPT partition parser (`kernel/include/gpt.h`) is **host-tested** (`gpt_test`, protects `efs`/`userdata`); `MSDC0` host controller driver is **Missing** | AuroraOS only has `virtio_blk` (`kernel/drivers/virtio_blk.c`); MediaTek `MSDC0` (`0x11230000`) DMA/CMD/tuning is **Missing** and **physically unverified on F04**. |
| **Display / DSI** | **Implemented, unverified on F04** (UI) / **Missing** (DSI) | Portrait `720x1600` rendering (`kernel/ui/shell.c`, `kernel/gfx/`) is **host-tested** & **QEMU-tested** on `ramfb`; MediaTek DSI/DDP/OVL driver is **Missing** | Needs `lk` pre-initialized simplefb/ramfb handoff or full MT6765 `disp_ovl`/`mipi_tx`/`dsi0` driver; **physically unverified on F04**. |
| **Jadard touch (`jadard-touchscreen`)** | **Missing** | AuroraOS uses `virtio-input` (`kernel/drivers/virtio_input.c`); `input_core.c` is **host-tested** | Needs MediaTek I2C/SPI bus driver + `jadard-touchscreen` MT-B protocol (`0..720` x `0..1600`) + `mtk-kpd`/PMIC keys; **physically unverified on F04**. |
| **USB** | **Missing** | No USB host/device (MUSB/MTU3) or gadget ADB/serial driver | Stock device exposes `VID_04E8&PID_6860` (`mtp,adb`, `COM3`); USB stack is **Missing** and **physically unverified on F04**. |
| **PMIC / battery / thermal** | **Missing** | No MediaTek PMIC wrapper (`pwrap`), MT6357 PMIC, fuel-gauge, or thermal-zone driver | Required for safe power rails, battery monitoring, and thermal throttling; **physically unverified on F04**. |
| **Audio** | **Missing** (MTK) / **Implemented & tested** (`virtio-snd`) | `virtio_snd.c` + `audiosys.c` + `audio_vad.c` are **host-tested** & **QEMU-tested**; MediaTek `mt-snd-card` AFE/codec driver is **Missing** | Needs MT6765 AFE + MT6357 audio codec driver; **physically unverified on F04**. |
| **Wi-Fi / BT** | **Missing** | No networking stack or MediaTek `conninfra`/`wmt` Wi-Fi/BT driver | Connectivity subsystem is **Missing** and **physically unverified on F04**. |
| **Sensors** | **Missing** | No I2C/SPI sensor hub or IMU/proximity/ambient-light drivers | Sensor subsystem is **Missing** and **physically unverified on F04**. |
| **Camera** | **Missing** | No MIPI CSI-2, ISP, or V4L2/camera sensor drivers | Camera subsystem is **Missing** and **physically unverified on F04**. |
| **Suspend / resume** | **Missing** | No CPU idle (`WFI`/`PSCI_CPU_SUSPEND`), SPM, or system suspend/resume state machine | Power management beyond basic `WFI` is **Missing** and **physically unverified on F04**. |
| **Verified boot** | **Blocked** | Read-only props confirm locked AVB 2.0 `green` state (`vbmeta*`); AuroraOS has Ed25519/SHA-256 for model volumes (**host-tested**) but no Android AVB signing/chain | Cannot boot unsigned images on locked `SM-E045F` (Issue #15 `NO-GO`); **physically unverified on F04**. |

---

## 6. Live ADB Device-Tree & Hardware Node Inventory (2026-12-02, Read-Only)

Additional hardware nodes observed directly via authorized read-only ADB on `SM-E045F` (identifiers/serials sanitized):
- **Reserved memory**: `37` child nodes under `/proc/device-tree/reserved-memory/` (including `mblock-1-dramc-rk0`, `mblock-4-atf-reserved`, `mblock-7-tee-secmem`, `mblock-8-SSPM-reserved`, `mblock-9-tee-reserved`, `mblock-14-framebuffer`, `mblock-15-SPM-reserved`, `mblock-16-SCP-reserved`, `sec-log-reserve-memory@0x46C00000`, `sec-lastklog@0x46E00000`, `sec-logger-reserve-memory@0x47000000`, `sec-autocomment-reserve-memory@0x47400000`, `sec-extrainfo-reserve-memory@0x47410000`, `wifi-reserve-memory`, `consys-reserve-memory`). Confirmed `FDT_MAX_RESERVED` / `MMP_MAX_NOMAP` must be `>= 64`.
- **Interrupt controller**: `interrupt-controller@0c000000`, `gic500@0c000000`, `gic_cpu@0c400000`, `psci`, `timer@10017000`.
- **Serial / Buses**: `serial@11020000`, `serial@11030000`, `i2c0@11007000`..`i2c6@1100d000`, `i2c-gpio@0`, `spi@1100a000`, `spi@11010000`..`spi@11015000`, `gpio@10005000`, `touch`.
- **eMMC / SD**: `msdc@11230000`, `msdc0_top@11cd0000`, `msdc0_pad_macro@11cd0000`, `msdc@11240000`, `msdc1_top@11c90000`.
- **Display pipeline**: `dispsys_config@14000000`, `disp_mutex0@14001000`, `disp_ovl0@1400b000`, `disp_ovl0_2l@1400c000`, `disp_rdma0@1400d000`, `disp_wdma0@1400e000`, `disp_color0@1400f000`, `disp_ccorr0@14010000`, `disp_aal0@14011000`, `disp_gamma0@14012000`, `disp_dither0@14013000`, `dsi0@14014000`, `disp_rsz0@14015000`, `disp_pwm@1100e000`, `dsi_te`.
- **Audio & Power**: `audio@11220000`, `audio_sram@11221000`, `mtk-btcvsd-snd@18050000`; `power_supply` (`battery`, `mtk-gauge`, `mtk-master-charger`, `mtk-slave-charger`, `mtk_charger_type`, `usb`, `otg`).
- **Partition table (`/dev/block/by-name` names only)**: `boot`, `boot_para`, `bota`, `btd`, `cache`, `dtbo`, `efs`, `efuse`, `expdb`, `frp`, `gz1`, `keydata`, `keyrefuge`, `lk`, `logo`, `md1img`, `md_udc`, `metadata`, `misc`, `mmcblk0`, `mmcblk0boot0`, `mmcblk0boot1`, `nvcfg`, `nvdata`, `nvram`, `omr`, `optics`, `para`, `param`, `persist`, `persistent`, `prism`, `proinfo`, `protect1`, `protect2`, `recovery`, `rsv1`, `scp1`, `sec1`, `sec_efs`, `seccfg`, `spmfw`, `spu`, `sspm_1`, `steady`, `super`, `tee1`, `tzar`, `up_param`, `userdata`, `vbmeta`, `vbmeta_system`, `vbmeta_vendor`.
