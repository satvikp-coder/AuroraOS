# Galaxy F04 (`SM-E045F`) First-Boot Readiness Checklist

This checklist tracks every technical prerequisite required before attempting a first safe AuroraOS boot on the Samsung Galaxy F04 (`SM-E045F`, `MT6765V/CB`, `m04ins`/`m04`).

> **Current Verdict: NO-GO for physical flashing/booting.**
> The connected `SM-E045F` remains unmodified with locked bootloader (`verifiedbootstate=green`) and has **not** executed AuroraOS on physical silicon.

---

## Verification Tier Legend
1. **Host-tested**: Verified on development host under ASan/UBSan (`tests/kernel-host/run.sh`).
2. **QEMU-tested**: Verified in `qemu-system-aarch64` (`tests/qemu/*.sh`).
3. **Source/DT-verified**: Derived from MT6765 bindings and read-only `SM-E045F` sysfs/proc metadata.
4. **Hardware-ready but untested**: Code exists in repo, not yet executed on `SM-E045F`.
5. **Physically verified**: Executed on physical `SM-E045F` hardware.

---

## 1. Boot Image & Bootloader Compatibility
- [x] ARM64 Linux `Image` header validator (`arm64_image_hdr_valid()` in `kernel/include/mt6765_hw.h`) — **Host-tested**
- [ ] **BLOCKER**: Prepend 64-byte ARM64 Linux `Image` header in `kernel/linker.ld` + `mkbootimg` packaging for Samsung LK/AVB — **Missing**
- [ ] **BLOCKER**: Bootloader unlock / custom `vbmeta` signing (never performed on user's locked phone without explicit human authorization) — **Blocked**

## 2. Kernel Entry & DTB Handoff
- [x] EL1 / EL2 entry trampoline with `SPSel=0/1` handling (`kernel/arch/aarch64/`) — **QEMU-tested**
- [x] FDT validation & `/memory` + `/reserved-memory` `no-map` exclusion (`fdt_parse`, `pmm`, `vmm_add_nomap`) — **Host-tested & QEMU-tested**
- [ ] **BLOCKER**: Verify Samsung LK's exact `x0` DTB physical address, whether DTB is appended vs separate, and `boot.img` load offset on `SM-E045F` — **Hardware-ready / Unverified on F04**

## 3. Memory Map & MMU Setup
- [x] W^X 39-bit identity-mapped page tables + stack guard pages (`vmm.c`, `mmpolicy.c`) — **QEMU-tested**
- [x] Dynamic FDT boot-console MMIO registration (`vmm_set_boot_console()` in `vmm.c`) — **QEMU-tested**
- [ ] **BLOCKER**: Verify physical RAM base (`0x40000000`) and all ATF/TEE/SCP `/reserved-memory` `no-map` regions from `SM-E045F` live DTB — **Hardware-ready / Unverified on F04**

## 4. CPU & Interrupt Initialization
- [x] GICv3 distributor/redistributor + `ICC_*` system-register driver (`gicv3.c`) — **QEMU-tested**
- [x] PSCI v0.2 function IDs (`mt6765_hw.h`) — **Source/DT-verified**
- [ ] **BLOCKER**: Secondary core (7x Cortex-A53) PSCI `CPU_ON` bring-up and MediaTek `SYS_CIRQ` wake/polarity controller — **Missing / Unverified on F04**

## 5. UART & Early Diagnostics
- [x] 32-bit 8250/MTK UART console (`console.c`), FDT UART discovery (`fdt_console_parse`), and `MTK_UART_HIGHS` baud math (`mtk_uart_calc_baud`) — **Host-tested & QEMU-tested**
- [ ] **BLOCKER**: `TOPCKGEN`/`INFRACFG_AO` UART0 clock gating & GPIO pinmux (and physical UART test pads on `SM-E045F` PCB) — **Unverified on F04**

## 6. eMMC Initialization & Partition Safety
- [x] GPT parser (`gpt.h`), fail-closed protected partition list (`efs`, `sec_efs`, `nvram`, `proinfo`, `lk`, `vbmeta*`, `userdata`), `blk_part.h`, `msdc0.c`, and unified `blk_dev.c` — **Host-tested**
- [ ] **BLOCKER**: Physical `MSDC0` (`0x11230000`) clock/reset, `MT6357` VEMC/VMCH power rails, HS200/HS400 tuning, and `GPD`/`BD` DMA rings — **Unverified on F04**

## 7. Display & Touchscreen Initialization
- [x] `720x1600` Aurora Glass layout across all 9 screens + modals (`shell.c`), `display_hal.h`, `jadard_touch.c` + `jadard_bus_ops` — **Host-tested**
- [ ] **BLOCKER**: `MT6765` `DISP_OVL0`/`RDMA0`/`DSI0` (`0x14014000`), `MIPI_TX0` (`0x11E50000`), panel DCS init, PWM backlight, and Jadard I2C/SPI + reset/IRQ GPIO driver — **Missing / Unverified on F04**

## 8. Power & Reset Requirements
- [x] Pure-logic thermal/battery policy + `model_shed` integration (`power_policy.c`) — **Host-tested**
- [ ] **BLOCKER**: `MT6357` PMIC Wrap (`0x1000D000`), battery fuel gauge, charger detection, and PSCI `SYSTEM_OFF`/`SYSTEM_RESET` — **Missing / Unverified on F04**

## 9. Proposed First-Boot & Rollback Procedure (For Future Human Review)
1. **Prerequisite**: Separate dedicated test device (never a primary personal phone), full Odin stock firmware (`SM-E045F`) backup verified, and UART/display diagnostics ready.
2. **Backup**: Archive stock `boot`, `vbmeta`, `efs`, `sec_efs`, `nvram`, `proinfo` before any modification.
3. **Dry-run**: Test `boot.img` packaging and DTB parsing against extracted stock DTB in QEMU/host harness first.
4. **Boot test**: Use temporary `fastboot boot` / non-destructive test boot where supported, or flash **only** `boot` (and `vbmeta` with verification disabled on unlocked test unit), leaving `efs`, `nvram`, `userdata`, `super` untouched.
5. **Rollback**: Re-flash stock `boot.img` + `vbmeta.img` via Odin/Heimdall and verify stock Android 14 boots cleanly.
