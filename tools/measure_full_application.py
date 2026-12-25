#!/usr/bin/env python3
"""Exercise Orbit's complete QML scene and record native Wayland process metrics."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import selectors
import select
import shutil
import subprocess
import tempfile
import time

if __package__:
    from tools.measure_performance import private_environment
else:
    from measure_performance import private_environment


class SanitizerFailure(RuntimeError):
    pass


def memory(pid: int) -> tuple[int, int]:
    values = {}
    for line in Path(f"/proc/{pid}/smaps_rollup").read_text().splitlines():
        key, _, rest = line.partition(":")
        if key in {"Rss", "Pss", "Pss_Anon", "Pss_File"}:
            values[key] = int(rest.split()[0])
    return values


def memory_snapshot(pid: int) -> dict:
    return {**memory(pid), "Threads": threads(pid)}


def threads(pid: int) -> int:
    for line in Path(f"/proc/{pid}/status").read_text().splitlines():
        if line.startswith("Threads:"):
            return int(line.split()[1])
    raise RuntimeError("process thread count is unavailable")


def loaded_graphics_libraries(pid: int) -> list[str]:
    paths = set()
    for line in Path(f"/proc/{pid}/maps").read_text().splitlines():
        fields = line.split()
        if len(fields) >= 6 and any(name in fields[-1] for name in
                                    ("libQt6", "libqwayland", "libvulkan", "libgallium", "libnvidia")):
            paths.add(fields[-1])
    return sorted(paths)


def cpu_ticks(pid: int) -> int:
    fields = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
    return int(fields[11]) + int(fields[12])


def contents_hash(path: Path, filter_text: str = "") -> str:
    names = sorted(entry.name for entry in os.scandir(path)
                   if not entry.name.startswith(".") and filter_text.casefold() in entry.name.casefold())
    return hashlib.sha256("".join(name + "\0" for name in names).encode()).hexdigest()


class Probe:
    def __init__(self, executable: Path, env: dict[str, str]):
        self.started = time.monotonic()
        self.process = subprocess.Popen([str(executable), "--validation-probe"], env=env,
                                        stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                        stderr=subprocess.PIPE, bufsize=0)
        assert self.process.stderr and self.process.stdin
        self.selector = selectors.DefaultSelector()
        self.selector.register(self.process.stderr, selectors.EVENT_READ)
        self.pending = b""
        self.events: list[dict] = []
        self.traces: list[str] = []
        self.timings: dict[str, list[float]] = {}
        self.gui_work: dict[str, list[float]] = {}
        self.stages: dict[str, dict] = {}
        self.renderer = ""
        self.sanitizer_reports: list[str] = []
        self.cursor = 0
        self.peak_rss, self.peak_pss = 0, 0
        self.peak_anon = 0
        self.last_sample = 0.0

    def next_event(self, timeout: float = 30) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            now = time.monotonic()
            if now - self.last_sample >= .05:
                try:
                    sample = memory(self.process.pid)
                    self.peak_rss = max(self.peak_rss, sample["Rss"])
                    self.peak_pss = max(self.peak_pss, sample["Pss"])
                    self.peak_anon = max(self.peak_anon, sample["Pss_Anon"])
                except (FileNotFoundError, ProcessLookupError):
                    pass
                self.last_sample = now
            while b"\n" not in self.pending:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError("timed out waiting for Orbit diagnostics")
                ready = self.selector.select(min(.01, remaining))
                if not ready:
                    if self.process.poll() is not None:
                        raise RuntimeError(f"Orbit exited early with {self.process.returncode}")
                    continue
                chunk = os.read(self.process.stderr.fileno(), 65536)
                if not chunk:
                    raise RuntimeError(f"Orbit closed diagnostics with {self.process.poll()}")
                self.pending += chunk
            line, self.pending = self.pending.split(b"\n", 1)
            if b"ThreadSanitizer" in line:
                self.sanitizer_reports.append(line.decode(errors="replace"))
            if line.startswith(b"ORBIT_TRACE "):
                self.traces.append(line.decode(errors="replace"))
                continue
            if line.startswith(b"ORBIT_GPU "):
                self.renderer = line[len(b"ORBIT_GPU "):].decode(errors="replace")
                continue
            if line.startswith(b"ORBIT_STAGES "):
                stages = json.loads(line[len(b"ORBIT_STAGES "):])
                self.stages[stages["operation"]] = stages
                continue
            if line.startswith(b"ORBIT_TIMING "):
                timing = json.loads(line[len(b"ORBIT_TIMING "):])
                self.timings[timing["operation"]] = timing["intervalsMs"]
                self.gui_work[timing["operation"]] = timing.get("guiWorkMs", [])
                continue
            if line.startswith(b"ORBIT_PROBE "):
                event = json.loads(line[len(b"ORBIT_PROBE "):])
                self.events.append(event)
                return event
        raise TimeoutError("timed out waiting for Orbit model/QML diagnostics")

    def wait(self, predicate, timeout: float = 30) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            while self.cursor < len(self.events):
                event = self.events[self.cursor]
                self.cursor += 1
                if predicate(event):
                    return event
            event = self.next_event(deadline - time.monotonic())
            if predicate(event):
                self.cursor = len(self.events)
                return event
        raise TimeoutError("Orbit did not reach the requested model/QML state")

    def command(self, command: str) -> dict:
        self.process.stdin.write((command + "\n").encode())
        self.process.stdin.flush()
        return self.wait(lambda event: event["event"] == "request")

    def finish(self) -> None:
        if self.process.poll() is None:
            self.process.stdin.write(b"QUIT\n")
            self.process.stdin.flush()
        try:
            _, tail = self.process.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.communicate()
            raise
        if self.process.returncode == 66 or self.sanitizer_reports or b"ThreadSanitizer" in self.pending + tail:
            raise SanitizerFailure(f"Orbit sanitizer failure: {self.process.returncode}, "
                                   f"{self.sanitizer_reports}, {(self.pending + tail).decode(errors='replace')}")
        if self.process.returncode != 0:
            raise RuntimeError(f"Orbit shutdown failed: {self.process.returncode}")

    def navigate(self, path: Path, count: int) -> tuple[int, int]:
        requested = self.command("NAV " + str(path))
        if count == 0:
            ready = self.wait(lambda e: e["state"] in {"ready", "error"} and
                              (e["path"] == str(path) or e["requestedPath"] == str(path)), 60)
            if ready["state"] != "ready" or ready["rows"] != 0 or ready["displayedRows"] != 0:
                raise AssertionError(f"empty fixture did not become ready: {ready}")
            if ready["nameHash"] != contents_hash(path):
                raise AssertionError(f"empty model differs from filesystem enumeration: {ready}")
            return requested["ms"], ready["ms"] - requested["ms"]
        first = self.wait(lambda e: e["event"] == "batch" and e["requestedPath"] == str(path), 60)
        ready = self.wait(lambda e: e["state"] in {"ready", "error"} and
                          (e["path"] == str(path) or e["requestedPath"] == str(path)), 60)
        if ready["historySize"] > 256 or not -1 <= ready["historyIndex"] < ready["historySize"]:
            raise AssertionError(f"history bounds/cursor invalid: {ready}")
        if ready["state"] != "ready":
            raise RuntimeError(f"navigation failed: {ready}")
        if ready["rows"] != count or ready["displayedRows"] != count:
            raise AssertionError(f"model/ListView count mismatch for {path}: {ready}")
        if ready["nameHash"] != contents_hash(path):
            raise AssertionError(f"model contents differ from filesystem enumeration for {path}")
        return first["ms"] - requested["ms"], ready["ms"] - requested["ms"]


def make_fixtures(root: Path) -> dict[int, Path]:
    root.mkdir(parents=True, exist_ok=True)
    fixtures = {}
    for count in (0, 1, 1000, 10000, 100000):
        folder = root / f"n{count}"
        folder.mkdir(exist_ok=True)
        if not any(folder.iterdir()):
            for index in range(count):
                (folder / f"item-{index:06d}").touch()
        actual = sum(1 for _ in os.scandir(folder))
        if actual != count:
            raise AssertionError(f"fixture {folder} has {actual}, expected {count}")
        fixtures[count] = folder
    return fixtures


def allocator(event: dict) -> dict:
    return {key: event[key] for key in ("allocatorAllocatedKiB", "allocatorFreeKiB", "allocatorArenaKiB")}


def measure_uninstrumented_idle(executable: Path, env: dict[str, str], seconds: int) -> dict:
    process = subprocess.Popen([str(executable)], env=env, stdout=subprocess.DEVNULL,
                               stderr=subprocess.PIPE, bufsize=0)
    assert process.stderr
    try:
        deadline = time.monotonic() + 30
        reached_ready = False
        while time.monotonic() < deadline:
            ready, _, _ = select.select([process.stderr], [], [], max(0, deadline - time.monotonic()))
            if not ready:
                break
            if process.stderr.readline().strip() == b"ORBIT_READY":
                reached_ready = True
                break
        if not reached_ready:
            raise RuntimeError("uninstrumented Orbit did not reach ORBIT_READY")
        time.sleep(3)
        before_mem = memory_snapshot(process.pid)
        before_cpu = cpu_ticks(process.pid)
        time.sleep(seconds)
        elapsed_cpu = cpu_ticks(process.pid) - before_cpu
        after_mem = memory_snapshot(process.pid)
        return {"seconds": seconds,
                "cpu_percent_one_core": elapsed_cpu / os.sysconf("SC_CLK_TCK") / seconds * 100,
                "initial_memory_kib": before_mem, "final_memory_kib": after_mem,
                "threads": threads(process.pid), "validation_trace": False, "heartbeat": False}
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("--fixtures", type=Path, required=True)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--idle-seconds", type=int, default=30)
    parser.add_argument("--roundtrips", type=int, default=100)
    parser.add_argument("--backend", choices=("software", "vulkan"), default="software")
    parser.add_argument("--qt-prefix", type=Path)
    args = parser.parse_args()
    sanitizer_failures = []
    executable = args.executable.resolve()
    fixtures = make_fixtures(args.fixtures.resolve())
    runtime = Path(tempfile.mkdtemp(prefix="orbit-phase025-", dir=executable.parent))
    runtime.chmod(0o700)
    socket = "orbit-phase025"
    with (runtime / "weston.log").open("w") as log:
        weston = subprocess.Popen(["weston", "--backend=headless", "--renderer=pixman",
                                   f"--socket={socket}", "--idle-time=0", "--width=1024",
                                   "--height=768", "--no-config"],
                                  env=private_environment(runtime, socket),
                                  stdout=log, stderr=subprocess.STDOUT)
    try:
        deadline = time.monotonic() + 10
        while not (runtime / socket).exists() and time.monotonic() < deadline:
            time.sleep(.05)
        if not (runtime / socket).exists():
            raise RuntimeError("private Weston socket did not appear")
        env = private_environment(runtime, socket)
        env.update(ORBIT_VALIDATION_TRACE="1")
        if args.qt_prefix:
            env["LD_LIBRARY_PATH"] = str(args.qt_prefix.resolve() / "lib")
        if args.backend == "software":
            env.update(QT_QUICK_BACKEND="software", QSG_RENDER_LOOP="basic")
        else:
            env.update(QSG_RHI_BACKEND="vulkan", QSG_RENDER_LOOP="threaded")
        for trial in range(1, args.runs + 1):
            probe = Probe(executable, env)
            try:
                startup = probe.wait(lambda e: e["state"] == "ready", 30)
                result = {"run": trial, "startup_ready_ms": startup["ms"],
                          "warm_process_to_model_ready_ms": (time.monotonic() - probe.started) * 1000,
                          "steps": [], "transitions": 0}
                probe.navigate(fixtures[0], 0)
                time.sleep(30)
                result["empty_baseline_memory_kib"] = memory_snapshot(probe.process.pid)
                result["empty_baseline_allocator_kib"] = allocator(probe.events[-1])
                result["initial_memory_kib"] = memory_snapshot(probe.process.pid)
                result["initial_allocator_kib"] = allocator(startup)
                result["threads"] = threads(probe.process.pid)
                before = cpu_ticks(probe.process.pid)
                time.sleep(3)
                result["idle_cpu_percent_one_core"] = ((cpu_ticks(probe.process.pid) - before) /
                                                        os.sysconf("SC_CLK_TCK") * 100)
                result["heartbeat_max_delay_ms"] = startup["heartbeatMaxDelayMs"]
                # Empty through 100k, including three large-directory round trips.
                sequence = [0, 1, 1000, 10000, 100000, *([0, 100000] * args.roundtrips), 0,
                            1000, 0, 10000, 1000]
                result["recovered_100k_round_trips"] = []
                result["populated_memory_by_size"] = {}
                result["recovered_memory_by_size"] = {}
                for count in sequence:
                    first_ms, ready_ms = probe.navigate(fixtures[count], count)
                    result["steps"].append({"entries": count, "first_batch_ms": first_ms if count else None,
                                            "ready_ms": ready_ms})
                    result["transitions"] += 1
                    if count in {1000, 10000, 100000}:
                        snapshot = {"memory_kib": memory_snapshot(probe.process.pid),
                                    "allocator_kib": allocator(probe.events[-1])}
                        result["populated_memory_by_size"].setdefault(str(count), []).append(snapshot)
                        if count == 100000 and len(result["populated_memory_by_size"][str(count)]) == 1:
                            result["populated_memory_kib"] = snapshot["memory_kib"]
                            result["populated_allocator_kib"] = snapshot["allocator_kib"]
                    elif count == 0 and len(result["steps"]) > 1:
                        previous_count = result["steps"][-2]["entries"]
                        if previous_count in {1000, 10000, 100000}:
                            first_return = previous_count == 100000 and not result["recovered_100k_round_trips"]
                            if first_return:
                                time.sleep(30)
                            snapshot = {"settle_seconds": 30 if first_return else 0,
                                        "memory_kib": memory_snapshot(probe.process.pid),
                                        "allocator_kib": allocator(probe.events[-1])}
                            result["recovered_memory_by_size"].setdefault(str(previous_count), []).append(snapshot)
                        if previous_count == 100000:
                            result["recovered_100k_round_trips"].append(snapshot)
                            completed = len(result["recovered_100k_round_trips"])
                            if completed in {1, 5, 255, 256, 257, args.roundtrips}:
                                result.setdefault("saturation_checkpoints", {})[str(completed)] = {
                                    **snapshot,
                                    "history_size": probe.events[-1]["historySize"],
                                    "history_cursor": probe.events[-1]["historyIndex"],
                                    "live_generations": probe.events[-1]["liveGenerationCount"],
                                    "live_generation_mapped_bytes": probe.events[-1]["liveGenerationMappedBytes"],
                                }
                if len(result["recovered_100k_round_trips"]) < args.roundtrips:
                    raise AssertionError(f"completed only {len(result['recovered_100k_round_trips'])} 100k round trips")
                # Parent, back and forward history through the populated QML scene.
                probe.command("PARENT")
                parent = probe.wait(lambda e: e["state"] == "ready" and e["rows"] == 5)
                probe.command("BACK")
                back = probe.wait(lambda e: e["state"] == "ready" and e["rows"] == 1000)
                probe.command("FORWARD")
                forward = probe.wait(lambda e: e["state"] == "ready" and e["rows"] == 5)
                if (parent["path"] != str(args.fixtures.resolve()) or
                    parent["nameHash"] != contents_hash(args.fixtures.resolve()) or
                    back["path"] != str(fixtures[1000]) or back["nameHash"] != contents_hash(fixtures[1000]) or
                    forward["path"] != str(args.fixtures.resolve()) or
                    forward["nameHash"] != contents_hash(args.fixtures.resolve())):
                    raise AssertionError(f"history navigation produced stale path/content: {parent}, {back}, {forward}")
                result["transitions"] += 3
                result["history"] = [parent["path"], back["path"], forward["path"]]
                result["history_size"] = forward["historySize"]
                result["history_cursor"] = forward["historyIndex"]
                # Filtering/sorting must update the displayed model; then clear the filter.
                probe.command("FILTER n0")
                filtered = probe.wait(lambda e: e["event"] == "model-reset")
                if (filtered["rows"] != 1 or filtered["displayedRows"] != 1 or
                    filtered["nameHash"] != contents_hash(args.fixtures.resolve(), "n0")):
                    raise AssertionError(f"filter result mismatch: {filtered}")
                probe.command("FILTER ")
                cleared = probe.wait(lambda e: e["event"] == "model-reset" and e["rows"] == 5)
                probe.command("SORT size")
                sorted_event = probe.wait(lambda e: e["event"] == "model-reset")
                if (cleared["displayedRows"] != 5 or cleared["nameHash"] != contents_hash(args.fixtures.resolve()) or
                    sorted_event["nameHash"] != contents_hash(args.fixtures.resolve())):
                    raise AssertionError(f"sorting changed directory contents: {sorted_event}")
                result["view"] = {"filtered": filtered["rows"], "cleared": cleared["rows"],
                                  "sorted": sorted_event["rows"]}
                probe.command("NAV " + str(fixtures[100000]))
                probe.command("NAV " + str(fixtures[1]))
                canceled = probe.wait(lambda e: e["state"] == "ready" and e["path"] == str(fixtures[1]))
                if canceled["rows"] != 1 or canceled["nameHash"] != contents_hash(fixtures[1]):
                    raise AssertionError(f"rapid navigation left stale results: {canceled}")
                result["transitions"] += 2
                # Failed navigation recovery.
                missing = fixtures[0] / "does-not-exist"
                probe.command("NAV " + str(missing))
                error = probe.wait(lambda e: e["state"] == "error")
                recovery = probe.navigate(fixtures[1], 1)
                result["transitions"] += 2
                result["failure_recovery"] = {"error": error["error"], "recovered": recovery[1]}
                # A watched filesystem change lands during the 10k enumeration.
                probe.command("NAV " + str(fixtures[10000]))
                changed = fixtures[10000] / "monitor-created"
                changed.touch()
                observed = probe.wait(lambda e: e["state"] == "ready" and e["rows"] == 10001, 20)
                if observed["displayedRows"] != 10001 or observed["nameHash"] != contents_hash(fixtures[10000]):
                    raise AssertionError(f"in-flight create was not displayed: {observed}")
                changed.unlink()
                removed = probe.wait(lambda e: e["state"] == "ready" and e["rows"] == 10000, 20)
                if removed["displayedRows"] != 10000 or removed["nameHash"] != contents_hash(fixtures[10000]):
                    raise AssertionError(f"in-flight delete was not displayed: {removed}")
                result["monitoring"] = [observed["rows"], removed["rows"]]
                result["transitions"] += 1
                resize_start = len(probe.events)
                probe.command("RESIZE")
                resize_navigation = probe.command("NAV " + str(fixtures[100000]))
                probe.command("NAV " + str(fixtures[1000]))
                resized_ready = probe.wait(lambda e: e["state"] == "ready" and e["path"] == str(fixtures[1000]))
                if resized_ready["rows"] != 1000 or resized_ready["nameHash"] != contents_hash(fixtures[1000]):
                    raise AssertionError(f"resize/navigation content mismatch: {resized_ready}")
                rendering = next((e for e in probe.events[resize_start:] if e["event"] == "resize-complete"), None)
                if rendering is None:
                    rendering = probe.wait(lambda e: e["event"] == "resize-complete", 60)
                expected_api = 1 if args.backend == "software" else 5
                expected_thread = "same" if args.backend == "software" else "separate"
                if (rendering["graphicsApi"] != expected_api or rendering["renderThread"] != expected_thread or
                    rendering["resizeCount"] != 40 or rendering["resizeFrames"] < 2 or
                    rendering["ms"] <= resize_navigation["ms"]):
                    raise AssertionError(f"unexpected renderer or resize behavior: {rendering}")
                result["rendering"] = {key: rendering[key] for key in
                                       ("graphicsApi", "renderThread", "resizeCount", "resizeFrames")}
                result["transitions"] += 2
                libraries = loaded_graphics_libraries(probe.process.pid)
                if args.qt_prefix:
                    for library in libraries:
                        if "libQt6" in library or "libqwayland" in library:
                            if not Path(library).is_relative_to(args.qt_prefix.resolve()):
                                raise AssertionError(f"Qt library outside isolated prefix: {library}")
                result["loaded_graphics_libraries"] = libraries
                probe.navigate(fixtures[0], 0)
                result["transitions"] += 1
                time.sleep(30)
                result["heartbeat_max_delay_ms"] = probe.events[-1]["heartbeatMaxDelayMs"]
                result["final_empty_settle_seconds"] = 30
                result["memory_kib"] = {**memory_snapshot(probe.process.pid),
                                         "sampled_peak_rss": probe.peak_rss,
                                         "sampled_peak_pss": probe.peak_pss,
                                         "sampled_peak_anonymous_pss": probe.peak_anon}
                result["final_model"] = {key: probe.events[-1][key] for key in
                                          ("historySize", "historyIndex", "liveGenerationCount",
                                           "liveGenerationMappedBytes")}
                if (result["memory_kib"]["Pss"] - result["empty_baseline_memory_kib"]["Pss"] > 10 * 1024 or
                    result["final_model"]["liveGenerationCount"] != 0 or
                    result["final_model"]["liveGenerationMappedBytes"] != 0):
                    raise AssertionError(f"memory recovery failed: {result['memory_kib']}, {result['final_model']}")
                if result["transitions"] < 20:
                    raise AssertionError(f"only {result['transitions']} transitions")
                stages = {line.split("stage=", 1)[1].split()[0] for line in probe.traces}
                required = {"request", "worker-scheduled", "worker-started", "enumeration-complete",
                            "first-batch-inserted", "model-ready"}
                if not required.issubset(stages):
                    raise AssertionError(f"navigation trace missing stages: {required - stages}")
                result["trace_stages"] = sorted(stages)
                result["validation_hash_max_ms"] = max(e.get("validationHashMs", 0) for e in probe.events)
                print(json.dumps(result, sort_keys=True), flush=True)
                print(json.dumps({"run": trial, "uninstrumented_idle": measure_uninstrumented_idle(
                    executable, env, args.idle_seconds)}, sort_keys=True), flush=True)
            finally:
                try:
                    probe.finish()
                except SanitizerFailure as failure:
                    sanitizer_failures.append(f"run {trial}: {failure}")
        # Shutdown during an active 100k request.
        probe = Probe(executable, env)
        try:
            probe.wait(lambda e: e["state"] == "ready", 30)
            probe.command("NAV " + str(fixtures[100000]))
        finally:
            try:
                probe.finish()
                print("active-work shutdown: pass", flush=True)
            except SanitizerFailure as failure:
                sanitizer_failures.append(f"active-work shutdown: {failure}")
        if sanitizer_failures:
            raise SanitizerFailure("\n".join(sanitizer_failures))
    finally:
        weston.terminate()
        try:
            weston.wait(timeout=5)
        except subprocess.TimeoutExpired:
            weston.kill()
            weston.wait()
        shutil.rmtree(runtime, ignore_errors=True)


if __name__ == "__main__":
    main()
