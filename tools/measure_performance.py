#!/usr/bin/env python3
"""Measure startup and idle resources for a built Orbit executable."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import time


def require_private_wayland(environment):
    """Accept only a repository-local socket served by headless Weston."""
    display = environment.get("WAYLAND_DISPLAY", "")
    runtime = environment.get("XDG_RUNTIME_DIR", "")
    if not display or not runtime:
        raise RuntimeError("private headless Weston socket required")
    path = (Path(runtime) / display).resolve()
    root = Path(__file__).resolve().parents[1]
    if not path.is_relative_to(root):
        raise RuntimeError("host desktop access is prohibited")
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
        client.connect(str(path))
        pid, uid, _ = struct.unpack("3i", client.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
    command = Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")
    if uid != os.getuid() or not command or Path(os.fsdecode(command[0])).name != "weston" or b"--backend=headless" not in command:
        raise RuntimeError("socket must belong to a private headless Weston")


def private_environment(runtime, display):
    """Never inherit host display, compositor IPC, or Qt plugin overrides."""
    env = {key: os.environ[key] for key in ("PATH", "HOME", "LANG", "LC_ALL") if key in os.environ}
    env.update(XDG_RUNTIME_DIR=str(runtime), WAYLAND_DISPLAY=display,
               QT_QPA_PLATFORM="wayland", XDG_CONFIG_HOME=str(runtime))
    return env


@contextmanager
def private_weston(renderer, directory, shell="kiosk"):
    with tempfile.TemporaryDirectory(prefix="orbit-private-", dir=directory) as temporary:
        runtime = Path(temporary).resolve()
        env = private_environment(runtime, "orbit-test")
        with (runtime / "weston.log").open("w+") as log:
            weston = subprocess.Popen(["weston", "--backend=headless", f"--renderer={renderer}", f"--shell={shell}",
                                       "--socket=orbit-test", "--idle-time=0", "--no-config",
                                       "--width=1024", "--height=768"], env=env,
                                      stdout=log, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 10
                while not (runtime / "orbit-test").exists():
                    if weston.poll() is not None or time.monotonic() >= deadline:
                        log.seek(0)
                        raise RuntimeError(f"private Weston failed: {log.read()}")
                    time.sleep(.05)
                require_private_wayland(env)
                yield env, log
            finally:
                weston.terminate()
                try:
                    weston.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    weston.kill()
                    weston.wait()


def launch(executable: str, platform: str, overrides=None) -> tuple[float, subprocess.Popen[str]]:
    environment = {}
    if platform == "wayland":
        environment = private_environment(os.environ.get("XDG_RUNTIME_DIR", ""),
                                          os.environ.get("WAYLAND_DISPLAY", ""))
        require_private_wayland(environment)
    elif platform == "offscreen":
        environment = {key: os.environ[key] for key in ("PATH", "HOME", "LANG") if key in os.environ}
    else:
        raise RuntimeError("unsupported validation platform")
    if overrides:
        environment.update({key: overrides[key] for key in ("QSG_RHI_BACKEND", "QSG_RENDER_LOOP")
                            if key in overrides})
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
