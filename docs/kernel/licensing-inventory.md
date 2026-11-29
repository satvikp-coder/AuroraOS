# AuroraOS Third-Party Licensing Inventory

This inventory records all vendored third-party components and external runtime/test dependencies in AuroraOS.

## Vendored Components (In-Repository)

| Component | Path | License | Notes |
|---|---|---|---|
| Monocypher (incl. Ed25519) | `third_party/monocypher/` | Dual-licensed: BSD-2-Clause or CC0-1.0 (`third_party/monocypher/LICENCE.md`) | Used for Ed25519 signed model-volume verification (`kernel/fs/model_signed_volume.c`). |
| Noto Sans Mono | `third_party/fonts/NotoSansMono/` | SIL Open Font License 1.1 (`third_party/fonts/NotoSansMono/OFL.txt`) | Rasterized bitmap font (`kernel/gfx/font_noto_mono.c`). |

## External Toolchain & Emulator Dependencies (Not Bundled)

- **AArch64 Cross Toolchain**: `aarch64-linux-gnu-gcc`, `binutils` (GPLv3 with GCC Runtime Library Exception; build-time only).
- **Host C Compiler**: `cc` / `gcc` (build-time tools `mkafs`, `mkdisk`, `mkmodel`, host tests).
- **QEMU ARM64 (`qemu-system-aarch64`)**: GPLv2 (execution environment for local QEMU beta and CI).
- **Python 3**: PSF License (test harnesses and offline model conversion scripts under `tools/model/`).

## External Model Assets (Not Bundled)

- **Qwen3-0.6B (`Qwen/Qwen3-0.6B`)**: Apache-2.0 upstream weights and `tokenizer.json`, converted locally via `tools/model/convert_qwen3_checkpoint.py` into `AURQ3` volumes. No model weights are committed to the repository.
