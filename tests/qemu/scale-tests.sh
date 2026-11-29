#!/bin/sh
# tests/qemu/scale-tests.sh - native text scaling and high contrast on the REAL shell under QEMU. Seven boots (sequential, one QEMU at a time):
# 200, 200 high contrast, 75, 150 high contrast, 125, 175 high contrast and 100 high contrast (all six scales, both contrast modes where listed). Each is driven by real QMP key and pointer events and checked on
# screendump pixels (scale_check.py). The appearance is selected by the test-only build flags AURORA_SHELL_TEXT_PCT / AURORA_SHELL_CONTRAST because
# no screen changes it yet; the shipped kernel starts at 100 percent, standard contrast. TCG only: no claim about real hardware.
# Usage: ./tests/qemu/scale-tests.sh
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
cd "$ROOT" || exit 1
OUT="$ROOT/build/scale-tests"; rm -rf "$OUT"; mkdir -p "$OUT"
FAILS=0; PASSES=0
ok()  { PASSES=$((PASSES + 1)); echo "  PASS: $1"; }
bad() { FAILS=$((FAILS + 1));   echo "  FAIL: $1"; }
QPID=""
stop_qemu() { if [ -n "$QPID" ]; then kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; QPID=""; fi; }
trap stop_qemu EXIT
trap 'stop_qemu; exit 130' INT TERM
LEG="-global virtio-mmio.force-legacy=false"
set -- 200_0 200_1 75_0 150_1 125_0 175_1 100_1
build_start=$(date +%s)
if ! AURORA_SHELL_TEXT_PCT= AURORA_SHELL_CONTRAST= BUILD_DIR="$OUT/kernels" \
    ./build.sh --scale-variants "$@" >"$OUT/build.log" 2>&1; then
    bad "scale variant build failed (see $OUT/build.log)"
    tail -20 "$OUT/build.log"
    exit 1
fi
echo "TIMING scale variant builds=$(($(date +%s) - build_start))s"

run_variant() {   # PCT_CONTRAST
    pct=${1%_*}; hc=${1##*_}; name="v$1"
    echo "== text scale $pct percent, high contrast $hc =="
    run_start=$(date +%s)
    L="$OUT/$name.log"; : > "$L"; rm -f "$OUT/$name.sock"
    qemu-system-aarch64 -machine virt,highmem=off -cpu cortex-a53 -smp 1 -m 256M -kernel "$OUT/kernels/$name/kernel.bin" \
        -display none -serial file:"$L" -monitor none -qmp unix:"$OUT/$name.sock",server=on,wait=off \
        -device ramfb $LEG -device virtio-keyboard-device -device virtio-tablet-device &
    QPID=$!
    python3 "$SCRIPT_DIR/scale_check.py" --qmp "$OUT/$name.sock" --serial "$L" --tmp "$OUT" --pct "$pct" --contrast "$hc" --timeout 420 > "$OUT/$name.check.log" 2>&1
    rc=$?
    echo "TIMING $name qemu_and_checker=$(($(date +%s) - run_start))s"
    cat "$OUT/$name.check.log"
    if [ "$rc" -eq 0 ]; then ok "$pct percent contrast $hc: all checks passed"; else bad "$pct percent contrast $hc: checks failed (see $OUT/$name.check.log)"; fi
    stop_qemu
}
for variant in "$@"; do run_variant "$variant"; done
echo "scale-tests: $PASSES passed, $FAILS failed"
[ "$FAILS" -eq 0 ]
