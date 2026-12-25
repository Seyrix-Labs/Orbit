#!/usr/bin/env python3
"""Validate, build, test, run, or clean the Orbit development tree."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build" / "debug"


def command(args: list[str], env: dict[str, str] | None = None) -> int:
    return subprocess.run(args, cwd=ROOT, env=env, check=False).returncode


def check() -> int:
    missing = [tool for tool in ("cmake", "ninja", "c++") if shutil.which(tool) is None]
    if missing:
        print("Missing required tools: " + ", ".join(missing), file=sys.stderr)
        return 1
    if command(["cmake", "--version"]):
        return 1
    return command(["cmake", "-S", ".", "-B", str(BUILD), "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Debug"])


def build() -> int:
    if not (BUILD / "build.ninja").exists() and check():
        return 1
    return command(["cmake", "--build", str(BUILD)])


def test() -> int:
    if not (BUILD / "build.ninja").exists() and build():
        return 1
    return command(["ctest", "--test-dir", str(BUILD), "--output-on-failure"])


def run(display_target: str | None = None) -> int:
    if display_target == "offscreen":
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
    elif display_target and display_target.startswith("wayland:"):
        socket = Path(display_target.removeprefix("wayland:"))
        if not socket.is_absolute() or not socket.is_socket():
            print("Display target must name an existing absolute Wayland socket, for example "
                  "--display-target wayland:/run/user/1000/orbit-validation", file=sys.stderr)
            return 2
        environment = os.environ.copy()
        environment.pop("DISPLAY", None)
        environment["QT_QPA_PLATFORM"] = "wayland"
        environment["XDG_RUNTIME_DIR"] = str(socket.parent)
        environment["WAYLAND_DISPLAY"] = socket.name
    else:
        print("Refusing to launch Orbit without an explicit display target; use "
              "--display-target offscreen or name an authorized Wayland socket with "
              "--display-target wayland:/absolute/path/to/socket.", file=sys.stderr)
        return 2
    if not (BUILD / "orbit").exists() and build():
        return 1
    return command([str(BUILD / "orbit")], env=environment)


def clean() -> int:
    shutil.rmtree(BUILD, ignore_errors=True)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", nargs="?", choices=("check", "build", "test", "run", "clean"))
    parser.add_argument("--display-target", help="offscreen or wayland:/absolute/path/to/socket")
    arguments = parser.parse_args()
    selected = arguments.command
    if selected == "run" or selected is None:
        if arguments.display_target is None:
            return run()
    actions = {"check": check, "build": build, "test": test, "clean": clean}
    if selected:
        return run(arguments.display_target) if selected == "run" else actions[selected]()
    for action in (check, build, test):
        result = action()
        if result:
            return result
    return run(arguments.display_target)


if __name__ == "__main__":
    raise SystemExit(main())
