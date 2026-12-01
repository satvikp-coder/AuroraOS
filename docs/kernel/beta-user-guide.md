# AuroraOS Local QEMU Beta User & Developer Guide

## 1. Building and Installing Locally

From a clean checkout with `aarch64-linux-gnu-gcc`, `cc`, `sha256sum`, and `qemu-system-aarch64`:

```sh
sh scripts/package-qemu.sh
cd build/pkg
sh verify-bundle.sh
sh fresh-install.sh
sh run.sh
```

- `fresh-install.sh` creates `data/aurora.img` from `aurora-fresh.img` and refuses to overwrite an existing disk unless `--force` is passed.
- `run.sh` boots QEMU (`virt`, `cortex-a53`, `256M`) on `data/aurora.img` so Notes, Settings, Spaces, and PIN state persist across reboots.
- Optional model volume: pass `AURORA_MODEL_IMG=/path/to/model.img sh run.sh` to attach a read-only signed model volume as the second `virtio-blk` device.

## 2. Included Native Applications & Features

- **Native EL0 Applications**: Notes, Calculator, Clock, Files (stored in `aurora-fresh.img` as installer-owned read-only EL0 ELFs).
- **Aurora Glass Shell**: Home, Spaces (4 workspaces with persistent selection), Pages multitasking, Index app search, Quick Center, Settings (theme & text scale), and Trail activity receipts.
- **Security**: PBKDF2-HMAC-SHA256 PIN lock (`10,000` iterations, persistent retry counts across reboots), Passport capability enforcement, Action Broker (`S0..S2`; `S3` destructive execution disabled), and Ed25519 signed model-volume verification (`model_signed_volume.c`).
- **Aura Quick Commands & Offline Speech**: Deterministic commands (`open home`, `open notes`, `open calculator`, `open clock`, `open files`, `timer <N> <unit>`, `cancel timer`, `find <app>`, `theme <auto|light|dark>`, `text <smaller|larger|N%>`) work with zero model loaded.

## 3. Known Limitations (QEMU Beta)

1. **Local QEMU Only**: Physical Samsung Galaxy F04 hardware bring-up is **NO-GO** (`docs/kernel/galaxy-f04-readiness.md`).
2. **Real Qwen3-0.6B EL0 Performance & Context**:
   - Bounded to compact EL0 profiles (up to 5 positions with per-head INT8 KV-cache or 3 positions with BF16 KV-cache in `224–231 KiB` `BOUNDED_ALLOC` slabs; 64-byte ASCII prompt limit).
   - ~12 seconds per token under QEMU TCG with `MODELOP_READ_BATCH` (64 KiB) + NEON (`~95s` for 5-token boot+generation); not real-time conversational speed under emulation. Deterministic Aura commands remain instantaneous.
3. **Model Signing Trust Root**: Default production builds have an empty Ed25519 trust table; test signing keys are compile-time test-only.
4. **Hardware Controls**: Display brightness and radio/hardware toggles report `AR_NO_HARDWARE` on QEMU.
