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

## Phase 0.2.2 final filesystem validation

**Date:** 2026-12-20. **Baseline:** `f63e6a6`. **Build:** GCC 16.2.1, Qt 6.12.1, x86_64 Linux. Timings below use the existing `QElapsedTimer` monotonic clock.

| Check | Result |
|---|---|
| Debug build and CTest | Pass, 2/2 tests; filesystem suite 13.59 s |
| Release build and CTest | Pass, 2/2 tests; filesystem suite 10.35 s |
| ASan/UBSan build and CTest, leak detection enabled | Pass, 2/2 tests; filesystem suite 32.47 s |
| Native Wayland smoke, Mesa software OpenGL | Pass on private Weston 15.0.1 headless/Pixman, `DISPLAY` unset |
| Native Wayland smoke, Qt Quick software scene graph | Pass on the same private compositor |

Focused Release probes measured 1,000-entry enumeration plus sort at 50 ms, 10,000 entries at 52 ms, and a 10,000-entry filter at 50 ms. Their `QTRY_*` checks use 50 ms polling, so these are coarse observed completion bounds, not precise operation latencies. The 100,000-entry model test reported first batch at 285 ms and completion with sort at 409 ms. It observes `rowsInserted`, `state == ready`, and row count. The repeated-navigation test reported median/p95/p99/maximum 1 ms timer heartbeat delays of 9/11/13/13 ms. That profile mixes enumeration, sorting and filtering; it measures event-loop timer delivery, not rendering.

### Populated-directory memory and timings

Three runs were collected for each size and configuration (36 runs total). The temporary in-repository validation driver linked `orbit_filesystem` and created a 960×640 `QQuickWindow`; it did not load Orbit's full QML screen. This isolates model population under the three Qt platform/scene-graph configurations, but its absolute idle PSS is not comparable to the full-app baselines above. `QElapsedTimer` supplied monotonic timing. `/proc/<pid>/smaps_rollup` and `/proc/<pid>/status` were sampled every 20 ms and at phase boundaries. Peaks below are sampled peaks, not absolute peaks. Memory is MiB (1024 KiB); values are means across runs except enumeration peak ranges (minimum to maximum of the three run peaks) and times (median).

| Configuration | Entries | Initial idle RSS/PSS | Enumeration peak RSS/PSS | Settled RSS/PSS | Highest sort/filter RSS/PSS | Recovered empty RSS/PSS | Idle/peak threads |
|---|---:|---:|---:|---:|---:|---:|---:|
| Offscreen | 0 | 33.2/12.7 | 33.2/12.7 | 33.2/12.7 | 33.2/12.7 | 33.2/12.7 | 2–3/3 |
| Offscreen | 1,000 | 33.3/12.8 | 34.6–34.8/13.9–14.1 | 34.6/14.0 | 34.9/14.3 | 34.9/14.3 | 2–3/3 |
| Offscreen | 10,000 | 33.3/12.7 | 44.2–45.5/23.7–24.9 | 45.0/24.4 | 48.4/27.9 | 47.5/26.9 | 2–3/3 |
| Offscreen | 100,000 | 33.2/12.7 | 140.6–142.0/120.0–121.4 | 141.1/120.5 | 169.6/149.2 | 160.4/139.9 | 2–3/3 |
| Wayland + Mesa software OpenGL | 0 | 165.0/112.5 | 164.9–165.8/112.6–113.0 | 165.8/112.9 | 167.6/114.3 | 167.5/113.0 | 39–40/40 |
| Wayland + Mesa software OpenGL | 1,000 | 165.0/112.1 | 168.6–168.8/115.3–115.4 | 168.7/115.3 | 169.1/115.4 | 169.0/114.4 | 39/40 |
| Wayland + Mesa software OpenGL | 10,000 | 165.0/112.9 | 177.7–177.9/123.2 | 177.8/123.2 | 180.8/126.2 | 180.7/126.1 | 39/40 |
| Wayland + Mesa software OpenGL | 100,000 | 164.9/112.9 | 277.1–292.1/222.7–237.4 | 282.3/227.7 | 320.6/266.2 | 293.8/239.2 | 39–40/40 |
| Wayland + Qt Quick software scene graph | 0 | 47.0/20.5 | 46.8–47.2/20.5–20.6 | 47.0/20.6 | 49.8/21.9 | 49.6/21.9 | 5–6/6 |
| Wayland + Qt Quick software scene graph | 1,000 | 46.9/20.5 | 48.1–50.9/21.8–23.1 | 49.9/22.7 | 51.2/23.4 | 51.1/23.4 | 5–6/6 |
| Wayland + Qt Quick software scene graph | 10,000 | 47.0/20.5 | 59.7–60.0/30.7–30.8 | 59.9/30.8 | 62.9/33.7 | 62.8/33.7 | 5/6 |
| Wayland + Qt Quick software scene graph | 100,000 | 47.0/20.5 | 156.8–168.6/127.7–139.5 | 161.5/132.5 | 197.6/168.5 | 180.9/151.8 | 5/6 |

The timing table reports median milliseconds across three runs. Empty directories have no first inserted batch.

| Configuration | Entries | First batch | Enumeration ready | Name sort | Size sort | Modified sort | Filter | 20 rapid filters |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Offscreen | 0 | — | 2 | 1 | 1 | 1 | 0 | 0 |
| Offscreen | 1,000 | 3 | 5 | 1 | 1 | 1 | 1 | 1 |
| Offscreen | 10,000 | 31 | 43 | 8 | 4 | 4 | 4 | 5 |
| Offscreen | 100,000 | 317 | 469 | 104 | 49 | 50 | 56 | 56 |
| Wayland + Mesa software OpenGL | 0 | — | 5 | 3 | 2 | 3 | 2 | 2 |
| Wayland + Mesa software OpenGL | 1,000 | 4 | 10 | 4 | 3 | 2 | 3 | 3 |
| Wayland + Mesa software OpenGL | 10,000 | 32 | 47 | 10 | 7 | 6 | 6 | 6 |
| Wayland + Mesa software OpenGL | 100,000 | 342 | 505 | 106 | 60 | 61 | 65 | 66 |
| Wayland + Qt Quick software scene graph | 0 | — | 3 | 1 | 1 | 1 | 1 | 1 |
| Wayland + Qt Quick software scene graph | 1,000 | 4 | 6 | 1 | 1 | 1 | 1 | 1 |
| Wayland + Qt Quick software scene graph | 10,000 | 31 | 44 | 8 | 5 | 5 | 5 | 5 |
| Wayland + Qt Quick software scene graph | 100,000 | 314 | 462 | 108 | 62 | 56 | 69 | 65 |

Completion used `rowsInserted` for first batch, ready state plus row count for enumeration/recovery, and `modelReset` for sort/filter completion. Empty-directory recovery is the first measured state after returning from the populated directory; the 100k recovery values show substantial retained resident memory. No allocator cache was released or measurement manipulated.

### Heartbeat profiles

A 1 ms `QTimer` recorded event-loop delay separately for each operation. The table aggregates per-run profiles across sizes/configurations: median of run medians, and maximum observed run p95/p99/max. Short operations sometimes produced too few timer ticks for a meaningful per-run percentile; 35–36 of 36 profiles were available per operation. These values measure Qt event-loop timer delivery, not rendered frame pacing.

| Operation | Median of run medians | Maximum run p95 | Maximum run p99 | Maximum delay |
|---|---:|---:|---:|---:|
| Enumeration | 0 ms | 6 ms | 7 ms | 18 ms |
| Name sorting | 0 ms | 5 ms | 11 ms | 11 ms |
| Size sorting | 0 ms | 5 ms | 11 ms | 11 ms |
| Modification-time sorting | 0 ms | 6 ms | 13 ms | 13 ms |
| Filename filtering | 0 ms | 5 ms | 11 ms | 11 ms |
| 20 rapid filter changes | 0 ms | 5 ms | 10 ms | 10 ms |

### Repeated 100k navigation

Each configuration ran three fresh-process traces. Each trace enumerated 100,000 entries, returned to empty, then repeated 100k-to-empty navigation three times, sampling after a 100 ms natural settle. Mean recovered PSS across the three processes was:

| Configuration | First empty recovery | Repeat 1 | Repeat 2 | Repeat 3 |
|---|---:|---:|---:|---:|
| Offscreen | 139.9 MiB | 223.5 MiB | 224.1 MiB | 224.4 MiB |
| Wayland + Mesa software OpenGL | 239.2 MiB | 319.9 MiB | 319.9 MiB | 319.9 MiB |
| Wayland + Qt Quick software scene graph | 151.8 MiB | 236.0 MiB | 237.4 MiB | 237.8 MiB |

The process retained a large additional amount after the first repeated round trip, then changed little over the next two. This shows incomplete recovery and a short observed plateau; it does not establish a leak or allocator cause. More cycles and a longer settle are needed to classify longer-term growth.

### TSan and ownership review

The filesystem library and tests link without Qt Quick, but still use Qt Core `QThreadPool`, queued QObject delivery and worker `QWaitCondition`. TSan CTest failed again with the `QWaitCondition::~QWaitCondition` versus `QWaitCondition::wait` report. The smoke test also reported Qt QML/libc shutdown activity and a TSan thread-registry failure. No report identifies an Orbit model field or worker callback body. No report was suppressed; TSan is not a pass.

A deliberate two-`std::thread` race was detected (exit 66, one race warning), confirming the runtime can detect a simple race. This does not validate Qt synchronization. Source review found workers capture the model as queued-call context, read shared atomic cancellation flags, and check cancellation/generation in model-thread callbacks. Destruction sets current enumeration/view cancellation flags and waits for the model-owned pool before closing inotify. Obsolete requests cancel their own flags before scheduling the next generation. Existing tests cover cancellation, stale-generation rejection and destruction during enumeration. This review is not a definitive sanitizer result.

A definitive future run requires Qt 6.12.1 Core (including `QThreadPool`/`QWaitCondition`), Test, QML/Quick and the transitive C/C++ runtime dependencies built with compatible TSan instrumentation, plus Orbit and the model tests rebuilt with the same compiler/runtime. Run model-only tests, then GUI shutdown tests and the deliberate-race control with normal reports enabled and no broad suppressions.

## Phase 0.2.3 filesystem memory optimization

**Date:** 2026-12-20. **Baseline:** `08c45cd`. Release, GCC 16.2, Qt 6.12.1. The retained `orbit_memory_benchmark` target links only the filesystem model and Qt Core. It samples Linux `smaps_rollup` every 20 ms during transitions, then reports RSS/PSS, PSS anonymous/file components, live rows and thread count. Qt's private pool queue depth is not exposed by this driver. Source review confirms the pool limit is two threads and reset swaps both model lists for empty lists, making their live size and capacity zero.

Reproduce with the existing repository fixtures:

```sh
cmake --build build/release --target orbit_memory_benchmark
QT_QPA_PLATFORM=offscreen ./build/release/orbit_memory_benchmark "$PWD/build/populated-fixtures/n1000" "$PWD/build/populated-fixtures/empty" 1000
QT_QPA_PLATFORM=offscreen ./build/release/orbit_memory_benchmark "$PWD/build/populated-fixtures/n10000" "$PWD/build/populated-fixtures/empty" 10000
QT_QPA_PLATFORM=offscreen ./build/release/orbit_memory_benchmark "$PWD/build/populated-fixtures/n100000" "$PWD/build/populated-fixtures/empty" 100000 20
```

The 100k command records populated memory immediately and at 1, 5 and 30 seconds, then records the first empty return immediately and at 1, 5 and 30 seconds. It performs 20 further populated/empty round trips. CSV memory units are KiB; RSS/PSS are process values and anonymous/file are PSS components.

### Attribution and changes

Previously each `Entry` stored native filename, native absolute path, display filename and display absolute path. `m_entries` and `m_visible` both owned full `Entry` objects; sort/filter also built a full-entry result. The change stores one entry array, stores sorted visible indices, and constructs absolute paths from the current directory plus preserved filename only when a role is requested. Batches move entries into the source array. Reset swaps source and visible lists with empty lists to release their capacities. Metadata and symlink handling are unchanged.

This removes two per-entry path objects/allocations, one full visible `Entry` copy, and full-entry sort/filter result copies. Sorting uses the same fields and native-name tie-break. Native bytes and display text remain owned because invalid-byte names require distinct byte-preserving and escaped representations. The model pool limit, cancellation tokens and generation checks are unchanged.

### Offscreen measurements

One run, QCore-only benchmark, values in MiB. Empty baseline was measured after the initial empty navigation became ready. Populated values were measured after sorting completed. Incremental PSS is populated PSS minus empty baseline.

| Entries | Empty baseline RSS/PSS | Populated RSS/PSS | Incremental PSS |
|---:|---:|---:|---:|
| 1,000 | 13.13/3.48 | 13.75/3.98 | 0.50 |
| 10,000 | 13.04/3.43 | 17.21/7.48 | 4.05 |
| 100,000 | 13.04/3.44 | 57.92/48.20 | 44.76 |

The prior 100k minimal-Quick-window run in this document measured 120.5 MiB settled PSS from a 12.7 MiB baseline (107.8 MiB incremental). The current QCore-only run is a different harness, so this is not a controlled comparison; its 44.8 MiB incremental result is about 58% lower and consistent with the removed copies. Existing asynchronous batch, sort/filter, cancellation and heartbeat tests exercise operation latency and GUI-thread responsiveness. The model memory driver contains no rendering path.

### 100k return and settling

| Point | RSS MiB | PSS MiB | Live rows | Threads |
|---|---:|---:|---:|---:|
| Empty baseline | 13.04 | 3.44 | 0 | 3 |
| Populated, immediate | 57.92 | 48.20 | 100,000 | 3 |
| Populated, 1 / 5 / 30 s | 58.17 | 48.21 | 100,000 | 1 |
| First empty return, immediate | 48.18 | 38.21 | 0 | 2 |
| First empty return, 1 / 5 / 30 s | 48.18 | 38.21 | 0 | 1 |
| Empty after cycle 20 | 74.66 | 64.69 | 0 | 2 |

Sampled peak was 84.66 MiB RSS / 74.69 MiB PSS. First empty-return memory stayed stable through 30 seconds. Empty-state PSS then rose in steps during cycles 1–4 and was effectively flat from cycle 5 through 20 (final change below 0.02 MiB). The model had zero live rows and its reset containers had zero size/capacity. This demonstrates process-level retention after repeated allocation churn; allocator caching or fragmentation is plausible, but no heap profiler was used to identify the allocator source and this is not evidence of a live-entry leak. No allocator trimming was used.

The 50% incremental populated-memory objective is approximately met by the non-identical harness comparison above. The empty-return objective is not met: cycle-20 empty PSS is 61.25 MiB above baseline. The no-progressive-growth objective is met only after an initial rise through cycle 4, not across the full trace starting at cycle 1. Exact queued request counts and live allocation totals are unavailable from Qt's public model/pool interfaces; RSS/PSS measure resident memory rather than live allocator blocks.

The focused post-change Release test reported 1k enumeration/sort at 50 ms, 10k at 52 ms, and 100k first batch / ready-with-sort at 264/355 ms. The previous recorded 100k baseline was 281/403 ms. The 1k/10k QTRY-based values are polling-granularity bounds; on this run the 1 ms heartbeat during 100 mixed navigations and sort/filter changes had median/p95/p99/max delays of 9/10/11/12 ms, compared with the prior 9/11/13/13 ms run. These runs show no responsiveness regression.

Release, Debug and ASan/UBSan CTest with leak detection each passed 2/2. Native Wayland smoke passed on private Weston 15.0.1 headless/Pixman with `DISPLAY` unset and `QT_QUICK_BACKEND=software`. Full TSan remains deferred as requested; the unchanged failing configuration was not rerun.

No new functional defect was confirmed. Debug, Release, ASan/UBSan and both private native Wayland smoke configurations passed. The populated memory driver used a minimal Quick window rather than Orbit's complete QML scene, so its absolute totals are not full-application memory figures. Headless checks do not establish physical GPU rendering or display pacing.

## Phase 0.2.4 allocator retention investigation

**Date:** 2026-12-20. **Comparison:** pre-optimization `08c45cd` versus `28b2b50`. Both used the same QCore-only benchmark source, 100,000-entry and empty fixtures, GCC 16.2.1, `-O3 -DNDEBUG`, Qt 6.12.1, glibc 2.44, offscreen QPA, 20 ms sampling, 30-second populated and first-empty settling, and a final 3-second empty settle. Three fresh processes per revision ran serially. The old revision was built in an isolated detached worktree; the active tree was not switched. No allocator or system configuration was changed.

### Controlled results

Mean PSS and glibc `mallinfo2()` values across the three runs, in MiB (1024 KiB):

| State | `08c45cd` PSS | `28b2b50` PSS | Pre `uordblks` / `fordblks` | Current `uordblks` / `fordblks` |
|---|---:|---:|---:|---:|
| Initial empty | 3.32 | 3.32 | 0.13 / 0.38 | 0.13 / 0.38 |
| Populated 100k | 112.15 | 47.22 | 70.34 / 39.56 | 10.09 / 24.05 |
| First empty, settled 30 s | 112.15 | 37.23 | 16.16 / 93.77 | 0.16 / 34.01 |
| Empty after cycle 4 | 178.41 | 60.01 | 16.17 / 160.83 | 0.17 / 56.74 |
| Empty after cycle 10 | 185.36 | 63.85 | 16.18 / 167.89 | 0.17 / 60.58 |
| Empty after cycle 20 | 189.45 | 65.04 | 16.19 / 172.43 | 0.18 / 61.76 |

Final-empty PSS ranges were 175.96–193.64 MiB before and 63.85–67.41 MiB after. The 100k populated mean fell by 64.93 MiB (about 58%). Final-empty mean fell by 124.41 MiB (about 66%). The current implementation materially reduces live model and transient sort/filter storage, while repeated allocation still leaves allocator pages resident. `fordblks` is free space in glibc arenas; it is not live application data. At final empty, current `uordblks` was only 0.18 MiB while `fordblks` averaged 61.76 MiB. `hblkhd` was zero at those points. RSS anonymous PSS tracked arena retention. After each ready state, the model reported zero rows; reset swaps its entry and visible lists to empty containers. The benchmark waits for enumeration and view-sort completion before sampling, then settles.

This identifies glibc arena retention and page residency as the principal source of post-navigation residual memory. The counters do not distinguish reusable free chunks from internal fragmentation, so fragmentation was not quantified. `malloc_info()`'s per-arena XML breakdown was not needed to establish that the retained bytes are free and trim-reclaimable; no individual live blocks were attributed to Orbit or Qt. No heap profiler was available in this run.

### Separate trim diagnostic

One additional fresh current-revision process completed the same 20-cycle workload. Natural final-empty PSS was 69.86 MiB. Calling `malloc_trim(0)` after the model was empty and settled reduced PSS immediately to 27.41 MiB (RSS 79.98 to 37.53 MiB). `uordblks` remained 0.17 MiB; allocator arena free space changed from 66.57 to 50.60 MiB. This confirms that a large part of resident memory was reclaimable allocator storage. The remaining PSS includes process, Qt and other mappings and is not assigned solely to Orbit. Trimmed values are diagnostic and excluded from every normal comparison. Production does not call `malloc_trim`.

### Full application and validation

The native Wayland startup smoke passed with Weston 15.0.1 headless/Pixman, `DISPLAY` unset, and `QT_QUICK_BACKEND=software`; Release CTest passed 2/2. A temporary build-only full Orbit/QML probe was also launched with native Wayland and the same software scene graph. Its instrumented directory request did not report a ready state within the 90-second diagnostic timeout, including the 10k fixture, so it produced no valid post-navigation full-app comparison. The probe did not alter production source; the UI navigation measurement remains unverified. No production code changed in Phase 0.2.4, so Debug and ASan/UBSan suites were not rerun. TSan remains deferred.

The repeated-cycle growth after optimization is attributable primarily to free arena storage rather than live model entries at the sampled empty checkpoints. The optimization remains actionable and effective; the residual allocator footprint is not a reason to add unconditional trimming or pursue an arbitrary RSS target. Phase 0.3 was not started.

## Phase 0.2.5 full-application navigation probe

**Date:** 2026-12-20. **Build:** Release, Qt 6.12.1, native Wayland, Qt Quick software scene graph. **Compositor:** private Weston headless/Pixman, 1024×768, `DISPLAY` unset. Run the reproducible probe with:

```sh
cmake --build build/release -j2
python3 tools/measure_full_application.py ./build/release/orbit \
  --fixtures ./build/phase-0.2.5-fixtures --runs 3
```

The script creates isolated 0/1/1,000/10,000/100,000-entry fixtures, starts private Weston, and runs the actual Orbit executable with the full `Main.qml` scene. Each fresh process checks 23 navigation transitions, including three large-directory round trips, parent/back/forward, rapid cancellation, missing-path recovery, sorting/filtering, a file created during 10,000-entry enumeration, and shutdown during active 100,000-entry work. It checks model row count, the QML `ListView.count`, and a SHA-256 of sorted model names against independent `scandir` results. The missing path is the negative readiness control: it must reach `error`, not `ready`, and then recover on a valid request. With `ORBIT_VALIDATION_TRACE=1`, diagnostic lines record request, worker scheduling/start, enumeration completion, first inserted batch, cancellation, and model-ready with generation, monotonic timestamp, and native path bytes. PSS/RSS peak sampling is at 50 ms; the 1 ms GUI heartbeat is active only during navigation.

All three runs passed. Across them, initial RSS was 65.50–65.68 MiB and PSS 29.71–31.04 MiB; process-to-initial-model-ready was 286–356 ms. Three-second idle CPU samples were 1%, 1%, and 2% of one core; thread count was 6 each time. Timings below are median with observed range, measured from each request:

| Fixture | First batch | Model ready and QML count |
|---|---:|---:|
| 0 | no inserted batch | 3–4 ms |
| 1 | 0–1 ms | 1–2 ms |
| 1,000 | 12–13 ms | 26–27 ms |
| 10,000 | 115–123 ms | 189–204 ms |
| 100,000, first visit per process | 1,075 ms (1,004–1,128) | 1,458 ms (1,384–1,504) |
| 100,000, later round trips | 445–470 ms | 567–601 ms |

For the populated 100,000-entry state, RSS was 116.0–116.4 MiB and PSS 78.1–78.6 MiB. The 50 ms sampled peaks were 116.3–116.7 MiB RSS and 78.4–78.9 MiB PSS. After returning to the empty fixture, RSS was 104.1–104.4 MiB and PSS 67.1–67.2 MiB, about 36.2 MiB above the initial PSS mean. No allocator trimming was used. The maximum 1 ms timer-delivery delay during navigation was 42–54 ms. These are private software-rendered Wayland measurements, not physical GPU or frame-pacing results.

### Timeout investigation and limits

The old Phase 0.2.4 runner remains in ignored `build/run_fullapp_memory_phase024*.py` files. It launches an executable in `build/allocator-fullapp-28b2b50`, which is no longer present, and its temporary instrumented application source was not retained. Its log contains no navigation events or signal trace. The old 90-second timeout therefore cannot be reconstructed from the retained evidence or attributed conclusively to model, QML, worker, or readiness detection.

The retained actual-executable probe above reaches ready for every fixture and validates the complete scene. Its empty-directory readiness and deferred QML count snapshot checks were corrected, but neither defect explains the historical 10,000-entry timeout. That timeout remains an inconclusive incident because the old executable, temporary probe source, and useful trace are unavailable. Separately, current full-application integration passed in three fresh 23-transition runs; this closes the present integration check without identifying the historical cause.

## Phase 0.2.6 natural recovery

**Date:** 2026-12-20. Release, GCC 16.2, Qt 6.12.1, glibc 2.44, x86_64. Model-only before/after runs used the same fixtures, offscreen Qt, 20 ms `/proc/self/smaps_rollup` sampling, 20 cycles at 100k, and 30 seconds of final natural settling. Memory is KiB. Each row is a fresh process. `op` is initial population plus sort latency; `used/free` are glibc `uordblks/fordblks` at final empty.

| Size | Run | Initial RSS/PSS | Populated RSS/PSS | Peak RSS/PSS | Final empty RSS/PSS | Final anon PSS | op ms | used/free |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 1k | before 1 | 13312/3375 | 13948/3889 | 14228/4013 | 14228/3919 | 1720 | 17 | 147/608 |
| 1k | before 2 | 13392/3382 | 14028/3895 | 14308/4019 | 14308/3926 | 1720 | 18 | 147/608 |
| 1k | before 3 | 13388/3382 | 14024/3895 | 14304/4019 | 14304/3926 | 1720 | 17 | 147/608 |
| 1k | after 1 | 13368/3388 | 14004/3902 | 14168/4034 | 14168/3816 | 1604 | 13 | 147/468 |
| 10k | before 1 | 13372/3386 | 17644/7535 | 17728/7619 | 16968/6610 | 4400 | 165 | 148/3283 |
| 10k | before 2 | 13380/3385 | 17652/7535 | 17736/7619 | 16976/6609 | 4404 | 169 | 148/3283 |
| 10k | before 3 | 13392/3405 | 17664/7554 | 17776/7666 | 17016/6657 | 4428 | 165 | 148/3311 |
| 10k | after 1 | 13364/3391 | 17500/7404 | 17732/7636 | 16972/6626 | 4408 | 43 | 149/3294 |
| 100k | before 1 | 13380/3394 | 58844/48735 | 90312/79954 | 80072/69713 | 67500 | 783 | 177/66342 |
| 100k | before 2 | 13380/3381 | 58620/48499 | 89248/78867 | 79008/68627 | 66432 | 791 | 177/65278 |
| 100k | before 3 | 13392/3394 | 58640/48519 | 85592/75233 | 75352/64993 | 62764 | 746 | 177/61610 |
| 100k | after 1 | 13372/3377 | 58268/48150 | 82156/71789 | 71916/61550 | 59348 | 723 | 176/58195 |
| 100k | after 2 | 13368/3390 | 57956/47855 | 80760/70410 | 70520/60170 | 57960 | 673 | 177/56802 |
| 100k | after 3 | 13348/3410 | 58904/48843 | 86280/75970 | 76040/65729 | 63496 | 619 | 177/62342 |

The temporary path removal improved baseline-adjusted final 100k PSS by 7.96 and 8.27 MiB in two runs; the third was 0.70 MiB higher. All three after runs still finished 55.5–60.9 MiB above their own initial PSS, so the 10 MiB target is not met. Empty-state PSS rose in steps early in the 20 cycles and was nearly flat across cycles 15–20.

The model owns native filename bytes and a display `QString` per entry. Enumeration publishes 256-entry queued batches. Sort/filter workers keep implicit-shared entry snapshots and index results; obsolete workers and queued callbacks retain their captures until completion, guarded by the existing cancellation and generation checks. Reset swaps the model lists empty. Final empty model-only samples had zero rows, about 0.17 MiB glibc `uordblks`, and 55.5–60.9 MiB `fordblks`. `malloc_info()` showed three arenas in a baseline 100k run, with free `rest` chunks of about 16.1, 17.4, and 31.2 MiB. These are free allocator chunks, not live model rows; internal fragmentation was not separately quantified.

Each old entry built an absolute `QString` path and a `QFileInfo` solely for icon selection. The change uses the existing display name and preserves the `location-home` key by comparing native parent/name bytes once per entry. It removes that per-entry path work without changing filename storage, metadata, sorting, filtering, worker ownership, or cancellation. No allocator trimming or system allocator setting was used.

The full-app comparison used private Weston headless/Pixman and native Wayland. Three before runs passed 59 transitions and 20 100k-to-empty round trips: empty baseline PSS 31.76–31.85 MiB; populated 100k 79.996–84.152 MiB; first return after 30 seconds 64.66–66.36 MiB; final empty after 30 seconds 69.92–74.09 MiB. One after run passed the same 59 transitions: empty baseline 31.05 MiB PSS, populated 74.78 MiB, sampled peak 76.85 MiB, first return after 30 seconds 64.79 MiB, and final empty after 30 seconds 66.83 MiB. The final empty state remained 35.78 MiB over baseline. Three after runs were not collected before the execution cap, so full-app acceptance is not established.

Full-app first-batch/ready latency was 12–13/26–28 ms at 1k and 119–124/199–202 ms at 10k across the three before runs; the single after run measured 8/23 ms and 88/166 ms. At 100k the before runs ranged 448–1,170/574–1,543 ms; after measured 531/655 ms. The after timings are within the before ranges, but one process is insufficient to establish a three-process comparison. Full-app matched before/after memory at 1k and 10k was not recorded. Filtering and alternate sort modes passed functional checks; separate final latency comparisons for those operations were not collected.

An uninstrumented full app measured 0.000% one-core idle CPU over 30 seconds in each of three before runs and the single after run, with validation tracing and heartbeat inactive. Probe heartbeat maxima were 23/40/23 ms before and 23 ms after. Synchronous validation name conversion/hash took at most 10/11/20 ms before and 18 ms after. A 40 ms heartbeat occurred with an 11 ms hash, so hashing does not explain every delay. The earlier 42–54 ms range was not reproduced; QML/model updates and scheduling remain possible causes.

### Phase 0.2.6 validation and blockers

- Debug CTest: pass, 2/2. Release CTest: pass, 2/2. ASan/UBSan with `ASAN_OPTIONS=detect_leaks=1`: pass, 2/2.
- The after full-app run passed model/QML counts, content hashes, history, sorting/filtering, monitoring, cancellation, shutdown during active 100k work, and 20 repeated 100k-to-empty round trips. Model-only completed three fresh 100k runs.
- The 10 MiB recovery objective is unmet in both benchmarks. The final 1k and 10k model comparisons have one after process each; the full-app after comparison has one process and lacks matched before/after small-directory memory. These sample counts do not meet the requested three-process comparisons.
- ASan/UBSan detected no CTest leaks. Compact storage, generation-scoped resources, and page-backed storage were not attempted; current measurements do not establish that they would return pages naturally. TSan and physical GPU checks remain assigned to later phases. Phase 0.2.7 was not started.

## Phase 0.2.6.1 reclaimable directory storage evaluation

**Date:** 2026-12-20. Source baseline: `3a65774`. Build: Release, GCC 16.2.1, Qt 6.12.1, glibc 2.44, x86_64. Model-only runs used the existing 1k/10k/100k fixtures, Qt offscreen, 20 ms `/proc/self/smaps_rollup` sampling, and three fresh processes per size. The 1k/10k runs returned to empty and settled naturally for 30 seconds. Each 100k run performed 20 100k-to-empty round trips and settled the final empty model for 30 seconds. No allocator trim was called. The complete-application runs used the same fixtures in three fresh Release processes, private Weston/Pixman, native Wayland, `QT_QUICK_BACKEND=software`, and 30-second initial and final empty settling. Each app process passed 59 transitions, including 20 large-directory round trips. Memory is MiB (1024 KiB); ranges are across fresh processes.

### Controlled baseline

| Entries | Initial RSS/PSS | Populated RSS/PSS | Sampled peak RSS/PSS | Final empty RSS/PSS | Final PSS minus baseline | Population + sort |
|---:|---:|---:|---:|---:|---:|---:|
| 1,000 | 13.04–13.11 / 3.29–3.31 | 13.66–13.73 / 3.79–3.81 | 13.82–13.89 / 3.92–3.94 | 13.82–13.89 / 3.71–3.72 | 0.40–0.42 | 13–15 ms |
| 10,000 | 13.00–13.05 / 3.27–3.30 | 17.09–17.23 / 7.24–7.34 | 17.27–17.32 / 7.42–7.45 | 16.53–16.58 / 6.43–6.47 | 3.16–3.18 | 132–135 ms |
| 100,000 | 13.06–13.08 / 3.30–3.31 | 57.25–57.63 / 47.37–47.74 | 80.65–83.99 / 70.54–73.86 | 70.65–74.00 / 60.74–63.86 | 57.44–60.57 | 597–619 ms |

At 100k empty after cycle 20, glibc `uordblks` was 0.172–0.173 MiB and `fordblks` was 57.25–60.57 MiB. `malloc_info()` showed three arenas. Their free `rest` chunks were 16.1 MiB, 17.2–17.6 MiB, and 23.5–27.2 MiB. This accounts for nearly all reported glibc free arena bytes and confirms that the retained resident memory is predominantly free allocator storage at the sample point, not live model rows. Across the late 100k cycles, empty PSS still rose by 4.4–8.6 MiB from cycles 5 to 20 in these runs; the no-growth acceptance condition is not met.

For the 1k/10k final empty checkpoints, glibc allocated/free/arena counters were 0.144/0.457/0.602 MiB and 0.145–0.146/3.217–3.222/3.363–3.367 MiB, respectively. The model benchmark observed three threads at initial/populated/peak checkpoints and one at final empty for all sizes. CSV and per-process `malloc_info()` XML for every run are retained under ignored `build/phase026-final-model-*` files.

The current full application measured empty baseline RSS/PSS of 68.3–68.7 / 31.0–31.1 MiB, 100k populated RSS/PSS of 111.5–112.1 / 74.1–74.7 MiB, sampled peak RSS/PSS of 114.0–115.1 / 76.7–77.7 MiB, and final empty RSS/PSS of 104.2–105.3 / 66.6–67.6 MiB after 30 seconds. Recovery remained 35.6–36.6 MiB over baseline. Empty PSS rose a further 2.4–3.0 MiB across the 20 repeated round trips after the first settled return. Threads were five empty and six populated. At the populated 100k checkpoint, glibc reported 20.5 MiB allocated, 21.2–21.7 MiB free, and 41.7–42.2 MiB in arenas. Per-transition allocator counters are retained in the full-app JSONL. Idle CPU stayed at 0.000% of one core for 30 seconds.

First-visit full-app timings across the three processes were 9 ms first batch / 23–26 ms ready at 1k, 86–88 / 165–171 ms at 10k, and 400–437 / 520–558 ms at 100k. Probe heartbeat maximums were 25, 29, and 30 ms. A verbose Release filesystem test measured 1k enumeration plus sort at 51 ms, 10k enumeration plus sort at 263 ms, 10k filtering at 50 ms, 100k first batch / ready at 294 / 405 ms, and a 1 ms timer heartbeat median/p95/p99/max of 9/11/18/20 ms. These test timings include fixture and QtTest polling overhead and are not standalone latency distributions.

### Reclaimable storage prototype

An isolated, non-production prototype used a `std::pmr::monotonic_buffer_resource` with a narrow Linux `mmap` upstream. It stored 100,000 compact metadata records in a `std::pmr::vector` and native/display filename bytes in a contiguous `std::pmr::vector<char>`, referenced by offsets. The 100k ASCII fixture required 3.2 MB of metadata and 2.4 MB of name bytes. Destruction of that generation unmapped its backing pages and reduced PSS from 6,684 KiB to 434 KiB (a 6.10 MiB drop) without allocator trimming. The prototype demonstrates that this backing strategy releases its own pages naturally.

The prototype did not exercise Qt roles, escaped invalid UTF-8, metadata/icon storage, batching, model resets, or worker callbacks, so that result alone did not establish Orbit recovery. It did justify an end-to-end candidate with generation ownership, the existing cancellation checks, and Qt-owned role values.

### Allocation-path analysis

Before the candidate, each entry owned a `QByteArray` native name, a `QString` display name, metadata, and an icon key. The worker built a complete `QList<Entry>`, then moved 256-entry `QList<Entry>` payloads into queued callbacks and the model. Qt's implicit sharing meant sort/filter snapshots did not immediately deep-copy every string, but they extended the source list's lifetime; each worker also built a separate visible-index list. Temporary display-name, icon-suffix, and role/path conversions used Qt/glibc allocations. Reset swapped the model lists empty, while canceled workers and queued callbacks could still own their captures until their generation checks ran.

At the baseline empty checkpoint, model rows and glibc allocated blocks were near zero while free arena storage remained 57.25–60.57 MiB across three arenas. The pool used up to two worker threads in addition to the owner thread. This identifies allocator-retained pages as the main model-only residual after live entries and pending work were gone. QML roles already returned owned `QVariant` values; the `ListView` and its visible delegates have separate Qt Quick lifetimes, which is why full-app PSS needs its own comparison. Generation sharing keeps mapped records alive until every worker or queued callback drops its owner, and local Qt views used by sort/filter never outlive that shared owner.

### Integrated generation storage candidate

The production candidate stores each generation's record vector, native filename bytes, and UTF-16 display names in a generation-owned `std::pmr::monotonic_buffer_resource` backed by private Linux `mmap` pages. Batch callbacks and sort/filter workers share the immutable generation owner rather than retaining per-batch Qt `QList<Entry>` payloads and implicit-shared entry snapshots. A loaded-entry count keeps view workers limited to batches already published. Model roles materialize owned Qt values; no view into the mapped storage escapes. Reset, cancellation, generation checks, incremental batch insertion, and the 256-entry batch size remain in force. Destroying the final generation owner unmaps its pages without allocator trimming.

The isolated Release build used GCC 16.2.1, Qt 6.12.1, and glibc 2.44. Model-only runs used Qt offscreen, three fresh processes per size, 20 ms `smaps_rollup` sampling, and 30 seconds of natural empty settling. The 100k runs each included 20 100k-to-empty round trips. Values below are PSS in MiB; timing is population plus sort.

| Entries | Initial empty PSS | Populated PSS | Final empty PSS | Final minus baseline | Population + sort |
|---:|---:|---:|---:|---:|---:|
| 1,000 | 3.31–3.33 | 3.78–3.81 | 3.45–3.47 | 0.145 | 13–17 ms |
| 10,000 | 3.31–3.33 | 7.37–9.39 | 3.66–3.68 | 0.355 | 127–136 ms |
| 100,000 | 3.28–3.32 | 40.80–42.78 | 5.12–5.16 | 1.83–1.84 | 587–623 ms |

For 100k, empty PSS rose only 20–24 KiB between cycles 5 and 20 in the three processes. Final empty allocator counters were 0.170 MiB allocated, 2.60 MiB free, and 2.77 MiB in glibc arenas. The baseline had 57.25–60.57 MiB free in three arenas. The mapped generation therefore returned the large directory pages naturally. The 1k and 10k results also returned close to each process's own empty baseline.

The complete application used three fresh Release processes, private Weston/Pixman, native Wayland, Qt Quick's software scene graph, all 0/1/1k/10k/100k fixtures, model/QML count and content-hash checks, and 30-second initial and final empty settling. Every run passed 59 transitions, including 21 observed 100k-to-empty returns, history, filtering/sorting, rapid cancellation, filesystem monitoring, failed-path recovery, and shutdown during active enumeration.

| Measurement | Three-process result |
|---|---:|
| Initial empty PSS | 31.0–31.2 MiB |
| First-visit 1k / 10k / 100k ready | 17–24 / 108–153 / 522–539 ms |
| First-visit 100k first batch | 394–420 ms |
| Populated 100k PSS | 67.0–71.1 MiB |
| Sampled peak PSS | 72.6–74.0 MiB |
| Final empty PSS after 30 seconds | 33.2–33.4 MiB |
| Final PSS minus that process's baseline | 2.18–2.28 MiB |
| Uninstrumented idle CPU over 30 seconds | 0.000% of one core in all runs |

Full-app PSS checkpoints during the repeated round trips varied by 0.45–0.95 MiB within each process. From cycle 5 to cycle 20, PSS increased by 188–207 KiB and glibc allocated bytes increased by 121–127 KiB. The 10 MiB recovery requirement passes with more than 7.7 MiB of margin, but this small full-app drift means the strict no-sustained-growth requirement is not claimed as passed. The model-only trace is flat after warmup. The full-app process also owns navigation history and QML/validation allocations outside the mapped generation; the measurements do not attribute the small drift to one of those owners.

### Validation and outcome

- Isolated Release CTest: pass, 2/2. Debug CTest: pass, 2/2. ASan/UBSan CTest with leak detection enabled: pass, 2/2; no sanitizer or leak reports.
- All three native Wayland full-app processes passed the 59-transition suite and active-work shutdown. Existing filesystem cases passed, including invalid UTF-8, symlinks, monitoring overflow, cancellation, and the new filter-during-batched-enumeration regression.
- The 10 MiB natural recovery target is met in model-only and full-app runs without `malloc_trim` or allocator replacement. Model-only PSS rose only 20–24 KiB from cycles 5 to 20. Full-app shows the small cycle-5-to-20 drift recorded above, so the all-criteria acceptance remains incomplete on the strict no-growth gate.
- Phase 0.2.7 was not started. CSV, allocator XML, and full-app JSONL measurements are retained under ignored `build/phase026-candidate/` files.

## Phase 0.2.6.3 final memory stability validation

**Baseline:** `e1ebc0d`. **Build:** Release, GCC 16.2.1, Qt 6.12.1, glibc 2.44. Model-only used Qt offscreen; the full application used private Weston/Pixman and native Wayland with the Qt Quick software scene graph. Three fresh full-app processes and three fresh model-only processes each completed 100 100k-to-empty round trips. The model-only extended trace completed 300 cycles. All samples were natural; no allocator trim was used.

### Cycle checkpoints

PSS and glibc counters below are KiB. Model-only baseline PSS was 3,342–3,377 KiB. Full-app settled empty baseline PSS was 31,761–31,770 KiB. Each full-app process also passed the existing content/hash, QML count, rapid cancellation, history, monitoring, failure-recovery and active-shutdown checks.

| Workload | Cycle 5 PSS | Cycle 20 PSS | Cycle 50 PSS | Cycle 100 PSS | Final empty after 30 s |
|---|---:|---:|---:|---:|---:|
| Model-only, three runs | 5,201–5,238 | 5,221–5,258 | 5,253–5,290 | 5,313–5,350 | 5,314–5,350 |
| Full app, three runs | 33,470–33,498 | 33,679–33,739 | 33,574–33,639 | 33,522–33,595 | 33,907–34,263 after the subsequent functional checks |

Full-app repeated-cycle PSS declined 134–218 KiB from cycle 20 to 100. Allocated glibc bytes changed +8 to +25 KiB from cycle 5 to 100, while free arena space increased 131–144 KiB. Final full-app PSS was 2.15–2.44 MiB over the settled baseline, within the 10 MiB natural-recovery threshold. The sampled peak PSS was 71.7–76.1 MiB. Threads were 5 at baseline and final empty. Cycle checkpoints had model rows and displayed rows at zero on empty returns. Validation hash work peaked at 28–65 ms per event and the heartbeat maximum was 25–30 ms; the 1 ms heartbeat and hashing are validation instrumentation and are inactive during the settled idle measurement.

The model-only extended run did not plateau under repeated direct `setPath` calls. At empty returns, PSS and glibc live allocated bytes were 5,222 KiB / 169 KiB at cycle 5, 5,339 / 223 at cycle 100, 5,443 / 280 at cycle 200, and 5,531 / 321 at cycle 300. Free glibc arena bytes fell from 2,666 to 2,514 KiB; arena size stayed 2,836 KiB, thread count stayed at 1–2, and the 30-second final sample was 5,531 KiB PSS with zero rows. Across the three 100-cycle model runs, live allocated bytes rose identically from 169 KiB at cycle 5 to 223 KiB at cycle 100. This is not a leak of mapped directory generations: empty resets release `m_entries`, and generation pages are unmapped when their final shared owner is destroyed. Queued callbacks and view workers hold generation owners only while their work is pending; every wait completed at the expected ready/empty state. The existing probe does not expose live generation count or mapped capacity directly, so those quantities were verified by ownership/source inspection rather than a dedicated runtime counter.

### Attribution and outcome

The small sustained model-only increase is explained by navigation history. Direct navigation (`action == 0`) appends the destination whenever it differs from the current path; alternating the same empty and 100k paths therefore retains two more history records per round trip. At 300 cycles the history has intentionally retained roughly 600 additional path visits. Back/forward requests move the history index and do not append records. This is intentional user-visible history state, not obsolete generation ownership or an allocator-only fluctuation. The QML `ListView` is virtualized and its delegate count remains bounded by the visible viewport; the probes found no evidence of delegate accumulation. Validation output is read by the driver per event rather than retained in the Orbit process.

The memory remains within 10 MiB of baseline after natural settling, and full-app cycle PSS reaches a plateau. However, direct-navigation history has no capacity limit and continues growing with navigation count. A history cap would discard user-visible back navigation and needs a product policy; no production change was justified within this phase. Therefore the overall acceptance is **not passed**: bounded retained memory has not been demonstrated for an indefinitely long direct-navigation session. No Phase 0.2.7 work was started.

The attempted trace-off comparison was invalid: `ORBIT_VALIDATION_TRACE` is tested for presence, so setting it to an empty string still enables tracing. No instrumentation-overhead conclusion is drawn from that run. Debug, ASan/UBSan, leak checks and separate native smoke tests were not rerun because production code did not change; the three full-app Wayland integration runs themselves passed. Detailed raw CSV/JSONL outputs and temporary drivers remain under ignored `build/phase0263-*` paths.

## Phase 0.2.6.4 bounded navigation history

**Baseline:** `57c2dee` (Phase 0.2.6.3). **Build:** Release, GCC 16.2.1, Qt 6.12.1, glibc 2.44. History is capped at 256 entries per `DirectoryModel`, including the current entry. Successful direct navigation truncates any forward branch, appends the destination, and evicts the oldest paired display/native path when needed. Failed, canceled, duplicate-current and refresh navigation do not change history. Separate model instances retain independent histories. Native history continues to use `QByteArray` paths.

Debug, Release, and leak-enabled ASan/UBSan CTest each passed 2/2. The filesystem suite exercised 255, 256, and attempted 257 entries, 1,024 direct navigations, eviction and oldest/newest traversal, branching, failure and cancellation at capacity, duplicate-current and refresh, invalid UTF-8 path bytes, and independent contexts. The complete existing filesystem suite still passed, including 100k enumeration, monitoring overflow, in-flight changes, and shutdown during active work.

Three fresh model-only Release processes each completed 300 100k-to-empty cycles and a final 30-second natural settle. KiB values below; cycle 128 is the first point at which the history has reached capacity.

| Run | Empty baseline PSS/RSS | Cycle 5 PSS | Cycle 20 PSS | Cycle 128 PSS | Cycle 300 PSS | Final empty PSS/RSS | Final live allocation | Ready latency median |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 3,352 / 13,332 | 5,212 | 5,236 | 5,348 | 5,388 | 5,388 / 15,740 | 251 KiB | 296 ms |
| 2 | 3,385 / 13,372 | 5,245 | 5,269 | 5,380 | 5,422 | 5,422 / 15,780 | 251 KiB | 290 ms |
| 3 | 3,363 / 13,340 | 5,222 | 5,246 | 5,358 | 5,398 | 5,398 / 15,748 | 251 KiB | 299 ms |

At cycles 128 and 300 all model-only histories were 256/255. Empty states reported zero live generations and zero generation-mapped bytes; populated states reported one generation and 79,593,472 mapped bytes. Threads were two at empty cycle samples and one after the final settle. From cycle 128 to 300, empty PSS rose 40–42 KiB and live glibc allocation rose 15 KiB by cycle 255, then stayed flat. The final PSS recovery was 2.00–2.03 MiB above each process baseline, within the 10 MiB requirement. Median repeated 100k enumeration-plus-sort latency was 290–299 ms; first populated navigation was 571–602 ms.

Three fresh native Wayland full-app Release processes each completed 301 observed 100k-to-empty returns, then passed content/QML, history, sort/filter, monitoring, cancellation, failed-path recovery, and active-work shutdown checks. Baseline and final values include RSS/PSS in KiB after the final 30-second natural settle.

| Run | Empty baseline RSS/PSS | Cycle 5 PSS | Cycle 255 PSS | Cycle 256 PSS | Cycle 300 PSS | Final empty RSS/PSS | 100k ready mean | Final history / generations |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| 1 | 70,048 / 31,769 | 33,470 | 37,063 | 33,571 | 33,899 | 72,468 / 34,128 | 511 ms | 256/255; 0, 0 bytes |
| 2 | 70,068 / 31,718 | 33,430 | 37,035 | 33,547 | 33,879 | 72,812 / 34,222 | 504 ms | 256/255; 0, 0 bytes |
| 3 | 70,188 / 31,818 | 33,541 | 37,126 | 33,638 | 33,966 | 72,952 / 34,339 | 504 ms | 256/255; 0, 0 bytes |

At every empty saturation checkpoint the full app reported zero live generations and zero generation-mapped bytes. Threads were six during cycle checkpoints and five at the final empty settle. Live glibc allocation was 8,287–8,290 KiB at cycle 257 and 8,459–8,467 KiB at cycle 300. The brief PSS rise at cycle 255 matched growth in free glibc arena space (about 6.2 MiB free, 14.7 MiB total); it naturally dropped at cycle 256 to 33.5–33.6 MiB as the arena returned to about 10.5 MiB. At cycle 300, PSS remained 33.9–34.0 MiB. Final settled PSS was 2.36–2.52 MiB above baseline, and RSS was 2.42–2.76 MiB above baseline. The 100k ready-time mean was 504–511 ms (median 516–518 ms, versus 567–601 ms in the previous full-app run); first-batch median was 388–390 ms. No material performance regression or obsolete generation retention was detected.

Overall Phase 0.2.6 acceptance is **passed**: history remained bounded, navigation semantics and native path bytes passed, natural recovery stayed within 10 MiB, post-saturation live allocation remained bounded, all requested Debug/Release/sanitizer/Wayland/filesystem checks passed, and no leak report was produced. Raw per-process measurements are retained under ignored `build/phase0264/` files. Phase 0.2.7 was not started.

## Phase 0.2.7 TSan environment validation — BLOCKED

At baseline `278ecda657d541a135bb1a893209e660f9382738`, the TSan build used GCC 16.2.1 Debug with `-fsanitize=thread -fno-omit-frame-pointer`, system Qt 6.12.1 shared libraries built without TSan, and glibc 2.44. The installed Clang 23.1.5 TSan runtime was checked separately. Both compiler runtimes detected a deliberate plain two-thread race on all three runs and stayed quiet for a mutex-protected control on all three runs. This validates the basic runtime controls only.

System Qt probes passed for QWaitCondition wait/wake, queued QObject invocation, and an offscreen Qt Quick window startup/shutdown. The minimal QThreadPool/`waitForDone()` probe emitted a `QWaitCondition::~QWaitCondition` versus `pthread_cond_timedwait` warning and a finished-worker thread-leak warning. Current Orbit TSan CTest was rebuilt and rerun (with `TSAN_OPTIONS=halt_on_error=0`): 0/2 passed. It repeats the QWaitCondition teardown warning; the GUI smoke path additionally reports Qt QML/libc shutdown accesses and Qt worker thread leaks. A prior run also encountered the sanitizer thread-registry CHECK failure. These results are not an application pass and were not suppressed.

The available, isolated route is a Clang 23 TSan build of Qt 6.12.1 Base and Declarative, including Core, Gui, Test, QML, Quick and Quick Controls 2, plus Qt Wayland's native platform plugin, followed by an Orbit build using that prefix and runtime. No Qt source checkout or cache was found. Estimated cost is 1–3 hours and 10–20 GiB temporary storage on the 16-logical-CPU host; 623 GiB is free. This estimate includes framework source/build/install and assumes existing development dependencies suffice. Qt's primary build instructions are [here](https://doc.qt.io/qt-6/linux-building.html), with Linux dependencies listed [here](https://doc.qt.io/qt-6.12/linux-requirements.html). No system packages, downloads, or framework build were performed. The required isolated build plus full acceptance matrix was not a reliable fit for the 90-minute phase budget.

No report identified a conflicting access to an Orbit-owned model field or callback. Since system Qt's pool and wait-condition code is uninstrumented and the TSan runtime also produced a registry failure in the prior suite, the reports cannot confirm or dismiss an Orbit defect. No production changes were made. Instrumented-Qt controls, the full concurrency workload matrix, and native Wayland TSan startup/shutdown remain unvalidated; Phase 0.2.7 is **BLOCKED**, not PASS. Phase 0.2.6 results above are preserved unchanged.

## Phase 0.2.7.1 staged filesystem TSan validation

**Date:** 2026-12-20. **Baseline:** `536877d2394046fbcdd3843a92a78a410b2fbf57`. The Qt Base 6.12.1 source archive came from the official [Qt download archive](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz.mirrorlist), measured 51,507,200 bytes, and verified as SHA-256 `cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53`. Clang 23.1.5, CMake 4.5.1, and Ninja 1.13.2 were already installed. No system package was installed and system Qt under `/usr` was untouched.

### Reproduction

Download and verify Qt Base, then configure a separate build directory. The source archive and every build/install artifact remain under ignored `build/tsan-qt/`.

```sh
mkdir -p build/tsan-qt/download build/tsan-qt/logs build/tsan-qt/build
curl --fail --location --retry 2 --connect-timeout 20 --max-time 900 \
  --output build/tsan-qt/download/qtbase-everywhere-src-6.12.1.tar.xz \
  https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz
echo 'cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53  build/tsan-qt/download/qtbase-everywhere-src-6.12.1.tar.xz' | sha256sum --check
tar -xJf build/tsan-qt/download/qtbase-everywhere-src-6.12.1.tar.xz --no-same-owner -C build/tsan-qt
cd build/tsan-qt/build
env CC=/usr/bin/clang CXX=/usr/bin/clang++ \
  ../qtbase-everywhere-src-6.12.1/configure \
  -prefix "$PWD/../prefix" -no-gui -no-dbus -no-icu -no-openssl \
  -sanitize thread -debug -nomake examples -nomake tests -cmake-generator Ninja
cmake --build . --parallel 4 --target Core Test
```

Qt's top-level install script visits every configured Qt Base module and fails when it reaches an intentionally unbuilt library. Install the Core/Test developer metadata, their generated module install scripts, and Qt's host tools explicitly:

```sh
cmake --install . --component Devel
cmake -DCMAKE_INSTALL_PREFIX="$PWD/../prefix" -DCMAKE_INSTALL_COMPONENT=Unspecified \
  -P src/corelib/cmake_install.cmake
cmake -DCMAKE_INSTALL_PREFIX="$PWD/../prefix" -DCMAKE_INSTALL_COMPONENT=Unspecified \
  -P src/testlib/cmake_install.cmake
cmake --build . --parallel 4 --target host_tools
cmake --install . --component host_tools
cmake -E copy_if_different lib/cmake/Qt6CoreTools/Qt6CoreToolsTargets.cmake \
  ../prefix/lib/cmake/Qt6CoreTools/Qt6CoreToolsTargets.cmake
cmake -E copy_if_different lib/cmake/Qt6CoreTools/Qt6CoreToolsAdditionalTargetInfo.cmake \
  ../prefix/lib/cmake/Qt6CoreTools/Qt6CoreToolsAdditionalTargetInfo.cmake
cmake -E copy_directory mkspecs/linux-clang ../prefix/mkspecs/linux-clang
```

Configure and build Orbit without its graphical application, using only that prefix and the same instrumented compiler/runtime:

```sh
cd ../../..
cmake -S . -B build/tsan-qt/orbit -G Ninja \
  -DCMAKE_PREFIX_PATH="$PWD/build/tsan-qt/prefix" \
  -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DCMAKE_CXX_FLAGS='-fsanitize=thread -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=thread' \
  -DCMAKE_SHARED_LINKER_FLAGS='-fsanitize=thread' \
  -DBUILD_TESTING=ON -DORBIT_BUILD_APP=OFF -DORBIT_BUILD_TSAN_CONTROLS=ON
cmake --build build/tsan-qt/orbit --parallel 4 \
  --target orbit_filesystem_tests orbit_tsan_controls
python3 tools/run_tsan_controls.py build/tsan-qt/orbit/orbit_tsan_controls
TSAN_OPTIONS='halt_on_error=1:exitcode=66' \
  ctest --test-dir build/tsan-qt/orbit --output-on-failure
```

### Results and resource use

`ldd build/tsan-qt/orbit/orbit_filesystem_tests` resolved `libQt6Core.so.6` and `libQt6Test.so.6` under `build/tsan-qt/prefix/lib`. The installed Core library contained unresolved `__tsan_read*`, `__tsan_write*`, and `__tsan_init` instrumentation symbols for the executable's matching Clang runtime. Orbit's CMake cache recorded Clang 23 and `-fsanitize=thread` compile and link flags.

The deliberate plain-data race emitted `WARNING: ThreadSanitizer: data race` and exited 66 in all three control repetitions. The mutex-protected counter, QWaitCondition wait/wake, QThreadPool task completion and teardown, and queued QObject callback each passed three times with no sanitizer warning or thread-lifetime report. The final positive race report is retained in ignored `build/tsan-qt/logs/race-positive.log`.

The final filesystem CTest passed 1/1 in 222.45 seconds. Its Qt Test output reported 17 passed, 0 failed, and no TSan report. The 100,000-entry fixture completed enumeration/sorting in 9,805 ms; first batch arrived at 5,333 ms. The 1,000-entry PMR/mmap lifetime test passed three construction/navigation/destruction cycles and returned both generation and mapped-byte counters to baseline. The test's asynchronous monitoring waits are 15 seconds to accommodate the observed instrumented latency; row-count and state assertions are unchanged. A prior run hit the former 5-second limit at 5.45 seconds, and the next hit another at 9.5 seconds. Neither run emitted a sanitizer warning.

Qt Core and Test compiled in 218.7 seconds across 365 Ninja steps. The Qt Base `host_tools` target compiled in 40.8 seconds across 111 steps, using four jobs. Peak sampled RSS of the build process tree was 1,016.6 MiB for Core/Test and 818.2 MiB for host tools. The installed prefix is 206 MiB. The maximum observed aggregate `build/tsan-qt/` footprint was 1,301,126,600 bytes (1.30 GB), including the 49.1 MiB archive, 336 MiB extracted source, build tree, prefix, Orbit build, and logs. Final free disk was 668,151,369,728 bytes (about 623 GiB). Resource samples used `du`, `df`, and a one-second `/proc` process-tree RSS sampler; no allocator trimming or system changes were used.

Qt source, build output, installed libraries, and detailed configure/build/test logs remain ignored under `build/tsan-qt/` so the build can be resumed or extended. They may be removed after graphical validation is complete, or if that follow-up is declined; the tracked instructions and source hashes are sufficient to reproduce the environment.

### Feasibility of graphical extension

Qt Gui is in the already downloaded Qt Base source. Qt Quick, QML, and Quick Controls are in Qt Declarative; Qt Shader Tools and Qt Wayland are separate small source archives. Qt's official archive lists Qt Declarative at 39,178,196 bytes (37 MiB), Qt Shader Tools at 1,244,764 bytes, and Qt Wayland at 908,124 bytes ([Declarative](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtdeclarative-everywhere-src-6.12.1.tar.xz.mirrorlist), [Shader Tools](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtshadertools-everywhere-src-6.12.1.tar.xz.mirrorlist), [Wayland](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtwayland-everywhere-src-6.12.1.tar.xz.mirrorlist)). The source downloads total about 41.3 MB (39.4 MiB); expanded sources and instrumented build artifacts are substantially larger.

On this host, extending the same Clang 23/TSan build at four jobs is feasible. Estimate 45–90 minutes of additional compilation, 4–8 GiB additional temporary storage, and 300–600 MiB of additional installed Qt modules. Wayland client/server, protocol, xkbcommon, DRM, and EGL pkg-config dependencies are present; the exact Qt configure feature probes still need to run. These figures are planning estimates, not measured results. No graphical modules were downloaded or built. Explicit approval is required before continuing to them.

## Phase 0.2.7.2 graphical concurrency validation — BLOCKED

**Date:** 2026-12-21. **Baseline:** `70744cf9daf4847597ac17f0e04e44f2d94626c4`. **Previous development checkpoint:** `8c26525727ba48ab8c3c4b223be53d8a5f9bec4d`. The worktree was clean at start. Qt 6.12.1 source archives were staged under ignored `build/tsan-qt/download/` and verified against official Qt Metalink metadata:

| Source | Bytes | SHA-256 |
|---|---:|---|
| Qt Base 6.12.1 | verified archive | `cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53` |
| Qt Declarative 6.12.1 | 39,178,196 | `91853e52d7ba958bfd85ea46b5efcf4a3b28b02e7bcd0e7c97a7b797ed6d1ecc` |
| Qt Shader Tools 6.12.1 | 1,244,764 | `f8c5b9c91eca0927198918c537d1b4d515f96dc9a3b178a88a1ff1d2f85c7877` |
| Qt Wayland 6.12.1 | 908,124 | `226cafcfd3b8c009f178d157d0772f902f6ee693ee39d219aba50eef0473c143` |

Qt Core, Test, Gui, ShaderTools, QML, Quick, Quick Controls, and Wayland were built with Clang 23 and TSan under `build/tsan-qt/`; system Qt was not replaced. The Qt Wayland 6.12.1 archive omits a header-only `WaylandGlobalPrivate` module declaration required by its sources, so that declaration was added only in the ignored extracted build source. Required same-version Wayland protocol data and the empty header-only module metadata were staged under the isolated prefix. The installed Qt Wayland client libraries and platform/shell plugins were built with TSan. `ldd` confirmed Qt Core/Gui/WaylandClient resolve to the isolated build/prefix; Orbit uses the same isolated Qt and Clang 23 TSan runtime. No transferred ignored artifacts or source archives were available; the archives were downloaded and hash verified.

The Qt component compilation took about 37 minutes summed across build targets: Qt Base about 3m50s, ShaderTools 24s, Network 50s, OpenGL 15s, Declarative 29m13s, Qt Wayland compositor modules about 80s, and Qt Wayland client targets about 38s, with small additional tool/plugin builds. Compilation began at four jobs, moved to twelve after observing stable temperatures, and used 24 only for a short isolated client-target build. The measured 24-job step rate did not improve over the 12-job sample, so parallelism was not increased further. The complete ignored tree measured about 12.2 GB, below the revised 50 GiB cap. RAM was 62 GiB; observed total use reached about 20 GiB (about 42 GiB available in the final sample). CPU Tctl reached 89°C, below the 90°C stop cutoff; thermal-throttle counters were not exposed by the host. No host desktop or system settings were changed.

All 15 existing controls passed (three each: deliberate race detected, mutex synchronization, QWaitCondition, QThreadPool, queued QObject callback). Instrumented filesystem CTest passed 1/1 in 180.50s with no TSan warning, preserving the filesystem result. Orbit offscreen smoke passed 1/1 after building the offscreen plugin into the isolated prefix. A private Weston headless/Pixman compositor was used for graphical checks. The software-rendered resize control passed but had no separate render thread. The native Wayland/OpenGL llvmpipe control completed 40 resizes and 81 frames with `render_thread=separate`; TSan reported eight warnings, reproduced with `second_deadlock_stack=1`:

- Qt OpenGL shared-resource lock-order inversion between `QOpenGLSharedResource` and `QOpenGLMultiGroupSharedResource` during threaded RHI creation/rendering.
- TSan races in Qt Wayland `QWaylandAbstractDecoration::contentImage()` and Qt Core `QEventDispatcherGlib` destruction, plus associated allocator/vptr reports.

The stacks resolve to the TSan-instrumented Qt 6.12.1 sources; no report identifies Orbit code. These are unexplained framework findings for this acceptance run, so no broad suppression or assertion change was made. Because the required threaded native Wayland graphical path is not clean, the complete Orbit graphical matrix (asynchronous navigation/cancellation, sorting/filtering, monitoring, Orbit resize/rendering repetitions, and shutdown) was not run. Native Wayland Orbit shutdown and the complete application CTest remain outstanding. No Orbit defect was confirmed and no production code changed. Existing Phase 0.2.6 acceptance guarantees were not modified; Phase 0.2.8 was not started.

**Acceptance: BLOCKED, not PASS.** The technical blocker is repeatable TSan findings inside instrumented Qt Wayland/Gui/Core during the independently controlled threaded renderer test. Continue only after those reports can be resolved without suppressions or weakened assertions; preserve `build/tsan-qt/` for resumption.

## Phase 0.2.7.3 Qt graphical concurrency investigation — BLOCKED

**Date:** 2026-12-22. **Baseline:** `6a96b8f492f1418086ff21cb6135b28f53d362a3`. The existing Clang 23 / TSan Qt 6.12.1 tree was reused. Qt components were not rebuilt. Temporary lifecycle-control sources and all new raw logs are under ignored `build/tsan-qt/phase0273-control/` and `build/tsan-qt/logs/phase0273/`; no system Qt, desktop state, or production source changed.

### Findings and classifications

| Finding | Accesses and ownership | Classification |
|---|---|---|
| OpenGL resource lock-order cycle (two TSan reports per initialization) | `QOpenGLMultiGroupSharedResource::value()` takes its shared-resource mutex before constructing a `QOpenGLSharedResource`, which takes the context-group mutex. The reverse path is `QOpenGLSharedResource::free()` → pending framebuffer cleanup → `QOpenGLFunctions` → the global `qt_gl_functions_resource` mutex. Both acquisition stacks are on `QSGRenderThread`; the global multi-group resource and context group can be reached by concurrent GL contexts. | **Confirmed upstream Qt defect.** The cycle is a possible deadlock; no deadlock was observed. TSan describes this class of report as a potential deadlock, not proof that this run deadlocked ([Clang TSan documentation](https://clang.llvm.org/docs/ThreadSanitizer.html)). No matching public Qt bug report or corrective commit was found. |
| `QPlatformWindow::geometry()` read during resize | `QWaylandWindow::surfaceSize()` calls `geometry()` (Qt Base `qwaylandwindow.cpp:929`); the render thread reads `QPlatformWindowPrivate::rect` while the GUI thread writes it in `QPlatformWindow::setGeometry()` (`qplatformwindow.cpp:104,113`). | **Confirmed upstream Qt defect.** The Qt Wayland render-size cache from [Qt Code Review 574983](https://codereview.qt-project.org/c/qt/qtwayland/+/574983) is already present in this 6.12.1 source, but it protects `QWaylandEglWindow::updateSurfaceSize()`, not this `surfaceSize()` decoration call. |
| `QWaylandAbstractDecoration::contentImage()` image/dirty state | The Wayland event/GUI thread marks `m_isDirty` in `update()` (`qwaylandabstractdecoration.cpp:107–111`); `QSGRenderThread` reads it, rebuilds `m_decorationContentImage`, and returns a reference from `contentImage()` (`:83–105`). The same path also reads live window geometry and margins. No lock or queued handoff protects these fields. | **Confirmed upstream Qt defect.** The unsynchronized shared image and dirty flag are directly visible in the TSan-instrumented source. No matching Qt report or fix was found. |
| `QEventDispatcherGlib` vptr teardown | Main thread destroys the application-owned dispatcher in `QCoreApplication::~QCoreApplication()`; `WaylandEventThread` concurrently queues `needReadAndDispatch()` through `QCoreApplication::postEvent()` and calls the dispatcher wake path. | **Confirmed upstream Qt defect.** The access is to the Qt dispatcher object after its destructor has begun; it reproduces in the minimal Qt Quick/Wayland control. No matching Qt report or fix was found. |
| `g_source_unref_internal()` free versus GLib atomic source reference | Application shutdown releases a GLib source while a concurrent GLib source-reference operation is visible through Qt's dispatcher path. GLib is the host, uninstrumented dependency. | **Dependency instrumentation limitation.** The report does not establish the GLib-side lifetime synchronization with an instrumented dependency; it is not counted as a false positive. |
| `QEventDispatcherGlib` source/list state at lines 373 and 380 | Main-thread dispatcher teardown races with `QEventDispatcherGlib::wakeUp()` reached from `WaylandEventThread` via `postEvent()`. These are two reports against separate dispatcher-owned fields. | **Confirmed upstream Qt defect.** Qt dispatcher storage and Wayland event-thread shutdown are involved; no Orbit object is accessed. |
| Additional Mesa llvmpipe fence teardown, two reports | With `QT_WAYLAND_DISABLE_WINDOWDECORATION=1`, render thread calls `lp_fence_destroy()` / `pthread_mutex_destroy()` while Mesa worker `T4` calls `pthread_mutex_lock()` on the same fence. Mesa/Gallium is not TSan-instrumented. | **Unresolved.** The POSIX calls are visible, but this run did not establish Mesa fence ownership or a matching upstream fix. It remains a blocker. |

The findings above correspond to the original eight warnings: two lock-order reports, one geometry race, one decoration race, one dispatcher vptr report, one GLib allocator report, and two dispatcher-field reports. No warning implicated Orbit code. No finding is called a sanitizer false positive. The complete TSan stacks retain ownership/thread creation evidence in `quick-control-rerun-stack.log`; the focused lifecycle and renderer logs are listed below.

### Controls and rendering matrix

The original standalone `QQuickWindow` resize control reproduced the eight reports with a private Weston headless/Pixman server. The `QPlatformWindow` access was between the GUI and `QSGRenderThread`; the decoration report paired `contentImage()` on `QSGRenderThread` with `update()` on the GUI path; dispatcher teardown paired the main thread and `WaylandEventThread`. The original control completed 40 resizes and 81 frames. A separate temporary minimal Qt Quick control then created and destroyed eight windows, resized each 40 times, and verified at least two submitted frames per window. Its controls completed 320 resizes each:

| Configuration | Actual backend / loop | Frames | Render thread | TSan result |
|---|---|---:|---|---|
| Qt offscreen, software | software / basic | 328 | GUI thread | Clean |
| Native Wayland, software scene graph | software / basic | 622 | GUI thread | Clean |
| Native Wayland, llvmpipe OpenGL (`QSG_RHI_BACKEND=opengl`) | OpenGL / basic | 624 | GUI thread | 16 lock-order reports across eight context lifetimes |
| Native Wayland, llvmpipe OpenGL (`QSG_RHI_BACKEND=opengl`) | OpenGL / threaded | 624 | separate `QSGRenderThread` | 16 lock-order reports across eight context lifetimes |

The Qt Quick logging category confirmed the selected scene-graph backend, QRhi OpenGL backend, and actual basic/threaded loop. `ldd` resolved Qt Core/Gui/OpenGL/Wayland modules to the isolated Qt tree; the GL reports resolve into Mesa `libgallium` llvmpipe. Renderer controls used `TSAN_OPTIONS=halt_on_error=0:exitcode=66:second_deadlock_stack=1`. The no-decoration comparison suppressed decoration and dispatcher paths by changing behavior; it is diagnostic only and not an acceptance configuration. It exposed the two unresolved Mesa fence reports above. The software matrix controls exited 0; both OpenGL lifecycle controls completed all eight windows and exited 66 for the sanitizer findings. A run with `QSG_RHI_BACKEND` unset stalled during initial scene-graph setup; the explicit RHI backend produced the complete reproduction. A separate no-backend threaded lifecycle attempt also stopped advancing after five QRhi contexts and timed out at 90 seconds. GDB could not attach because the host denies ptrace under its current policy, so no blocked-thread stack was captured.

Reproduction uses the retained control and the four environment combinations in the table. For a single-window Qt Wayland/GL reproduction, start a private compositor with `XDG_RUNTIME_DIR="$PWD/build/tsan-qt/runtime" weston --backend=headless --renderer=pixman --socket=orbit --idle-time=0 --no-config`, then run:

```sh
env -u DISPLAY XDG_RUNTIME_DIR="$PWD/build/tsan-qt/runtime" WAYLAND_DISPLAY=orbit \
  QT_QPA_PLATFORM=wayland QSG_RHI_BACKEND=opengl QSG_RENDER_LOOP=threaded \
  LIBGL_ALWAYS_SOFTWARE=1 \
  TSAN_OPTIONS='halt_on_error=0:exitcode=66:second_deadlock_stack=1' \
  build/tsan-qt/quick-resize-control/quick_resize_control
```

For the repeated window lifecycle matrix, build the ignored control with its `CMakeLists.txt` using `-DCMAKE_PREFIX_PATH="$PWD/build/tsan-qt/prefix"`, Clang, and `-fsanitize=thread -fno-omit-frame-pointer`, then replace the executable path with `build/tsan-qt/phase0273-control/build/qt_quick_lifecycle_control`. Run offscreen with `QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QSG_RENDER_LOOP=basic`; native Wayland software uses `QT_QPA_PLATFORM=wayland QT_QUICK_BACKEND=software QSG_RENDER_LOOP=basic`; native OpenGL uses `QT_QPA_PLATFORM=wayland QSG_RHI_BACKEND=opengl` and `QSG_RENDER_LOOP=basic|threaded`, leaving `QT_QUICK_BACKEND` unset. Raw outputs are retained under `build/tsan-qt/logs/phase0273/`.

The upstream Qt Wayland size fix was already in the reused 6.12.1 source and did not cover the decoration getter reported here. No additional framework patch was made: no verified upstream correction was found for the lock cycle, decoration image access, event-dispatcher teardown, or Mesa fence lifetime. There is no patch diff to report. No production dependency patch, renderer-policy change, permanent threaded-renderer disablement, or suppression was made.

All 15 positive/negative controls passed again (three repetitions of each). The instrumented filesystem CTest passed 1/1 with no report. The first combined CTest invocation found the isolated QML plugin path was absent from CTest's environment; rerunning `orbit_smoke_test` with `QT_PLUGIN_PATH` and `QML2_IMPORT_PATH` set to the isolated prefix passed 1/1. The separate manual smoke also reached `ORBIT_READY`. The full Orbit graphical concurrency matrix was not run because the independent native Wayland OpenGL controls did not pass. Navigation, cancellation, sorting/filtering, monitoring, Orbit-level resizing and shutdown under graphical TSan therefore remain unvalidated.

**Acceptance: BLOCKED, not PASS.** Mandatory Qt and Mesa reports remain, and the Orbit graphical matrix was not run. Phase 0.2.6 guarantees are unchanged. No production code changed; no unrelated suites were rerun. Phase 0.2.8 was not started.

## Phase 0.2.7.4 upstream concurrency remediation and backend isolation — BLOCKED

**Date:** 2026-12-23. **Baseline:** `d6f0d6d3927633e6f45eb74d02031f4f5c2077a5`. Re-read the exact Phase 0.2.7.3 classifications and inspected the retained Qt 6.12.1 source and raw logs. The source confirms the `QWaylandAbstractDecoration::contentImage()` dirty flag and backing image are accessed without synchronization, and the reported surface-size path calls into live platform-window geometry. The Qt OpenGL shared-resource implementation and dispatcher teardown stacks remain in the instrumented logs. These are reproducible Qt-owned accesses, not Orbit accesses.

No applicable upstream correction could be verified in the available source/build evidence, and no minimal correction was available to test. The existing source is Qt 6.12.1; changing ignored third-party source would require rebuilding and maintaining a Qt patch stack. That is outside this phase's safe minimal remediation route, so no Qt patch was applied. The GLib report remains an instrumentation limitation because the host GLib is not instrumented; it is not reclassified as a false positive. The two Mesa reports remain unresolved: the stacks show fence destruction and worker mutex use in llvmpipe, but the uninstrumented Mesa dependency prevents proving its ownership protocol or excluding a real lifetime defect. No Mesa source or broad suppression was introduced.

The prior controls independently validate Qt offscreen software and native Wayland software scene-graph configurations (basic loop) as clean for the tested 8-window/320-resize lifecycle. They establish that this workload can run under the private headless Wayland/Pixman compositor and that the reported OpenGL findings are associated with selecting the OpenGL path. They do not isolate llvmpipe from Qt's OpenGL integration because both are in the failing path. Vulkan was not independently validated: the retained controls do not contain a Vulkan run, and no hardware-capable render device is exposed beyond `/dev/dri/renderD128`; there is no recorded Vulkan-capable Qt control result. Therefore OpenGL remains blocked, Vulkan remains unclassified, and no conclusion that shared graphical infrastructure is defective is supported.

The requested full Orbit graphical concurrency matrix and repeated hardware-capable controls were not run. This environment exposes no readable thermal-zone sensor, so the required quiet thermal monitoring and 90°C cutoff cannot be enforced during a sustained compilation or graphical stress run. The existing instrumented Qt tree was not changed, and no system library, desktop setting, or permanent Orbit backend setting was modified. Scoped software-control results remain limited to the Phase 0.2.7.3 independent lifecycle controls; they are not full Orbit scoped acceptance.

**Acceptance: BLOCKED, not PASS.** Qt upstream findings remain confirmed, Mesa fence ownership remains unresolved, Vulkan is unvalidated, and the full Orbit matrix was not executed. Complete remediation appears to require third-party Qt and possibly Mesa patch maintenance; stop here for engineering direction before starting that work. Phase 0.2.8 physical GPU acceptance was not started.

## Phase 0.2.7.5 alternative backend validation

**Dates:** 2026-12-24–25 UTC. **Baseline:** `98dc5d891eec336e78d0091229523685fc75d2f4`.

### Thermal and isolation

The current host exposes no `thermal_zone*` entries. It does expose `k10temp` under `/sys/class/hwmon`, with a readable and changing `Tctl` input. The host is an AMD Ryzen 9 5900X. The previous phase recorded the missing thermal-zone reading and did not record hwmon readings. Read-only kernel journals for the preceding boots show the same CPU and no relevant driver failure. The thermal-zone-only observation therefore cannot establish that CPU telemetry was unavailable through hwmon at the time. The historical cause remains unproven.

`tools/thermal_guard.py` discovers Tctl by sensor name and label, fails closed on missing readings, stops the command group at 90°C, and checks the repository build tree against 50 GiB. The isolated builds reached a monitored peak of 81.125°C. The build tree was about 24 GiB. The long software command's original guard session ended while its child continued. Monitoring was reattached to that process group, with a peak of 58°C afterward. Continuous coverage during the brief handover cannot be certified. A SIGTERM handler now cleans up the command group when the guard is stopped.

All graphical runs used a private headless Weston/Pixman compositor and native Wayland. No host workspace, system dependency or graphics configuration was changed. The Vulkan runs used the installed Mesa lavapipe ICD. The host Vulkan loader also enumerated an NVIDIA RTX 5070 Ti. Physical GPU rendering remains outside this phase.

### Qt and runtime

The original instrumented Qt 6.12.1 prefix was reused for software. Its Vulkan feature was off because the original configure did not find Vulkan headers. The Vulkan variant was built from the existing Qt Base, Shader Tools and Declarative sources under `build/phase0275/vulkan/`. Comparing those source files with the retained archives found no content differences. No Qt or Mesa source patch was added. Vulkan-Headers 1.4.309 was staged inside the repository from the [Khronos release archive](https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.309.tar.gz), SHA-256 `437925ada160d86ed763d29dcb9318c1bb0d024d7deaf77bc7c170b8eb6b6f10`.

Both builds use Clang 23 and TSan. The new Qt Base build initially enabled D-Bus by default and both Vulkan lifecycle controls reported a libdbus lock-order inversion. A private session bus reproduced it. Matching the original Qt build's `FEATURE_dbus=OFF` removed that configuration difference. The Vulkan variant also omits unused Qt Widgets, SQL and PrintSupport. The failed D-Bus control logs remain under `build/phase0275/vulkan-private-*-control.log`.

The Qt feature caches confirmed Vulkan and TSan enabled in the new build. The Orbit binary contains `__tsan_init` from the linked Clang runtime, and Qt libraries reference TSan instrumentation. The software process maps resolved Qt and the Wayland plugin to the original prefix. Vulkan process maps resolved them to the new prefix and loaded `/usr/lib/libvulkan.so.1.4.370` and `/usr/lib/libvulkan_lvp.so`. The system driver itself is uninstrumented. No sanitizer suppression was used.

### Scoped results

| Configuration | Result |
| --- | --- |
| Native Wayland software, basic | **PASS** for the tested Orbit matrix. Three fresh processes each completed 219 transitions, 100 round trips and 40 resizes. A supplemental run completed 23 transitions with resize overlapping navigation and cancellation. Qt reported software and GUI-thread rendering. |
| Vulkan lavapipe, basic and threaded | **BLOCKED** for sanitizer acceptance. Empty-window controls each completed eight lifetimes and 320 resizes cleanly. The threaded control confirmed a separate render thread. Drawing a rectangle in the independent control reproduced driver-side races in both loops. |
| OpenGL | **BLOCKED**, unchanged. The Phase 0.2.7.3–0.2.7.4 Qt lock-order, Wayland geometry/decoration and dispatcher findings remain confirmed. GLib instrumentation and the llvmpipe fence reports remain unresolved. |

Software final empty PSS changes after 30 seconds were +1,253, +2,931 and −2,152 KiB. Sampled peak PSS was 322,269, 323,748 and 318,636 KiB. All final live generation counts and mapped bytes were zero. Content hashes, model/QML agreement, sorting/filtering, history, cancellation, monitoring and active-work shutdown passed. These TSan results do not replace the earlier non-sanitized allocator measurements. In particular, `mallinfo2` returned zero under TSan and cannot establish allocator retention.

All three full Vulkan Orbit runs completed 221 transitions and 100 large round trips each. They confirmed Vulkan, a separate render thread and 88–97 resize frames. Final empty PSS changes were −77,089, −16,923 and −72,415 KiB. All final live generation counts and mapped bytes were zero. Every full run exited 66 for TSan findings. The active-work shutdown check also exited 66. Vulkan functional and recovery checks passed for the completed workloads, but **sanitizer acceptance is blocked**.

The shorter Orbit reproduction captured complete stacks under `build/phase0275/vulkan-short-tsan.*`. The standalone drawing control reproduced mutex/condition-variable destruction against lavapipe worker operations in `libvulkan_lvp.so` in both loops. Further reports involved driver-internal memcpy and LLVM string comparisons. The driver build ID was `0c8fab316b3efce3a641368098617d3861e7c536`. These stacks do not identify an Orbit access. Uninstrumented driver internals prevent proving the ownership protocol or dismissing the reports. Full-run stacks are in `build/phase0275/vulkan-full-tsan.*`.

The shorter reproduction's final startup watchdog expired while other validation processes were running. That attempt is excluded from shutdown acceptance. The subsequent full run reached active-work shutdown and retained its sanitizer failure.

### Reproduction

Run from the repository root. The existing verified Qt source archives and original prefix are described in Phase 0.2.7.2. The following commands show the Vulkan build configuration. Use the matching local Clang and the staged headers.

```sh
VP="$PWD/build/phase0275/vulkan"
VH="$PWD/build/phase0275/Vulkan-Headers-1.4.309/include"
SRC="$PWD/build/tsan-qt"
python3 tools/thermal_guard.py -- cmake -S "$SRC/qtbase-everywhere-src-6.12.1" \
  -B "$VP/base" -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_INSTALL_PREFIX="$VP/prefix" -DFEATURE_sanitize_thread=ON \
  -DFEATURE_vulkan=ON -DFEATURE_dbus=OFF -DFEATURE_widgets=OFF \
  -DFEATURE_sql=OFF -DFEATURE_printsupport=OFF -DQT_BUILD_TESTS=OFF \
  -DQT_BUILD_EXAMPLES=OFF -DVulkan_INCLUDE_DIR="$VH" \
  -DVulkan_LIBRARY=/usr/lib/libvulkan.so
python3 tools/thermal_guard.py -- cmake --build "$VP/base" --target install -j 4
for module in shadertools declarative; do
  python3 tools/thermal_guard.py -- cmake -S "$SRC/qt${module}-everywhere-src-6.12.1" \
    -B "$VP/$module" -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_PREFIX_PATH="$VP/prefix" -DCMAKE_INSTALL_PREFIX="$VP/prefix" \
    -DFEATURE_sanitize_thread=ON -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF \
    -DVulkan_INCLUDE_DIR="$VH" -DCMAKE_CXX_FLAGS="-I$VH"
  python3 tools/thermal_guard.py -- cmake --build "$VP/$module" --target install -j 4
done
python3 tools/thermal_guard.py -- cmake -S . -B "$VP/orbit" -G Ninja \
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_PREFIX_PATH="$VP/prefix" -DVulkan_INCLUDE_DIR="$VH" \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer -I$VH" \
  -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=thread \
  -DORBIT_BUILD_TSAN_CONTROLS=ON
python3 tools/thermal_guard.py -- cmake --build "$VP/orbit" -j 4
```

Use the original prefix for software and the new prefix for Vulkan. The graphical script starts its own private compositor. Set a private D-Bus session, runtime directory and cache inside the repository. For example

```sh
export LD_LIBRARY_PATH="$VP/prefix/lib" QT_PLUGIN_PATH="$VP/prefix/plugins"
export QML2_IMPORT_PATH="$VP/prefix/qml"
export XDG_CACHE_HOME="$PWD/build/phase0275/cache"
export TMPDIR="$PWD/build/phase0275/runtime-vulkan"
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$TMPDIR/no-system-bus"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json MESA_SHADER_CACHE_DISABLE=true
export TSAN_OPTIONS="halt_on_error=0:exitcode=66:second_deadlock_stack=1:log_path=$PWD/build/phase0275/tsan"
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
python3 tools/thermal_guard.py -- dbus-run-session -- \
  python3 tools/measure_full_application.py "$VP/orbit/orbit" \
  --fixtures "$PWD/build/phase0275/fixtures" --runs 3 --roundtrips 100 \
  --backend vulkan --qt-prefix "$VP/prefix"
```

Create the private runtime directory with mode 0700 first. For software omit `--backend vulkan` and use the original prefix and executable. The standalone `orbit_quick_lifecycle_control` takes `software`, `vulkan-basic` or `vulkan` and optionally `draw`. Run it against the private compositor with `QT_QPA_PLATFORM=wayland`, `QSG_RHI_BACKEND=vulkan` and `QSG_RENDER_LOOP=basic|threaded` for Vulkan. For software set `QT_QUICK_BACKEND=software` and `QSG_RENDER_LOOP=basic`. Set `WAYLAND_DISPLAY` and `XDG_RUNTIME_DIR` to the private compositor socket and directory.

All 15 sanitizer controls passed for each prefix. Filesystem and smoke CTest passed in both configurations, and the validation-tool unit tests passed. Raw outputs are retained in the ignored `build/phase0275/` tree. No Phase 0.2.8 work was started.

## Phase 0.2.8.1 — Physical GPU isolation

**Status: BLOCKED for final acceptance.** Host testing stopped after a focus-policy violation. No product optimization was justified or applied. The mandatory host isolation policy now governs further work.

The retained [measurements](evidence/phase-0.2.8.1/physical.json) are diagnostic. Release, RTX 5070 Ti, NVIDIA 620.85.02, Qt threaded OpenGL, Niri DP-1 at 2560×1440 and 144.000 Hz. Both windows reported 1280×1412. The third control produced only two intervals and is excluded from pacing comparison.

| Run | Orbit PSS KiB | Control PSS KiB | Orbit GPU MiB | Control GPU MiB |
|---|---:|---:|---:|---:|
| 1 | 61609 | 44194 | 36 MiB | 32 MiB |
| 2 | 61868 | 44147 | 36 MiB | 32 MiB |
| 3 | 61459 | 44191 | 36 MiB | 32 MiB |

GPU memory is reported separately by NVIDIA. Orbit mapping groups were approximately 17.5 MiB graphics libraries, 12.6 MiB Qt, 12.4–12.8 MiB other anonymous, 7.5 MiB heap, 9.5 MiB other files and 0.26 MiB repository files. The control used approximately 17.4 MiB graphics libraries, 7.5 MiB Qt, 7.4 MiB other anonymous and 2.9 MiB heap. These groups do not identify individual heap allocations. No separate shared-buffer mapping was identified.

The minimal accelerated window already exceeded 40 MiB. Orbit adds Qt/QML initialization and heap residency. The data do not establish an achievable 40 MiB budget with the current stack and functionality. No specific avoidable allocation was demonstrated.

Swap timings in ms use nearest-rank percentiles. Entries give count and p50 / p95 / p99 / maximum. Exact values and CPU/GPU stage distributions are in the JSON.

| Workload | Run 1 | Run 2 | Run 3 |
|---|---|---|---|
| control_pace | 280, 6.922 / 7.770 / 8.320 / 8.485 | 287, 6.924 / 8.472 / 8.962 / 9.355 | Excluded |
| orbit_pace | 265, 6.904 / 8.495 / 8.861 / 9.221 | 282, 6.951 / 7.421 / 8.296 / 8.645 | 252, 7.564 / 9.341 / 9.995 / 100.320 |
| scroll | 189, 6.569 / 12.245 / 13.863 / 13.931 | 176, 6.270 / 12.211 / 13.812 / 14.592 | 189, 6.410 / 12.554 / 13.298 / 13.454 |
| resize | 141, 6.791 / 11.005 / 16.824 / 24.901 | 138, 6.894 / 11.658 / 15.204 / 21.170 | 56, 6.888 / 101.140 / 102.524 / 102.524 |

Missed intervals exceed 1.5 × 6.944 ms, allowing small callback jitter. Orbit pace misses were 0/265, 0/282 and 2/252. Scroll misses were 45/189, 48/176 and 41/189. Resize misses were 8/141, 10/138 and 9/56. The two valid controls had zero misses. The p95 gate remains 6.944 ms and was missed by both control and Orbit. Idle produced zero frames during three seconds per run.

Qt synchronization and CPU render callback durations are recorded separately. OpenGL elapsed queries span rendering through the swap callback and can include GPU idle or swap waiting. They cannot isolate GPU execution. The compositor mode confirms configured output refresh, while Qt callbacks do not measure physical scanout latency. Similar control pacing points to shared presentation scheduling as a contributor without establishing a unique root cause. Large-directory ready times and stage distributions are retained in the JSON.

The benchmark used Niri focus-window repeatedly before Orbit workloads and control runs. Those calls explicitly changed host focus. Launching visible windows and resizing test windows also affected the live compositor layout. Read-only Niri queries recorded output and window information. No desktop restoration was attempted. Focus calls were removed and validation launchers now require a repository-local headless Weston socket. Physical-display validation remains blocked pending specific authorization under the isolation policy. No host desktop tests were run after the policy change.

Release CTest passed 3/3 before the policy change. Python checks passed after the tooling correction. The thermal guard peaked at 48.250°C on the final physical run. No driver or compositor settings were changed.

### Phase 0.2.8.1 isolated follow-up

Physical-display acceptance remains **BLOCKED** under Host Desktop Isolation. The preserved physical runs above remain unchanged. The control's p95 of 7.770–8.472 ms and Orbit's 7.421–9.341 ms both exceed the 6.944 ms target. Scroll missed 41–48 intervals per run. These callback measurements cannot identify scanout delays or establish a unique bottleneck.

The [isolated memory results](evidence/phase-0.2.8.1/isolated-memory.json) use private headless Weston with NVIDIA EGL and Qt's threaded OpenGL renderer, both verified as RTX 5070 Ti. The kiosk shell was used for both windows. One uninstrumented pair measured 60,553 KiB Orbit PSS and 43,662 KiB control PSS. NVIDIA reported 22 and 18 MiB GPU memory respectively. Orbit reached 101,509 KiB PSS with 100k entries and returned to 65,709 KiB after an empty navigation and one second of settling. Live glibc allocation fell from 20,821 to 19,535 KiB while free arena space rose from 6,318 to 7,604 KiB.

The separate gperftools run replaces the allocator and increases residency, so its PSS is diagnostic only. Live allocation stacks grouped by their first non-allocator library attributed approximately 9.98 MiB to NVIDIA EGL in both idle processes. Orbit also attributed approximately 2.5 MiB each to Qt QML and Qt Core. These are allocation sizes, not resident pages or GPU memory. Library attribution does not establish application ownership or a leak. Raw heap dumps are retained under the ignored build directory for local inspection.

The [isolated frame results](evidence/phase-0.2.8.1/isolated-frames.json) use a private desktop shell with virtual output. Swap callbacks were near 16.5 ms and cannot validate the physical 144 Hz gate. During synthetic scrolling, the GUI-thread property update and offset read took 2.32 ms median and 3.02 ms p95 across 240 calls. The QML handler changes ListView contentY on each update. The probe schedules updates every 4 ms, independently of rendering. Resize calls took 0.22 ms median and 0.28 ms p95. Scroll synchronization and CPU rendering were 0.31 and 0.14 ms p95. The elapsed GL query includes swap waiting. Validation hashes traverse the entire model on ready/reset and took 11–13 ms in this run; this work is probe-only. No production optimization is justified by these measurements alone.

The prior interference came from Niri focus-window calls and visible window launches/resizes as documented above. This follow-up used private sockets and sanitized child environments. An initial offscreen smoke test failed because an inherited GTK platform theme attempted display initialization after DISPLAY was removed. The smoke test now also removes Qt theme overrides. No host focus, workspace, window or compositor operations were performed.

Reproduce with the Release build and existing fixtures, using the thermal guard. These commands start only private headless Weston instances. The memory run requires gperftools and the NVIDIA OpenGL renderer.

```sh
python3 -B -c 'from pathlib import Path; from tools.measure_full_application import make_fixtures; make_fixtures(Path("build/phase028/fixtures"))'
python3 -B tools/thermal_guard.py -- python3 -B -m tools.isolate_physical_gpu \
  build/phase028 build/phase028/fixtures build/phase028/memory.json --memory-profile
python3 -B tools/thermal_guard.py -- python3 -B -m tools.isolate_physical_gpu \
  build/phase028 build/phase028/fixtures build/phase028/frames.json --isolated-frames
```

The final memory and frame runs peaked at 55.625°C and 55.000°C Tctl respectively. Phase 0.2.9 has not started.
