#!/usr/bin/env python3
"""Run a validation command while monitoring CPU temperature and build storage."""

import argparse
import os
from pathlib import Path
import signal
import subprocess
import time


def cpu_temperature() -> int:
    for sensor in Path("/sys/class/hwmon").glob("hwmon*"):
        if (sensor / "name").read_text().strip() == "k10temp":
            for label in sensor.glob("temp*_label"):
                if label.read_text().strip() == "Tctl":
                    value = int(label.with_name(label.name.replace("_label", "_input")).read_text())
                    if 0 < value < 150_000:
                        return value
    raise RuntimeError("readable k10temp Tctl is required")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command:
        parser.error("provide a command")
    if cpu_temperature() >= 90_000:
        raise RuntimeError("CPU is already at or above 90 C")
    process = subprocess.Popen(command, start_new_session=True)
    peak = 0
    next_storage = 0.0
    try:
        while process.poll() is None:
            temperature = cpu_temperature()
            peak = max(peak, temperature)
            if temperature >= 90_000:
                raise RuntimeError("CPU reached 90 C")
            if time.monotonic() >= next_storage:
                size = int(subprocess.check_output(["du", "-sb", "build"]).split()[0])
                if size >= 50 * 1024**3:
                    raise RuntimeError("build storage reached 50 GiB")
                next_storage = time.monotonic() + 30
            time.sleep(1)
        return process.returncode
    finally:
        print(f"thermal guard peak: {peak / 1000:.3f} C", flush=True)
        if process.poll() is None:
            try:
                os.killpg(process.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()


def stop(signum, _frame) -> None:
    raise SystemExit(128 + signum)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, stop)
    raise SystemExit(main())
