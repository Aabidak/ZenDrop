# ZenDrop Wire Protocol Specification (`ZDRP` v1)

## 1. Transport & Cryptographic Layer

- **Transport:** TCP over local IPv4/IPv6 LAN interfaces (ephemeral port by default, advertised via mDNS/DNS-SD `_zendrop._tcp` and admin-scoped multicast `239.255.77.88:41927`).
- **Encryption & Authentication:** OpenSSL 3 **TLS 1.3 only** (`SSL_CTX_set_min_proto_version(..., TLS1_3_VERSION)`), mutual certificate authentication (`SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT`).
- **Device Identity:** Persistent local **ECDSA P-256** keypair (`device.key`, `0600`) and self-signed X.509v3 certificate (`device.crt`) inside `0700` identity directory.
  - `fingerprint` = lowercase hex `SHA-256(SubjectPublicKeyInfo DER)` (64 hex chars).
  - `deviceId` = first 32 hex chars of `fingerprint` (cryptographically bound to the public key; cannot be spoofed independently of the TLS certificate).
- **Short Authentication String (SAS):** Derived symmetrically on both peers via RFC 8446 TLS 1.3 keying material exporter (`SSL_export_keying_material`, label `"EXPORTER-zendrop-sas-v1"`, 32 bytes) hashed with sorted `(fpA, fpB)` into a 6-digit decimal verification code (`NNN NNN`).

## 2. Binary Frame Envelope

Every message inside the TLS 1.3 stream uses a 10-byte big-endian header:

| Offset | Size | Field | Description |
| :--- | :--- | :--- | :--- |
| `0` | 4 B | `magic` | ASCII `"ZDRP"` (`0x5A 0x44 0x52 0x50`) |
| `4` | 1 B | `version` | Protocol version (`0x01`) |
| `5` | 1 B | `type` | Message type (`MsgType` enum) |
| `6` | 4 B | `length` | Big-endian `uint32` payload size (capped at `256 KiB` for control & chunk frames) |

## 3. Session & Transfer State Machine

1. **`Hello` (`0x01`) / `HelloAck` (`0x02`):** Exchanges display name, avatar ID, 128-bit cryptographic nonce, Unix timestamp (`±120s` skew window enforced by `ReplayGuard`), and optional QR pairing token. Verifies `claimed_device_id == tls_spki_fingerprint[0..32]`.
2. **`ConnectRequest` (`0x03`):** Initiator requests an interactive sharing session and includes a sanitized preview summary (`preview_files`, `total_files`, `total_bytes`) over the authenticated TLS 1.3 channel. Receiver verifies `zendropEnabled` and `allowIncomingRequests`, starts a 45-second expiry timer, and triggers the incoming frosted-glass & top-center water-ripple sequence (unless auto-accepted by explicit user trust configuration).
3. **`ConnectDecision` (`0x04`):** Receiver sends `{ "accepted": true|false }`. If accepted after previewing files, the receiver binds a single-use preview commitment so any bait-and-switch `TransferOffer` exceeding the previewed manifest is downgraded to an explicit consent prompt. If declined or expired, connection closes gracefully without showing any confirmation animation.
4. **`SessionConfirmed` (`0x05`):** Sent upon verified acceptance; triggers the synchronized top-center frosted-glass & water-ripple confirmation animation on **both** sender and receiver.
5. **`TransferOffer` (`0x10`) / `TransferDecision` (`0x11`):** Sender transmits authenticated file manifest (`rel_path`, `size`, `sha256`). Receiver validates path containment (`SafeFs`), checks free disk space (`statvfs`), computes any verified `.part` prefix SHA-256 offsets for resume, and prompts for user consent + conflict policy (`keep_both`, `skip`, `replace`).
6. **`ChunkData` (`0x12`):** Multiplexed binary frame `[uint8 tidLen][tid utf8][uint32_be fileIndex][uint64_be offset][data...]` using `64 KiB` streaming chunks with `<= 512 KiB` socket backpressure.
7. **`FileComplete` (`0x13`) & `TransferComplete` (`0x14`):** Receiver finalizes incremental `EVP_sha256()` digest, compares against manifest `sha256`, `fsync`s, atomically renames `.part` into destination, and returns `{ "verified": true }`. Completion ripple triggers **only** after SHA-256 verification succeeds.
8. **`TransferCancel` (`0x15`), `FileRequest` (`0x16`), `Disconnect` (`0x20`), `Error` (`0x7F`):** Clean cancellation, polite local-picker prompt (zero remote filesystem browsing), and graceful teardown.

## 4. Authenticated QR Pairing URI

```text
zendrop://pair/v1?id=<32-hex>&fp=<64-hex-spki-sha256>&name=<urlencoded>&host=<lan-ip>&port=<tcp-port>&tok=<32-hex-ephemeral>&v=1
```
