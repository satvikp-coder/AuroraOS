#!/bin/sh
# Opt-in production QEMU test using disposable disks and a synthetic PIN.
set -eu
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
cd "$ROOT"
mkdir -p build
OUT=$(mktemp -d "$ROOT/build/pin-boot.XXXXXX")
echo "PIN boot artifacts: $OUT"

QPID=
stop_qemu() {
    if [ -n "$QPID" ]; then
        kill "$QPID" 2>/dev/null || :
        wait "$QPID" 2>/dev/null || :
        QPID=
    fi
}
trap stop_qemu EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

env -i PATH="$PATH" AURORA_PRODUCTION=1 BUILD_DIR="$OUT/kernel" sh ./build.sh
cc -std=c11 -Wall -Wextra -Werror -O1 -I tests/tools/shim -I kernel/include \
    -o "$OUT/mkafs" tests/tools/mkafs.c kernel/fs/afs.c

python3 - "$OUT" <<'PY'
import hashlib
from pathlib import Path
import struct
import sys

out = Path(sys.argv[1])
salt = bytes(range(16))
digest = hashlib.pbkdf2_hmac("sha256", b"4062", b"AURORA-PIN-V1" + salt, 10000)
body = b"APIN" + struct.pack("<III", 1, 10000, 0) + salt + digest
valid = body + hashlib.sha256(body).digest()
(out / "pin.bin").write_bytes(valid)
(out / "bad-pin.bin").write_bytes(valid[:-1] + bytes([valid[-1] ^ 1]))
PY

"$OUT/mkafs" "$OUT/valid.img" 2048 0x7F000003 3 pin.v1 "$OUT/pin.bin"
"$OUT/mkafs" "$OUT/corrupt.img" 2048 0x7F000003 3 pin.v1 "$OUT/bad-pin.bin"

boot() {
    scenario=$1
    image=$2
    drive_options=${3:-}
    qemu-system-aarch64 -machine virt,highmem=off -cpu cortex-a53 -smp 1 -m 256M \
        -kernel "$OUT/kernel/kernel.bin" -display none -monitor none -serial "file:$OUT/$scenario.log" \
        -qmp "unix:$OUT/$scenario.sock,server=on,wait=off" \
        -global virtio-mmio.force-legacy=false -device ramfb \
        -device virtio-keyboard-device -device virtio-tablet-device \
        -drive "file=$OUT/$image,if=none,format=raw,id=d0$drive_options" -device virtio-blk-device,drive=d0 &
    QPID=$!
    python3 "$SCRIPT_DIR/pin_boot_check.py" "$OUT" "$scenario"
    stop_qemu
}

boot first valid.img
boot threshold valid.img
boot restart valid.img
boot readonly valid.img ",readonly=on"
boot corrupt corrupt.img
echo "pin-boot-tests: 5 scenarios passed"
