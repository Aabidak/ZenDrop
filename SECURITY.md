# Security Policy

## Supported Versions

| Version | Supported |
| :--- | :--- |
| `1.1.x` | Yes |
| `1.0.x` | Security fixes migrated to `1.1.x` |

## Security & Privacy Architecture Summary

ZenDrop assumes an active adversary may operate on the local Wi-Fi/LAN or control intermediate network links:

- **Zero Pre-Consent Listeners:** Package installation starts zero services and opens zero ports. First-launch onboarding opens zero network listeners until the user explicitly confirms setup or starts `zendrop receive`.
- **Untrusted Discovery:** mDNS (`_zendrop._tcp`) and LAN multicast announcements are treated strictly as unauthenticated hints and never confer trust or file-write permission.
- **Nearby Mutual TLS 1.3 (`ZDRP` v1):** Every local session requires OpenSSL 3+ TLS 1.3 mutual certificate authentication (`SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT`), ECDSA P-256 keys (`0700` dir / `0600` key), RFC 8446 TLS 1.3 exporter 6-digit SAS verification or QR token pairing, and SQLite SPKI SHA-256 fingerprint pinning with anti-TOFU-overwrite enforcement.
- **Remote Authenticated PAKE & AEAD (Magic Wormhole):** Optional remote transfers use single-use PGP word codes with `SPAKE2-Symmetric` (Ed25519), `HKDF-SHA256` subkey derivation, and `XSalsa20-Poly1305` (NaCl SecretBox) authenticated encryption. Rendezvous mailbox and transit relay servers never possess decryption keys, though relay operators can observe client IP metadata and encrypted byte volume.
- **Strict Destination & Argument Safety:** Received paths are validated against traversal (`..`), absolute paths, control bytes, `NAME_MAX` limits, and symlink chains (`O_NOFOLLOW` + per-component `lstat`), streamed into `.zendrop-tmp/` `.part` files, verified end-to-end with streaming `EVP_sha256()`, and finalized atomically with non-executable `0644` permissions. Received files are **never** automatically executed. All file-manager and CLI adapters enforce POSIX `--` end-of-options boundaries without unsafe shell string interpolation.
- **Screen-Lock & Local IPC Hardening:** Local single-instance IPC requires matching Linux `SO_PEERCRED` UID and a `0600` 256-bit random session token. When a session is locked (or lock state cannot be authoritatively verified), desktop snapshots fail closed and notification banners redact sender/filename/SAS details.
- **Supply-Chain & Package Trust:** Native packages build 100% offline from distribution-packaged libraries (`Rules-Requires-Root: no`, full ELF `hardening=+all`), contain zero setuid/privileged helpers, and validate via repository-scoped GPG `Signed-By` keyrings (`InRelease`) and `SHA256SUMS`.

See [docs/THREAT_MODEL.md](docs/THREAT_MODEL.md) and [PRIVACY.md](PRIVACY.md) for complete STRIDE and privacy details.

## Reporting a Vulnerability

Please do **not** open public issue trackers for suspected security vulnerabilities.

1. Prepare a minimal reproduction including affected version, distribution, desktop/compositor, root-cause details, and impact.
2. Report privately through the repository's private Security Advisory channel once published, or directly to the maintainers.
3. Expect acknowledgment within 72 hours and coordinated disclosure once a verified fix and regression test are ready.
