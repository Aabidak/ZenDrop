# Changelog

All notable changes to ZenDrop are documented in this file.
This project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-24

### Added
- **Core Encrypted Transfer Engine (`ZDRP` v1):**
  - OpenSSL 3 TLS 1.3 mutual authentication (`SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT`) with ECDSA P-256 persistent local identity keys (`0700` dir / `0600` key).
  - SPKI SHA-256 peer identity pinning in SQLite WAL store with anti-TOFU-overwrite protection and explicit revocation.
  - RFC 8446 TLS 1.3 exporter-derived 6-digit SAS confirmation code.
  - Authenticated `ConnectRequest` metadata-only file preview (sender identity, auth status, file count, total transfer size, sanitized file list, and single-use bait-and-switch commitment; zero file content bytes transmitted prior to explicit acceptance).
  - 64 KiB bounded streaming chunks with multiplexed transfer IDs, individual per-file progress and overall progress, speed & ETA estimates, verified prefix-SHA-256 resume, bandwidth throttling, 64 GiB manifest overflow protection, disk-space prechecks, and conflict resolution (`keep_both`, `skip`, `replace`).
  - Master `ZenDrop On / Off` network switch and `Allow incoming requests` control.
  - `SafeFs` canonical destination containment rejecting path traversal, absolute paths, control characters, and symlink chains (`O_NOFOLLOW` + per-component `lstat`), writing non-executable `0644` files and refusing automatic execution of received scripts/binaries.
- **Signature Frosted Liquid-Glass Water-Ripple Engine:**
  - Precompiled QSB 2-stage separable Gaussian spatial frosted-glass pyramid (`shaders/gaussian_blur.frag`) developing softly frosted translucent liquid glass (`0–400 ms`) with zero sharp bleed-through while keeping desktop geometry legible.
  - Solitary top-center `(0.50, 0.00)` compact-support $C^3$ radial water-droplet refraction shader (`shaders/fluid_wave.frag`, `400–1700 ms`) bending actual desktop pixels across both bottom corners at native 60–144 Hz VSync (`FrameAnimation`), followed by smooth clarity restoration (`1700–2050 ms`) and undistorted request card reveal.
  - Event-scoped `zwlr_screencopy_manager_v1` (Wayland) and X11 root capture with automatic suppression on locked sessions, DND, and fullscreen apps, instant safety dismissal on user click/scroll or window/workspace/monitor changes, and immediate zero-fill buffer & GPU texture release on completion.
- **Brand Identity & Minimalist Native Qt 6 Desktop Application:**
  - Original **Meniscus Drop** blue/cyan liquid-glass brand identity (`io.github.zendrop.ZenDrop.svg`, dark/light variants, monochrome symbolic, dark/light tray icons, and `16–512 px` hicolor PNG suite).
  - Lazy QML scene-graph loading in `--background` tray mode (`< 20 MiB` background receiver PSS) and lazy per-tab `Loader` architecture in `Main.qml`.
  - System tray menu (`Open ZenDrop`, `ZenDrop Enabled`, `Visible to Nearby Devices`, live transfer status, `Open Received Folder`, `Quit ZenDrop`).
  - Wallpaper-adaptive Caelestia theme integration and standalone ocean-glass dark/light palette for XFCE/X11.
- **Desktop, CLI & Packaging Integration:**
  - Unified CLI (`discover`, `devices`, `send`, `receive`, `status`, `history`, `trust`, `settings`, `--help`, `--version`) with POSIX `--` end-of-options filename protection.
  - Reversible Thunar custom action (`Send Nearby with ZenDrop`, `zendrop send -- %F`) preserving spaces, Unicode, leading dashes, and shell-special characters with zero shell interpolation.
  - AppStream metadata (`io.github.zendrop.ZenDrop.metainfo.xml`), `PRIVACY.md`, `SECURITY.md`, `RELEASE_NOTES.md`, SPDX 2.3 SBOM, reproducible `.deb` and source `.tar.gz`, and `SHA256SUMS`.
