# Orbit contributor instructions

- Keep Orbit native, independent, and compatible with C++23 and Qt 6.
- Keep filesystem access read-only unless a later approved phase explicitly adds mutations.
- Keep application logic separate from QML presentation.
- Do not add an embedded browser engine or mandatory shared UI framework.
- Build with CMake and Ninja; register automated tests with CTest.
- Do not install system packages, modify host graphics settings, or work outside this repository without owner authorization.
- Do not publish this repository or select a permanent license without owner approval.
- Keep changes within the explicitly requested phase.
