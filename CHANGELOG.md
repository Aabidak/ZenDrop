# Changelog

All notable changes to ZenDrop are documented in this file.
This project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.1.0] - 2026-12-24

### Added (Liquid Sonic Identity — Native Procedural Audio Engine)
- **Original 4-Event Liquid-Glass Sonic Identity (`SoundEngine`, `assets/sounds/*.wav`, `scripts/synthesize_sounds.py`):**
  - Embedded four procedurally synthesized `48 kHz` `16-bit` Mono LPCM WAV assets (`request.wav` Velvet Meniscus, `accepted.wav` Octave Halo Merge, `completed.wav` Octave Cushion Close, `failed.wav` Capillary Crown Rest; `< 55 KiB` each, `CC0-1.0`) synchronized with the top-center floating popup descent (`OverlayCard::revealStarted`) and verified protocol milestones.
  - Implemented lazy `dlopen` `libpulse` playback (`+0.39 MiB` transient PSS, `0` idle background threads) with hardware sink-mute detection, `220 ms` anti-overlap gating, DND/lockscreen suppression, Settings toggle/volume/preview controls, and `282/282` passing CTest assertions.

### Added (Stage 7 — Universal Linux Distribution, Packaging & Installation Assurance)
- **Native Multi-Distribution & Multi-Architecture Packaging (`amd64` / `arm64`):**
  - Production Debian `3.0 (quilt)` source packaging (`debian/control`, `debian/rules` with `Rules-Requires-Root: no` and `hardening=+all`, `debian/copyright` DEP-5, `debian/changelog`, `debian/install`, `debian/manpages`, `debian/watch`) verified across **Kali Linux Rolling**, **Debian 13 (`trixie`)**, and **Ubuntu 26.04 LTS (`resolute`)** on `amd64` and `arm64`.
  - Native **Arch Linux** `packaging/arch/PKGBUILD` and `.SRCINFO` (`makepkg` + `pacman` verified).
  - Native **Fedora Linux** `packaging/fedora/zendrop.spec` RPM packaging (`rpmbuild` + `dnf` verified, OpenSSL 3.x & 4.x compatible).
  - Standards-compliant manual page `docs/man/zendrop.1` (`zendrop(1)`), local GPG-signed multi-suite/multi-arch APT repository structure (`InRelease` + `zendrop-archive-keyring` package + repository-scoped DEB822 `Signed-By`), and multi-arch `libzendrop_ui.so` / `qsb` / `libsodium.so.23..28` discovery.
- **First-Launch Consent & Accessible Onboarding Hardening:**
  - Enforced strict pre-onboarding network silence (`AppController::applyRuntimeNetworkPolicy()`): fresh package installation and initial launch prior to completing onboarding open **zero** TCP or UDP network sockets.
  - Added AT-SPI2 accessibility roles/labels and full keyboard navigation (`Tab`, `Space`, `Enter`) across `OnboardingView.qml`.
- **Complete Public Release Documentation Suite:**
  - Added `docs/INSTALLATION.md`, `docs/CLI_REFERENCE.md`, `docs/TROUBLESHOOTING.md`, `docs/REPOSITORY_SUBMISSION.md`, and updated `README.md`, `docs/USER_GUIDE.md`, `docs/BUILDING.md`, `SECURITY.md`, `CONTRIBUTING.md`, `THIRD_PARTY_NOTICES.md`, and `RELEASE_NOTES.md`.

### Added (Stage 6 — Universal Linux Desktop Compatibility & Assurance)
- **12 Linux Desktop Environments + Headless CLI (`EnvironmentDetector`, `AppController`, `FileManagerAdapter`, `CaelestiaThemeAdapter`):**
  - Implemented honest runtime capability detection (`TIER_A` optical snapshot + wave + glass card; `TIER_B` floating glass card; `TIER_C` desktop notification + accessible consent dialog; `HEADLESS` pure `QCoreApplication` CLI) across Xfce, Hyprland, KDE Plasma, GNOME, i3, Sway, MATE, LXDE, LXQt, Cinnamon, Enlightenment, and COSMIC with zero Caelestia/Hyprland/Quickshell dependency.
  - Added idempotent, reversible `"Share with ZenDrop"` context-menu adapters for 9 Linux file managers (`thunar`, `dolphin`, `nautilus`, `caja`, `nemo`, `pcmanfm`, `pcmanfm-qt`, `cosmic-files`, `efm`), Caelestia-free cached wallpaper WCAG AA+ accent extraction, High-Contrast Light/Dark accessibility modes, 200% HiDPI compact navigation rail, trayless UI lifecycle parity, and conservative screen-lock snapshot/notification redaction.

### Added (Stage 5 — Complete Transfer Functionality & Reliability)
- **Complete File, Folder, Text & Explicit Clipboard Sharing (`SafeFs`, `AppController`, `SendView`, `RemoteView`, `CliHandler`):**
  - Preserved empty root/nested directories and `0`-byte files across Nearby (`ZDRP` v1) and Remote (`zlib` ZIP), scaled manifests to `10,000` entries, added explicit text & one-shot clipboard sharing, multi-recipient fan-out, outgoing transfer queue, live `Pause` / `Resume` / `Cancel` / `Retry`, SPKI-pinned `.part` prefix-SHA256 resume, SQLite v2 searchable history, and Netlink + `login1` sleep/resume recovery.

### Added (v1.1.0-remote — Magic Wormhole Remote Sharing & Floating Top-Center Glass Panel)
- **Optional Magic Wormhole Remote Backend (`WormholeEngine`) & Synchronized Top-Center Dropdown Panel (`OverlayCard.qml`):**
  - Lazy C++20 `SPAKE2-Ed25519` + `XSalsa20-Poly1305` SecretBox remote sharing with Direct P2P + Encrypted Transit Relay fallback, adjustable frosted blur strength (`0%–150%`), semantic green connection indicators, and **Negative-Space `Z`** vector brand identity.

## [1.0.0] - 2026-12-24

### Added
- Initial release of ZenDrop nearby OpenSSL 3 TLS 1.3 mutually authenticated file sharing, precompiled QSB 2-stage separable Gaussian frosted-glass + solitary top-center `(0.50, 0.00)` water-droplet refraction engine, SQLite SPKI trust pinning, and headless CLI.
