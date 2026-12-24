# ZenDrop Privacy Policy

**Effective Version:** ZenDrop v1.0.0 + Remote Sharing Extension  
**Last Updated:** 2026-12-24

ZenDrop is designed from the ground up as a local-first, privacy-preserving Linux desktop application.

## 1. Zero Accounts, Zero Telemetry, Local-First Operation

- ZenDrop requires **no user account**, **no registration**, and **no proprietary cloud subscription**.
- ZenDrop embeds **zero analytics SDKs**, **zero crash-reporting beacons**, **zero usage tracking**, and **zero advertisements**.
- **Nearby Mode (Default):** Operates 100% locally on your authorized LAN over mutually authenticated TLS 1.3 with zero internet traffic.
- **Remote Mode (Explicit User Action Only):** Connects to the configured Magic Wormhole Rendezvous Mailbox (`ws://`/`wss://`) and Transit Relay (`tcp:host:port`) **strictly** while you actively create an invitation or enter a one-time connection code. There is **no background remote polling**, **no internet-wide device discovery**, **no remote shell or desktop control**, and all remote sockets close immediately when the session finishes or is cancelled.
- **End-to-End Encryption Through Relays:** In Remote Mode, all mailbox phases and transit file records are end-to-end encrypted and MAC-authenticated (`SPAKE2-Ed25519` + `HKDF-SHA256` + `XSalsa20-Poly1305` SecretBox) before leaving your computer; neither the Rendezvous Mailbox nor the Transit Relay can decrypt filenames, device names, or file contents.

## 2. Local Network Discovery & Identity

- **Opt-In Visibility:** By default, ZenDrop starts in **Hidden** mode (`discoverable = false`). Your device does not broadcast its presence until you explicitly enable visibility.
- **No Personal OS Exposure:** Your Linux login username and raw system hostname are never broadcast automatically; you choose your own display name (up to 48 characters).
- **Local Cryptographic Identity:** On first launch, ZenDrop generates a local ECDSA P-256 keypair and self-signed X.509v3 certificate stored exclusively in `$XDG_DATA_HOME/zendrop/identity/` with `0700` directory and `0600` private-key permissions.

## 3. File Transfer Consent & Data Handling

- **Explicit Approval Required:** Unauthenticated peers cannot send file bytes. Every connection completes a mutual TLS 1.3 handshake first, displays a cryptographic RFC 8446 exporter 6-digit confirmation code (or checks a pinned trusted fingerprint), and requires explicit recipient consent before file content is streamed.
- **Local Storage Only:** Received files are streamed directly into `$ReceiveDir/.zendrop-tmp/` (`0700`), verified against their SHA-256 digest, and atomically moved into your chosen Receive folder with non-executable `0644` permissions. ZenDrop never automatically executes or extracts received files.
- **Local History Control:** Transfer history and pinned trusted device fingerprints are stored locally in `$XDG_DATA_HOME/zendrop/zendrop.sqlite` (`0600`) and can be cleared or revoked at any time from the UI or CLI (`zendrop history --clear`, `zendrop trust revoke <id>`).

## 4. Event-Scoped Frosted-Glass Animation Snapshot Safety

- When the liquid-glass connection animation is enabled, ZenDrop captures **a single in-memory frame** of the target display strictly **after** an incoming request has passed mutual TLS 1.3 authentication and local rate/eligibility checks.
- **Never Saved or Transmitted:** Captured screen pixels live exclusively in local process/GPU memory for the ~2.05-second transition, are **never written to disk**, are **never logged**, and are **never transmitted over any network socket**.
- **Automatic Suppression & Memory Wipe:** Capture is automatically suppressed when animations are turned off, when the session is locked, when Do Not Disturb is active, or when a fullscreen application is focused. Immediately after the transition ends (or if dismissed early by user input or window/monitor changes), the CPU buffer is overwritten with zeros (`ScreenSnapshotProvider::clearAndWipeAll()`) and the GPU render targets are destroyed (`QQuickWindow::releaseResources()`).
