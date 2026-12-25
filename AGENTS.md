# Orbit contributor instructions

- Keep Orbit native, independent, and compatible with C++23 and Qt 6.
- Keep Orbit application filesystem access read-only unless a later approved phase explicitly adds mutations. This restriction governs production application behavior and does not prohibit authorized repository maintenance.
- Keep application logic separate from QML presentation.
- Do not add an embedded browser engine or mandatory shared UI framework.
- Build with CMake and Ninja; register automated tests with CTest.
- Do not install system packages, modify host graphics settings, or work outside this repository without owner authorization.
- Do not publish this repository or select a permanent license without owner approval.
- Keep changes within the explicitly requested phase.

## Repository Hygiene and Script Policy

- Never commit or push temporary scripts, diagnostic utilities, experimental benchmarks, or one-off automation.
- Keep temporary tooling and generated artifacts in Git-ignored local directories.
- When persistent development automation is necessary, consolidate it into the single root-level Python script `dev.py`.
- `dev.py` must support environment validation, compilation, testing, and application launching.
- Reuse the existing native build systems.
- Return accurate exit codes and stop when mandatory checks fail.
- Additional standalone automation scripts require explicit owner approval.
- Permanent regression tests, essential build-system files, and CI/CD workflows are exempt from this policy.
- Review staged files before every commit and push.
