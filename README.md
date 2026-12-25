# ZenDrop

**Share seamlessly.** — Universal, lightweight Linux nearby (TLS 1.3 LAN) and optional remote (Magic Wormhole) file sharing with a capability-adaptive frosted-glass connection experience across Wayland, X11, and headless CLI.

- **Version:** `1.1.0` (`Protocol v1`)
- **License:** Apache License 2.0 (`SPDX-License-Identifier: Apache-2.0`)
- **Architectures:** `amd64` (`x86_64`) and `arm64` (`aarch64`)

> **Independent Project Notice:** ZenDrop is an independent open-source Linux project. It is not affiliated with, endorsed by, or associated with Kali Linux, Offensive Security, Debian, Canonical, Apple Inc., SHAREit, Zendrop LLC (`zendrop.com`), Magic Wormhole maintainers, or any commercial entity. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party dependency licenses, public relay fair-use policies, and project naming/trademark review findings.

---

## Feature Overview

- **Mutually Authenticated Local LAN Sharing (`ZDRP` v1):** Automatic mDNS/DNS-SD (`_zendrop._tcp`) and LAN UDP multicast discovery, OpenSSL 3+ **TLS 1.3 mutual authentication**, ECDSA P-256 SPKI SHA-256 fingerprint pinning, RFC 8446 6-digit Short Authentication String (SAS) confirmation, and QR URI pairing (`zendrop://pair/v1`).
- **Optional Open-Source Remote Sharing (Magic Wormhole):** Native C++20 wire-compatible Magic Wormhole engine (`SPAKE2-Ed25519` + `HKDF-SHA256` + `XSalsa20-Poly1305` NaCl SecretBox) loaded lazily via `dlopen("libsodium.so.*")` only when Remote mode is used. Supports one-time PGP word codes, **Direct P2P TCP** where network/NAT topology allows, **Encrypted Transit Relay** fallback, explicit recipient consent, and self-hosted mailbox/transit servers.
- **Universal 12-Desktop + Headless CLI Architecture:** One shared `/usr/bin/zendrop` binary and lazy `libzendrop_ui.so` UI module adapting at runtime across **Xfce, Hyprland, KDE Plasma, GNOME, i3, Sway, MATE, LXDE, LXQt, Cinnamon, Enlightenment, COSMIC**, and **Headless Linux CLI** (`~15.3 MiB` CLI PSS, `~20.5–27.7 MiB` background receiver PSS, `0` processes when disabled).
- **Three Honest Capability-Based Visual Tiers:**
  - **Tier A:** Event-scoped frosted desktop snapshot + single top-center `(0.50, 0.00)` refractive water ripple + floating 26 px frosted-glass request panel (`Hyprland`, `Sway`, `Labwc`, composited X11).
  - **Tier B:** Top-center floating frosted-glass request panel with native compositor blur where advertised (`KDE Plasma Wayland`, `COSMIC`) — zero fake fullscreen refraction.
  - **Tier C:** Native `org.freedesktop.Notifications` banner + accessible in-application consent dialog (`GNOME Wayland`, uncomposited X11).
- **Nine File-Manager Context-Menu Integrations (`"Share with ZenDrop"`):** Idempotent, reversible support for **Thunar, Dolphin, Nautilus, Caja, Nemo, PCManFM, PCManFM-Qt, COSMIC Files**, and **Enlightenment File Manager** (`zendrop integrate install --fm auto`).
- **Privacy-First Installation Lifecycle:** Installing ZenDrop opens **zero** network ports, creates **zero** background daemons, and requires **zero** accounts. First-launch onboarding completes locally before any network listener is bound.

---

## Supported Distributions & Desktops (`v1.1.0`)

| Distribution | Tested Release | Architectures | Native Package | Verification Status |
| :--- | :--- | :--- | :--- | :--- |
| **Kali Linux** | Rolling (`2026.4`) | `amd64`, `arm64` | `.deb` (`1.1.0-1kali1`) | Verified (Host `amd64` + Clean Chroot/Container `amd64`/`arm64`) |
| **Debian Stable** | `13` (`trixie`) | `amd64`, `arm64` | `.deb` (`1.1.0-1~deb13u1`) | Verified (Clean `trixie` `amd64` & `arm64` builds + install) |
| **Ubuntu LTS** | `26.04.1 LTS` (`resolute`) | `amd64`, `arm64` | `.deb` (`1.1.0-1ubuntu1~26.04.1`) | Verified (Clean `resolute` `amd64` & `arm64` builds + install) |
| **Arch Linux** | Rolling | `x86_64` (`aarch64` spec) | `PKGBUILD` / `.pkg.tar.zst` | Verified (Clean `makepkg` build + `pacman -U` install) |
| **Fedora Linux** | `42` & `45` | `x86_64` (`aarch64` spec) | `.rpm` (`1.1.0-1.fc*`) | Verified (Clean `rpmbuild` + `dnf install` verification) |

*(Requires `Qt >= 6.5` and `OpenSSL >= 3.0`. Legacy releases shipping Qt 6.4 such as Debian 12 `bookworm` or Ubuntu 24.04 `noble` are below the minimum Qt 6.5 baseline.)*

---

## Quick Start

```bash
# Debian / Kali / Ubuntu LTS (via configured APT repository or local .deb)
sudo apt install zendrop

# Launch desktop GUI (accessible first-launch onboarding on initial run)
zendrop

# Verify CLI & environment tier
zendrop --version
zendrop --help
zendrop status

# Enable "Share with ZenDrop" context menus for installed file managers
zendrop integrate install --fm auto
```

---

## Documentation Index

- [Installation, Signed APT Setup & Uninstallation Guide](docs/INSTALLATION.md)
- [User Guide (Nearby, Remote, QR Pairing, Relay Limits & Accessibility)](docs/USER_GUIDE.md)
- [CLI Command Reference (`zendrop(1)`)](docs/CLI_REFERENCE.md)
- [Troubleshooting Guide](docs/TROUBLESHOOTING.md)
- [Developer Build & Multi-Distro Packaging Guide](docs/BUILDING.md)
- [Architecture & Design Decisions](docs/ARCHITECTURE.md)
- [Wire Protocol & Cryptography Specification](docs/PROTOCOL.md)
- [STRIDE Threat Model & Security Controls](docs/THREAT_MODEL.md)
- [Official Repository Submission Readiness & Hosting Evaluation](docs/REPOSITORY_SUBMISSION.md)
- [Privacy Policy](PRIVACY.md) · [Security Policy](SECURITY.md) · [Contributing](CONTRIBUTING.md)
- [Third-Party Notices & Brand Conflict Review](THIRD_PARTY_NOTICES.md) · [Changelog](CHANGELOG.md) · [Release Notes](RELEASE_NOTES.md)

---

## License

Licensed under the **Apache License 2.0** (`SPDX-License-Identifier: Apache-2.0`). See [LICENSE](LICENSE).
