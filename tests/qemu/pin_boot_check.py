#!/usr/bin/env python3
"""Drive the production PIN boot lock with QMP and inspect its framebuffer."""
import argparse
from pathlib import Path
import re
import time

from gfx_check import Qmp, read_ppm, wait_serial

READY = "shell: ready keyboards=1 pointers=1"
RECORD_OK = "shell: PIN restored; locked"
RECORD_INVALID = "shell: PIN record invalid; locked"
SCRIM = bytes((0x52, 0x5A, 0x66))
FIXTURE_PIN = "4062"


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
    parser.add_argument("scenario", choices=("first", "restart", "corrupt"))
    args = parser.parse_args()
    prefix = args.directory / args.scenario
    deadline = time.time() + 180
    serial = prefix.with_suffix(".log")
    qmp = Qmp(str(prefix.with_suffix(".sock")), deadline)
    check(wait_serial(serial, READY, deadline), "production kernel reached the shell")
    boot = serial.read_text(encoding="latin-1").split(READY, 1)[0]
    expected = RECORD_INVALID if args.scenario == "corrupt" else RECORD_OK
    check(expected in boot, "record result precedes interactive input")

    def tap(key):
        events = [{"type": "key", "data": {"down": pressed, "key": {"type": "qcode", "data": key}}}
                  for pressed in (True, False)]
        qmp.cmd("input-send-event", events=events)
        time.sleep(0.25)

    def enter_pin(pin):
        for key in pin:
            tap(key)
        tap("ret")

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
    if args.scenario == "corrupt":
        enter_pin(FIXTURE_PIN)
        check(is_locked(), "a corrupt record never accepts the fixture PIN")
    else:
        before = dialog_pixels()
        enter_pin("9999")
        check(until(lambda: dialog_pixels() != before) and is_locked(),
              "wrong PIN changes the dialog and leaves the shell locked")
        enter_pin(FIXTURE_PIN)
        check(until(lambda: not is_locked()), "correct PIN removes the lock scrim")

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
