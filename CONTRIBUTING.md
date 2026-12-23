# Contributing to ZenDrop

Thank you for your interest in contributing to ZenDrop!

## Core Engineering Standards

- **Native & Lightweight:** Keep ZenDrop fast, low-memory, and native to Linux (C++20, Qt 6 / QML, OpenSSL 3). Do not introduce Electron, Chromium wrappers, Python background daemons, custom cryptography, or telemetry.
- **Equal Platform Support:** Changes affecting windowing, overlays, or theming must preserve first-class support for both X11 (XFCE) and Wayland (Hyprland) without making Caelestia a hard dependency.
- **Security by Default:** Never weaken TLS 1.3 verification, SPKI pinning, destination containment (`SafeFs`), or explicit user consent gates.
- **Zero Warnings:** Code must compile cleanly with `-Wall -Wextra -Wpedantic` under C++20.

## Development Workflow

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure -V
```

## Pull Request Checklist

1. Add or update automated tests in `tests/test_core.cpp` for every bug fix or protocol/security change.
2. Verify `ctest --test-dir build --output-on-failure` passes 100%.
3. Visually verify UI changes in Dark, Light, and (where available) Caelestia themes without clipping or QML console errors.
4. Update relevant documentation under `docs/` and add an entry to `CHANGELOG.md`.
5. Confirm all contributions are original work compatible with the Apache-2.0 license.
