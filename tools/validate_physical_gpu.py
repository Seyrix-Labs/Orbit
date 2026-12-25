#!/usr/bin/env python3
"""Measure the Release application on the authorized, current Wayland session."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
import time

from tools.measure_full_application import Probe, cpu_ticks, memory_snapshot
from tools.measure_performance import launch


def check_campaign():
    for comm in Path("/proc").glob("[0-9]*/comm"):
        try:
            name = comm.read_text().strip()
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue
        if name.startswith(("qemu-system", "qemu-kvm")):
            raise RuntimeError("QEMU is active; defer timing measurements")


def settle(seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        check_campaign()
        time.sleep(min(1, max(0, end - time.monotonic())))


def idle(pid, seconds=10):
    settle(3)
    before = cpu_ticks(pid)
    initial = memory_snapshot(pid)
    start = time.monotonic()
    settle(seconds)
    elapsed = time.monotonic() - start
    return {"seconds": elapsed, "cpu_percent_one_core": (cpu_ticks(pid) - before) /
            os.sysconf("SC_CLK_TCK") / elapsed * 100,
            "initial_kib": initial, "final_kib": memory_snapshot(pid)}


def pacing(samples):
    if len(samples) < 2:
        raise AssertionError("insufficient frame samples")
    ordered = sorted(samples)
    return {"intervals_ms": samples, "median_ms": statistics.median(samples),
            "p95_ms": ordered[min(len(ordered) - 1, int(len(ordered) * .95))],
            "max_ms": max(samples)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("fixtures", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    check_campaign()
    if os.environ.get("XDG_SESSION_TYPE") != "wayland" or not os.environ.get("WAYLAND_DISPLAY"):
        raise RuntimeError("a live Wayland session is required")
    exe = args.executable.resolve()
    fixtures = {n: args.fixtures.resolve() / f"n{n}" for n in (0, 1, 1000, 10000, 100000)}
    for count, path in fixtures.items():
        if sum(1 for _ in path.iterdir()) != count:
            raise AssertionError(f"invalid fixture {path}")

    # Clear child-only rendering overrides so a software or isolated driver cannot be selected.
    env = os.environ.copy()
    for key in ("QT_QUICK_BACKEND", "QT_OPENGL", "LIBGL_ALWAYS_SOFTWARE", "MESA_LOADER_DRIVER_OVERRIDE",
                "LD_LIBRARY_PATH", "VK_ICD_FILENAMES", "VK_DRIVER_FILES", "ORBIT_VALIDATION_TRACE",
                "QSG_RENDER_LOOP", "QT_QPA_PLATFORMTHEME"):
        env.pop(key, None)
    env.update(QT_QPA_PLATFORM="wayland", QSG_RHI_BACKEND="opengl")
    result = {"session": "native Wayland", "backend": "OpenGL", "normal_starts_ms": []}
    # The launch helper inherits the same environment as the probe.
    os.environ.clear()
    os.environ.update(env)
    for i in range(6):
        check_campaign()
        latency, process = launch(str(exe), "wayland")
        try:
            result["normal_starts_ms"].append(latency)
            if i == 0:
                result["normal_idle"] = idle(process.pid)
        finally:
            process.terminate()
            process.wait(timeout=5)
    check_campaign()
    probe = Probe(exe, env)
    try:
        probe.wait(lambda e: e["state"] == "ready")
        result["probe_idle"] = idle(probe.process.pid)
        result["navigation"] = []
        for count in (1000, 10000, 100000):
            check_campaign()
            first, ready = probe.navigate(fixtures[count], count)
            result["navigation"].append({"entries": count, "first_batch_ms": first, "ready_ms": ready,
                                         "memory_kib": memory_snapshot(probe.process.pid)})
        if "RTX 5070 Ti" not in probe.renderer:
            raise AssertionError(f"physical GPU not confirmed: {probe.renderer!r}")
        result["renderer"] = probe.renderer
        for command in ("SCROLL", "RESIZE"):
            check_campaign()
            probe.command(command)
            event = probe.wait(lambda e: e["event"] == command.lower() + "-complete", 30)
            result[command.lower()] = {**pacing(probe.timings[command.lower()]),
                                      "render_thread": event["renderThread"], "graphics_api": event["graphicsApi"]}
            if event["graphicsApi"] != 3:
                raise AssertionError(f"unexpected graphics API: {event}")
            if command == "SCROLL":
                if event["scrollDistance"] <= 0:
                    raise AssertionError("scroll did not move the view")
                result["scroll"]["max_offset_px"] = event["scrollDistance"]
            if command == "RESIZE" and (event["resizeCount"] != 40 or event["resizeFrames"] < 2):
                raise AssertionError(f"resize failed: {event}")
            if command == "RESIZE":
                result["resize"].update(requests=event["resizeCount"], observed_sizes=event["observedResizeSizes"])
        probe.command("NAV " + str(fixtures[100000]))
        probe.command("NAV " + str(fixtures[1]))
        ready = probe.wait(lambda e: e["state"] == "ready" and e["path"] == str(fixtures[1]))
        if ready["rows"] != 1 or ready["displayedRows"] != 1:
            raise AssertionError(f"cancellation failed: {ready}")
        probe.navigate(fixtures[0], 0)
        settle(30)
        result["recovered"] = {"memory_kib": memory_snapshot(probe.process.pid),
                               "live_generations": probe.events[-1]["liveGenerationCount"],
                               "mapped_bytes": probe.events[-1]["liveGenerationMappedBytes"]}
        if result["recovered"]["live_generations"] or result["recovered"]["mapped_bytes"]:
            raise AssertionError("directory generations retained")
        active = probe.command("NAV " + str(fixtures[100000]))
        if active["state"] != "loading":
            raise AssertionError(f"shutdown did not overlap active work: {active}")
        probe.finish()
        result["active_shutdown"] = "clean exit"
    finally:
        if probe.process.poll() is None:
            probe.process.kill()
            probe.process.wait()
    args.output.write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    main()
