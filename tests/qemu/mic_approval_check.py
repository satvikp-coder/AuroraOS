"""Drive decisions only after the compositor presents each microphone prompt."""

from pathlib import Path
import re
import sys
import time

from gfx_check import Qmp, wait_serial


def main():
    artifacts = Path(sys.argv[1])
    serial = artifacts / "serial.log"
    deadline = time.time() + 240
    qmp = Qmp(str(artifacts / "control.sock"), deadline)

    def wait(message):
        if not wait_serial(serial, message, deadline):
            raise RuntimeError(f"guest did not report {message!r}; see {serial}")

    def tap(key):
        events = [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": key}}}
                  for down in (True, False)]
        qmp.cmd("input-send-event", events=events)

    wait("mic fixture presented 1")
    tap("esc")
    wait("mic first denied")
    wait("mic fixture presented 2")
    tap("tab")
    tap("ret")
    wait("mic one-shot allow")
    wait("mic fixture presented 3")
    tap("tab")
    tap("ret")
    wait("mic exiting with unconsumed allow")
    wait("mic fixture presented 4")
    tap("esc")
    wait("mic replacement denied")
    log = serial.read_text(errors="replace")
    instances = re.findall(r"mic fixture instance pid=(\d+) gen=(\d+)", log)
    if len(instances) != 2 or instances[0][0] != instances[1][0] or instances[0][1] == instances[1][1]:
        raise RuntimeError(f"expected reused PID with distinct generations, got {instances}")
    if any(marker in log for marker in ("KERNEL PANIC", "SELFTEST FAILED", "mic fixture failed",
                                        "mic fixture signal failed", "mic fixture launch failed")):
        raise RuntimeError(f"guest reported a failure; see {serial}")
    print(f"mic approval passed for PID {instances[0][0]}, generations {instances[0][1]} and {instances[1][1]}")


if __name__ == "__main__":
    main()
