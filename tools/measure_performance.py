#!/usr/bin/env python3
"""Measure startup and idle resources for a built Orbit executable."""

import argparse
import os
from pathlib import Path
import select
import subprocess
import time


def launch(executable: str, platform: str) -> tuple[float, subprocess.Popen[str]]:
    environment = os.environ.copy()
    environment["QT_QPA_PLATFORM"] = platform
    started = time.perf_counter()
    process = subprocess.Popen([executable], env=environment, stdout=subprocess.DEVNULL,
                               stderr=subprocess.PIPE, text=True)
    assert process.stderr is not None
    while True:
        if not select.select([process.stderr], [], [], 20)[0]:
            process.terminate()
            process.wait(timeout=5)
            raise RuntimeError("Orbit did not become ready within 20 seconds")
        line = process.stderr.readline()
        if "ORBIT_READY" in line:
            return (time.perf_counter() - started) * 1000, process
        if process.poll() is not None:
            raise RuntimeError(f"Orbit exited before ready ({process.returncode})")


def memory(pid: int) -> tuple[int, int]:
    values = {}
    for line in Path(f"/proc/{pid}/smaps_rollup").read_text().splitlines():
        key, _, rest = line.partition(":")
        if key in {"Rss", "Pss"}:
            values[key] = int(rest.split()[0])
    return values["Rss"], values["Pss"]


def thread_count(pid: int) -> int:
    for line in Path(f"/proc/{pid}/status").read_text().splitlines():
        if line.startswith("Threads:"):
            return int(line.split()[1])
    raise RuntimeError(f"thread count unavailable for process {pid}")


def cpu_ticks(pid: int) -> int:
    fields = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
    return int(fields[11]) + int(fields[12])


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("--platform", choices=("wayland", "offscreen"), default="wayland")
    parser.add_argument("--settle-seconds", type=float, default=5)
    parser.add_argument("--sample-seconds", type=float, default=10)
    arguments = parser.parse_args()
    executable = str(Path(arguments.executable).resolve())

    starts = []
    for _ in range(6):
        latency, process = launch(executable, arguments.platform)
        starts.append(latency)
        if len(starts) == 1:
            time.sleep(arguments.settle_seconds)
            rss, pss = memory(process.pid)
            threads = thread_count(process.pid)
            before = cpu_ticks(process.pid)
            time.sleep(arguments.sample_seconds)
            after = cpu_ticks(process.pid)
            clock_ticks = os.sysconf("SC_CLK_TCK")
            idle_cpu = (after - before) / clock_ticks / arguments.sample_seconds * 100
        process.terminate()
        process.wait(timeout=5)

    print(f"Qt platform: {arguments.platform}")
    print(f"Startup first (ms): {starts[0]:.1f}")
    print("Startup warm (ms): " + ", ".join(f"{value:.1f}" for value in starts[1:]))
    print(f"Idle RSS/PSS (MiB): {rss / 1024:.2f}/{pss / 1024:.2f}")
    print(f"Idle threads: {threads}")
    print(f"Idle CPU (% of one core): {idle_cpu:.3f}")
    print(f"Executable size (bytes): {Path(executable).stat().st_size}")
    print("Runtime dependencies:")
    subprocess.run(["ldd", executable], check=False)


if __name__ == "__main__":
    main()
