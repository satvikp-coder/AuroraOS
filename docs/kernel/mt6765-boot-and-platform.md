# MT6765V/CB (Samsung Galaxy F04 `SM-E045F`) First-Boot & Platform Architecture

This document defines the technically grounded first-boot architecture, QEMU `virt` vs. MediaTek `MT6765` differences, and missing hardware prerequisites for **Samsung Galaxy F04 (`SM-E045F`, `m04ins`/`m04`)**.

> **Safety & Evidence Policy**: All on-device data comes strictly from read-only ADB reconnaissance on an unmodified, bootloader-locked (`verifiedbootstate=green`) device. Every claim below is categorized by verification tier:
> - **Host-tested**: Verified under ASan/UBSan in `tests/kernel-host/run.sh`.
> - **QEMU-tested**: Verified in `qemu-system-aarch64` (`tests/qemu/*.sh`).
> - **Source/DT-verified**: Derived from MT6765 DT bindings and read-only `SM-E045F` sysfs/proc properties.
> - **Hardware-ready / Unverified on F04**: Implemented in portable C, not yet executed on physical `SM-E045F` silicon.

---

## 1. Boot Chain & Image Format

| Component | QEMU `virt` | Galaxy F04 (`SM-E045F`) | Status |
|---|---|---|---|
| Bootloader | QEMU `-kernel` direct load | Samsung LK / Preloader + Android Verified Boot (`vbmeta` green, locked) | Blocked on physical unlock |
| Kernel Image Format | Raw ELF / `kernel.bin` | Android `boot.img` containing ARM64 Linux `Image` (`"ARM\x64"` magic at `0x38`) + compressed/appended DTB | Header validator in `mt6765_hw.h` (Host-tested) |
| Entry Exception Level | EL1 or EL2 (`SPSel=1`) | EL1/EL2 from ATF (`BL31` at EL3) | Entry trampoline handles EL1/EL2 (QEMU-tested) |
| Secondary Cores | Single-core by default | 8x Cortex-A53 (`2.301 / 1.800 GHz`), parked in ATF PSCI | `PSCI_0_2_FN64_CPU_ON` IDs defined; SMP bring-up Missing |
| RAM Base & Map | `0x40000000`, 128–512 MiB | `0x40000000` (expected), `3,872,976 kB` (~3.69 GiB) with ATF/TEE `/reserved-memory` `no-map` regions | `fdt_parse` + `pmm` + `vmm_add_nomap` (Host & QEMU-tested) |

### Missing Boot Prerequisites
1. **Android `boot.img` + ARM64 `Image` header linker stub**: `kernel/linker.ld` currently outputs ELF/`kernel.bin` without the 64-byte ARM64 Linux `Image` header (`text_offset`, `image_size`, `"ARM\x64"` magic).
2. **VMM dynamic boot-console MMIO mapping**: `vmm_init()` currently registers `0x09000000` (PL011). On MT6765, early MMU setup must register the FDT-discovered UART page (`0x11002000`) and GICv3 distributor/redistributor (`0x0C000000`, `0x0C100000`).

---

## 2. Interrupt Controller (GICv3)

- **QEMU `virt`**: GICv2 (`0x08000000`/`0x08010000`) or `virt,gic-version=3`.
- **MT6765 (`SM-E045F`)**: `arm,gic-v3` with GICD `0x0C000000` (`0x40000`) and GICR `0x0C100000` (`0x200000`), plus MediaTek `SYS_CIRQ` wake/polarity controller (Missing).
- **Status**: `gicv3.c` + `fdt_platform_parse()` are **QEMU-tested**; physical MT6765 `SYS_CIRQ` and SPI routing (`UART0 = 123`, `MSDC0 = 111`) are **Hardware-ready / Unverified on F04**.

---

## 3. UART & Early Console (`0x11002000`)

- **Register layout**: 32-bit MMIO with `reg-shift = <2>` (`CONSOLE_8250_32`), compatible `mediatek,mt6765-uart` / `mediatek,mt6577-uart`.
- **Baud & Clocks**: Standard 16x divisor for `<= 115200` baud; `MTK_UART_HIGHS = 3` (`0x24`), `SAMPLE_CNT` (`0x28`), `SAMPLE_PT` (`0x2C`) for high baud (`921600`), implemented in `mtk_uart_calc_baud()` (**Host-tested**).
- **Hardware gaps**: `TOPCKGEN` / `INFRACFG_AO` UART clock gating and GPIO pinmux (`UTXD0`/`URXD0`) currently rely on LK/Preloader leaving UART0 active (**Unverified on F04**).

---

## 4. Storage (MSDC0 `0x11230000` + GPT + `blk_part`)

- **Stack**: `msdc0.c` (PIO/command/error state machine) -> `gpt.c` (GPT header & entry validation) -> `blk_part.h` (bounded slice wrapper + fail-closed protected partition list: `efs`, `sec_efs`, `nvram`, `proinfo`, `lk`, `vbmeta*`, `userdata`).
- **Hardware gaps**: `MSDC0` PLL/clock enable (`INFRACFG`/`TOPCKGEN`), eMMC 1.8V/3.0V VEMC/VMCH PMIC rails (`MT6357`), HS200/HS400 tuning, and `GPD`/`BD` DMA descriptor rings (**Unverified on F04**).

---

## 5. Display (`720x1600` MIPI DSI) & Jadard Touch

- **Display**: `720x1600 @ 300 dpi` portrait (`XRGB8888`, `stride = 2880` bytes). All 9 Aurora Glass screens + modals are **Host-tested** at `100%` and `150%` text scales. Hardware `DSI0` (`0x14014000`), `MIPI_TX0`, `DISP_OVL0`/`RDMA0`, panel DCS init sequence, and PWM backlight are **Missing**.
- **Touch (`jadard-touchscreen`)**: `jadard_touch.c` packet parser + `input_core` `720x1600` MT slot 0 scaling are **Host-tested**; I2C/SPI bus driver and IRQ/reset GPIO wiring are **Missing**.

---

## 6. Power, Thermal & Optional Peripherals

- **Thermal/Battery Policy**: `power_policy.c` evaluates temperature (`<45C`, `45-59C`, `60-74C`, `>=75C`) and battery percentage (`<=15%`, `<=5%`) to throttle or shed resident Qwen3 weights via `model_shed.h` (**Host-tested**).
- **Missing / Unverified**: `MT6357` PMIC Wrap (`0x1000D000`) SPI/ADC driver, battery fuel gauge, USB charger detection, MT6631 Wi-Fi/BT, audio I2S/codec, sensors, and camera.
