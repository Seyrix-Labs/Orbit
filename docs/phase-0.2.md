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
