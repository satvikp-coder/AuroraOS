#!/usr/bin/env python3
"""Drive the production PIN boot lock with QMP and inspect its framebuffer."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import time
import zlib

from gfx_check import Qmp, read_ppm, wait_serial

READY = "shell: ready keyboards=1 pointers=1"
RECORD_OK = "shell: PIN restored; locked"
RECORD_INVALID = "shell: PIN record invalid; locked"
SCRIM = bytes((0x52, 0x5A, 0x66))
FIXTURE_PIN = "4062"


def fixture_count(image, fixture):
    # mkafs installs only pin.v1, so its live AuroraFS inode is the first one.
    # Use its block pointer: a COW overwrite leaves stale APIN bytes in free sectors.
    with image.open("rb") as disk:
        disk.seek(512)
        inode = disk.read(256)
        state, _, owner, perm, size, blocks, data_crc = struct.unpack_from("<7I", inode)
        block = struct.unpack_from("<I", inode, 60)[0]
        inode_crc = struct.unpack_from("<I", inode, 252)[0]
        if (state, owner, perm, size, blocks) != (0xA11CE5ED, 0x7F000003, 3, 96, 1):
            return None
        if not inode[28:60].startswith(b"pin.v1\0") or zlib.crc32(inode[:252]) != inode_crc:
            return None
        disk.seek(block * 512)
        record = disk.read(size)
    if (zlib.crc32(record) != data_crc or hashlib.sha256(record[:64]).digest() != record[64:]
            or record[:12] != fixture[:12] or record[16:64] != fixture[16:64]):
        return None
    return struct.unpack_from("<I", record, 12)[0]


def check(condition, message):
    if not condition:
        raise SystemExit(f"FAIL: {message}")
    print(f"PASS: {message}")


def until(predicate, timeout=15):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if predicate():
            return True
        time.sleep(0.2)
    return False


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("scenario", choices=("first", "threshold", "restart", "readonly", "corrupt"))
    args = parser.parse_args()
    prefix = args.directory / args.scenario
    deadline = time.time() + 180
    serial = prefix.with_suffix(".log")
    qmp = Qmp(str(prefix.with_suffix(".sock")), deadline)
    check(wait_serial(serial, READY, deadline), "production kernel reached the shell")
    boot = serial.read_text(encoding="latin-1").split(READY, 1)[0]
    expected = RECORD_INVALID if args.scenario == "corrupt" else RECORD_OK
    check(expected in boot, "record result precedes interactive input")

    def send(keys):
        events = [{"type": "key", "data": {"down": pressed, "key": {"type": "qcode", "data": key}}}
                  for key in keys for pressed in (True, False)]
        qmp.cmd("input-send-event", events=events)

    def tap(key):
        send((key,))
        time.sleep(0.25)

    def enter_pin(pin):
        send((*pin, "ret"))

    def screenshot():
        image = prefix.with_suffix(".ppm")
        qmp.cmd("screendump", filename=str(image), format="ppm")
        return read_ppm(image)

    def is_locked():
        width, height, pixels = screenshot()
        if (width, height) != (1024, 768):
            return False
        # Well outside the centered lock dialog, cursor and dock.
        i = 3 * (width * 350 + 30)
        return pixels[i:i + 3] == SCRIM

    def dialog_pixels():
        width, _, pixels = screenshot()
        return b"".join(pixels[3 * (width * y + 292):3 * (width * y + 732)]
                        for y in range(84, 345))

    check(until(is_locked), "boot draws the full-screen lock scrim")
    image = args.directory / "valid.img"
    fixture = (args.directory / "pin.bin").read_bytes()

    def count_is(expected):
        return fixture_count(image, fixture) == expected

    def wrong_to(expected):
        enter_pin("9999")
        check(until(lambda: count_is(expected)), f"wrong PIN commits retry count {expected}")
        check(is_locked(), "wrong PIN leaves the shell locked")

    if args.scenario == "corrupt":
        enter_pin(FIXTURE_PIN)
        tap("tab")
        check(is_locked(), "a corrupt record never accepts the fixture PIN")
    elif args.scenario == "first":
        check(count_is(0), "fixture begins with a zero retry count")
        for count in range(1, 5):
            wrong_to(count)
    elif args.scenario == "threshold":
        check(count_is(4), "same disk retains four wrong attempts after reboot")
        idle = dialog_pixels()
        (args.directory / "pin-ready.rgb").write_bytes(idle)
        for count in range(5, 9):
            wrong_to(count)
            check(until(lambda: dialog_pixels() != idle), "threshold enables the cooldown dialog")
            if count < 8:
                check(until(lambda: dialog_pixels() == idle, timeout=25), "guest cooldown expires")
        check(is_locked(), "reboot fixture retains the higher retry count while locked")
    elif args.scenario == "readonly":
        check(count_is(0), "read-only boot retains the reset count")
        idle = dialog_pixels()
        enter_pin(FIXTURE_PIN)
        check(until(lambda: dialog_pixels() != idle) and is_locked(),
              "even a correct PIN on read-only media leaves the shell locked")
        check(count_is(0), "read-only submission leaves the live credential unchanged")
    else:
        check(count_is(8), "boot restores the higher count from the same disk")
        idle = (args.directory / "pin-ready.rgb").read_bytes()
        check(dialog_pixels() != idle, "reboot starts with a cooldown dialog")
        enter_pin(FIXTURE_PIN)
        # The PIN field can briefly redraw masked digits while the cooldown is
        # active. Wait for the known empty, ready-to-enter-PIN dialog.
        check(until(lambda: dialog_pixels() == idle, timeout=25) and is_locked(),
              "reconstructed cooldown expires while the session stays locked")
        check(count_is(8), "correct PIN during cooldown did not reset the durable count")
        enter_pin(FIXTURE_PIN)
        check(until(lambda: count_is(0)) and until(lambda: not is_locked()),
              "correct PIN persists the reset before the lock clears")

        def focus():
            values = re.findall(r"shell: focus=(\w+)", serial.read_text(encoding="latin-1"))
            return values[-1] if values else None

        for _ in range(24):
            if focus() == "4":
                break
            tap("tab")
        check(focus() == "4", "keyboard focus can reach the Index dock control")
        tap("ret")
        check(until(lambda: "shell: screen=Index" in serial.read_text(encoding="latin-1")),
              "unlocked user can open Index")

    log = serial.read_text(encoding="latin-1")
    check("KERNEL PANIC" not in log and "SELFTEST FAILED" not in log, "no panic or self-test failure")


if __name__ == "__main__":
    main()
