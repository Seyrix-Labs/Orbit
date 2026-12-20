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
