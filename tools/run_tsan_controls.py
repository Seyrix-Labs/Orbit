#!/usr/bin/env python3
"""Run the Qt/TSan positive and negative controls three times each."""

import os
import subprocess
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} CONTROL_EXECUTABLE", file=sys.stderr)
        return 2

    environment = os.environ.copy()
    environment["TSAN_OPTIONS"] = "halt_on_error=1:exitcode=66"
    modes = ("race", "synchronized", "waitcondition", "threadpool", "queued")
    failures = 0
    for mode in modes:
        for repetition in range(1, 4):
            try:
                result = subprocess.run(
                    [sys.argv[1], mode], capture_output=True, text=True,
                    env=environment, timeout=15
                )
            except subprocess.TimeoutExpired:
                failures += 1
                print(f"{mode} repetition {repetition}: FAIL (timeout)")
                continue
            report = result.stdout + result.stderr
            detected = "WARNING: ThreadSanitizer: data race" in report
            if mode == "race":
                passed = detected and result.returncode == 66
            else:
                passed = result.returncode == 0 and "WARNING: ThreadSanitizer:" not in report
            print(f"{mode} repetition {repetition}: {'PASS' if passed else 'FAIL'}")
            if not passed:
                failures += 1
                print(f"exit={result.returncode}\n{report}", file=sys.stderr)

    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
