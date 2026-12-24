# Changelog

All notable changes to ZenDrop are documented in this file.
This project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.1.0] - 2026-12-24

### Added (Stage 5 — Complete Transfer Functionality & Reliability)
- **Complete File, Folder, Text & Explicit Clipboard Sharing (`SafeFs`, `AppController`, `SendView`, `RemoteView`, `CliHandler`):**
  - Preserved empty root/nested directories and `0`-byte files across both Nearby (`ZDRP` v1 `"dir": true` manifest entries) and Remote (`zlib` Deflate ZIP directory entries), scaled manifest support up to `10,000` entries (`2 MiB` `kMaxManifestFrameBytes` strictly scoped to `TransferOffer`/`TransferDecision`), enforced UTF-8 `255`-byte `NAME_MAX` segment validation + UTF-8 codepoint-safe `keep_both` collision naming, and disambiguated duplicate top-level filenames.
  - Added explicit text note staging (`stageTextNote`, `--text`, `<= 1 MiB` UTF-8, `0600` `O_EXCL | O_NOFOLLOW`) and explicit one-shot clipboard sharing (`stageClipboardText`, `--clipboard`) with zero background clipboard monitoring and zero automatic execution of received files.
  - Added multi-recipient nearby selection & fan-out (`sendToSelectedRecipients`, multiple `--to` targets) and mandatory explicit overwrite confirmation before `Replace` when destination conflicts exist.
- **Transfer Queue, Pause/Resume/Cancel/Retry & Searchable SQLite v2 History (`TransferEngine`, `WormholeEngine`, `Config`, `TransfersView`):**
  - Outgoing `maxConcurrentTransfers` (`1..4`, default `2`) queue with automatic promotion and manual `Start Now`.
  - Live TLS 1.3 wire `TransferPause` (`0x17`) / `TransferResume` (`0x18`), `.part` cleanup on explicit user `Cancel`, `.part` retention on unexpected network drops with SPKI-fingerprint-pinned prefix-SHA256 `Retry`, and live TCP Transit flow-control `Pause` / `Resume` + honest single-use PAKE `New Code` re-invitation for Magic Wormhole sessions.
  - Upgraded SQLite history & trust store (`PRAGMA user_version = 2`) with idempotent `ALTER TABLE` migrations (`custom_alias`, `transport`, `route_mode`, `verified`, `is_text_note`, `source_paths_json`), trusted-device local renaming, 24h stale `.part` pruning, and searchable/filterable History UI & CLI.
- **Event-Driven Connection Reliability & Headless CLI Parity (`Discovery`, `AppController`, `CliHandler`):**
  - Linux `NETLINK_ROUTE` (`AF_NETLINK`) zero-polling interface monitor (`600 ms` debounce) for seamless Wi-Fi/Ethernet re-binding, `org.freedesktop.login1.Manager` `PrepareForSleep` D-Bus sleep/resume handler, and bounded `12 s` connect timeouts.
  - Pure headless `QCoreApplication` CLI (`0` GUI/GPU init) covering `remote send`, `remote receive`, `pair [--qr|<uri>]` (terminal Unicode half-block QR), `trust [list|rename|revoke]`, `transfers`, `pause`, `resume`, `cancel`, `retry`, and `history [--filter|--search|--clear]`.

## [1.1.0-remote] - 2026-12-24

### Added
- **Optional Magic Wormhole Remote File-Sharing Backend (`WormholeEngine` + `LocalWormholeServer`):**
  - Native C++20 wire-compatible Magic Wormhole implementation (`SPAKE2-Symmetric` over Ed25519 via lazy `dlopen("libsodium.so.26")`, OpenSSL 3 `HKDF-SHA256`, `XSalsa20-Poly1305` NaCl SecretBox, 256-pair PGP odd/even wordlist one-time codes, RFC 6455 WebSocket Mailbox v1 client, Direct P2P TCP Transit negotiation with Encrypted Transit Relay fallback, multi-file/directory `zlib` Deflate ZIP staging with `SafeFs` symlink/traversal containment, and end-to-end streaming `EVP_sha256()` verification).
  - Lazy on-demand initialization (`ensureRemoteEngine()`): zero permanent additional daemon, zero background remote discovery loop, and zero open remote sockets until the user creates an invitation or submits a connection code.
  - Configurable Mailbox URL, Transit Relay endpoint, Direct P2P toggle, Relay fallback toggle, code word count (`2–4`), and one-time invitation TTL (`5–1800 s`).
- **Synchronized Both-Endpoint Connection Experience & Top-Center Dropdown Panel (`A–G`):**
  - Replaced the corner notification card with a horizontally centered floating top-center dropdown panel (`WaylandOverlayAdapter` `AnchorTop`, `X11OverlayAdapter` top-center screen geometry, `OverlayCard.qml`) originating entirely outside the top display edge (`y < 0`), descending smoothly after the preserved top-center `(0.50, 0.00)` liquid-glass water ripple (`Easing.OutBack`, `overshoot: 0.34`), and retracting smoothly upward (`Easing.InCubic`) upon confirmation, decline, or cancellation.
  - Synchronized protocol-event triggers on both sender (pending approval mode) and receiver (file preview + `Accept` / `Decline`), followed by a single confirmation ripple on both endpoints strictly upon authenticated Transit channel establishment (`"go\n"`) before file bytes stream.
- **Enterprise-Quality UI & Regenerated Negative-Space `Z` Brand Identity:**
  - Dedicated `RemoteView.qml` (`Send Invitation` & `Receive with Code` workflows, PGP word autocomplete suggestions, live countdown, transport badge, verification code, and accessible in-app acceptance fallback when animations/overlays are disabled or suppressed).
  - Regenerated geometric **Negative-Space `Z`** brand identity (`io.github.zendrop.ZenDrop.svg`, dark/light logos, symbolic tray icons, and `16–512 px` `hicolor` PNGs) replacing the v1.0.0 water-droplet mark across ZenDrop, Caelestia's app drawer, Thunar, and XFCE.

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
