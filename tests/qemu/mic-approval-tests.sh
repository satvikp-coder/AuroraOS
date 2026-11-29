#!/bin/sh
# QEMU-only logical permission test. No emulated audio, audio backend, network, or host microphone.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
OUT=$(mktemp -d "${TMPDIR:-/tmp}/aurora-mic-approval.XXXXXX")
echo "mic approval artifacts: $OUT"
CC=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
"$CC" -O1 -ffreestanding -fno-builtin -nostdlib -static -no-pie -fno-pic -fno-pie \
    -mgeneral-regs-only -fno-stack-protector -Wall -Wextra -Werror -I kernel/include \
    -Wl,-T,tests/programs/user.ld -Wl,-z,noexecstack -Wl,-z,max-page-size=4096 \
    -Wl,--build-id=none -o "$OUT/micclient.elf" tests/programs/micclient.c
cc -std=c11 -Wall -Wextra -O1 -I tests/tools/shim -I kernel/include \
    -o "$OUT/mkafs" tests/tools/mkafs.c kernel/fs/afs.c
"$OUT/mkafs" "$OUT/disk.img" 2048 installer 0x7 micclient.elf "$OUT/micclient.elf" > "$OUT/mkafs.log"
AURORA_SHELL_CLIENTS=8388608 BUILD_DIR="$OUT/kernel" sh build.sh > "$OUT/build.log" 2>&1
qemu-system-aarch64 -machine virt,highmem=off -accel tcg -cpu cortex-a53 -smp 1 -m 256M \
    -kernel "$OUT/kernel/kernel.bin" -display none -serial "file:$OUT/serial.log" -monitor none \
    -qmp "unix:$OUT/control.sock,server=on,wait=off" -nic none -global virtio-mmio.force-legacy=false \
    -device ramfb -device virtio-keyboard-device -drive "file=$OUT/disk.img,if=none,format=raw,id=d0" \
    -device virtio-blk-device,drive=d0 &
pid=$!
stop_guest() { kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; }
trap stop_guest EXIT
trap 'exit 130' INT TERM
python3 tests/qemu/mic_approval_check.py "$OUT"
