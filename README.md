# ZenDrop

**Share seamlessly.** — Native, lightweight Linux nearby (TLS 1.3 LAN) and optional remote (Magic Wormhole) file sharing with a synchronized top-center liquid-glass connection experience.

![License](https://img.shields.io/badge/license-Apache--2.0-blue)

> **Independent Project Notice:** ZenDrop is an independent open-source Linux project. It is not affiliated with, endorsed by, or associated with Kali Linux, Offensive Security, Apple, SHAREit, Magic Wormhole maintainers, or any commercial entity. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party licenses, public relay fair-use policies, and branding/trademark overlap findings.

---

## Highlights

- **100% Local LAN Nearby Sharing (`ZDRP` v1 — Preserved Intact):** Automatic peer discovery via Avahi mDNS/DNS-SD (`_zendrop._tcp`) with admin-scoped LAN multicast fallback (`239.255.77.88:41927`), Manual Local IP, and Authenticated QR Pairing. Zero accounts, zero telemetry.
- **Optional Open-Source Remote Sharing (Native C++20 Magic Wormhole):**
  - Lazily loaded (`dlopen("libsodium.so.26")`) **only** when the user initiates a Remote Send or Receive session — zero permanent background daemon, zero remote sockets when idle or in Nearby mode, zero paid infrastructure, and zero user-facing terminal commands.
  - One-time PGP 256-word human-memorable connection codes (`<channel>-<even_word>-<odd_word>`), `SPAKE2-Symmetric` (Ed25519) balanced PAKE agreement, `HKDF-SHA256` subkey derivation, NaCl SecretBox (`XSalsa20` + `Poly1305`) authenticated encryption, **Direct P2P TCP** with **Encrypted Transit Relay** fallback, explicit recipient acceptance, and independent streaming `EVP_sha256()` verification.
  - Fully configurable Mailbox WebSocket URL and Transit Relay endpoint (compatible with self-hosted or permitted community Magic Wormhole infrastructure).
- **Synchronized Connection Experience & Floating Top-Center Dropdown Panel:**
  - Precompiled GPU GLSL 2-stage separable Gaussian spatial frost (`shaders/gaussian_blur.frag`) + solitary top-center `(0.50, 0.00)` water-droplet refraction shader (`shaders/fluid_wave.frag`) preserved untouched at native 60–144 Hz VSync.
  - **Protocol-Event-Driven Both-Endpoint Synchronization:** When the recipient enters the one-time code and PAKE authentication succeeds, **both sender and receiver** play the signature frosted-glass liquid ripple; a floating connection panel descends smoothly from entirely above the top display edge (`y < 0`) to top-center (`Easing.OutBack`, `overshoot: 0.34`), showing pending status on the sender and file preview + `Accept` / `Decline` controls on the receiver. When accepted and the authenticated Transit channel is confirmed, **both endpoints** play **one** confirmation ripple, retract the panel smoothly upward above the top edge, and **only then** stream file data. Declined, expired, unauthenticated, or failed requests never trigger confirmation animations.
- **Regenerated Negative-Space `Z` Brand Identity:**
  - Original geometric vector mark formed by two 180°-rotationally-symmetric connected endpoint forms carving a negative-space `'Z'` liquid-meniscus exchange channel (`io.github.zendrop.ZenDrop.svg`, dark/light variants, symbolic tray icons, and `16–512 px` `hicolor` PNGs applied across ZenDrop, Caelestia's app drawer, Thunar, and XFCE).
- **Security-First Protocol (`ZDRP` v1):**
  - Strict **OpenSSL 3 TLS 1.3 mutual TLS (mTLS)** with locally generated ECDSA P-256 identity keys (`0700` dir / `0600` key).
  - SPKI SHA-256 identity pinning with anti-TOFU-overwrite protection and explicit trust revocation.
  - RFC 8446 TLS 1.3 exporter-bound 6-digit Short Authentication String (SAS) verification code.
  - Replay protection, per-IP request rate limiting, 45-second expiring requests, strict canonical destination containment, symlink-chain rejection, and live streaming SHA-256 integrity verification.
- **High-Throughput Streaming & Transfer Management Engine:** 64 KiB bounded chunk streaming (`265–363 MiB/s` measured NVMe encrypted streaming across `100 MiB`–`5 GiB` single-file payloads with constant `~35.5 MiB` `O(1)` sender `VmHWM` and `964.5 files/s` across `3,200+` small files + nested empty subdirectories), `maxConcurrentTransfers` (`1..4`) outgoing transfer queue, live `Pause` / `Resume` / `Cancel` / `Retry`, verified `.part` prefix-SHA256 reconnect resume (strictly pinned to `peerDeviceId` + 64-hex SPKI `peerFingerprint`), explicit text & one-shot clipboard sharing (never monitoring clipboard), multi-recipient fan-out, and safe conflict handling (`keep_both`, `skip`, and explicit-confirmation `replace`).
- **Event-Driven Connection Reliability:** Zero-polling Linux `NETLINK_ROUTE` (`AF_NETLINK`) interface change detection for automatic multicast/Avahi re-bind across Wi-Fi/Ethernet switches, `org.freedesktop.login1.Manager` `PrepareForSleep` D-Bus sleep/resume recovery, bounded `12 s` connect timeouts, and Direct P2P -> Encrypted Relay fallback.
- **Native Desktop & Complete Headless CLI Parity:** Single lightweight binary (`21.22 MiB` X11 / `24.69 MiB` Wayland background receiver PSS; `66.00 MiB` GUI open PSS; `0` processes when disabled) providing GUI, pure headless `QCoreApplication` CLI (`discover`, `devices`, `send`, `receive`, `remote send`, `remote receive`, `pair`, `trust`, `transfers`, `pause`, `resume`, `cancel`, `retry`, `history`, `settings`, `status`), XDG `.desktop` launcher, optional system tray background receiving, and reversible Thunar right-click `"Send Nearby with ZenDrop"` action.

---

## Target Platforms (`v1.1.0`)

| Platform | Display Server | Overlay Mechanism | Status |
| :--- | :--- | :--- | :--- |
| **Kali Linux — Hyprland / Caelestia** | Wayland | `zwlr_layer_shell_v1` Overlay + Caelestia palette | Live hardware verified (`144 Hz`, `24.69 MiB` bg PSS) |
| **Kali Linux — XFCE (`xfwm4`)** | X11 | Composited ARGB + `XFixes` click-through / fallback | Verified in isolated `Xvfb`/`xfwm4` (`21.22 MiB` bg PSS; physical 2-machine WAN/LAN test pending) |
| **Other Linux (Debian, Ubuntu, Arch, Fedora)** | X11 / Wayland | Runtime capability detection (no hardcoded distro locks) | Designed for portability; universal desktop review follows Stage 5 |

---

## Quick Start

### Install from `.deb` Package (Kali / Debian amd64)

```bash
sudo apt install ./dist/zendrop_1.1.0_amd64.deb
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
zendrop receive --auto-accept-trusted
zendrop send --to 192.168.1.25:43210 --to 192.168.1.42:53317 -- ./report.pdf ./photos/
zendrop send --to 192.168.1.25:43210 --text "Deployment checksum OK"
zendrop send --to 192.168.1.25:43210 --clipboard
zendrop remote send -- ./archive.tar.zst
zendrop remote receive 7-guitarist-revenge
zendrop pair --qr
zendrop trust rename <device-id> "Studio Workstation"
zendrop trust revoke <device-id>
zendrop transfers --json
zendrop pause <transfer-id>
zendrop resume <transfer-id>
zendrop retry <transfer-id>
zendrop history --filter remote --search archive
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
