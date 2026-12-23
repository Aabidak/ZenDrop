# ZenDrop

**Share seamlessly.** — Native, lightweight, mutually authenticated TLS 1.3 nearby file sharing for Linux desktops.

![License](https://img.shields.io/badge/license-Apache--2.0-blue)

> **Independent Project Notice:** ZenDrop is an independent open-source Linux project. It is not affiliated with, endorsed by, or associated with Kali Linux, Offensive Security, Apple, SHAREit, or any commercial entity. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for pre-launch branding/trademark overlap findings.

---

## Highlights

- **100% Local LAN & Offline-Capable:** Automatic peer discovery via Avahi mDNS/DNS-SD (`_zendrop._tcp`) with admin-scoped LAN multicast fallback (`239.255.77.88:41927`), plus Manual Local IP and Authenticated QR Pairing when multicast is restricted. Zero accounts, zero cloud relays, zero telemetry.
- **Signature Frosted Liquid-Glass & Solitary Water-Ripple Animation:** GPU-accelerated GLSL 2-stage separable Gaussian spatial frost (`shaders/gaussian_blur.frag`) + optical water-droplet ripple (`shaders/fluid_wave.frag`, precompiled via `qsb` to SPIR-V/GLSL) originating at exact top-center `(0.50, 0.00)` and refracting actual frosted desktop pixels across one continuous radial wavefront (`Signature 2.05s`: `0–400ms` genuine spatial frosted-glass diffusion, `400–1700ms` single radial refractive wave past both bottom corners, `1700–2050ms` smooth clarity restoration & undistorted request card reveal):
  - **Wayland / Hyprland:** `zwlr_layer_shell_v1` passive Overlay surface (`144.41 FPS`, `0` missed frames) with event-scoped single-frame `zwlr_screencopy_manager_v1` in-memory `memfd` snapshot (`overlay_cursor = 0`), frozen-snapshot click/scroll & window-change immediate dismissal guard, post-wave RAM zero-wipe & GPU FBO release (`0.00 MiB` retained), and Caelestia wallpaper-adaptive card styling.
  - **X11 / XFCE:** Compositor-aware ARGB overlay with event-scoped single-frame X11 root capture (`QScreen::grabWindow(0)`), `XFixesSetWindowShapeRegion` click-through, and graceful notification fallback when compositing is disabled.
- **Security-First Protocol (`ZDRP` v1):**
  - Strict **OpenSSL 3 TLS 1.3 mutual TLS (mTLS)** with locally generated ECDSA P-256 identity keys (`0700` dir / `0600` key).
  - SPKI SHA-256 identity pinning with anti-TOFU-overwrite protection and explicit trust revocation.
  - RFC 8446 TLS 1.3 exporter-bound 6-digit Short Authentication String (SAS) verification code.
  - Replay protection, per-IP request rate limiting, 45-second expiring requests, strict canonical destination containment, symlink-chain rejection, and live streaming SHA-256 integrity verification.
- **High-Throughput Streaming Engine:** 64 KiB bounded chunk streaming (`314.5 MiB/s` measured loopback encrypted transfer with `<0.2 MiB` memory overhead on a 128 MiB payload), verified partial-hash resume, bidirectional transfers, simultaneous transfer multiplexing, and explicit conflict handling (`keep_both`, `skip`, `replace`).
- **Native Desktop & CLI Integration:** Single native binary providing GUI, full CLI (`discover`, `send`, `receive`, `status`, `history`, `trust`, `settings`), XDG `.desktop` launcher, optional system tray background receiving, and reversible Thunar right-click `"Send Nearby with ZenDrop"` action.

---

## Initial Target Platforms (v1.0.0)

| Platform | Display Server | Overlay Mechanism | Status |
| :--- | :--- | :--- | :--- |
| **Kali Linux — Hyprland / Caelestia** | Wayland | `zwlr_layer_shell_v1` Overlay + Caelestia palette | Live hardware verified |
| **Kali Linux — XFCE (`xfwm4`)** | X11 | Composited ARGB + `XFixes` click-through / fallback | Verified in isolated `Xvfb`/`xfwm4` (physical second-machine test pending) |
| **Other Linux (Debian, Ubuntu, Arch, Fedora)** | X11 / Wayland | Runtime capability detection (no hardcoded distro locks) | Designed for portability; community testing welcome |

---

## Quick Start

### Install from `.deb` Package (Kali / Debian amd64)

```bash
sudo apt install ./dist/zendrop_1.0.0_amd64.deb
```

### Build from Source

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/zendrop
```

See [docs/BUILDING.md](docs/BUILDING.md) for full dependencies and reproducible packaging instructions.

### CLI Examples

```bash
zendrop --version
zendrop status --json
zendrop discover --timeout 4
zendrop receive
zendrop send ./report.pdf ./photos/ --to 192.168.1.25:43210
zendrop send ./report.pdf --qr "zendrop://pair/v1?..."
zendrop trust list
zendrop history --json
```

### Optional Thunar Right-Click Action

```bash
/usr/share/zendrop/thunar/install-thunar-action.sh
# Reversible removal (preserves all other custom actions):
/usr/share/zendrop/thunar/uninstall-thunar-action.sh
```

---

## Documentation

- [Architecture & Design Decisions](docs/ARCHITECTURE.md)
- [Wire Protocol & Cryptography Specification](docs/PROTOCOL.md)
- [Threat Model & Security Controls](docs/THREAT_MODEL.md)
- [User Guide & Privacy Model](docs/USER_GUIDE.md)
- [Building & Packaging Guide](docs/BUILDING.md)
- [Privacy Policy](PRIVACY.md)
- [Security Policy & Disclosure](SECURITY.md)
- [Release Notes (v1.0.0)](RELEASE_NOTES.md)
- [Changelog](CHANGELOG.md)
- [Third-Party Notices & Branding Review](THIRD_PARTY_NOTICES.md)

---

## License

Licensed under the **Apache License 2.0** (`SPDX-License-Identifier: Apache-2.0`). See [LICENSE](LICENSE).
