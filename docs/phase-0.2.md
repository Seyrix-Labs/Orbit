# Phase 0.2 validation

## Implementation

The existing `DirectoryModel` now enumerates Linux directories on a two-thread bounded pool, cancels obsolete requests, and publishes model rows in 256-entry batches on the model thread. Sorting and filtering run on the pool with generation checks. Native filename/path bytes are retained beside escaped display names. The model exposes metadata, loading/ready/error state, history, parent/home navigation, sorting, filtering, and hidden-file control. A coalesced inotify watch reconciles create, delete, rename, and metadata events. The QML path field and navigation buttons call the model API.

Semantic icon roles return lightweight keys for location, recognized folder names, selected exact filenames, extensions, symlinks, special entries, and generic fallbacks. Artwork, user overrides, MIME lookup, and thumbnails remain deferred.

## Validation

- Debug CTest: pass.
- Release CTest: pass.
- AddressSanitizer + UndefinedBehaviorSanitizer CTest: pass.
- Release native Wayland smoke: pass under a private Weston 15 headless/Pixman compositor; `DISPLAY` unset.
- Fixtures cover 1,000, 10,000, and 100,000 entries; Unicode and invalid UTF-8 names; hidden entries; broken links; FIFO special entries; permission errors; relative paths; rapid navigation; failed navigation; sorting/filtering; create/rename/delete monitoring; and shutdown during enumeration.
- A 100,000-entry check confirmed multiple `rowsInserted` batches on the model thread.

ThreadSanitizer built and ran, but CTest did not pass: reports point into Qt 6's uninstrumented `QThreadPool`/event-queue internals (`QWaitCondition` teardown and concurrent internal moves) and libc allocation/free during immediate process exit. They do not provide enough instrumented framework code to confirm or dismiss an Orbit race, so TSan remains an unresolved blocker; no suppression was added.

## Measurements

Release filesystem test timings on the current x86_64 host (Qt 6.12.1, GCC 16.2):

| Fixture | First batch | Ready with sorting |
|---|---:|---:|
| 1,000 entries | — | 50 ms |
| 10,000 entries | — | 53 ms |
| 100,000 entries | 281 ms | 403 ms |

The 10,000-entry filter measurement was 50 ms at the test's 50 ms polling granularity, so the actual completion is at or below that reported interval.

Private Weston native Wayland measurements used the existing performance script with a 2-second settle and 3-second CPU sample. Startup: 101.5 ms first, 100.7–106.9 ms warm. Idle RSS/PSS: 193.11/127.91 MiB. Idle CPU: 0.000% of one core. Executable: 267,440 bytes. This is software-rendered headless Wayland; it is not a physical GPU measurement. Compared with the recorded Phase 0.1.2 headless PSS of 131.84 MiB, this run measured 3.93 MiB lower PSS under the same named compositor/Qt graphics configuration.

## Remaining validation gaps

- TSan remains inconclusive for the Qt/libc reports above.
- Peak memory and recovery after leaving a 100,000-entry directory were not measured.
- Event-queue overflow recovery and directory relocation/deletion were implemented but not forced in automated fixtures.
- Repeated-navigation stability and GUI frame/heartbeat latency were not separately benchmarked.

## Phase 0.2.1 reliability follow-up

The worker lambdas no longer read `QPointer<DirectoryModel>` from pool threads. They capture the model context for queued delivery; the destructor cancels both jobs and waits for the model-owned pool before the QObject is destroyed. Cancellation flags remain atomic and generation checks remain on the model thread. This removes an unnecessary cross-thread QObject guard read. TSan cannot provide a clean independent confirmation with the installed Qt build.

The in-flight filesystem event test exposed and fixed two confirmed defects. First, the watch was installed after enumeration, so changes during a large navigation could be lost. Orbit now attempts to watch the requested directory before enumeration, retains the prior valid watch if the new path cannot be watched, and restores the prior watch if enumeration fails. Second, a deferred event refresh could cancel a navigation still in progress and omit that navigation from history. Refreshes now wait until the active enumeration publishes, then reconcile once. The 32-file in-flight fixture and 20,000-file overflow fixture both converge to independent filesystem enumeration, including a symlink alias that resolves to the same watch descriptor. Back/forward history remains consistent after 100 transitions.

Debug, Release, and ASan/UBSan CTest suites passed after the change. The tests now cover 100 alternating navigations across 10, 100, 1,000, and 10,000-entry directories with sort/filter changes, back/forward history checks, deletion and relocation of a watched directory, recreation and rewatching, and a 20,000-create burst. The burst was created synchronously while the owner event loop was blocked. The host's read-only `/proc/sys/fs/inotify/max_queued_events` value was 16,384; after two existing entries, the model then converged to the independently enumerated 20,002 entries. This exercises kernel overflow recovery without changing the limit. Another fixture creates 32 files immediately after requesting a 10,000-entry navigation and checks convergence after pending events and enumeration complete.

The 100-transition Release run recorded GUI event-loop heartbeat delay against a 1 ms `QTimer`: median 9 ms, p95 11 ms, p99 13 ms, maximum 15 ms. These are timer-delivery delays in the Qt event loop, not physical frame-pacing measurements. Final path, row count, back/forward history, and absence of stale results passed. The Release 100,000-entry enumeration completed in about 0.4 seconds in the existing test run; Debug and ASan/UBSan runs also passed. The active-work destruction test passed.

### TSan classification

The rebuilt TSan suite remains failed and is not classified as a clean pass. The model test warning is in `QWaitCondition::~QWaitCondition` versus `QWaitCondition::wait` in uninstrumented Qt 6.12.1. The smoke test additionally reports races in Qt Quick/QML and libc allocation paths, thread-leak reports during Qt shutdown, and an internal TSan thread-registry check failure. No TSan report identifies a concurrently accessed `DirectoryModel` field or an Orbit worker callback body. Removing worker-side `QPointer` reads reduced Orbit-owned cross-thread state access, but the installed uninstrumented Qt and TSan runtime do not allow definitive validation. Rebuilding Qt was outside the 30-minute budget and was not attempted; no broad suppression was used.

### Outstanding acceptance blockers

- PSS idle/peak/recovered measurements for 1,000, 10,000, and 100,000 model entries have not been collected in each of the three rendering configurations. The recorded Phase 0.1.2 idle baselines remain 25.62 MiB offscreen, 127.10 MiB native Wayland with Mesa software OpenGL, and 29.49 MiB with Qt Quick software scene graph. Those are empty/idle process baselines and cannot substitute for population and recovery measurements.
- Three idle PSS/thread measurements per rendering configuration and a native Wayland/Pixman smoke check were completed in this follow-up; 1,000/10,000/100,000-entry peak and recovery measurements remain outstanding.
- TSan remains blocked by Qt/runtime instrumentation; its reports do not confirm an Orbit race, and the required definitive TSan pass is outstanding.
- Heartbeat percentiles were collected during repeated asynchronous navigation, but separate sorting/filtering-only and peak-memory workloads were not profiled.

## Phase 0.2.2 final validation (2026-12-20)

Baseline commit: `f63e6a6`. No application code or feature was added in this phase.

### Regression checks

- Debug build and CTest: pass, 2/2; filesystem test 13.59 s.
- Release build and CTest: pass, 2/2; filesystem test 10.35 s.
- ASan/UBSan with `ASAN_OPTIONS=detect_leaks=1`: pass, 2/2; filesystem test 32.47 s.
- Native Wayland smoke with Mesa software OpenGL and with `QT_QUICK_BACKEND=software`: both pass on private Weston 15.0.1 headless/Pixman with `DISPLAY` unset.
- Focused Release measurements: 1,000 entries 50 ms; 10,000 entries 52 ms; 100,000 entries first batch 285 ms and ready with sort 409 ms. The 1k/10k probes use 50 ms `QTRY_*` polling and should be treated as coarse upper bounds.
- Existing 100-navigation, 1 ms Qt timer heartbeat: median/p95/p99/max 9/11/13/13 ms. It mixes enumeration, sort and filter and measures event-loop timer delay, not physical rendering.

No new functional defect was confirmed.

### Remaining acceptance blockers

- The full populated memory matrix is now measured in three fresh runs per size and rendering configuration, using 20 ms `/proc` sampling plus phase-boundary samples. The tables in [performance.md](performance.md) record RSS/PSS, sampled peaks, settled and recovered values, threads, monotonic operation times, and separate heartbeat profiles. The temporary model driver used a minimal `QQuickWindow`, not Orbit's complete QML scene; absolute totals therefore do not substitute for full-application PSS.
- Three additional 100k-to-empty round trips were recorded in each configuration with 100 ms natural settling. PSS rose substantially after the first repeated round trip, then changed little in the next two. This is incomplete recovery with a short observed plateau; it does not establish a leak or its cause. No allocator caches were released. More cycles and longer settling remain useful to classify long-term retention.
- TSan remains inconclusive. The filesystem target is independent of Qt Quick but depends on uninstrumented Qt Core pool and queued-delivery internals. The repeated report is `QWaitCondition::~QWaitCondition` versus worker `QWaitCondition::wait`; the smoke test also reports Qt QML/libc shutdown activity and a TSan registry failure. No report identifies an Orbit model field or worker callback body, and none was suppressed.
- TSan's deliberate two-thread race negative control was detected (exit 66, one data-race warning). This confirms basic detector operation, not Qt synchronization correctness.

Worker ownership review: each worker uses the model as the queued-call context, shared atomic cancellation flags, and generation checks in model-thread callbacks. The destructor cancels current enumeration and view jobs and waits for the model-owned pool before closing inotify; superseded requests cancel their own tokens. Functional tests cover cancellation, stale results and active-work destruction. This does not replace instrumented-framework TSan validation.

For a definitive TSan result, build Qt 6.12.1 Core (including `QThreadPool`/`QWaitCondition`), Test, QML/Quick and transitive C/C++ runtime libraries with compatible TSan instrumentation, then rebuild Orbit and tests with the same compiler/runtime. Run model-only, GUI shutdown and negative-control tests without broad suppressions.

## Phase 0.2.3 filesystem memory optimization

Baseline commit: `08c45cd`. The model now stores one complete `Entry` array and a sorted visible-index array. Native and display absolute paths are reconstructed on role access, avoiding their per-entry storage. Batch insertion moves entries into source storage. Full-entry copies during sort/filter were replaced by sorted indices, and model lists are swapped with empty lists on reset to release capacity. Filename bytes, escaped display names, symlink checks, metadata, sorting tie-breaks, history and async cancellation remain intact.

### Validation

- Release CTest: pass, 2/2.
- Debug CTest: pass, 2/2; filesystem suite 13.54 s.
- ASan/UBSan CTest with leak detection: pass, 2/2; filesystem suite 26.99 s.
- Native Wayland smoke with `QT_QUICK_BACKEND=software`: pass on private Weston 15.0.1 headless/Pixman, with `DISPLAY` unset.
- Existing fixtures passed for 1k, 10k and 100k directories, invalid UTF-8 names and native path roles, symlinks, metadata, history, cancellation, shutdown, inotify monitoring and overflow recovery.
- Focused Release timings: 1k enumeration/sort 50 ms; 10k 52 ms; 100k first batch 264 ms and ready with sort 355 ms. The prior 100k baseline was 281/403 ms. QTRY polling limits precision for the 1k/10k results.
- 1 ms event-loop heartbeat during 100 mixed navigations and sort/filter changes: median/p95/p99/max 9/10/11/12 ms.

### Memory result and limits

The reproducible QCore-only driver and command are in [performance.md](performance.md). Measured incremental PSS was 0.50 MiB at 1k, 4.05 MiB at 10k and 44.76 MiB at 100k. Against the prior, non-identical minimal-Quick-window baseline, this is about a 58% lower 100k increment; treat it as directional rather than a controlled comparison. The 100k process measured 48.20 MiB populated PSS and 38.21 MiB after the first empty return, unchanged after 1/5/30 seconds. Following 20 further cycles, empty PSS reached 64.69 MiB, 61.25 MiB above the 3.44 MiB baseline. It rose through cycle 4 and stayed effectively flat from cycles 5–20.

Confirmed root cause of the large live footprint: duplicated full entries, redundant absolute paths, and full-entry sort/filter snapshots. The implementation removes those costs. Confirmed after reset: zero live rows and zero source/visible list capacity. Process-level residual memory remains unexplained below the allocator boundary. Allocator caching/fragmentation is plausible, but no allocator profiler was used, so this is not classified as a leak. The 10 MiB empty-return objective is unmet; growth during cycles 1–4 also means stability across the whole 20-cycle trace is unmet. Exact pending worker count and live allocator blocks could not be measured through Qt's public interfaces. No forced trim was used.

Full TSan remains deferred and the prior failing uninstrumented-Qt configuration was not rerun. Phase 0.3 was not started.

## Phase 0.2.4 allocator retention investigation

The QCore-only comparison used identical benchmark source, fixtures, compiler options, allocator, sampling and settle intervals for three fresh processes at `08c45cd` and `28b2b50`. The historical source was built in an isolated checkout. Current mean PSS was 47.22 MiB populated and 65.04 MiB empty after cycle 20, compared with 112.15 and 189.45 MiB before optimization. At current cycle 20, glibc reported 0.18 MiB in use and 61.76 MiB free in arenas. `malloc_trim(0)` reduced a separate run from 69.86 to 27.41 MiB PSS; this was a diagnostic and is not part of normal measurements or production.

Finding: the prior model's duplicated entries and full-entry snapshots were actionable and their removal reduced populated and retained memory substantially. Remaining empty-state residency is primarily free glibc arena storage, not live model entries. No further production change was justified. The full Orbit/QML native Wayland probe did not reach a ready state within 90 seconds for either 100k or 10k, so a complete-app before/after navigation measurement remains open; native Wayland startup smoke passed. Release CTest passed 2/2. No Debug/ASan/UBSan rerun was needed because production files did not change. Full TSan remains deferred, and Phase 0.3 was not started. Detailed methodology and values are in [performance.md](performance.md#phase-024-allocator-retention-investigation).

## Phase 0.2.5 full-application integration validation

The actual Orbit executable now has an opt-in `--validation-probe` input/diagnostic path. The complete QML `ListView` exposes count/delegate observations, and `tools/measure_full_application.py` retains fixture generation, navigation, independent content-hash, memory, and timing checks. It uses private Weston headless/Pixman, native Wayland, and `QT_QUICK_BACKEND=software`. Normal launches do not enable the probe.

Three fresh Release runs each passed 23 transitions, including 0/1/1k/10k/100k fixtures, large round trips, rapid cancellation, parent/back/forward, sorting/filtering, failed-navigation recovery, create/delete during 10k enumeration, and shutdown during active 100k work. Model rows, QML `ListView.count`, and independent filesystem name hashes agreed. The missing-path negative control reached `error` and recovered on the next valid request. Debug CTest, Release CTest, and ASan/UBSan CTest with leak detection each passed 2/2. The full native Wayland/software-scene-graph validation passed. Existing filesystem tests include monitoring and overflow recovery.

Full-scene Release results over three fresh processes: initial RSS/PSS 65.50–65.68/29.71–31.04 MiB; process-to-model-ready 286–356 ms; idle CPU 1–2% over 3 seconds; 6 threads. First-visit 100k first batch/ready was 1,004–1,128/1,384–1,504 ms. Later 100k round trips were 445–470/567–601 ms. Populated RSS/PSS was 116.0–116.4/78.1–78.6 MiB; sampled peak RSS/PSS was 116.3–116.7/78.4–78.9 MiB. Empty-return RSS/PSS was 104.1–104.4/67.1–67.2 MiB. Maximum 1 ms heartbeat delay was 42–54 ms. Full measurements and reproduction command are in [performance.md](performance.md#phase-025-full-application-navigation-probe). No allocator trimming was used.

The historical 90-second timeout remains an inconclusive incident: the old executable, temporary probe source, and useful trace are unavailable, so its cause was not identified. Separately, current full-application integration passed in all three fresh 23-transition runs above. The successful current runs close the present integration check and do not explain the historical timeout. TSan remains reserved for Phase 0.2.7 and physical GPU validation for Phase 0.2.8.

## Phase 0.2.6 natural memory recovery

The retained full-app benchmark now records per-phase PSS/RSS, anonymous/file PSS, glibc allocator counters, thread counts, and operation timings. Its one after run passed 59 transitions including 20 100k round trips; the three-process after comparison was not completed before the execution budget ended. Idle CPU was 0.000% over 30 seconds with validation tracing and heartbeat inactive.

The model-only Release comparison used three fresh processes for 100k before and after, 20 cycles, and 30 seconds of final natural settling. Removing per-entry absolute-path and `QFileInfo` icon temporaries improved baseline-adjusted final PSS by 7.96 and 8.27 MiB in two runs; the third was 0.70 MiB worse. All after processes still retained 55.5–60.9 MiB above their own initial baseline. Final model rows were zero and glibc reported only about 0.17 MiB allocated versus 55.5–60.9 MiB free arena space. The acceptance target is not met. The full-app single after run finished 35.78 MiB above its settled empty baseline.

The 1k and 10k model after comparisons and the full-app after comparison each have one fresh process, and matched full-app memory at 1k/10k is absent. The small-sample after runs were within the recorded full-app latency ranges, but they do not meet the requested controlled three-process comparison.

Debug CTest, Release CTest, and ASan/UBSan CTest with leak detection passed 2/2 each. Native Wayland navigation, content/QML agreement, monitoring, cancellation, active-work shutdown, and 20 repeated large-directory round trips passed in the after full-app run. The historical Phase 0.2.5 timeout remains inconclusive; successful current integration does not identify its cause. TSan and physical GPU validation remain assigned to later phases. Phase 0.2.7 was not started.

## Phase 0.2.6.1 reclaimable directory storage

The production model now stores immutable directory generations in a generation-owned PMR arena backed by Linux `mmap` pages. Queued batches and sort/filter workers share the generation owner; roles return owned Qt values, and loaded-entry tracking preserves incremental batches during filtering. Existing cancellation, generation checks, invalid-name handling, and history behavior remain covered.

Three fresh model-only runs at each of 1k, 10k, and 100k entries returned to empty after 30 seconds within 0.145, 0.355, and 1.83–1.84 MiB of their own initial PSS. Each 100k process completed 20 round trips; empty PSS rose only 20–24 KiB from cycles 5 to 20. Three fresh native Wayland full-app runs passed all 59 transitions and ended 2.18–2.28 MiB over their initial empty PSS after 30 seconds. Their first-visit 100k first-batch/ready times were 394–420/522–539 ms, within the previous three-run range. No allocator trim or replacement was used.

The strict no-sustained-growth gate remains unclaimed: full-app PSS increased 188–207 KiB from cycle 5 to cycle 20, and model-only PSS increased 20–24 KiB. The complete acceptance is therefore not declared, although the 10 MiB natural-recovery requirement passes in both modes. Debug, isolated Release, and leak-enabled ASan/UBSan CTest passed 2/2; all three Wayland runs passed content/QML agreement, history, sort/filter, monitoring, cancellation, and active-work shutdown. Details and per-process data are in [performance.md](performance.md#phase-0261-reclaimable-directory-storage-evaluation). Phase 0.2.7 was not started.

## Phase 0.2.6.3 final memory stability validation

Baseline `e1ebc0d`. Three fresh model-only and three fresh native Wayland full-app Release processes each completed 100 100k-to-empty round trips; an additional model-only process completed 300. Full-app cycle PSS was 33.47–33.50 MiB at cycle 5, 33.52–33.60 MiB at cycle 100, and 2.15–2.44 MiB above settled initial PSS after the final 30-second settle. It declined after cycle 20. All three runs passed the full existing model/QML content, cancellation, history, monitoring, and shutdown checks.

Model-only PSS rose from 5.22 MiB at cycle 5 to 5.53 MiB at cycle 300. `mallinfo2` allocated bytes rose from 169 to 321 KiB while free arena bytes declined by 152 KiB; arena size and thread count remained stable. Source and state review found no obsolete directory generations: empty reset drops the model owner, and pending callbacks/workers release their shared generation owner when complete. The QML list remains virtualized. The residual growth comes from intentional navigation history: repeated direct navigation appends each changed destination, adding two retained path records per round trip; back/forward changes only the cursor.

Natural recovery remains within 10 MiB and no generation leak was found. Overall acceptance is **not passed** because direct navigation history has no capacity bound and the model-only trace continues growing through cycle 300. Capping it would alter the user's available back history and requires an explicit product policy. No production code changed, so Debug/Release/ASan/UBSan regression suites were not rerun; the native Wayland full-app validation passed in all three measured processes. Validation tracing overhead was not isolated because an empty environment variable still enables tracing. Phase 0.2.7 was not started. Raw measurements are recorded in [performance.md](performance.md#phase-0263-final-memory-stability-validation).

## Phase 0.2.6.4 bounded navigation history

Navigation history is capped at 256 entries per model, including the current path. On successful direct navigation, forward entries are discarded and the oldest entry is evicted if the cap is exceeded. Failure, cancellation, duplicate-current navigation, and refresh do not append history. Native byte paths are retained; each `DirectoryModel` owns its independent history.

Functional coverage verifies 255/256/257 attempted entries, 1,024 successful direct navigations, oldest eviction and back/forward endpoints, branching, failure and cancellation at capacity, refresh, duplicate-current navigation, invalid UTF-8 paths, and independent contexts. Debug CTest, Release CTest, and leak-enabled ASan/UBSan CTest passed 2/2 each. All three fresh native Wayland full-app processes passed 301 100k-to-empty returns and the existing content/QML, monitoring, cancellation, recovery, and shutdown checks.

Three fresh model-only processes ended after 30 seconds at 5.388–5.422 MiB PSS, 2.00–2.03 MiB above their baselines. History was 256/255, with zero live generations and zero generation-mapped bytes on empty returns. Between saturation at cycle 128 and cycle 300, empty PSS increased only 40–42 KiB, and live allocated memory plateaued at 251 KiB. Three fresh full-app processes ended 2.36–2.52 MiB above baseline after 30 seconds; history was 256/255 and no generations or mapped bytes remained. Full-app PSS briefly reached 37.0–37.1 MiB at cycle 255, then naturally returned to 33.5–33.6 MiB at cycle 256 as free glibc arena space was released. Cycle 300 PSS was 33.9–34.0 MiB. Full-app 100k ready means were 504–511 ms, within or faster than the previous measured 567–601 ms range. No leak report, obsolete generation, or sustained post-saturation live-allocation growth was observed.

Phase 0.2.6 acceptance is **fully passed**. The implementation, tests, and benchmark/report updates are committed in this revision. Phase 0.2.7 was not started. Raw per-process data is retained under ignored `build/phase0264/`; detailed results are in [performance.md](performance.md#phase-0264-bounded-navigation-history).

## Phase 0.2.7 ThreadSanitizer validation — BLOCKED

**Baseline:** `278ecda657d541a135bb1a893209e660f9382738` (Phase 0.2.6.4). The baseline worktree was clean. No production source, CMake configuration, or test source changed in this phase. Phase 0.2.6 acceptance remains as recorded above.

### Environment and controls

- Orbit's existing TSan build is Debug, GCC 16.2.1, `-fsanitize=thread -fno-omit-frame-pointer`, linked to shared system Qt 6.12.1 (release build, GCC 16.2.1) and glibc 2.44. The actual `libQt6Core.so.6` is not TSan-instrumented. The active TSan runtime is GCC `libtsan.so.2`.
- Clang 23.1.5 and its TSan runtime are also installed. Standalone deliberate-race and mutex-protected controls each behaved correctly in three runs under both GCC and Clang: every race run reported a data race and exited 66; every synchronized run exited 0 without a report.
- Minimal probes against system Qt 6.12.1: QWaitCondition wait/wake and queued QObject callback exited 0; Qt Quick offscreen show/close exited 0; a QThreadPool task followed by `waitForDone()` reported a `QWaitCondition::~QWaitCondition` race and a thread leak. This reproduces the framework synchronization instrumentation gap independently of Orbit.
- Rebuilt current Orbit TSan targets and reran CTest with `TSAN_OPTIONS=halt_on_error=0`: **0/2 passed**. Filesystem tests report `QWaitCondition::~QWaitCondition` versus worker `QWaitCondition::wait`; the application smoke test reports Qt QML/libc shutdown activity, QWaitCondition teardown, and finished Qt worker threads as leaks. The earlier CTest record also contains a TSan thread-registry `CHECK` failure. No broad suppressions were used.

### Isolated Qt assessment

Qt 6.12.1 source is not present in the repository, the local source cache, or `/usr/src`. The installed Clang 23 toolchain and Qt's existing system dependencies provide a plausible isolated build route: build Qt Base (Core, Gui, Test), Qt Declarative (QML, Quick, Quick Controls 2), and Qt Wayland's native platform plugin with Clang 23 and TSan, install under ignored `build/tsan-qt/`, then configure Orbit against that prefix with the same compiler/runtime. This would not replace system Qt. Qt's documented Linux source build requires the relevant development dependencies and a separate build directory ([Qt Linux build guide](https://doc.qt.io/qt-6/linux-building.html), [Qt Linux requirements](https://doc.qt.io/qt-6.12/linux-requirements.html)).

Estimated effort on this 16-logical-CPU, 31-GiB host: roughly 1–3 hours to fetch, configure, compile and install the required instrumented modules, plus another 30–60 minutes for Orbit controls, regression suites and full-app Wayland validation. Estimated temporary storage is 10–20 GiB. These are planning estimates, not a measured build. The filesystem has 623 GiB free; no package installation is authorized, and no Qt source download or build was started. The full required environment and acceptance matrix therefore cannot be established within this phase's 90-minute budget.

### Race review and outcome

Existing functional tests and the Phase 0.2.6 ownership review cover concurrent enumeration, cancellation, batched filtering/sorting, generation checks, PMR generation ownership, mmap reclamation, obsolete results, monitoring/overflow recovery, history eviction, active-work shutdown, and model destruction. This phase did not obtain a reliable instrumented Qt synchronization layer, so those cases were not reclassified as TSan-clean. Current reports do not demonstrate a race in an Orbit-owned model field or callback, and no Orbit defect was confirmed. No code fix is justified from these reports.

**Acceptance: BLOCKED, not PASS.** The instrumented-Qt positive/negative/Qt probes, full Orbit concurrency matrix, and native Wayland TSan startup/shutdown acceptance remain outstanding. Debug, Release, ASan/UBSan, and non-TSan Wayland suites were not rerun because no production code changed. Phase 0.2.8 was not started.

## Phase 0.2.7.1 staged filesystem TSan validation

**Date:** 2026-12-20. **Baseline:** `536877d2394046fbcdd3843a92a78a410b2fbf57`. Phase 0.2.6 implementation and acceptance record remain unchanged. Qt Base 6.12.1 (Core and Test) and Orbit's filesystem target were instrumented with Clang 23.1.5 and its matching TSan runtime. The instrumented Qt libraries resolved from ignored `build/tsan-qt/prefix`; system Qt was not modified. Qt Gui, QML, Quick, Quick Controls, and the Qt Wayland module were not built.

The official Qt Base archive (51,507,200 bytes) matched SHA-256 `cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53`. Core and Test built in 3m 38.7s; Qt Base host tools built in 40.8s, both at four jobs. The isolated prefix is 206 MiB. The observed maximum size of `build/tsan-qt` was 1.30 GB; peak sampled build-process RSS was 1,016.6 MiB. The host ended with 623 GiB free. Configure and install steps, exact flags, and logs are documented in [performance.md](performance.md#phase-0271-staged-filesystem-tsan-validation).

Clang 23 positive/negative controls passed 15/15: the deliberate race was reported in all three runs; mutex synchronization, QWaitCondition wait/wake, QThreadPool execution/teardown, and queued QObject delivery each passed three times without sanitizer or thread-lifetime warnings. `ldd` resolved both Qt Core and Qt Test from the isolated prefix. The final filesystem CTest passed 1/1, with Qt Test reporting 17 passed, 0 failed, and no sanitizer report. Coverage includes asynchronous enumeration, rapid navigation and cancellation, sorting/filtering during batched enumeration, stale-generation rejection, inotify monitoring and overflow recovery, history capacity, shutdown, the 100,000-entry fixture, and three repeated model lifetimes. A new test verifies live generation and mmap-backed PMR storage counters return to baseline after navigation and destruction.

The instrumented 100,000-entry fixture required 9.8 seconds to become ready with sorting, so its existing asynchronous inotify waits were raised from 5 to 15 seconds. Row-count, name, and model-state assertions remain unchanged. No production defect was confirmed and no production source was changed. Debug, Release, ASan/UBSan, and native Wayland regression runs were therefore not repeated.

**Filesystem concurrency acceptance: PASS** for the tested Clang 23 / Qt 6.12.1 Core+Test configuration. Full Phase 0.2.7 acceptance remains pending: Qt Gui, QML, Quick, Quick Controls, and native Wayland concurrency validation have not run. Extending the isolated build is feasible; additional source sizes and an estimated 45–90 minute build with 4–8 GiB temporary storage are recorded in [performance.md](performance.md#phase-0271-staged-filesystem-tsan-validation). No further Qt components were built in this stage.

## Phase 0.2.7.2 graphical concurrency validation — BLOCKED

**Date:** 2026-12-21. **Baseline:** `70744cf9daf4847597ac17f0e04e44f2d94626c4`; previous development checkpoint: `8c26525727ba48ab8c3c4b223be53d8a5f9bec4d`. The official Qt 6.12.1 archives were verified and the required TSan-instrumented Qt Core/Test, Gui, ShaderTools, QML/Quick/Quick Controls, and Wayland components were built in ignored `build/tsan-qt/`. No system Qt or desktop state was changed.

All 15 existing sanitizer controls passed, the instrumented filesystem CTest passed 1/1, and the isolated offscreen smoke test passed. Actual dynamic-library resolution points to the isolated Qt build/prefix; the matching Clang 23 TSan runtime is active. The isolated tree occupied about 12.2 GB. Compilation took about 37 minutes of summed component build wall time. The observed peak CPU temperature was 89°C; no thermal-throttle counter was reported. System memory use peaked around 20 GiB during the work, with about 42 GiB available at the final sample. The 50 GiB build budget was not approached.

The native Wayland, OpenGL llvmpipe, threaded Qt Quick resize control completed 40 resizes and 81 frames on a separate render thread, but TSan reported eight warnings. They include a Qt OpenGL shared-resource lock-order inversion and races in Qt Wayland decoration image access and Qt event-dispatcher teardown. These stacks resolve to Qt 6.12.1 sources, not Orbit. The control repeated with `second_deadlock_stack=1` and reproduced the reports. No suppression was added. Since the mandatory threaded graphical path is not sanitizer-clean, the complete Orbit graphical concurrency matrix was not run and acceptance cannot pass. No Orbit defect was confirmed and no production source changed. Phase 0.2.8 was not started. Detailed evidence and remaining gates are in [performance.md](performance.md#phase-0272-graphical-concurrency-validation--blocked).

## Phase 0.2.7.3 Qt graphical concurrency investigation — BLOCKED

**Date:** 2026-12-22. **Baseline:** `6a96b8f492f1418086ff21cb6135b28f53d362a3`. Reused the isolated, instrumented Qt 6.12.1 tree without rebuilding Qt. The original eight reports were reproduced with a minimal Qt Quick window and independently traced to a Qt OpenGL shared-resource lock cycle, Wayland geometry and decoration access, and application event-dispatcher teardown. A further no-decoration run exposed two unresolved llvmpipe fence mutex teardown reports. Individual classifications, source locations, participating threads, upstream search results, exact commands, and retained logs are in [performance.md](performance.md#phase-0273-qt-graphical-concurrency-investigation--blocked).

Offscreen software and native Wayland software completed eight create/destroy cycles, 320 resizes, and 328/622 frames without TSan reports. Native Wayland OpenGL basic and threaded loops completed the same 320 resizes and 624 frames, with the threaded configuration confirming a distinct `QSGRenderThread`; both emitted repeated Qt lock-order reports. The single-window threaded OpenGL control reproduced all eight original reports. An upstream Qt Wayland size-cache fix is already in the 6.12.1 source but does not cover the decoration getter involved in the geometry report. No verified upstream correction was found for the other Qt findings, so no framework or production patch was made.

All 15 sanitizer controls passed again, and the instrumented filesystem CTest passed 1/1. The initial combined CTest smoke lacked the isolated QML import path; rerunning that smoke case with the isolated plugin and QML paths passed 1/1. The full Orbit graphical concurrency matrix was not run because the independent native OpenGL controls remain sanitizer-unclean. **Acceptance remains BLOCKED, not PASS.** No production code changed, Phase 0.2.6 guarantees remain intact, and Phase 0.2.8 was not started.

## Phase 0.2.7.4 upstream concurrency remediation and backend isolation — BLOCKED

**Date:** 2026-12-23. Re-reviewed the 0.2.7.3 stacks and retained Qt source. The Qt lock-order, Wayland geometry/decoration, and event-dispatcher findings remain confirmed framework defects. GLib remains an instrumentation limitation; two llvmpipe fence reports remain unresolved because Mesa is uninstrumented. No verified applicable upstream correction was available to test without introducing a maintained third-party patch stack. Existing standalone controls validate offscreen and native Wayland software scene graphs only. OpenGL is blocked, Vulkan is unvalidated, and the full Orbit graphical matrix was not run. Thermal-zone temperature is unreadable in this environment, preventing required 90°C-cutoff monitoring for longer stress work. Detailed classification and limits are in [performance.md](performance.md#phase-0274-upstream-concurrency-remediation-and-backend-isolation--blocked). No production or system changes were made. Phase 0.2.8 was not started.

## Phase 0.2.7.5 alternative backend validation

**Dates:** 2026-12-24–25 UTC. **Baseline:** `98dc5d891eec336e78d0091229523685fc75d2f4`.

Native Wayland software passes the scoped Orbit graphical matrix. Three fresh instrumented processes each completed 219 transitions and 100 large round trips. A supplemental run exercised resizing during navigation and cancellation. Each run verified the software API, GUI-thread rendering, content hashes, monitoring, history bounds, shutdown and memory recovery. Final empty PSS changes were +1,253, +2,931 and −2,152 KiB. Live generation counts and mapped bytes returned to zero.

Vulkan through Mesa lavapipe rendered on both basic and threaded loops. Empty-window controls passed with the original Qt D-Bus configuration, but a drawing control and Orbit reported driver-side races. Vulkan acceptance is **BLOCKED**. The full Orbit workload was exercised and its sanitizer failures remain failures. Driver ownership remains unresolved because Mesa is uninstrumented. The earlier OpenGL findings remain unresolved.

Filesystem TSan controls and CTest passed in both Qt configurations. No filesystem implementation, permanent rendering choice, system dependency or Qt/Mesa source patch was changed. Thermal monitoring used the readable `k10temp` Tctl hwmon sensor with a 90°C cutoff. See [performance.md](performance.md#phase-0275-alternative-backend-validation) for scope, evidence and limitations. Phase 0.2.8 was not started.

## Phase 0.2.7.6 graphics concurrency isolation — acceptance blocked

**Baseline:** `f6f88ab`. No production code or rendering configuration changed. This phase reviewed the retained minimal Vulkan drawing controls, Orbit Vulkan runs, and the prior isolated OpenGL controls. The headless private Weston/Pixman test environment and monitored `k10temp` path remain in use. The previously recorded passing native Wayland software, filesystem and memory-recovery results remain unchanged.

### Distinct unresolved findings

- **Lavapipe synchronization/lifetime reports:** the smallest independent Vulkan drawing control reproduces these in both basic and threaded Qt Quick loops. TSan observes `pthread_mutex_destroy` concurrent with worker `pthread_mutex_lock`, `pthread_cond_destroy` concurrent with `pthread_cond_broadcast`, and additional driver-internal memcpy/string-compare accesses. Stacks enter `libvulkan_lvp.so` build `0c8fab316b3efce3a641368098617d3861e7c536` from `QRhiVulkan::create`; the Orbit full runs reproduce them as well. This establishes a lavapipe-path finding, but does not establish whether the driver violates its synchronization contract because the installed Mesa/LLVM stack is uninstrumented. It is not safe to call harmless. No Orbit-owned shared state appears in these access stacks. A Mesa TSan-enabled build and same-driver instrumented control, or an upstream fix applicable to this exact path, is needed to settle ownership. Mesa has previously carried TSan-specific llvmpipe handling for fence-signalled status, and current upstream history includes synchronization changes around shared LLVM state, showing this class merits driver-side investigation. Neither is evidence that the exact reported accesses are fixed.
- **OpenGL Qt findings:** retained minimal native Wayland OpenGL controls independently reproduce a Qt shared-resource lock-order cycle, Wayland geometry/decoration access, and event-dispatcher teardown findings. These are confirmed framework defects for the tested Qt 6.12.1 source/configuration, with source locations and stacks recorded in the Phase 0.2.7.3 report. The llvmpipe fence reports are unresolved across the uninstrumented Mesa boundary. GLib event-dispatcher synchronization is an instrumentation limitation because the system GLib is uninstrumented, while the Qt-origin stacks remain actionable framework findings. No relevant verified upstream correction was established in the retained review.
- **Orbit-owned findings:** none confirmed. The Vulkan and OpenGL smallest controls reproduce without Orbit's model workload. The full Orbit Vulkan runs still fail TSan and therefore do not pass acceptance. Independent reproduction narrows attribution but cannot clear the product's graphics path.

### Remediation and recommendation

Do not add TSan suppressions, alter system Qt/Mesa, or switch the production backend. The targeted path is an isolated validation environment: first test a current supported Qt patch release against the same minimal OpenGL controls, and test an instrumented Mesa/LLVM lavapipe build against the existing Vulkan drawing controls, all headless with k10temp's 90°C guard and bounded job count. Use only fixes demonstrated by those controls, then rerun Orbit's full graphical matrix and the existing software/filesystem/recovery gates. This requires no full graphics-stack rebuild in this phase. The installed Mesa driver's lack of instrumentation currently prevents decisive Vulkan classification, and no targeted validation-only change presently resolves the findings. **Graphical concurrency acceptance remains blocked.** Phase 0.2.8 was not started.

## Phase 0.2.7.7 instrumented graphics dependencies — incomplete, acceptance blocked

**Baseline:** `c1622b732618d61423068d978246cfe6c34ab39a`. No production source, system library, rendering backend or workspace state was changed. The existing `build/tsan-qt` and `build/phase0275` artifacts were preserved.

### Stage A — Qt candidate assessment

The official Qt 6.12 release index lists 6.12.1 as the newest available 6.12 patch release at investigation time. The existing 6.12.1 Qt source archives had verified provenance in the prior phase, and the retained controls are built from those sources. No later supported patch candidate was available to test. The earlier source review found the Qt Wayland size-cache correction already present in 6.12.1, but it does not cover the decoration getter access implicated by the retained geometry report. No source evidence ties an available patch to the OpenGL lock-order cycle, event-dispatcher teardown or decoration access. Therefore rebuilding 6.12.1 would provide no new source delta and no justified Qt candidate was rebuilt. Qt findings remain open.

### Stage B — instrumentation scope and resource gate

Observed toolchain is Clang/LLVM 23.1.7, system GLib 2.90.2, Mesa Vulkan loader 1.4.370, and system Mesa lavapipe. The existing Qt/Orbit builds use Clang 23 TSan, while `/usr/lib/libvulkan_lvp.so`, the system LLVM dependency and GLib are not TSan-instrumented. Existing independent drawing controls are the minimum reproducer and already show driver stacks in mutex/condition lifetime operations and LLVM-backed memory/string operations.

To make those stacks attributable, the minimum meaningful Vulkan experiment is an isolated TSan Mesa Gallium build containing lavapipe plus its LLVM dependency built with the same Clang/TSan runtime. Merely instrumenting Mesa while retaining uninstrumented LLVM cannot settle the reported LLVM-backed accesses. GLib instrumentation is not necessary for the Vulkan reproductions, but would be required to resolve the separate OpenGL event-dispatcher boundary if GLib is implicated by those controls. GLib and LLVM instrumentation must stay private to the validation prefix. No bundled matching LLVM TSan or GLib TSan prefix exists in the retained artifact tree. The required source/dependency build could exceed the 50 GiB incremental budget and sustained compilation would compete with active desktop load. Because the budget could not be established from a validated size estimate before compilation, no dependency build was started. The initial 50 GiB budget was preserved. This is a resource-scope blocker, not evidence that the findings are harmless.

### Stage C — acceptance

No new controls or Orbit matrix were run in this phase. The existing minimal Vulkan drawing controls remain positive reproductions; their negative synchronized and unsynchronized detector controls passed in the prior recorded matrix. The retained software Wayland, filesystem concurrency and memory recovery results remain preserved and unchanged. OpenGL and Vulkan graphical concurrency acceptance remain **BLOCKED**. No unexplained report was suppressed, and Phase 0.2.8 was not started.

### Exact host snapshot and next gate

At investigation start, 24 logical CPUs were present, available memory was 51 GiB, free disk was 354 GiB, Tctl was 41.5°C, and no Seyrix-Linux build process was detected. Several active desktop/browser processes were using CPU, so no compile was launched. Later Tctl sample was 39.1°C. These are point observations, not measured build peaks or consumption. Build consumption for this phase was zero bytes and zero compilation jobs. To resume Stage B, first pin exact Mesa and LLVM source revisions, verify upstream provenance, estimate their isolated installed/build-tree footprint under the 50 GiB cap, and recheck active load, 16 GiB available-memory floor and Tctl before starting at 12 jobs. Increase jobs only after sampling shows those limits remain satisfied. The Qt release index was checked at [Qt official releases](https://download.qt.io/official_releases/qt/6.12/). Mesa documents TSan-specific llvmpipe handling in its release notes, which confirms that sanitizer-sensitive paths exist but does not clear this report: [Mesa 24.1.0 release notes](https://docs.mesa3d.org/relnotes/24.1.0.html).

### Resumed execution record

**Baseline:** `e24d8680d9b87708a2e38edc8d22cb1eeacaeabe`. The 6.12.1 Qt source was left unchanged. Verified source archives were fetched for Mesa 25.3.3 (SHA-256 `05328b3891c000e6a110a3e7321d8bfbb21631d132bf86bd3d4a8f45c535ef6b`) and LLVM 23.1.7 (SHA-256 `dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c`). LLVM static component libraries and Mesa llvmpipe/lavapipe were built into `build/phase0277/install` with Clang/LLVM 23.1.7 and TSan. Mesa was restricted to llvmpipe and lavapipe, Wayland/EGL, and no GLX/GBM. GLib was not instrumented because the new Vulkan findings occurred inside Mesa and its C11 thread wrappers, with no GLib stack. Mako, MarkupSafe, packaging and PyYAML were installed only in an ignored repository-local Python virtual environment.

The first shared LLVM link failed because sanitizer symbols were not included. A static component configuration then exposed the need for the Clang shared TSan runtime on DSO links. The first Mesa compile also hit a Clang 23 warning-as-error for discarded `memchr` qualifiers. The final Mesa configuration uses the shared runtime and narrowly demotes only that compiler warning. No source patches or suppressions were applied. The matching `libclang_rt.tsan.so` is a DT_NEEDED dependency of both the instrumented lavapipe DSO and the rebuilt Orbit controls. A control using the system loader without preloading this runtime produced the expected dynamic-TLS allocation failure, so it was not used for acceptance.

The independent detector controls passed: synchronized, QWaitCondition, QThreadPool and queued-delivery controls each exited 0 with zero reports; the deliberate race exited 66 with one report. CTest on the new Clang 23 / instrumented Qt 6.12.1 build passed 3/3, including filesystem concurrency and offscreen smoke, in 188.87 seconds. A one-run, two-round-trip software full-application probe exited 0. It reached 25 transitions, preserved bounded history, reported zero live generations and mapped bytes at shutdown, and recorded ready times of 14.4–14.6 seconds for 100,000 entries under TSan. Idle PSS was about 208.6 MiB before and 166.7 MiB after the 30-second settle in the probe’s separate uninstrumented idle sample. TSan-mode allocator counters are zero and are not evidence about allocator retention. A 3-run/100-round-trip software matrix was interrupted before measurements when a timing-sensitive Seyrix-Linux QEMU acceptance run began.

### Mesa fence race, lifecycle and TSan shutdown follow-up

The smallest existing independent reproducer is the native Wayland Vulkan drawing control (`orbit_quick_lifecycle_control vulkan draw`) running against the private headless Weston instance and instrumented lavapipe DSO. It draws a simple rectangle across eight window lifecycles with repeated resize activity. It reproduced all three Mesa reports in one execution. This is independent of Orbit production logic, though it still exercises Mesa through Qt Quick. A raw Vulkan-only Mesa reproducer has not been reduced. Full symbolized reports and the final crash diagnostic remain preserved in ignored `build/phase0277/logs/vulkan-draw.230465`.

#### Exact conflicting accesses and ownership

The first TSan report records thread T3 writing the eight-byte `scene->fence` field through `lp_fence_reference` at `lp_scene.c:305` while thread T8 reads that same field at `lp_rast.c:1098` in `rasterize_scene`. They hold different mutexes, with no common lock. T3 is the lavapipe queue-submit/setup path recycling a completed scene. T8 is a llvmpipe raster worker processing that scene. The accessed object is allocated as part of an `lp_scene` slab object.

A scene owns the initial fence reference created in `begin_binning`. `lp_rast_queue_scene` also stores a reference in `rast->last_fence`. Raster workers borrow `scene->fence` and call `lp_fence_signal` on it. `lp_scene_end_rasterization` clears the scene's reference. The worker's borrowed pointer is not itself reference-counted. The scene mutex protects scene reset, but the worker-side pointer read and `lp_fence_reference` write do not use that mutex. The fence's own mutex protects its signal count and condition broadcast, after the worker has already loaded the pointer. Reference counting therefore does not make this pointer handoff safe.

The `mtx_destroy` report is thread T3 destroying the fence mutex while T9 is inside `mtx_lock` from `lp_fence_signal`. The `cnd_destroy` report is T3 destroying the same fence condition variable while T9 broadcasts it. These point to the same fence lifetime/handoff defect as the `scene->fence` race, not independent C11 wrapper bugs. The destroy reports show the same fence allocation being destroyed while T9 is using its synchronization objects. The pointer-field report shows the scene handoff that can expose a borrowed fence pointer during recycling. The expected fix must synchronize publication/clearing of the scene pointer and keep a valid fence reference for every worker that can signal it, or defer final release until worker completion is established. A refcount-only change without synchronizing pointer access would be insufficient.

#### Upstream source and issue review

Mesa 26.3.3 was checked as a supported newer release. Its official source archive hash is `36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025`. Direct comparison of the relevant 25.3.3 and 26.3.3 files found the `lp_scene_end_rasterization` reference drop and worker-side `scene->fence` read/signal unchanged. The fence header differs only in whitespace. The C11 thread wrappers are byte-identical. The race therefore persists in the newer source structurally. Mesa 26.3.3 was not rebuilt or rerun under TSan, so runtime reproduction on that release is not claimed. Its release notes contain no matching llvmpipe fence/lifetime correction. Earlier Mesa TSan-specific handling for fence signalled-status checks does not cover this pointer handoff. No directly matching upstream issue or correction was located. A historic third-party TSan report against Mesa 24.2.8 similarly named `lp_fence_destroy`, but its description alone does not establish that it is this race.

References: [Mesa 26.3.3 source release and checksum](https://docs.mesa3d.org/relnotes/26.3.3.html), [Mesa 26.3.3 release notes](https://docs.mesa3d.org/relnotes/26.3.3.html), [historical lp_fence_destroy TSan report](https://bugzilla.mozilla.org/show_bug.cgi?id=1930713).

#### TSan shutdown crash

After the three reports, the TSan runtime faults in the main process with a read SEGV at `0x7f6d52fd95d0`; the captured log ends with the signal summary and has no further symbolized crash stack. This is preserved as crash evidence. It is separate from the Mesa fence race because it occurs inside the detector during process shutdown, and it prevents treating the run as a successful exit. Its cause remains unresolved. No evidence currently establishes whether the fence defect triggers the runtime crash.

#### Validation decision and gate

No applicable upstream correction exists in the inspected newer release, so no candidate dependency patch was built. The previously passing independent synchronized and deliberate-race detector controls remain valid and unchanged. The affected graphics control still has three Mesa reports and a TSan shutdown crash. No suppressions were added. The smallest technically justified remediation is a Mesa fence-pointer handoff/lifetime fix with explicit worker ownership or an equivalent proven completion barrier, followed by synchronized/race controls and the affected graphics controls. A custom Mesa patch would alter the isolated dependency source and is not authorized in this phase without owner approval. OpenGL with the new llvmpipe DRI target remains unvalidated, Qt 6.12.1 OpenGL findings remain open, and the 3-run/100-round-trip Orbit graphics matrix was not completed. Existing phase 0.2.7.5 software, filesystem and memory-recovery acceptance evidence remains unchanged. **Phase acceptance remains blocked.** No production backend changed and Phase 0.2.8 was not started.

### Resource record

Compilation started at 12 jobs and stayed at 12. The phase build tree peaked at about 6.0 GiB, well below the 100 GiB incremental limit. Observed available memory minimum during compilation was 38.9 GiB, above the 16 GiB floor. The highest sampled Tctl was 68.4°C, below the 90°C cutoff. No system libraries were replaced. Two timing-sensitive Seyrix-Linux runs became active during Orbit software matrix attempts. Each Orbit matrix attempt was stopped before new measurements, and active Seyrix work was left untouched. The final short probe and CTest ran in gaps between Seyrix runs.

## Phase 0.2.7.9 Experimental Mesa fence correction — blocked

**Baseline** `d3e6fc6e17646f4637c6060a345de6d273c9ee43`. The patch is an isolated Mesa 25.3.3 validation change. No Orbit production code, system library, rendering setting, or Qt source changed. The original instrumented Mesa build remains under `build/phase0277/`. The reviewable patch is [`patches/mesa-25.3.3/0001-llvmpipe-scene-fence-lifetime.patch`](../patches/mesa-25.3.3/0001-llvmpipe-scene-fence-lifetime.patch).

### Stage A — unpatched reproduction

The original instrumented lavapipe DSO in `build/phase0277/install/` was preserved. Its SHA-256 is `6fe96e24f01fd4f02ae8ccd2363b9b0ba5c3e036b03daca500ad4ad4452a045c`. The verified Mesa 25.3.3 source archive hash is `05328b3891c000e6a110a3e7321d8bfbb21631d132bf86bd3d4a8f45c535ef6b`.

The existing native Wayland Vulkan draw control reproduced the same three TSan findings and shutdown SEGV. A temporary raw Vulkan control then submitted 64 offscreen triangle draws without Qt. The unpatched build reproduced the scene-fence pointer race, `mtx_destroy` report, `cnd_destroy` report, and the same TSan shutdown SEGV. The raw control source and logs remain in ignored `build/phase0279/` for this validation session.

### Stage B — correction and ownership review

The worker now acquires a fence reference while holding `scene->mutex`, signals through that owned reference, and releases it after the signal returns. `lp_scene_end_rasterization` uses the same scene mutex while clearing the scene-owned reference. Each raster worker therefore holds the fence alive for its signal call, including the interval after the final count makes the scene eligible for reset.

The complete reference path is the scene's initial reference, the rasterizer's `last_fence` reference, query references where present, and one temporary reference per raster worker. The worker drops its temporary reference after signalling. Existing scene, rasterizer, and query releases remain in place. The worker adds no shared global lock.

The review also found that `lp_fence_signalled` reads the completion count without the mutex used by `lp_fence_signal`. The patch adds a short lock around that read. This makes completion status use the same synchronization object as count updates.

The patched Mesa build uses the existing Clang/LLVM 23.1.7 TSan build and a separate Mesa source, build, and install tree under `build/phase0279/`. The patched DSO SHA-256 is `46008fb18eb5a7febfc09c71f1b3a2a56cfb1873f1f006d18e431c6f8d7485cb`. The 25.3.3 correction builds successfully. The retained Mesa 26.3.3 archive hash is `36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025`. Its available source still reads `scene->fence` in `rasterize_scene` and clears it in `lp_scene_end_rasterization` without a shared handoff.

### Stage C — validation

The unpatched Wayland control reports the original three races. The patched Wayland draw run and the raw Vulkan draw run emitted zero TSan race reports. The raw run completed 64 submissions, returned successfully from `vkQueueWaitIdle`, and destroyed its device. Both patched Vulkan runs then failed during shutdown with a TSan SEGV. The SEGV also occurs in Vulkan Quick controls without the rectangle. The Wayland software control completed all eight windows and 320 resizes with zero reports and a clean exit.

The raw Vulkan device create/destroy control with no submitted work exited cleanly on both Mesa builds. The raw drawing control reaches device destruction on both builds and then hits the shutdown SEGV. This isolates the crash from Qt and associates it with the submitted-rendering shutdown path. Its cause is unresolved. The TSan SEGV remains a blocker even though fence, mutex, and condition-variable race reports disappear on the patched run.

The synchronized detector control and deliberate-race control each passed three repetitions. The other retained wait-condition, thread-pool, and queued-delivery controls also passed three repetitions. No TSan suppression was added.

The required ten consecutive clean patched Vulkan executions were not achieved because the patched executions still fail during TSan shutdown. A full Mesa test suite, explicit image readback, and a completed fence create/destroy balance check were not run. Source-level review confirms a temporary fence reference is acquired before each worker signal and released after it, with the existing scene, rasterizer, and query references retained. Dynamic fence reference balance remains unverified. Orbit Vulkan concurrency tests were not run because the independent graphics controls did not pass. Existing filesystem, software-rendering, and memory-recovery results remain unchanged. Phase 0.2.8 was not started.

### Resource record

The separate Mesa build used eight jobs. The thermal guard reported a 57.75°C peak. Mid-build and post-build available-memory samples were 50.2 GiB and 50.6 GiB. The retained `build/` tree measured about 31 GiB at closeout, below the 50 GiB limit. No system libraries were replaced. A later Seyrix-Linux QEMU acceptance run became active during shutdown investigation. It was left untouched, and timing-sensitive tests were paused while it ran.

### Upstream assessment

The small patch is a plausible upstream candidate after its validation is complete. It is not suitable for submission now because the TSan shutdown SEGV remains unexplained, the ten-run acceptance gate failed, the dynamic fence reference balance is unverified, and the Mesa test suite was not run. Mesa's current guidance calls for testing, a GitLab merge request, contributor-authored communication, and disclosure of AI involvement where applicable. A future submission would need those steps and an upstream review. See the [Mesa submitting patches guidance](https://docs.mesa3d.org/submittingpatches.html).

## Phase 0.2.7.10 Vulkan shutdown crash isolation — acceptance closeout

**Baseline** `b3df0ec9f17e68a566808f506f32941c0c416620`. This phase reuses the preserved TSan Mesa 25.3.3 trees and raw Vulkan draw control. No Orbit production source, system library, rendering setting, Qt source, or sanitizer suppression was changed. Full GDB transcripts, loader traces, and control logs are preserved in ignored `build/phase0279/logs/`.

### Crash evidence

GDB ran the unpatched and fence-patched 64-submission raw Vulkan controls with debug information and the preserved TSan settings. Both reached `vkQueueWaitIdle`, destroyed their Vulkan resources and device, returned from `vkDestroyInstance`, and then faulted during process exit. The last successful Vulkan operation was `vkDestroyInstance`.

At the fault, `RIP` was `0x7fffec3d95d0`. The address was absent from the process mappings, so GDB could not read or disassemble the instruction. Its callback registration had been captured earlier at the same address. The original lavapipe mapping base was `0x7fffebc00000`, making the callback offset `0x7d95d0`, the local `options_tbl_fini` symbol. The registration caller resolves to `os_get_option_cached`. The TSan runtime backtrace enters its `atexit` interceptor and calls the stale pointer. The loader trace records lavapipe finalization and link-map destruction before that callback is invoked. GDB saved all registers, mappings, shared-library records, and full backtraces for every thread in `gdb-patched.log` and `gdb-unpatched.log`. At the fault only main and the TSan helper remained. All llvmpipe workers had exited.

The raw control and local Mesa DSOs contain debug information. The TSan runtime is stripped. Its Build ID and the loaded support-library identities are listed in `gdb-library-identities.txt`. `gdb-fault-disassembly.txt` records the callback-call instruction offset and matching Clang 23.1.7 source line. The faulting Mesa instruction itself is unavailable because its mapping was already gone.

The exact failure is a TSan `atexit` DSO-lifetime issue. Its plain `atexit` interceptor stores the Mesa callback without a DSO handle, so unloading lavapipe leaves a process-exit callback pointing into unmapped code. The crash reproduces in both fence states and is separate from the fence race. The equivalent uninstrumented system-lavapipe control exits cleanly.

The preserved Mesa build has `llvm-orcjit=false`, contains no `lpjit_exit` symbol, and its callback trace contains no ORC JIT exit registration. The observed stale callback is `options_tbl_fini`. The normal screen teardown calls `lp_rast_destroy`, which joins raster threads, before `lp_jit_screen_cleanup`. No Gallium ORC teardown change is supported by this evidence.

Patch [`0002-lavapipe-atexit-dso-lifetime.patch`](../patches/mesa-25.3.3/0002-lavapipe-atexit-dso-lifetime.patch) changes only the isolated Mesa prefix to register this finalizer through DSO-aware `__cxa_atexit`. It is a TSan validation workaround for the stale callback, not an upstream fix proposal. Focused raw controls after this change exited without a TSan report. The post-change GDB readback run stopped at `exit` after `vkDestroyInstance`, then continued to a normal process exit. At the breakpoint only main and the TSan helper remained, and lavapipe was no longer mapped. Its evidence is in `gdb-postfix.log`.

The clean isolated DSO, with the temporary reference counters removed, has SHA-256 `09acb278ad47c21df7ffc6272c6fb1550be1d4c7eff2616ba8be4daa1051f7e4` and Build ID `bb5a3717bc6ca7b8cb64b3e7f13814838aefecc9`. It retains debug information. The clean install rebuild completed under the thermal guard with a 45°C peak.

### Fence review and readback

The scene-recycling path uses `scene->mutex` while releasing the scene-owned fence. Each raster worker now takes its own reference under that same mutex before using the fence, signals through the held reference, and releases it after signalling. Fence completion is counted under `fence->mutex`, and `lp_fence_signalled` now reads the count under that mutex. The setup thread can recycle a scene after all worker signals. The workers no longer access its render resources after their signal, while their temporary references keep the fence and its synchronization objects alive through the signal return. `lp_rast_destroy` joins worker threads before destroying their synchronization state. Existing scene, rasterizer, and query references remain intact.

Temporary reference tracing in the isolated build confirmed balanced per-fence create, add, drop, and destroy events for one and 64 draws. The one-draw control recorded two fences with 2 creates, 60 adds, 62 drops, and 2 destroys. The 64-draw control recorded 128 fences with 128 creates, 3336 adds, 3464 drops, and 128 destroys. Every fence ID had one create and one destroy, with `creates + adds = drops`. Explicit image readback passed in both cases with corner pixel `13,38,76,255` and center pixel `64,128,191,255`.

The patched TSan readback controls completed one and 64 submissions with zero reports. The unpatched one- and 64-submission controls still report the fence race, `mtx_destroy`, `cnd_destroy`, and shutdown SEGV. Patched and unpatched no-submission create/destroy controls complete cleanly. The uninstrumented system-lavapipe raw draw control also completes 64 submissions. The preserved Mesa runtime build keeps `build-tests=false`. A separate test build was later configured with tests enabled and its llvmpipe suite is recorded below.

After removing the temporary counters, ten consecutive clean patched TSan runs each submitted 64 draws, passed explicit readback with the expected pixels, destroyed the device and instance, exited with status 0, and emitted no TSan report. Per-run output is preserved in `acceptance-tsan/run-1.log` through `run-10.log`. The thermal guard reported a 42.625°C peak. No system library or sanitizer configuration changed.

### Independent Wayland control and Orbit Vulkan regression

The accepted private Wayland run used the retained Qt 6.12.1 Vulkan prefix and the threaded Qt Quick render loop. It completed eight cycles, 320 resizes, and 647 frames across eight windows. The control reported `graphics_api=5` and `render_thread=separate`, exited successfully, and produced no TSan report. Its log is `wayland-acceptance-06.log`. Earlier Wayland setup attempts remain excluded from acceptance because they used an unsupported Qt configuration, system Qt with an uninstrumented DBus race, or an Orbit executable without the shared TSan runtime linked at process start.

The full Orbit Vulkan regression ran three times with `tools/measure_full_application.py`. Every run completed 221 state transitions, 100 full 100,000-entry round trips after initial population, and the expected content-hash, sort, filter, cancellation, recovery, monitoring, and resize checks. Each run reported Vulkan API 5 and a separate render thread, with 40 resizes and 89, 92, and 84 rendered resize frames. All runs settled to `liveGenerationCount=0` and `liveGenerationMappedBytes=0`. Shutdown during an active 100,000-entry request passed. No TSan report files were produced. The Orbit CTest run passed all three registered tests.

### Mesa test coverage

The separate ignored Mesa test build used the same patched Mesa 25.3.3 source, Clang 23.1.7 TSan configuration, and LLVM 23.1.7 toolchain. It enabled `build-tests=true` and kept its install prefix separate from the accepted runtime DSO. Meson exposed six llvmpipe tests. All six targets built successfully.

`lp_test_blend`, `lp_test_printf`, and `lp_test_lookup_multiple` passed. `lp_test_arit`, `lp_test_format`, and `lp_test_conv` aborted in LLVM `APInt` signed or unsigned range assertions reached through unchanged Gallivm constant helpers. GDB identified out-of-width values passed to `LLVMConstInt` with extension settings in `lp_build_const_int_vec`, `lp_build_const_int32`, and `lp_build_const_elem`. The private LLVM was built with assertions enabled. The failing test and constant-generation source files match the preserved unpatched Mesa source, and the two phase patches touch only `lp_rast.c`, `lp_fence.c`, and `os_misc.c`. These three results are test failures. No sanitizer report appeared. The six registered llvmpipe tests do not directly test scene-fence reference balance or Vulkan shutdown lifetime. Other Mesa test suites were not run.

### Acceptance status

**PASS**

- The preserved Mesa identity remains version 25.3.3, DSO SHA-256 `09acb278ad47c21df7ffc6272c6fb1550be1d4c7eff2616ba8be4daa1051f7e4`, and Build ID `bb5a3717bc6ca7a8cb64b3e7f13814838aefecc9`. Both phase patches reverse dry-run cleanly.
- The ten-run raw Vulkan acceptance remains intact. Per-fence reference balance and the expected corner and center readback pixels are preserved above.
- The independent threaded Wayland control, three full Orbit Vulkan runs, and three Orbit CTest targets passed.
- TSan remained clean in the accepted raw, Wayland, and Orbit runs. Orbit resources returned to zero live generations and zero mapped generation bytes, and active-work shutdown passed.

**FAIL**

- Three of six llvmpipe unit tests abort in the LLVM assertion path described above. The suite is therefore not fully green under the retained assertions-enabled LLVM build.

**NOT RUN**

- Mesa tests outside the llvmpipe suite and physical-GPU validation were not run.
- Phase 0.2.8 and upstream patch submission were not started.

The build-tests=false execution gap is now covered by an enabled, separate test build and recorded results. The three assertion failures remain open for a future, separately scoped Mesa or LLVM investigation. No Orbit production source, host library, rendering setting, or sanitizer suppression changed. The Mesa DSO used for acceptance was not replaced by the test build.

## Phase 0.2.7.11 Mesa dependency regression isolation

**Baseline** `e3171a0`. The two phase patches introduce no observed regression in the six selected llvmpipe tests. Three failures reproduce on pristine Mesa 25.3.3 with the same assertions and call paths. They remain dependency failures.

### Method and configuration

Reused `build/phase0279/build/mesa-tests` and its existing Meson configuration. Clang 23.1.7, LLVM 23.1.7 Release with assertions ON, X86 target, LLVM compiled with `-fsanitize=thread -fno-omit-frame-pointer`, and static LLVM linkage were unchanged. Mesa used debugoptimized, TSan, shared-libsan, llvmpipe, swrast Vulkan, Wayland, EGL enabled, GLX and GBM disabled, RTTI disabled and tests enabled. The retained `meson-private/cmd_line.txt`, `meson-logs/meson-log.txt` and LLVM `CMakeCache.txt` contain the full settings.

The source trees differ only in the three patched files (`lp_rast.c`, `lp_fence.c`, `os_misc.c`) plus a backup file. After running the patched binaries, the three source files were temporarily replaced with their pristine counterparts. Ninja rebuilt three objects, two archives and relinked the six tests. All other objects and the LLVM libraries were reused. The patched files were restored and the same targets rebuilt. The accepted runtime DSO and previous graphics evidence were untouched. The thermal guard peaked at 49.250°C.

### Matched results

| Test | Patched | Pristine | Matching failure path |
| --- | --- | --- | --- |
| arit | SIGABRT | SIGABRT | APInt.h:121 signed range, `lp_build_const_int_vec` (2147483648) |
| blend | PASS | PASS | |
| conv | SIGABRT | SIGABRT | APInt.h:128 unsigned range, `lp_build_const_elem` (-128) |
| format | SIGABRT | SIGABRT | APInt.h:128 unsigned range, `lp_build_const_int32` (-1) |
| lookup_multiple | PASS | PASS | |
| printf | PASS | PASS | |

Both configurations used `TSAN_OPTIONS=halt_on_error=0:exitcode=66`. No TSan report appeared. GDB confirmed matching LLVMConstInt → ConstantInt::get → APInt assertion stacks and corresponding Mesa callers. [Results and six backtraces](evidence/phase-0.2.7.11/) retain the evidence. Raw process logs and build logs remain under `build/phase02711/`. The source path in both stacks is the same reused build path.

### Upstream review

LLVM's [ConstantInt change](https://lists.llvm.org/pipermail/llvm-commits/Week-of-Mon-20260105/1811387.html) disabled implicit truncation by default. LLVM 23's `LLVMConstInt` calls `ConstantInt::get` without requesting truncation. Mesa 25.3.3 passes values outside the selected width in these paths. The retained Mesa 26.3.3 release archive contains `lp_build_const_int_trunc`, which masks values to the destination width, and uses it in all three implicated helpers. This is an existing upstream correction candidate. Its archive SHA-256 is `36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025`. It was reviewed in source only and was not built or applied.

Mesa 25.3.3's Meson LLVM minimum on this llvmpipe configuration is 8.0.0. That minimum does not establish compatibility with every later LLVM. An older LLVM predating the truncation change is a candidate for a separately validated configuration. No alternate LLVM build was tested here. Disabling assertions would conceal the failure and is outside scope.

### Acceptance recommendation

Accept the two Mesa patches for the scoped Phase 0.2.7 graphics validation on the strength of the preserved raw Vulkan, Wayland and Orbit evidence and this matched comparison. Record the llvmpipe suite as **3 passed, 3 failed** in both configurations. If acceptance requires a fully green dependency suite, that gate remains **blocked** pending a separately validated upstream version or supported LLVM combination. No production rendering change, host library modification or upstream submission was made. Phase 0.2.8 has not started.

## Phase 0.2.7 scoped closeout

**Scoped Orbit validation PASS.** The preserved Vulkan, Wayland, filesystem,
software and Orbit regression evidence and the matched Mesa comparison support
this scope. The complete dependency suite is not PASS. The selected llvmpipe
suite remains 3 passed and 3 failed in both patched and pristine builds
(`arit`, `conv`, `format` fail on the documented LLVM assertions).
See [Phase 0.2.7.11 evidence](evidence/phase-0.2.7.11/).

## Phase 0.2.8 physical GPU validation

The authorized visible test used native Wayland on the existing Niri session.
The Qt Quick OpenGL context returned
`NVIDIA GeForce RTX 5070 Ti/PCIe/SSE2`, with a separate render thread.
Host NVIDIA driver 620.85.02 was unchanged. Niri reported DP-1 at
2560×1440 144 Hz and HDMI-A-1 at 1920×1080 71.91 Hz. The test did not
identify which output presented each frame. No workspace switching or
host graphics configuration changes were made.

Release build used system Qt 6.12.1 and GCC 16.2. Timing ran between
Seyrix-Linux QEMU campaigns, with a process check before each run and during
settling. The thermal guard peaked at 45.250 °C against the 90 °C cutoff.
[Raw measurements](evidence/phase-0.2.8/physical.json) retain frame intervals
and memory samples.

| Measure | Result | Target or interpretation |
| --- | --- | --- |
| Normal idle RSS / PSS | 157.67 / 60.92 MiB | PSS ≤40 MiB missed |
| Normal idle CPU | 0.000% of one core over 10 s | ≤0.1% met at clock-tick resolution |
| Warm startup | 111.55–121.04 ms, median 112.18 ms | ≤200 ms met for process to ORBIT_READY |
| Probe idle RSS / PSS | 157.98 / 61.10 MiB | PSS +0.18 MiB versus normal in separate samples |
| 1k / 10k / 100k ready | 21 / 58 / 518 ms | First batch 6 / 42 / 405 ms |
| Scroll frame swaps | median 5.69 ms, p95 11.24 ms, max 12.73 ms | p95 exceeds 6.94 ms at 144 Hz |
| Resize frame swaps | median 7.15 ms, p95 13.13 ms, max 22.22 ms | p95 exceeds 6.94 ms at 144 Hz |
| Recovery | 66.71 MiB PSS after 30 s, zero live generations and mapped bytes | +5.61 MiB against probe idle |
| Active shutdown | clean exit | pass |

The probe exercised synthetic scrolling across the 100k view and observed
3,598,640 px maximum offset. Forty resize requests yielded three observed
window sizes. Rapid navigation canceled the large request and reached the
one-entry directory. The idle CPU sample showed no ticks. Qt frame swaps
are application-side timing, with no physical scanout or input-to-photon
measurement. The 144 Hz presentation target remains unverified and the
measured p95 frame-swap budget was missed. Startup stops at the application's
ready marker before the event loop, so first visible frame latency remains
unmeasured. Normal idle and startup were sampled without the probe; navigation
and frame results include probe overhead. The idle difference is a single
pair of samples and cannot isolate a causal overhead estimate.

Release build and CTest passed 3/3. The physical functional checks passed
with the performance misses above. No dependency patches were deployed.
Phase 0.2.9 has not started.

Reproduce from the repository root on the authorized Wayland session, with
no active timing-sensitive QEMU campaign. This opens visible windows and
requires owner authorization. The fixture creation writes only under build.

```sh
cmake -S . -B build/phase028 -G Ninja -DCMAKE_BUILD_TYPE=Release
python3 tools/thermal_guard.py -- cmake --build build/phase028 -j 6
ctest --test-dir build/phase028 --output-on-failure
python3 -B -c 'from pathlib import Path; from tools.measure_full_application import make_fixtures; make_fixtures(Path("build/phase028/fixtures"))'
python3 -B tools/thermal_guard.py -- python3 -B -m tools.validate_physical_gpu \
  build/phase028/orbit build/phase028/fixtures build/phase028/physical.json
```
