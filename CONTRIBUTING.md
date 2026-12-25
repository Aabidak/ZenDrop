# Contributing to ZenDrop

Thank you for your interest in contributing to ZenDrop!

## Core Engineering Standards

- **Native & Lightweight:** Keep ZenDrop fast, low-memory, and native to Linux (C++20, Qt 6 / QML, OpenSSL 3+, SQLite 3). Do not introduce Electron, Chromium wrappers, permanent background daemons, custom cryptographic primitives, or telemetry.
- **Universal Desktop & Architecture Compatibility:** Changes affecting windowing, notifications, file managers, or theming must preserve clean capability-based behavior (`TIER_A`, `TIER_B`, `TIER_C`, `HEADLESS`) across Wayland and X11 on both `x86_64` (`amd64`) and `aarch64` (`arm64`) without making any specific desktop environment a hard dependency.
- **Security & Consent by Default:** Never weaken TLS 1.3 mutual verification, SPAKE2/SecretBox verification, SPKI pinning, `SafeFs` `O_NOFOLLOW` containment, POSIX `--` CLI boundaries, screen-lock snapshot suppression, or explicit user consent gates.
- **Clean Warnings & Thermal-Friendly Builds:** Code must compile cleanly with `-Wall -Wextra -Wpedantic` under C++20. Default local builds should respect bounded parallelism (`-j2`).

## Development Workflow

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
ctest --test-dir build --output-on-failure -V
```

## Pull Request Checklist

1. Add or update automated regression assertions in `tests/test_core.cpp` for every bug fix, adapter, or protocol/security change.
2. Verify `ctest --test-dir build --output-on-failure` passes 100%.
3. Validate packaging metadata when touching install targets (`desktop-file-validate`, `appstreamcli validate --no-net`, `lintian`).
4. Update synchronized documentation under `docs/` and record changes in `CHANGELOG.md`.
5. Confirm all contributions are original work licensed under Apache-2.0.
