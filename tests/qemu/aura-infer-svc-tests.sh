#!/bin/sh
# Opt-in QEMU test for native EL0 Aura Inference Service (aura_infer_el0.c).
set -eu
ROOT=$(CDPATH='' cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"

out=$(mktemp -d /tmp/aurora-aura-svc.XXXXXX)
echo "EL0 Aura inference service artifacts: $out"
qemu_pid=
cleanup()
{
    if [ -n "$qemu_pid" ]; then kill "$qemu_pid" 2>/dev/null || :; wait "$qemu_pid" 2>/dev/null || :; fi
    rm -rf -- "$out"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM

AURORA_INFER_TEST=1 BUILD_DIR="$out/kernel" sh ./build.sh >"$out/build.log" 2>&1 ||
    { tail -30 "$out/build.log"; exit 1; }

CC="${CROSS_COMPILE:-aarch64-linux-gnu-}gcc"
PF="-Os -ffunction-sections -fdata-sections -ffreestanding -fno-builtin -nostdlib -static -no-pie -fno-pic -fno-pie -mgeneral-regs-only -fno-stack-protector -Wall -Wextra -Werror -Wl,-T,tests/programs/user.ld -Wl,-z,noexecstack -Wl,-z,max-page-size=4096 -Wl,--gc-sections -Wl,--build-id=none"
$CC $PF -I kernel/include -o "$out/aura_infer_el0.elf" \
    tests/programs/aura_infer_el0.c \
    kernel/ui/aura_cmd.c \
    kernel/ui/broker_policy.c
cc -std=c11 -Wall -Wextra -O1 -I tests/tools/shim -I kernel/include -o "$out/mkafs" tests/tools/mkafs.c kernel/fs/afs.c
cc -std=c11 -Wall -Wextra -O1 -I kernel/include -o "$out/mkmodel" tests/tools/mkmodel.c kernel/fs/modelstore.c kernel/crypto/sha256.c
printf 'stub' > "$out/stub.bin"
"$out/mkmodel" "$out/model.img" "stub=$out/stub.bin" >/dev/null
"$out/mkafs" "$out/sys.img" 2048 installer 0x7 inferclient.elf "$out/aura_infer_el0.elf" >"$out/mkafs.log"

: >"$out/serial.log"
qemu-system-aarch64 -machine virt,highmem=off -cpu cortex-a53 -smp 1 -m 256M \
    -kernel "$out/kernel/kernel.bin" -nodefaults -display none -monitor none -nic none \
    -serial "file:$out/serial.log" -global virtio-mmio.force-legacy=false \
    -drive "file=$out/sys.img,if=none,format=raw,id=s0" -device virtio-blk-device,drive=s0 \
    -drive "file=$out/model.img,if=none,format=raw,readonly=on,id=m0" -device virtio-blk-device,drive=m0 \
    >"$out/qemu.log" 2>&1 &
qemu_pid=$!

for i in $(seq 1 120); do
    if grep -q 'aura_infer_el0: deterministic + broker PASS' "$out/serial.log" &&
        grep -q 'aura_infer_el0: model response PASS' "$out/serial.log" &&
        grep -q 'aura_infer_el0: S3 proposal rejected PASS' "$out/serial.log" &&
        grep -q 'aura_infer_el0: cancel + shed PASS' "$out/serial.log" &&
        grep -q 'aura_infer_el0: SYS_IPC roundtrip PASS' "$out/serial.log" &&
        grep -q 'object 0 as PRINCIPAL_INFER: terminated with exit 0: PASS' "$out/serial.log" &&
        grep -q 'denied: object 0 under an ordinary application identity: exit 4: PASS' "$out/serial.log" &&
        grep -q 'no leaks: every page is back and no process remains: PASS' "$out/serial.log" &&
        grep -q 'Boot complete' "$out/serial.log"; then
        echo "PASS: EL0 Aura inference service verified in QEMU (deterministic, model, S3 rejection, cancel/shed, zero leaks)"
        exit 0
    fi
    if grep -Eq 'SELFTEST FAILED|KERNEL PANIC' "$out/serial.log" ||
        ! kill -0 "$qemu_pid" 2>/dev/null; then break; fi
    sleep 0.25
done
tail -30 "$out/serial.log"
cat "$out/qemu.log"
echo "FAIL: expected EL0 Aura inference service markers" >&2
exit 1
