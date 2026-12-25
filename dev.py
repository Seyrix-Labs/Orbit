#!/usr/bin/env python3
"""Validate, build, test, run, or clean the Orbit development tree."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build" / "debug"


def command(args: list[str]) -> int:
    return subprocess.run(args, cwd=ROOT, check=False).returncode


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


def run() -> int:
    if not (BUILD / "orbit").exists() and build():
        return 1
    return command([str(BUILD / "orbit")])


def clean() -> int:
    shutil.rmtree(ROOT / "build", ignore_errors=True)
    shutil.rmtree(ROOT / "out", ignore_errors=True)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", nargs="?", choices=("check", "build", "test", "run", "clean"))
    selected = parser.parse_args().command
    actions = {"check": check, "build": build, "test": test, "run": run, "clean": clean}
    if selected:
        return actions[selected]()
    for action in (check, build, test, run):
        result = action()
        if result:
            return result
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
