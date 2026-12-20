# Performance baseline procedure

Run the Release build on the target session and retain the complete output:

```sh
python3 tools/measure_performance.py ./build/release/orbit
```

The script requires the Wayland session environment and forces Qt's Wayland platform. It reports one first launch (cold relative to this run), five warm launches, idle RSS/PSS, idle CPU over a sampled interval, executable size, and `ldd` dependencies. It does not flush host caches; the first launch is therefore not a controlled cold-cache measurement. Repeat on the same hardware and session for comparisons. Idle CPU and memory are measured after a settling interval.

Use `--platform offscreen` only for isolated checks. Offscreen measurements do not validate native Wayland rendering or presentation. Record GPU, compositor, display refresh rate, power state, Qt version, and whether the run was offscreen when comparing results. The 144 Hz target needs compositor/display frame-pacing validation on capable hardware.

Targets are provisional: PSS at most 40 MiB, idle CPU at most 0.1%, warm startup at most 200 ms, and event-driven idle rendering. Report actual results even when a target is missed.

## Recorded baseline

**Date:** 2026-12-20. **Build:** Release, GCC 16.2, Qt 6.12.1, x86_64 Linux, Intel Core i9-9880H. **Session:** Niri Wayland host, measured with isolated Qt offscreen platform (`QT_QPA_PLATFORM=offscreen`).

| Measurement | Result | Provisional target |
|---|---:|---:|
| First process launch | 57.5 ms | — |
| Five warm launches | 57.0, 53.6, 56.2, 53.8, 56.7 ms | ≤200 ms |
| Idle RSS | 56.57 MiB | — |
| Idle PSS | 25.89 MiB | ≤40 MiB |
| Idle CPU (10 s sample) | 0.000% of one core | ≤0.1% |
| Executable | 153,952 bytes | — |
| `ldd` resolved shared libraries | 78, including transitive dependencies | — |

The first launch was not measured with a cleared OS cache. This remains an offscreen baseline, not a native Wayland/GPU rendering measurement. Qt's offscreen QPA plugin was used; Qt Quick did not report a scene graph renderer in this Release build. No hardware limitation was inferred from these offscreen results.

## Native Wayland headless validation

**Date:** 2026-12-20. **Build:** Release, GCC 16.2, Qt 6.12.1, x86_64 Linux, Intel Core i9-9880H. **Compositor:** Weston 15.0.1 headless backend, private `orbit-validation` socket, 1024×768 virtual output, Pixman renderer. **Qt platform:** native Wayland QPA with `DISPLAY` unset for the smoke check; XWayland was not used. **Qt Quick graphics API:** OpenGL, reported by `QQuickWindow::rendererInterface()`. The Wayland EGL trace identified Mesa `swrast`, and submitted buffers used `wl_shm`; this run therefore used software rasterization. The headless compositor also used software rendering.

| Measurement | Result | Provisional target |
|---|---:|---:|
| First process launch | 80.4 ms | — |
| Five warm launches | 81.9, 86.0, 81.5, 80.2, 82.4 ms | ≤200 ms |
| Idle RSS | 194.73 MiB | — |
| Idle PSS | 131.84 MiB | ≤40 MiB |
| Idle CPU (10 s sample) | 0.000% of one core | ≤0.1% |
| Executable size | 153,952 bytes | — |
| `ldd` resolved shared libraries | 78, including transitive dependencies | — |

Orbit's native smoke test exited successfully after creating and destroying its Wayland surface. A normal event-loop run was configured by the compositor and committed rendered SHM buffers. The performance script ends each measured process with SIGTERM. These headless measurements validate native Wayland protocol and software rendering only; they do not establish physical GPU acceleration, a physical display refresh rate, or 144 Hz frame pacing. The Weston virtual output advertises 60 Hz, which is not a physical display measurement.

## Phase 0.1.2 memory investigation

**Date:** 2026-12-20. **Build:** Release, GCC 16.2, Qt 6.12.1, x86_64 Linux. **Compositor:** private Weston 15.0.1 headless/Pixman socket, 1024×768. The compositor used `XDG_RUNTIME_DIR` inside the repository's ignored `build/wayland-validation/runtime`; `DISPLAY` was unset for every Wayland client. All windows requested 960×640. Each process reached `ORBIT_READY`, settled for 3 seconds, then had `smaps_rollup`, `smaps`, and task count sampled. Three fresh processes were measured per configuration. No cache flushing was done.

| Configuration | PSS mean (range), MiB | RSS mean, MiB | Threads | PSS anonymous / file / shmem, MiB |
|---|---:|---:|---:|---:|
| Orbit, Qt offscreen | 25.62 (25.58–25.64) | 56.43 | 2 | 13.46 / 12.15 / 0 |
| Orbit, Wayland + OpenGL + forced Mesa swrast | 127.10 (126.86–127.25) | 189.83 | 39 | 80.33 / 44.29 / 2.48 |
| Orbit, Wayland + Qt Quick software scene graph (`QT_QUICK_BACKEND=software`) | 29.49 (29.47–29.51) | 64.30 | 5 | 13.86 / 12.99 / 2.64 |
| Minimal `QQuickWindow`, Wayland + OpenGL + forced Mesa swrast | 112.88 (112.82–113.00) | 167.36 | 38 | 70.82 / 39.58 / 2.48 |
| Orbit, Wayland + default Mesa selection | 127.34 (126.99–127.80) | 189.99 | 39 | 80.52 / 44.34 / 2.48 |

PSS components are rounded independently. Wayland shared-memory buffers account for about 2.5–2.6 MiB PSS in the two Wayland modes; they do not explain the roughly 100 MiB OpenGL increase. In forced-swrast Orbit, private dirty memory was 80.33 MiB and private clean was 26.50 MiB. Shared clean was 78.04 MiB and shared dirty was 4.96 MiB. The minimal reference had about 70.82 MiB anonymous PSS and 25.80 MiB private clean memory.

The OpenGL/swrast `smaps` attribution repeatedly included about 28.5 MiB PSS mapped from `libLLVM.so.23.1`, about 4.1 MiB from Mesa Gallium, and about 2.5 MiB from a `mesa-shared` memfd. The largest remaining group was anonymous mappings (about 53 MiB PSS in Orbit); the heap was about 20 MiB. The OpenGL process also had 39 threads versus 2 offscreen and 5 with Qt Quick's software scene graph. These are confirmed mappings and residency, not proof that every mapped library page is exclusively allocated to Orbit. PSS apportions shared resident pages. The anonymous total is not fully explained by these snapshots and may include driver allocations and thread stacks.

**Finding:** the increase primarily comes from the Qt Quick OpenGL/Mesa software-rendering path, not Orbit's filesystem model. The minimal Quick window still used 112.88 MiB PSS. Orbit added about 14.2 MiB in this comparison, but that difference includes Orbit's QML, Controls, directory model, and UI scene, so it cannot be assigned to the model alone. Qt Quick's software scene graph reduced native Wayland Orbit to 29.49 MiB, within the provisional 40 MiB target, without changing the permanent rendering backend. This identifies the graphics stack as the principal source of excess memory; it does not by itself justify a product backend change.

The default Mesa run did not reduce memory and retained the LLVM/Gallium software-rendering mapping pattern. Although DRM render nodes existed and were accessible, this private Weston headless/Pixman setup did not establish a hardware-accelerated client renderer. Hardware acceleration and a physical-display memory profile remain unverified.

To repeat the process measurements, launch the private Weston command recorded in `build/wayland-validation/weston-phase-0.1.2.log`, point `XDG_RUNTIME_DIR` and `WAYLAND_DISPLAY=orbit-validation` at that private socket, unset `DISPLAY`, and run each command three times with the same 3-second settle period:

```sh
python3 tools/measure_performance.py ./build/release/orbit --platform offscreen --settle-seconds 3
env -u DISPLAY XDG_RUNTIME_DIR="$PWD/build/wayland-validation/runtime" WAYLAND_DISPLAY=orbit-validation LIBGL_ALWAYS_SOFTWARE=1 python3 tools/measure_performance.py ./build/release/orbit --platform wayland --settle-seconds 3
env -u DISPLAY XDG_RUNTIME_DIR="$PWD/build/wayland-validation/runtime" WAYLAND_DISPLAY=orbit-validation QT_QUICK_BACKEND=software python3 tools/measure_performance.py ./build/release/orbit --platform wayland --settle-seconds 3
```

Build and measure the minimal reference with the same settled process procedure:

```sh
c++ -std=c++23 -fPIC -O2 tools/qt_quick_reference.cpp -o build/wayland-validation/qt_quick_reference $(pkg-config --cflags --libs Qt6Quick)
env -u DISPLAY XDG_RUNTIME_DIR="$PWD/build/wayland-validation/runtime" WAYLAND_DISPLAY=orbit-validation LIBGL_ALWAYS_SOFTWARE=1 python3 tools/measure_performance.py ./build/wayland-validation/qt_quick_reference --platform wayland --settle-seconds 3
```

Run each command three times for the recorded comparison. Capture `/proc/PID/smaps` and `smaps_rollup` while the process is idle; the existing performance script reports rollup PSS/RSS but does not retain full mapping detail. No GPU settings, system packages, or files outside the repository were changed.

## Phase 0.2.1 idle recheck

**Date:** 2026-12-20. **Build:** Release, GCC 16.2, Qt 6.12.1. Three fresh processes per configuration were measured against the same private Weston 15.0.1 headless/Pixman output described above. `DISPLAY` was unset for Wayland clients. The procedure used a 0.5-second settle and CPU sample to fit the validation budget; the Phase 0.1.2 baseline used 3 seconds, so small differences should not be treated as controlled regressions. The script now also records idle thread count from `/proc/PID/status`.

| Configuration | PSS runs (MiB) | Mean | Difference from Phase 0.1.2 baseline | Idle threads |
|---|---:|---:|---:|---:|
| Qt offscreen | 26.54, 26.55, 26.52 | 26.54 | +0.92 MiB vs 25.62 | 3 each |
| Native Wayland + Mesa software OpenGL | 126.65, 126.51, 126.66 | 126.61 | -0.49 MiB vs 127.10 | 40 each |
| Native Wayland + Qt Quick software scene graph | 30.45, 30.40, 30.39 | 30.41 | +0.92 MiB vs 29.49 | 6 each |

The native Wayland smoke test passed on the private Weston/Pixman socket with `DISPLAY` unset. These are idle process measurements only. They do not contain 1,000/10,000/100,000-entry population, peak, or post-return recovery samples; they do not establish a leak or allocator retention pattern. Mesa PSS remains much higher than offscreen/software-scene-graph PSS, consistent with the earlier attribution to the software OpenGL stack. The permanent backend was not changed.

The memory measurement script reports one idle thread count alongside RSS/PSS. Directory-size memory and thread trends remain unmeasured because the existing app has no test-only directory launch control and introducing one would alter application behavior outside the requested validation scope.
