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
import time
import xml.etree.ElementTree as ET

from tools.measure_full_application import Probe, memory_snapshot
from tools.validate_physical_gpu import check_campaign
from tools.measure_performance import require_private_wayland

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


def alarm(_signum, _frame):
    check_campaign()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("fixtures", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    require_private_wayland(os.environ)
    check_campaign()
    env = os.environ.copy()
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
