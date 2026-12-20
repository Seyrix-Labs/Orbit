# Orbit

Orbit is an independent native file manager for Seyrix-Linux. This repository contains the Phase 0.1 application foundation.

## Build

Requirements: C++23 compiler, CMake 3.24+, Ninja, and Qt 6.5+ with Quick, Quick Controls, and Test.

```sh
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure

cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
```

Run with `./build/release/orbit`. The initial filesystem model only reads the selected directory.

## Performance baseline

See [`docs/performance.md`](docs/performance.md) and run `python3 tools/measure_performance.py ./build/release/orbit` from a graphical Wayland session. Use `--platform offscreen` for isolated startup and idle resource checks when no private compositor is available.
