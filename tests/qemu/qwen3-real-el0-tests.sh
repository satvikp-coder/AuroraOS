#!/bin/sh
# Opt-in native test. Supply an existing converted Qwen3-0.6B model.
set -eu
usage()
{
    echo "usage: $0 [--neon] [--svc-bridge] [--two-position | --three-position | --gen5 | --prompt TEXT EXPECTED_ID EXPECTED_ID] MODEL [tokenizer.json]" >&2
    exit 2
}
neon=0
svc_bridge=0
profile=Q3F_SINGLE_POSITION
prompt=
while [ "$#" -gt 0 ]; do
    case "$1" in
        --neon) neon=1; shift ;;
        --svc-bridge) svc_bridge=1; shift ;;
        --two-position) profile=Q3F_TWO_POSITION; shift ;;
        --three-position) profile=Q3F_THREE_POSITION; shift ;;
        --gen5) profile=Q3F_GEN5; shift ;;
        --prompt)
            [ "$#" -ge 4 ] && [ -n "$2" ] || usage
            profile=Q3F_TWO_POSITION
            prompt=$2
            id0=$3
            id1=$4
            for id in "$id0" "$id1"; do
                case "$id" in ''|*[!0-9]*) usage ;; esac
            done
            shift 4
            ;;
        --) shift; break ;;
        -*) usage ;;
        *) break ;;
    esac
done
[ "$#" -ge 1 ] && [ "$#" -le 2 ] || usage
verify_profile=$profile
if [ -n "$prompt" ]; then verify_profile=prefill; fi
model=$(realpath "$1")
[ -f "$model" ] || exit 2
root=$(CDPATH='' cd "$(dirname "$0")/../.." && pwd)
tokenizer=
if [ "$#" -eq 2 ]; then
    tokenizer=$(realpath "$2")
    [ -f "$tokenizer" ] || exit 2
fi
cd "$root"
work=$(mktemp -d /tmp/aurora-qwen-real.XXXXXX)
echo "Native model test artifacts: $work"

set --
if [ -n "$tokenizer" ]; then
    python3 tools/model/export_qwen3_pieces.py "$tokenizer" "$work/pieces.qtp"
    set -- -DQ3F_CHECK_PIECES
    if [ -n "$prompt" ]; then
        python3 tools/model/export_qwen3_merges.py "$tokenizer" "$work/merges.qtm"
        printf '%s' "$prompt" >"$work/prompt.txt"
        set -- "$@" -DQ3F_CHECK_PROMPT
    fi
fi
if [ "$neon" = 1 ]; then set -- "$@" -DQ3F_EL0_NEON; fi
cancel_test=${AURORA_QWEN_CANCEL_TEST:-0}
if [ "$cancel_test" = 1 ]; then
    [ -z "$tokenizer" ] || { echo "cancel fixture accepts only the model" >&2; exit 2; }
    set -- "$@" -DQ3F_CANCEL_TEST
fi
if [ "$svc_bridge" = 1 ]; then
    [ -n "$tokenizer" ] || { echo "--svc-bridge requires tokenizer.json" >&2; exit 2; }
    aarch64-linux-gnu-gcc -Os -ffunction-sections -fdata-sections "$@" -DAURORA_QWEN_SVC_BRIDGE -DAURA_CMD_COMPACT \
        -D"$profile" -ffreestanding -fno-builtin -fno-math-errno \
        -nostdlib -static -no-pie -Wall -Wextra -Werror -Wl,-T,tests/programs/user.ld \
        -Wl,-z,max-page-size=4096 -Wl,--gc-sections -Wl,--build-id=none -I kernel/include \
        -o "$work/inferclient.elf" tests/programs/qwen3-real-el0.c \
        kernel/ui/aura_cmd.c kernel/ui/broker_policy.c
    aarch64-linux-gnu-strip "$work/inferclient.elf"
    elf_bytes=$(wc -c < "$work/inferclient.elf")
    echo "Stripped inferclient.elf size: $elf_bytes bytes"
    [ "$elf_bytes" -le 24576 ] || { echo "ELF exceeds mkafs 24576-byte cap: $elf_bytes" >&2; exit 1; }
else
    aarch64-linux-gnu-gcc -O2 "$@" -D"$profile" -ffreestanding -fno-builtin -fno-math-errno \
        -nostdlib -static -no-pie -Wall -Wextra -Werror -Wl,-T,tests/programs/user.ld \
        -Wl,-z,max-page-size=4096 -Wl,--build-id=none -I kernel/include \
        -o "$work/inferclient.elf" tests/programs/qwen3-real-el0.c
fi
cc -O2 -I tests/tools/shim -I kernel/include -o "$work/mkafs" tests/tools/mkafs.c kernel/fs/afs.c
cc -O2 -I kernel/include -o "$work/mkmodel" tests/tools/mkmodel.c kernel/fs/modelstore.c kernel/crypto/sha256.c
set --
if [ "$profile" = Q3F_THREE_POSITION ]; then set -- -DQ3F_THREE_POSITION; fi
if [ "$profile" = Q3F_GEN5 ]; then set -- -DQ3F_GEN5; fi
cc -O2 "$@" -I kernel/include -o "$work/host" tests/kernel-host/qwen3_full_test.c -lm

if [ -n "$prompt" ]; then
    "$work/host" "$model" "$id0" "$id1" >"$work/host.log"
else
    "$work/host" "$model" 151643 >"$work/host.log"
fi
expected=$(sed -n 's/^qwen3_full: prefill [12] tokens .* first generated token=\([0-9][0-9]*\)$/\1/p' "$work/host.log")
[ -n "$expected" ] || { cat "$work/host.log"; exit 1; }

"$work/mkafs" "$work/system.img" 2048 installer 0x7 inferclient.elf "$work/inferclient.elf"
set -- "qwen3:1=$model"
if [ -n "$tokenizer" ]; then set -- "$@" "qwen3-pieces=$work/pieces.qtp"; fi
if [ -n "$prompt" ]; then
    set -- "$@" "qwen3-merges=$work/merges.qtm" "prompt=$work/prompt.txt"
fi
"$work/mkmodel" "$work/model.img" "$@"
long_test=0
budget=360
if [ "$profile" != Q3F_SINGLE_POSITION ]; then
    long_test=1
    budget=450
fi
AURORA_INFER_TEST=1 AURORA_INFER_LONG_TEST="$long_test" BUILD_DIR="$work/kernel" sh ./build.sh >"$work/build.log" 2>&1

log="$work/serial.log"
: >"$log"
start=$(date +%s)
qemu-system-aarch64 -machine virt,highmem=off -cpu cortex-a53 -smp 1 -m 256M \
    -kernel "$work/kernel/kernel.bin" -display none -nic none -monitor none \
    -serial "file:$log" -global virtio-mmio.force-legacy=false \
    -drive "file=$work/system.img,if=none,format=raw,id=sys" -device virtio-blk-device,drive=sys \
    -drive "file=$work/model.img,if=none,format=raw,readonly=on,id=model" -device virtio-blk-device,drive=model \
    >"$work/qemu.log" 2>&1 &
pid=$!
cleanup() { kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; }
trap cleanup EXIT
trap 'exit 130' INT TERM

deadline=$((start + budget))
while kill -0 "$pid" 2>/dev/null && [ "$(date +%s)" -lt "$deadline" ]; do
    if grep -Eq 'Boot complete|KERNEL PANIC|SELFTEST FAILED' "$log"; then break; fi
    sleep 1
done
tail -25 "$log"
grep -q 'Boot complete' "$log"
if [ "$neon" = 1 ]; then grep -q 'qwen-real: NEON row-dot smoke passed' "$log"; fi
grep -q 'qwen-real: verified 28-layer model index' "$log"
if [ "$cancel_test" = 1 ]; then
    grep -q 'qwen-real: cancelled vocabulary scan published no result' "$log"
    grep -Eq 'object 0 as PRINCIPAL_INFER: terminated with exit 0: PASS' "$log"
    grep -Eq 'no leaks: every page is back and no process remains: PASS' "$log"
    section=$(sed -n '/qwen-real: verified 28-layer model index/,$p' "$log")
    ! printf '%s\n' "$section" | grep -Eq 'qwen-real: next token|FAULT at EL0' || exit 1
    echo 'PASS: real model EL0 cancellation published no token or logit and reclaimed resources'
    exit 0
fi
grep -Eq "qwen-real: next token $expected[[:space:]]*$" "$log"
python3 - "$work/host.log" "$log" "$verify_profile" <<'PY_LOGIT'
import math
from pathlib import Path
import re
import struct
import sys

host = float(re.search(r"first logit=([^\s]+)", Path(sys.argv[1]).read_text()).group(1))
bits = int(re.search(r"qwen-real: logit bits (\d+)", Path(sys.argv[2]).read_text()).group(1))
guest, = struct.unpack("<f", struct.pack("<I", bits))
print(f"Selected-token logit: host {host:.8g}, EL0 {guest:.8g}, absolute difference {abs(host - guest):.3g}")
if not math.isclose(host, guest, rel_tol=1e-4, abs_tol=1e-4):
    raise SystemExit("EL0 logit differs from the host runtime")
positions = {"Q3F_SINGLE_POSITION": (), "prefill": (), "Q3F_TWO_POSITION": ("second",),
             "Q3F_THREE_POSITION": ("second", "third"), "Q3F_GEN5": ("second", "third")}
for label in positions[sys.argv[3]]:
    host_result = re.search(rf"{label} token=(\d+) logit=(\S+)", Path(sys.argv[1]).read_text())
    serial = Path(sys.argv[2]).read_text()
    guest_token = re.search(rf"qwen-real: {label} token (\d+)", serial)
    guest_bits = re.search(rf"qwen-real: {label} logit bits (\d+)", serial)
    if not (host_result and guest_token and guest_bits):
        raise SystemExit("missing later-position results")
    guest_logit, = struct.unpack("<f", struct.pack("<I", int(guest_bits[1])))
    tol_rel = 5e-4 if sys.argv[3] == "Q3F_GEN5" else 1e-4
    tol_abs = 5e-3 if sys.argv[3] == "Q3F_GEN5" else 1e-4
    if guest_token[1] != host_result[1] or not math.isclose(
            guest_logit, float(host_result[2]), rel_tol=tol_rel, abs_tol=tol_abs):
        raise SystemExit(f"{label} position differs: host {host_result.groups()}, EL0 {guest_token[1]}, {guest_logit}")
    print(f"{label} position matched: token {guest_token[1]}, selected logit {guest_logit:.8g}")
PY_LOGIT
if [ -n "$tokenizer" ]; then
    python3 - "$work/pieces.qtp" "$log" "$expected" "$verify_profile" "$work/host.log" <<'PY_PIECE'
from pathlib import Path
import re
import struct
import sys

table = Path(sys.argv[1]).read_bytes()
log = Path(sys.argv[2]).read_text()
tokens = [int(sys.argv[3])]
if sys.argv[4] != "Q3F_SINGLE_POSITION":
    host = Path(sys.argv[5]).read_text()
    tokens.append(int(re.search(r"second token=(\d+)", host).group(1)))
count, = struct.unpack_from("<I", table, 8)
if sys.argv[4] in ("Q3F_THREE_POSITION", "Q3F_GEN5"):
    tokens.append(int(re.search(r"third token=(\d+)", host).group(1)))
if sys.argv[4] == "Q3F_GEN5":
    for step in (3, 4):
        m = re.search(rf"step={step} token=(\d+)", host)
        if m: tokens.append(int(m.group(1)))
pool = 12 + 4 * (count + 1)
seen = re.findall(
    r"qwen-real: piece token (\d+)\n.*?qwen-real: piece bytes (\d+)\n"
    r".*?qwen-real: piece special (\d+)\n.*?qwen-real: piece hash (\d+)",
    log,
)
expected = []
pieces = []
for token in tokens:
    if not 0 <= token < count:
        raise SystemExit("generated token has no published tokenizer piece")
    start, end = struct.unpack_from("<II", table, 12 + 4 * token)
    piece = table[pool + (start & 0x7FFFFFFF):pool + (end & 0x7FFFFFFF)]
    checksum = 2166136261
    for byte in piece:
        checksum = ((checksum ^ byte) * 16777619) & 0xFFFFFFFF
    expected.append(tuple(str(value) for value in (token, len(piece), start >> 31, checksum)))
    pieces.append(piece)
if seen != expected:
    raise SystemExit(f"EL0 tokenizer piece mismatch: {seen!r} vs {expected!r}")
print(f"EL0 decoded published tokenizer pieces for {tokens}: {b''.join(pieces)!r}")
PY_PIECE
fi
if [ -n "$prompt" ]; then
    actual=$(sed -n 's/^.*qwen-real: prompt token \([0-9][0-9]*\)[[:space:]]*$/\1/p' "$log")
    expected_ids=$(printf '%s\n%s' "$id0" "$id1")
    [ "$actual" = "$expected_ids" ] || { echo "EL0 prompt token sequence differs from reference"; exit 1; }
    printf 'EL0 prompt token IDs matched trusted input: %s %s\n' "$id0" "$id1"
fi
if [ "$svc_bridge" = 1 ]; then
    grep -q 'qwen-real: svc-bridge deterministic + broker PASS' "$log"
    grep -q 'qwen-real: svc-bridge model text PASS' "$log"
    grep -q 'qwen-real: svc-bridge S3 rejected PASS' "$log"
    grep -q 'qwen-real: svc-bridge shed PASS' "$log"
    echo 'PASS: real Qwen3-0.6B EL0 -> aura_infer_svc + Action Broker + SYS_IPC bridge verified'
fi
grep -Eq 'object 0 as PRINCIPAL_INFER: terminated with exit 0: PASS' "$log"
grep -Eq 'no leaks: every page is back and no process remains: PASS' "$log"
section=$(sed -n '/\[infer-test\] setup/,$p' "$log")
if printf '%s\n' "$section" | grep -Eq 'FAULT at EL0|KERNEL PANIC|SELFTEST FAILED'; then exit 1; fi
printf 'PASS: real model EL0 next token %s matched the full host runtime; QEMU boot and inference %ss\n' \
    "$expected" "$(($(date +%s) - start))"
