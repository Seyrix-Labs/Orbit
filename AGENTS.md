# Orbit contributor instructions

- Keep Orbit native, independent, and compatible with C++23 and Qt 6.
- Keep filesystem access read-only unless a later approved phase explicitly adds mutations.
- Keep application logic separate from QML presentation.
- Do not add an embedded browser engine or mandatory shared UI framework.
- Build with CMake and Ninja; register automated tests with CTest.
- Do not install system packages, modify host graphics settings, or work outside this repository without owner authorization.
- Do not publish this repository or select a permanent license without owner approval.
- Keep changes within the explicitly requested phase.

## Host Desktop Isolation — Mandatory

The host desktop is the developer's personal working environment. Agents must never interfere with it.

Prohibited operations:

- Switching, creating, removing, renaming or reordering host workspaces.
- Moving windows between workspaces.
- Moving, resizing, closing, minimizing, maximizing or fullscreening existing host windows.
- Changing window focus or activating another application.
- Injecting keyboard or mouse input into the host desktop.
- Changing monitor configuration, compositor settings, window rules or desktop configuration.
- Launching visible windows without explicit authorization.
- Using Niri IPC, compositor commands, automation tools or indirect mechanisms to perform any prohibited operation.

These restrictions apply even when performing graphical testing, screenshots, benchmarking, debugging or automated acceptance.

Required alternatives

- Private nested Wayland compositors.
- Headless or offscreen rendering.
- Isolated QEMU guest displays.
- Private display sockets and test environments.
- Explicitly authorized physical-display testing.

Authorization to run a graphical test does not constitute authorization to manipulate the host desktop.

If a test cannot proceed without violating these restrictions, stop and report BLOCKED. Request specific authorization before continuing.

Do not attempt to restore or rearrange the user's desktop automatically after an accidental violation.

This policy overrides all phase objectives, testing requirements and convenience considerations.

Inspect the current validation tooling for violations and correct any unsafe behavior before resuming graphical tests. Preserve existing results and report which operations caused the interference.

Apply this rule permanently without introducing additional scripts.

Validation launchers must use a verified repository-local headless compositor socket or an offscreen platform. Construct child environments explicitly, removing inherited host display and compositor IPC endpoints. Verify the actual rendering backend and keep headless timing separate from physical presentation acceptance.
