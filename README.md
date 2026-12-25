# Orbit

Orbit is an independent native file manager for Seyrix-Linux. This repository contains the Phase 0.1 application foundation.

## Build

Requirements: C++23 compiler, CMake 3.24+, Ninja, and Qt 6.5+ with Quick, Quick Controls, and Test.

`python3 dev.py` validates the environment, configures and builds the Debug tree,
runs CTest, then launches Orbit. Use `python3 dev.py check`, `build`, `test`,
`run`, or `clean` to run one step. The underlying CMake and Ninja files remain
available for release and specialized builds.

Run with `./build/release/orbit`. The initial filesystem model only reads the selected directory.

## Performance baseline

See [`docs/performance.md`](docs/performance.md) and run `python3 tools/measure_performance.py ./build/release/orbit` from a graphical Wayland session. Use `--platform offscreen` for isolated startup and idle resource checks when no private compositor is available. The documented measurement and sanitizer tools remain tracked because they support reproducible engineering evidence.
