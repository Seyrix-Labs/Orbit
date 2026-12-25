#!/usr/bin/env python3
"""Run comparisons on a private headless Weston socket only."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import signal
import statistics
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
from collections import Counter

from tools.measure_full_application import Probe, allocator, memory_snapshot
from tools.validate_physical_gpu import check_campaign
from tools.measure_performance import private_weston, require_private_wayland

BUDGET = 1000 / 144


def distribution(values):
    if not values:
        return {"count": 0}
    ordered = sorted(values)
    def percentile(p):
        return ordered[max(0, math.ceil(p * len(ordered)) - 1)]
    return {"count": len(values), "p50_ms": percentile(.5), "p95_ms": percentile(.95),
            "p99_ms": percentile(.99), "max_ms": ordered[-1]}


def summarize(stages):
    swaps = stages["swapMs"]
    return {"swap": distribution(swaps), "sync": distribution(stages["syncMs"]),
            "render_cpu": distribution(stages["renderCpuMs"]), "gpu": distribution(stages["gpuMs"]),
            "over_budget": sum(x > BUDGET for x in swaps),
            "missed_intervals": sum(x > 1.5 * BUDGET for x in swaps),
            "missed_ratio": sum(x > 1.5 * BUDGET for x in swaps) / len(swaps) if swaps else None}


def mappings(pid):
    groups = {}
    current = None
    for line in Path(f"/proc/{pid}/smaps").read_text().splitlines():
        if re.match(r"^[0-9a-f]+-[0-9a-f]+ ", line):
            fields = line.split(maxsplit=5)
            path = fields[5] if len(fields) > 5 else ""
            name = Path(path).name
            if path == "[heap]":
                current = "heap"
            elif path.startswith("/"):
                if "libQt6" in name or "libqt" in name or "/qt6/" in path.lower():
                    current = "qt"
                elif any(x in path.lower() for x in ("nvidia", "libgl", "libegl", "dri/", "vulkan")):
                    current = "graphics_libraries"
                elif path.startswith(str(Path.cwd())):
                    current = "orbit_files"
                else:
                    current = "other_files"
            elif "memfd:" in path or "shm" in path:
                current = "shared_buffers"
            else:
                current = "anonymous_other"
        elif line.startswith("Pss:") and current:
            groups[current] = groups.get(current, 0) + int(line.split()[1])
    return groups


def gpu_memory(pid):
    try:
        root = ET.fromstring(subprocess.check_output(["nvidia-smi", "-q", "-x"], timeout=5))
        for process in root.findall(".//process_info"):
            if process.findtext("pid") == str(pid):
                return process.findtext("used_memory")
    except (OSError, subprocess.SubprocessError, ET.ParseError):
        pass
    return None


def snapshot(pid):
    return {"process_kib": memory_snapshot(pid), "mapping_pss_kib": mappings(pid),
            "gpu_process_memory": gpu_memory(pid)}


def heap_summary(path):
    """Attribute live allocation stacks to their first non-allocator mapped library."""
    lines = path.read_text().splitlines()
    maps = []
    for line in lines:
        match = re.match(r"([0-9a-f]+)-([0-9a-f]+) \S+ ([0-9a-f]+) \S+ \S+\s+(/.*)", line)
        if match:
            start, end, offset, name = match.groups()
            maps.append((int(start, 16), int(end, 16), int(offset, 16), name))
    owners = Counter()
    stacks = []
    for line in lines:
        match = re.match(r"\s*(\d+):\s*(\d+) \[.*\] @ (.*)", line)
        if not match:
            continue
        count, size, addresses = match.groups()
        for address in addresses.split():
            pc = int(address, 16)
            mapping = next((m for m in maps if m[0] <= pc < m[1]), None)
            if not mapping:
                continue
            start, _, offset, name = mapping
            base = Path(name).name
            if base.startswith(("libtcmalloc", "libc.so", "libstdc++", "libgcc", "ld-linux")):
                continue
            owners[base] += int(size)
            stacks.append((int(size), base, name, pc - start + offset))
            break
    top = []
    for size, base, name, offset in sorted(stacks, reverse=True)[:8]:
        symbol = subprocess.run(["addr2line", "-C", "-f", "-e", name, hex(offset)],
                                capture_output=True, text=True, check=False).stdout.splitlines()
        top.append({"bytes": size, "library": base, "symbol": symbol[0] if symbol else "unknown"})
    return {"live_bytes_by_first_library": dict(owners.most_common()), "largest_stacks": top}


def memory_profile(build, fixtures, output):
    """Compare an uninstrumented and a heap-profiled private session."""
    output.parent.mkdir(parents=True, exist_ok=True)
    profiles = Path(tempfile.mkdtemp(prefix="heap-profiles-", dir=output.parent))
    results = {}
    with private_weston("gl", Path("build").resolve()) as (base, log):
        base.update(QSG_RHI_BACKEND="opengl", QSG_RENDER_LOOP="threaded")
        for profiled in (False, True):
            check_campaign()
            label = "profiled" if profiled else "native"
            env = base.copy()
            if profiled:
                env.update(LD_PRELOAD="/usr/lib/libtcmalloc_and_profiler.so",
                           HEAPPROFILE=str(profiles / "orbit"), HEAPPROFILESIGNAL=str(signal.SIGUSR2.value))
            probe = Probe(build / "orbit", env)
            try:
                ready = probe.wait(lambda e: e["state"] == "ready")
                time.sleep(1)
                ready = probe.command("STATUS")
                if ready["graphicsApi"] != 3 or "RTX 5070 Ti" not in probe.renderer:
                    raise RuntimeError(f"hardware OpenGL unconfirmed: {ready}, {probe.renderer}")
                result = {"renderer": probe.renderer, "graphics_api": ready["graphicsApi"],
                          "idle": snapshot(probe.process.pid), "allocator_idle": allocator(ready)}
                if profiled:
                    os.kill(probe.process.pid, signal.SIGUSR2)
                first, complete = probe.navigate(fixtures / "n100000", 100000)
                ready = probe.command("STATUS")
                result["populated"] = snapshot(probe.process.pid)
                result["allocator_populated"] = allocator(ready)
                result["ready_ms"] = complete
                if profiled:
                    os.kill(probe.process.pid, signal.SIGUSR2)
                probe.navigate(fixtures / "n0", 0)
                time.sleep(1)
                ready = probe.command("STATUS")
                result["recovered"] = snapshot(probe.process.pid)
                result["allocator_recovered"] = allocator(ready)
                if profiled:
                    os.kill(probe.process.pid, signal.SIGUSR2)
                probe.finish()
            finally:
                if probe.process.poll() is None:
                    probe.process.kill()
                    probe.process.wait()
            control_env = base.copy()
            if profiled:
                control_env.update(LD_PRELOAD=env["LD_PRELOAD"], HEAPPROFILE=str(profiles / "control"),
                                   HEAPPROFILESIGNAL=str(signal.SIGUSR2.value))
            control = subprocess.Popen([str(build / "orbit_quick_pacing_control")], env=control_env,
                                       stderr=subprocess.PIPE)
            try:
                time.sleep(1)
                result["control_idle"] = snapshot(control.pid)
                if profiled:
                    os.kill(control.pid, signal.SIGUSR2)
                _, stderr = control.communicate(timeout=15)
                if control.returncode:
                    raise RuntimeError(f"control failed: {stderr.decode(errors='replace')}")
                result["control_renderer"] = next((x for x in stderr.decode().splitlines()
                                                   if x.startswith("CONTROL_GPU ")), "")
                if "RTX 5070 Ti" not in result["control_renderer"]:
                    raise RuntimeError("control hardware OpenGL unconfirmed")
            finally:
                if control.poll() is None:
                    control.kill()
                    control.wait()
            results[label] = result
        log.flush()
        log.seek(0)
        results["weston_gl"] = [line.strip() for line in log if "GL renderer:" in line or "EGL vendor:" in line]
    for name in ("orbit", "control"):
        files = sorted(profiles.glob(f"{name}.*.heap"))
        if not files:
            raise RuntimeError(f"no {name} heap profiles produced")
        results[f"{name}_heap"] = {file.name: heap_summary(file) for file in files}
    output.write_text(json.dumps(results, indent=2) + "\n")


def isolated_frames(build, fixtures, output):
    with private_weston("gl", Path("build").resolve(), shell="desktop") as (env, log):
        env.update(QSG_RHI_BACKEND="opengl", QSG_RENDER_LOOP="threaded")
        probe = Probe(build / "orbit", env)
        try:
            probe.wait(lambda e: e["state"] == "ready")
            probe.navigate(fixtures / "n100000", 100000)
            ready = probe.command("STATUS")
            if ready["graphicsApi"] != 3 or "RTX 5070 Ti" not in probe.renderer:
                raise RuntimeError(f"hardware OpenGL unconfirmed: {probe.renderer}")
            result = {"renderer": probe.renderer, "graphics_api": ready["graphicsApi"],
                      "presentation": "private headless Weston; no physical scanout measurement"}
            for command in ("PACE", "SCROLL", "RESIZE"):
                check_campaign()
                probe.command(command)
                event = probe.wait(lambda e: e["event"] == command.lower() + "-complete")
                name = command.lower()
                stages = summarize(probe.stages[name])
                result[name] = {**{key: stages[key] for key in ("swap", "sync", "render_cpu", "gpu")},
                                "gui_work": distribution(probe.gui_work.get(name, [])),
                                "scroll_distance_px": event["scrollDistance"],
                                "resize_requests": event["resizeCount"],
                                "observed_resize_sizes": event["observedResizeSizes"]}
            result["validation_hash_ms"] = [e["validationHashMs"] for e in probe.events
                                              if e["state"] == "ready" and e["validationHashMs"] > 0]
            probe.finish()
        finally:
            if probe.process.poll() is None:
                probe.process.kill()
                probe.process.wait()
        log.flush()
        log.seek(0)
        result["weston_gl"] = [line.strip() for line in log if "GL renderer:" in line or "EGL vendor:" in line]
    output.write_text(json.dumps(result, indent=2) + "\n")


def alarm(_signum, _frame):
    check_campaign()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("fixtures", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--memory-profile", action="store_true")
    parser.add_argument("--isolated-frames", action="store_true")
    args = parser.parse_args()
    if args.memory_profile:
        memory_profile(args.build.resolve(), args.fixtures.resolve(), args.output.resolve())
        return
    if args.isolated_frames:
        isolated_frames(args.build.resolve(), args.fixtures.resolve(), args.output.resolve())
        return
    require_private_wayland(os.environ)
    check_campaign()
    from tools.measure_performance import private_environment
    env = private_environment(os.environ["XDG_RUNTIME_DIR"], os.environ["WAYLAND_DISPLAY"])
    for key in ("QT_QUICK_BACKEND", "QT_OPENGL", "LIBGL_ALWAYS_SOFTWARE", "MESA_LOADER_DRIVER_OVERRIDE",
                "LD_LIBRARY_PATH", "VK_ICD_FILENAMES", "VK_DRIVER_FILES", "ORBIT_VALIDATION_TRACE",
                "QT_QPA_PLATFORMTHEME", "QT_QPA_PLATFORMTHEME_QT6"):
        env.pop(key, None)
    env.update(QT_QPA_PLATFORM="wayland", QSG_RHI_BACKEND="opengl", QSG_RENDER_LOOP="threaded")
    build = args.build.resolve()
    fixtures = args.fixtures.resolve()
    results = []
    signal.signal(signal.SIGALRM, alarm)
    signal.setitimer(signal.ITIMER_REAL, 1, 1)
    try:
        for run in range(3):
            check_campaign()
            probe = Probe(build / "orbit", env)
            try:
                ready = probe.wait(lambda e: e["state"] == "ready")
                time.sleep(3)
                ready = probe.command("STATUS")
                idle_memory = snapshot(probe.process.pid)
                probe.command("STAGES_START")
                time.sleep(3)
                probe.command("STAGES_STOP idle")
                probe.command("PACE")
                probe.wait(lambda e: e["event"] == "pace-complete")
                if "RTX 5070 Ti" not in probe.renderer:
                    raise RuntimeError(f"unconfirmed physical renderer {probe.renderer}")
                result = {"run": run + 1, "renderer": probe.renderer,
                          "orbit_size": [ready["width"], ready["height"]],
                          "orbit_memory": idle_memory,
                          "idle": summarize(probe.stages["idle"]),
                          "orbit_pace": summarize(probe.stages["pace"]), "navigation": {}}
                for count in (1000, 10000, 100000):
                    check_campaign()
                    probe.command("STAGES_START")
                    first, complete = probe.navigate(fixtures / f"n{count}", count)
                    probe.command(f"STAGES_STOP nav{count}")
                    result["navigation"][str(count)] = {
                        "first_ms": first, "ready_ms": complete, **summarize(probe.stages[f"nav{count}"])}
                for operation in ("SCROLL", "RESIZE"):
                    check_campaign()
                    probe.command(operation)
                    event = probe.wait(lambda e: e["event"] == operation.lower() + "-complete")
                    result[operation.lower()] = {**summarize(probe.stages[operation.lower()]),
                                                 "graphics_api": event["graphicsApi"]}
                probe.navigate(fixtures / "n0", 0)
                result["recovered_memory"] = snapshot(probe.process.pid)
                probe.finish()
            finally:
                if probe.process.poll() is None:
                    probe.process.kill()
                    probe.process.wait()
            # The compositor controls the final size. Retry only the control when it differs.
            attempts = []
            for attempt in range(5):
                check_campaign()
                control = subprocess.Popen([str(build / "orbit_quick_pacing_control")], env=env,
                                           stderr=subprocess.PIPE)
                try:
                    time.sleep(1)
                    control_memory = snapshot(control.pid)
                    control_output = None
                    _, stderr = control.communicate(timeout=15)
                    if control.returncode:
                        raise RuntimeError(f"control exit {control.returncode}: {stderr.decode(errors='replace')}")
                    lines = stderr.decode().splitlines()
                    size = next(x.removeprefix("CONTROL_SIZE ") for x in lines if x.startswith("CONTROL_SIZE "))
                    renderer = next((x for x in lines if x.startswith("CONTROL_GPU ")), "")
                    if "RTX 5070 Ti" not in renderer:
                        raise RuntimeError(f"unconfirmed control renderer {renderer}")
                    stages = json.loads(next(x.removeprefix("ORBIT_STAGES ") for x in lines
                                             if x.startswith("ORBIT_STAGES ")))
                    attempts.append(size)
                    result.update(control_size=size, control_memory=control_memory,
                                  control_pace=summarize(stages), control_renderer=renderer, control_output=control_output,
                                  control_matched=list(map(int, size.split())) == result["orbit_size"])
                    if result["control_matched"] and result["control_pace"]["swap"]["count"] >= 100:
                        break
                finally:
                    if control.poll() is None:
                        control.kill()
                        control.wait()
            result["control_sizes_tried"] = attempts
            results.append(result)
            args.output.write_text(json.dumps(results, indent=2) + "\n")
    finally:
        signal.setitimer(signal.ITIMER_REAL, 0)


if __name__ == "__main__":
    main()
