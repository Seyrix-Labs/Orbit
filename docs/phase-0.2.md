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
