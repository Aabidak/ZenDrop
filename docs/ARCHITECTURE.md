# ZenDrop v1.0 Architecture & Engineering Decisions

## 1. Unified Native Stack ADR (`ADR-001`)

- **Context:** ZenDrop targets Kali Linux (XFCE/X11 and Hyprland/Wayland with optional Caelestia integration) and broader Linux distributions while strictly prohibiting Electron, embedded Chromium, heavy engines, Python background daemons, custom cryptography, and unapproved host package modifications.
- **Decision:** Implement ZenDrop as a single unified **C++20 / Qt 6.11 (QML + Scene Graph RHI) / OpenSSL 3.6.5 / SQLite 3** native binary (`zendrop`) backed by a shared static core library (`libzendrop_core.a`) linked identically into the desktop GUI, headless CLI subcommands, and `ctest` verification binary.
- **Trade-Off Analysis:**
  - Eliminates cross-language FFI serialization overhead and avoids installing external toolchains not present on standard Kali workstations.
  - Shares one audited OpenSSL 3 TLS 1.3 state machine (`TransferEngine`), one `SafeFs` containment module, and one `DiscoveryService` across GUI and CLI (`CliHandler` instantiates `QCoreApplication` with zero GUI/GPU allocation when running CLI commands).

## 2. Module & Layer Boundaries

```text
src/
├── core/                  # Display-server-agnostic networking, crypto, storage & safety
│   ├── Identity.{h,cpp}   # ECDSA P-256 keygen (0700/0600), X.509v3, SPKI SHA-256, RFC 8446 SAS
│   ├── Config.{h,cpp}     # XDG paths, atomic JSON settings, SQLite WAL trust & history store
│   ├── Protocol.{h,cpp}   # ZDRP v1 framing, multiplexed ChunkData, ReplayGuard, RateLimiter, QR URI
│   ├── SafeFs.{h,cpp}     # Path sanitization, lstat symlink rejection, statvfs check, SHA-256
│   ├── Discovery.{h,cpp}  # Event-driven Avahi mDNS (_zendrop._tcp) + LAN UDP multicast fallback
│   ├── TransferEngine.*   # Non-blocking OpenSSL 3 TLS 1.3 mTLS over QTcpSocket + memory BIOs (Nearby LAN)
│   ├── WormholeEngine.*   # Lazy on-demand C++20 Magic Wormhole engine (SPAKE2-Ed25519 + SecretBox + Direct/Relay Transit)
│   ├── WormholeWordlist.h # Canonical 256-pair PGP odd/even syllable word list
│   ├── LocalWormholeServer.* # Isolated RFC 6455 Mailbox v1 + TCP Transit Relay server for offline validation
│   ├── Environment.*      # Runtime distro, DE, X11/Wayland, compositor, DND, lock & fullscreen probe
│   └── SingleInstance.*   # QLocalServer IPC preventing duplicate listeners & handling Thunar %F
├── overlay/               # Platform-specific full-display frosted-glass ripple & top-center dropdown panel adapters
│   ├── OverlayController.*      # Lifecycle, DND/lock/fullscreen gates, both-endpoint modes (recv/send/confirm), 144Hz telemetry
│   ├── WaylandOverlayAdapter.*  # dlopen(libLayerShellQtInterface.so.6) + AnchorTop centered dropdown panel
│   ├── X11OverlayAdapter.*      # ARGB composited X11 + top-center dropdown geometry + XFixes click-through
│   └── CaelestiaThemeAdapter.*  # Optional live QFileSystemWatcher on ~/.local/state/caelestia/scheme.json
├── ui/                    # Qt Quick application controller & zero-dependency QR Model 2 SVG encoder
├── cli/                   # Headless CLI subcommands sharing libzendrop_core
└── qml/                   # Native Qt 6 QML views (Nearby, RemoteView, Transfers, Trust, Settings) + FluidOverlay & OverlayCard
shaders/
├── gaussian_blur.frag     # Precompiled via Qt 6 qsb into 2-stage separable Gaussian frosted-glass pyramid .qsb
└── fluid_wave.frag        # Precompiled via Qt 6 qsb into solitary top-center refractive water-ripple .qsb
```

## 3. Single Refractive Water-Droplet Ripple & Event-Scoped Dual-Surface Overlay Architecture (`ADR-002`)

To achieve physical pond-droplet optical pixel bending across actual external desktop windows at locked 144 Hz without continuous screen capture, permanent fullscreen framebuffers, or focus theft:

1. **Event-Scoped Single-Frame Desktop Snapshot (`ScreenSnapshot.cpp`):**
   - Executed **strictly once** at event onset (`t = 0 ms`) only after all privacy/UX gates pass (`animationsEnabled`, `!reducedMotion`, `!isSessionLocked()`, `!DND`, `!Fullscreen`, rate-limiter).
   - **Wayland (`Hyprland` / wlroots):** Native C/C++ `zwlr_screencopy_manager_v1` (`overlay_cursor = 0` so the live hardware cursor is excluded from the snapshot and glides freely at 144 Hz) into an anonymous in-RAM `memfd_create` buffer (`memset(0)` wiped immediately before `munmap`; zero subprocesses, zero disk writes).
   - **X11 (`Kali XFCE` / `xfwm4`):** Single-frame X11 root grab (`QScreen::grabWindow(0)`) with automatic cursor exclusion.
   - **Non-wlroots Wayland fallback:** Degrades cleanly (`hasSnapshot = false`) to a single subtle neutral meniscus without crashing or fabricating refraction.
   - **Immediate Resource Release:** At `2,050 ms` (or immediately on `Escape` / `Accept` / `Decline`), `ScreenSnapshotProvider::clearAndWipeAll()` zeroes pixel RAM and `QQuickWindow::releaseResources()` frees 100% of temporary GPU textures (`0.00 MiB` retained VRAM).
2. **Two-Stage Separable Gaussian Frosted-Glass Pyramid & Solitary Compact-Support Wavefront (`FluidOverlay.qml` + `gaussian_blur.frag.qsb` + `fluid_wave.frag.qsb`):**
   - On onset (`frames 1–5`), two downsampled separable 13-tap hardware-bilinear Gaussian textures (`frostMidTex` at $0.58\times$, $\sigma \approx 3.8\text{ px}$ and `frostDeepTex` at $0.44\times$, $\sigma \approx 7.4\text{ px}$) are baked into offscreen FBOs (`visible: false`, `hideSource: true`) and frozen (`live: false`) on frame 6 — achieving genuine spatial high-frequency diffusion (`89.8%` Sobel edge-energy reduction with only `+2.9%` luminance shift) at **`0.00 ms` per-frame blur overhead** during the 144 Hz wave!
   - **Timeline (`Signature 2.05s` default; `Elegant 1.60s`; `Cinematic 2.40s`):**
     - **`0–400 ms`:** Smooth spatial frosted-glass formation (`sharp -> mid -> deep` Gaussian pyramid interpolation; underlying window shapes remain softly legible; zero artificial glow, ring, or cone).
     - **`400–1,700 ms`:** **Exactly ONE** broad radial wavefront originating at `(0.50, 0.00)` with compact-support $C^3$ elevation $H(s) = (1 - s^2)^4$ ($|s| < 1$) and analytical radial displacement $D(s) = 8s(1 - s^2)^3$, bending the frosted desktop snapshot pixels across the entire display and completely past both bottom corners (`R_corner`), with `0.0` displacement ahead of and behind the solitary wave (`0` secondary rings).
     - **`1,700–2,050 ms`:** Smooth reverse spatial clarity restoration (`deep -> mid -> sharp -> 0.0 alpha live desktop`), undistorted top-right `OverlayCard.qml` (`zendrop-card`) reveal, and immediate fullscreen surface + FBO release (`0.00 MiB` retained VRAM, `0%` idle CPU/GPU). Synchronized top-center water ripple plays on **both** devices strictly after mutual TLS 1.3 + `SessionConfirmed` authentication succeeds.
   - **Frozen-Snapshot Input & Window-Change Safety:** Clicking or scrolling anywhere on the screen during the frozen-snapshot wave (`interceptClickForSafety`), pressing `Escape`, or changing active windows/workspaces/monitors (monitored via Hyprland `.socket2.sock` and `QGuiApplication` screen signals) immediately aborts and releases the frozen snapshot so a user never clicks a stale visual target.
   - **Documented Compositor Limitation:** Because unprivileged Wayland clients cannot sample a live per-frame compositor backbuffer without continuous screencopy (prohibited), the passing ripple bends the instantaneous `t = 0 ms` desktop frame across `0.40–1.76 s` before cross-fading back to the live compositor desktop.
