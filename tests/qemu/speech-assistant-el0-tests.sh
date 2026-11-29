#!/bin/sh
# Opt-in native EL0 Speech Assistant end-to-end test:
# Provisions speech_assistant_el0.elf as rxreader.elf on AuroraFS, boots
# AURORA_SND_RX_APP_TEST=1 with a private PulseAudio FIFO source streaming
# silence followed by a 500 Hz square-wave speech cue, and verifies:
#   1. Silence frames stop at VAD (SA_SILENCE)
#   2. Captured PCM16 speech frame matches SKW_CMD_HOME -> AK_HOME -> "Home" TTS
#   3. Replay nonce is denied fail-closed with "Denied" TTS
#   4. Clean exit 0, indicator cleared, capture revoked and drained
set -eu
ROOT=$(CDPATH='' cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
if [ "$#" -eq 0 ]; then
    sh tests/tools/pulse-capture-fixture.sh sh "$ROOT/tests/qemu/speech-assistant-el0-tests.sh" private-fixture
    exit
fi
[ "$#" -eq 1 ] && [ "$1" = private-fixture ] && [ -p "${AURORA_PCM_FIFO:-}" ]
[ "$PULSE_SERVER" = "unix:${AURORA_PCM_FIFO%/*}/native" ]

out=$(mktemp -d /tmp/aurora-speech-el0.XXXXXX)
echo "EL0 speech assistant artifacts: $out"
feed_pid=
qemu_pid=
cleanup()
{
    if [ -n "$feed_pid" ]; then kill "$feed_pid" 2>/dev/null || :; wait "$feed_pid" 2>/dev/null || :; fi
    if [ -n "$qemu_pid" ]; then kill "$qemu_pid" 2>/dev/null || :; wait "$qemu_pid" 2>/dev/null || :; fi
    rm -rf -- "$out"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM

AURORA_SND_RX_APP_TEST=1 BUILD_DIR="$out/kernel" sh ./build.sh >"$out/build.log" 2>&1 ||
    { tail -30 "$out/build.log"; exit 1; }

CC="${CROSS_COMPILE:-aarch64-linux-gnu-}gcc"
PF="-Os -ffunction-sections -fdata-sections -ffreestanding -fno-builtin -nostdlib -static -no-pie -fno-pic -fno-pie -mgeneral-regs-only -fno-stack-protector -Wall -Wextra -Werror -Wl,-T,tests/programs/user.ld -Wl,-z,noexecstack -Wl,-z,max-page-size=4096 -Wl,--gc-sections -Wl,--build-id=none"
$CC $PF -I kernel/include -o "$out/speech_assistant_el0.elf" \
    tests/programs/speech_assistant_el0.c \
    kernel/proc/audio_vad.c \
    kernel/ui/aura_cmd.c \
    kernel/ui/broker_policy.c
cc -std=c11 -Wall -Wextra -O1 -I tests/tools/shim -I kernel/include -o "$out/mkafs" tests/tools/mkafs.c kernel/fs/afs.c
"$out/mkafs" "$out/sys.img" 2048 installer 0x7 rxreader.elf "$out/speech_assistant_el0.elf" >"$out/mkafs.log"

: >"$out/serial.log"
timeout 90 python3 - "$AURORA_PCM_FIFO" "$out/serial.log" <<'PY' >"$out/fixture-feed.log" 2>&1 &
from pathlib import Path
import struct, subprocess, sys, time

serial = Path(sys.argv[2])
for _ in range(400):
    if b"sound capture input started" in serial.read_bytes() and subprocess.check_output(
        ["pactl", "list", "short", "source-outputs"]
    ).strip():
        break
    time.sleep(0.1)
else:
    raise SystemExit("Guest START or QEMU input connection did not appear")

silence = struct.pack("<h", 0) * 320
home_wave = b"".join(struct.pack("<h", 3000 if ((i // 16) % 2 == 0) else -3000) for i in range(320))
try:
    with open(sys.argv[1], "wb", buffering=0) as pipe:
        for i in range(300):
            frame = silence if i < 15 else home_wave
            if pipe.write(frame) != len(frame):
                raise SystemExit("short fixture write")
            time.sleep(0.020)
except BrokenPipeError:
    pass
PY
feed_pid=$!

qemu-system-aarch64 -machine virt,highmem=off -cpu cortex-a53 -smp 1 -m 256M \
    -kernel "$out/kernel/kernel.bin" -nodefaults -display none -monitor none -nic none \
    -serial "file:$out/serial.log" -global virtio-mmio.force-legacy=false \
    -drive "file=$out/sys.img,if=none,format=raw,id=s0" -device virtio-blk-device,drive=s0 \
    -audiodev "pa,id=fixture,server=$PULSE_SERVER,in.name=aurora_fixture,out.name=aurora_silence,in.mixing-engine=off,in.fixed-settings=off,in.latency=20000" \
    -device ramfb -device virtio-sound-device,audiodev=fixture,streams=2 >"$out/qemu.log" 2>&1 &
qemu_pid=$!

for i in $(seq 1 240); do
    if grep -q 'speech_el0: matched open home -> Home' "$out/serial.log" &&
        grep -q 'speech_el0: replay denied -> Denied' "$out/serial.log" &&
        grep -q 'speech_el0: silence frames ' "$out/serial.log" &&
        grep -q 'sound capture exit revoked EL0 owner' "$out/serial.log" &&
        grep -q 'sound capture EL0 self-test passed' "$out/serial.log" &&
        grep -q 'Boot complete' "$out/serial.log"; then
        echo "PASS: EL0 speech assistant captured PCM, gated silence, matched Home, denied replay, and exited cleanly"
        exit 0
    fi
    if grep -Eq 'SELFTEST FAILED|KERNEL PANIC|speech_el0: .*error|speech_el0: .*failed|speech_el0: missing|speech_el0: unexpected|speech_el0: replay was not' "$out/serial.log" ||
        ! kill -0 "$qemu_pid" 2>/dev/null; then break; fi
    sleep 0.25
done
tail -25 "$out/serial.log"
cat "$out/qemu.log" "$out/fixture-feed.log"
echo "FAIL: expected EL0 speech assistant markers and completed boot" >&2
exit 1
