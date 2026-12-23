# ZenDrop v1.0 Threat Model (STRIDE & Local Network Attacker)

## Trust Assumptions & Attack Surface

- **Adversary Model:** Any unprivileged or rogue device connected to the same Wi-Fi, Ethernet, or hotspot LAN capable of sniffing multicast packets, spoofing mDNS records, flooding TCP ports, or sending crafted TLS/protocol payloads.
- **Untrusted Inputs:** All mDNS/multicast discovery packets, peer display names, incoming TCP connections, X.509 certificates, JSON control frames, relative file paths, file contents, and partial `.part` resume files.

## STRIDE Mitigation Matrix

| Threat Category | Attack Scenario | Implemented Mitigation | Verification Test |
| :--- | :--- | :--- | :--- |
| **Spoofing** | Attacker broadcasts fake mDNS name/ID of a trusted colleague | Discovery is untrusted; `TransferEngine` binds `deviceId` to TLS 1.3 peer SPKI SHA-256 and blocks any mismatch against pinned SQLite `trusted_peers` (`WHERE fingerprint = excluded.fingerprint`). | `T16`, `T17`, `T58`, `T59` |
| **Tampering** | On-path manipulation of file chunks or malicious `.part` resume injection | TLS 1.3 AEAD protects wire confidentiality/integrity; resume requires cryptographic prefix SHA-256 match (`computeFileSha256(part, offset)`); final file requires full SHA-256 match before atomic rename. | `T28`, `T32`, `T33` |
| **Repudiation / Unauthorized Consent** | Silent file write without user awareness | Discoverability is opt-in (`false` by default); both `ConnectRequest` and `TransferOffer` require explicit user confirmation; failed/rejected handshakes never trigger confirmation UI. | `T13`, `T56`, `T57` |
| **Information Disclosure** | Screen-locked notification leak, username leak, or remote directory browsing | Default device name is `"Linux Device"` (never OS username); `FileRequest` only prompts peer locally and exposes zero filesystem paths; `EnvironmentDetector::isSessionLocked()` suppresses lockscreen overlays; identity key stored `0600` in `0700` dir. | `T52`, `T69` |
| **Denial of Service** | Connection/overlay spam, giant JSON OOM, or disk exhaustion | Per-IP & global `RateLimiter` (`24/min` per IP, `60/min` global) + `2.5s` visual overlay cooldown + event coalescing; `256 KiB` strict frame length cap before allocation; `45s` request expiry; `statvfs` disk-space precheck; `512 KiB` socket backpressure. | `T15`, `T34`, `T64`, `T65`, `T66`, `Anim-T27` |
| **Elevation of Privilege / Path Escape** | `../../.bashrc`, absolute paths, symlink escape, or shell injection via Thunar filenames | `SafeFs` rejects `..`, leading `/`, backslashes, NUL/control chars, and walks every parent component via `lstat` + opens `.part` with `O_NOFOLLOW`; Thunar passes `%F` directly as structured `argv` with zero shell command construction; app runs strictly unprivileged. | `T61`, `T62`, `T63`, `T67`, `T68`, `T70` |

## Residual Risks & Operational Guidance

1. **First-Time Unpinned Pairing (SAS Visual Check):** When connecting to a new device without QR pairing, both users should visually compare the 6-digit TLS 1.3 SAS security code before pinning `"Trust this device"`.
2. **Untrusted Received Payloads:** ZenDrop verifies transport integrity (SHA-256) and never executes or auto-opens received files, but users should still treat files received from untrusted peers with standard caution.
