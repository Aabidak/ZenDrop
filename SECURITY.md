# Security Policy

## Supported Versions

| Version | Supported |
| :--- | :--- |
| 1.0.x | Yes |

## Security Architecture Summary

ZenDrop assumes an active attacker may be present on the same local network:

- **Untrusted Discovery:** mDNS and multicast discovery broadcasts are treated purely as hints and never trusted for identity or authorization.
- **Mutual TLS 1.3:** Every network session requires OpenSSL 3 TLS 1.3 with mutual peer certificate verification (`TLS1_3_VERSION`), ECDSA P-256 keys stored with `0700`/`0600` filesystem permissions, and SPKI SHA-256 identity verification.
- **Out-of-Band & Pinned Verification:** First-time connections display an RFC 8446 TLS 1.3 exporter-bound 6-digit SAS code or use authenticated QR pairing containing the pinned SPKI fingerprint and ephemeral token. Once pinned, any mismatched certificate fingerprint is blocked automatically.
- **Strict Destination Safety:** All received filenames are validated against traversal (`..`), absolute paths, control characters, and symlink chains (`O_NOFOLLOW` + per-component `lstat`), written into private `.zendrop-tmp/` `.part` files, verified with incremental SHA-256, and finalized atomically only inside the user-selected receiving directory.
- **Zero Privilege Escalation:** ZenDrop runs entirely as an unprivileged user process and never requires root, sudo rules, firewall changes, or public internet exposure.

See [docs/THREAT_MODEL.md](docs/THREAT_MODEL.md) for the complete STRIDE threat model.

## Reporting a Vulnerability

Please do **not** open public GitHub issues for suspected security vulnerabilities.

1. Prepare a minimal reproduction report including affected version, platform (X11/Wayland, distro), root-cause details, and security impact.
2. Report privately via the repository's private Security Advisory channel once published, or directly to the project maintainers.
3. Expect acknowledgment within 72 hours and coordinated disclosure once a verified patch and regression test are ready.
