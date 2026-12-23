# Changelog

All notable changes to ZenDrop are documented in this file.
This project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-24

### Added
- **Core Encrypted Transfer Engine (`ZDRP` v1):**
  - OpenSSL 3 TLS 1.3 mutual authentication (`SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT`) with ECDSA P-256 persistent local identity keys (`0700` dir / `0600` key).
  - SPKI SHA-256 peer identity pinning in SQLite WAL store with anti-TOFU-overwrite protection and explicit revocation.
  - RFC 8446 TLS 1.3 exporter-derived 6-digit SAS verification code.
  - 64 KiB bounded streaming chunks with multiplexed transfer IDs, simultaneous & bidirectional transfers, verified prefix-SHA-256 resume, bandwidth throttling, disk-space prechecks, and conflict resolution (`keep_both`, `skip`, `replace`).
  - Replay nonce/timestamp guard, per-IP request rate limiter, and 45-second expiring connection requests.
  - `SafeFs` canonical destination containment rejecting path traversal, absolute paths, control characters, and symlink chains.
- **Nearby Device Discovery:**
  - Event-driven Avahi mDNS/DNS-SD (`_zendrop._tcp`) filtering virtual container/bridge interfaces (`docker*`, `br-*`, `veth*`, `virbr*`, `lo`).
  - Admin-scoped local UDP multicast fallback (`239.255.77.88:41927`), duplicate-name disambiguation, protocol-version compatibility gating, manual local IP:port connection, and pure-C++ QR-assisted pairing.
- **Native Qt 6 / QML Desktop UI:**
  - Privacy-first onboarding, Nearby Radar & Accessible Compact List views, Send & Session view with drag-and-drop and native pickers, Transfers & History dashboard, Trusted Devices manager, and Settings & Privacy page.
  - Dark, Light, System, and live wallpaper-adaptive Caelestia theme support.
- **Signature Full-Display Fluid Animation:**
  - Procedural GPU GLSL fragment shader (`shaders/fluid_wave.frag`) compiled with Qt Shader Baker (`qsb`).
  - Wayland/Hyprland `zwlr_layer_shell_v1` adapter (`libLayerShellQtInterface.so.6`) and X11/XFCE composited ARGB + `XFixes` click-through adapter with non-composited notification fallback.
  - Automatic gating for Do Not Disturb, fullscreen applications, locked sessions, reduced motion, disabled animations, active-monitor default, and immediate surface destruction on completion.
- **Desktop & CLI Integration:**
  - Unified CLI (`discover`, `devices`, `send`, `receive`, `status`, `history`, `trust`, `settings`, `--help`, `--version`) sharing the exact engine and security guarantees.
  - Reversible Thunar custom action (`Send Nearby with ZenDrop`) passing `%F` safely without shell interpolation.
  - Reproducible native `.deb` packaging, SHA-256 checksums, and SPDX SBOM.
