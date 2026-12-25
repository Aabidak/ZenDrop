# ZenDrop v1.1.0-rc1 — Release Candidate Notes

- **Package / Product:** `zendrop` (`ZenDrop` — *Share seamlessly.*)
- **Candidate Version:** `1.1.0-1` (`v1.1.0-rc1`, Wire Protocol `v1`)
- **License:** Apache License 2.0 (`SPDX-License-Identifier: Apache-2.0`)
- **Architectures:** `amd64` (`x86_64`) and `arm64` (`aarch64`)
- **Publication State:** Local Stage 7 Release Candidate (not published externally)

---

## 1. What's New in `v1.1.0-rc1`

1. **Native Multi-Distro & ARM64 Packaging:**
   - Debian `3.0 (quilt)` source & binary `.deb` packages validated across **Kali Linux Rolling**, **Debian 13 (`trixie`)**, and **Ubuntu 26.04.1 LTS (`resolute`)** for both `amd64` and `arm64`.
   - Native **Arch Linux** (`PKGBUILD` + `.SRCINFO` -> `.pkg.tar.zst`) and **Fedora Linux** (`zendrop.spec` -> `.src.rpm` + `.x86_64.rpm`) packages, compatible with both OpenSSL 3.x and OpenSSL 4.x.
   - Local GPG-signed multi-suite APT repository structure (`InRelease` + `zendrop-archive-keyring` package + repository-scoped DEB822 `Signed-By`).
2. **Universal Linux Desktop & Headless CLI Support:**
   - Validated across 12 Linux desktop environments (Xfce, Hyprland, KDE Plasma, GNOME, i3, Sway, MATE, LXDE, LXQt, Cinnamon, Enlightenment, COSMIC) and Headless Linux CLI using one shared `/usr/bin/zendrop` binary and lazy `libzendrop_ui.so` module.
   - Nine reversible `"Share with ZenDrop"` file-manager context-menu integrations (`zendrop integrate install --fm auto`).
3. **Nearby TLS 1.3 + Optional Magic Wormhole Remote Sharing:**
   - Local mDNS/multicast discovery with mutual TLS 1.3, ECDSA P-256 SPKI pinning, 6-digit RFC 8446 SAS verification, QR pairing, multi-recipient fan-out, and resumable streaming transfers.
   - Optional C++20 Magic Wormhole one-time-code remote transfers (`SPAKE2-Ed25519` + `XSalsa20-Poly1305` SecretBox) with Direct P2P and configurable Encrypted Transit Relay fallback.
4. **Privacy-First Installation Lifecycle:**
   - Zero post-install daemons or open ports; accessible first-launch onboarding holds all network listeners closed until explicit user consent; closing the app exits to `0` processes when background receiving is off.

---

## 2. Documented Scope & Known Limitations

- **Minimum Distribution Baseline:** Requires `Qt >= 6.5` and `OpenSSL >= 3.0` (Debian 13+, Ubuntu 26.04 LTS+, Kali Rolling, Arch Linux, Fedora 42+). Legacy Qt 6.4 distributions (Debian 12, Ubuntu 24.04) are not targeted without Qt 6.5+.
- **Remote Relay Conditions:** Direct P2P connectivity depends on NAT/firewall topology; community Magic Wormhole relays operate under volunteer fair-use policies with no guarantee of unlimited bandwidth or uptime.
- **Physical Hardware Test Boundaries:** ARM64 runtime verification in Stage 7 was executed in user-mode QEMU `linux/arm64` containers (`native physical ARM64 performance: NOT_TESTED`), and physical two-computer multi-ISP WAN testing remains `NOT_TESTED` pending a second physical host on an independent ISP.
- **Brand Notice:** Unrelated commercial e-commerce SaaS usage of `"Zendrop"` exists (`zendrop.com`); formal trademark clearance is not claimed (see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
