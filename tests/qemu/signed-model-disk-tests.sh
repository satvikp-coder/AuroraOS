#!/bin/sh
# Check the kernel's modelvol_check() path over real virtio-blk disk images.
# No production key or policy is installed. The normal v1 model tests stay separate.
set -eu
cd "$(dirname "$0")/../.."
case "${1-}" in ""|--build-only) ;; *) echo "usage: $0 [--build-only]" >&2; exit 2;; esac
work=$(mktemp -d)
pid=
cleanup() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; fi
    rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
python3 -B tests/qemu/signed-volume/fixture.py "$work" --disks
if AURORA_PRODUCTION=1 AURORA_MODEL_TEST=1 AURORA_MODEL_TEST_ROOT="$work/model_test_root.h" \
    BUILD_DIR="$work/prohibited" sh build.sh >"$work/guard.log" 2>&1; then
    echo "production build accepted a fixture root" >&2; exit 1
fi
grep -q 'requires a non-production model-test build' "$work/guard.log"
AURORA_MODEL_TEST=1 AURORA_MODEL_TEST_ROOT="$work/model_test_root.h" BUILD_DIR="$work/kernel" \
    sh build.sh >"$work/build.log" 2>&1 || { cat "$work/build.log"; exit 1; }
if [ "${1-}" = --build-only ]; then echo 'signed disk fixtures and test kernel built'; exit 0; fi
truncate -s 1M "$work/system.img"
boot() {
    name=$1
    expected=$2
    log="$work/$name.log"
    : >"$log"
    qemu-system-aarch64 -machine virt,highmem=off -cpu cortex-a53 -m 256M -nographic -nic none \
        -serial "file:$log" -monitor none -kernel "$work/kernel/kernel.bin" \
        -global virtio-mmio.force-legacy=false -drive "file=$work/system.img,if=none,id=sys,format=raw" \
        -device virtio-blk-device,drive=sys -drive "file=$work/$name.img,if=none,id=model,format=raw,readonly=on" \
        -device virtio-blk-device,drive=model &
    pid=$!
    for i in $(seq 1 240); do
        grep -Eq '^\[model\]|KERNEL PANIC|SELFTEST FAILED' "$log" && break
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.25
    done
    kill "$pid" 2>/dev/null || :
    wait "$pid" 2>/dev/null || :
    pid=
    tr -d '\r' < "$log" | grep -Fx "$expected" || { tail -50 "$log"; exit 1; }
}
boot trusted '[model] volume valid: 1 objects'
boot unknown '[model] volume INVALID: signature authentication failed'
boot unsigned '[model] volume INVALID: signature authentication failed'
boot damaged '[model] volume INVALID: object digest mismatch'
echo 'signed disks: four kernel model-volume policy cases passed'
