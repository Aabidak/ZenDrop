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
| `6` | 4 B | `length` | Big-endian `uint32` payload size (capped at `256 KiB` for general control/chunk frames and `2 MiB` exclusively for `TransferOffer` / `TransferDecision` manifests up to `10,000` entries) |

## 3. Session & Transfer State Machine

1. **`Hello` (`0x01`) / `HelloAck` (`0x02`):** Exchanges display name, avatar ID, 128-bit cryptographic nonce, Unix timestamp (`±120s` skew window enforced by `ReplayGuard`), and optional QR pairing token. Verifies `claimed_device_id == tls_spki_fingerprint[0..32]`.
2. **`ConnectRequest` (`0x03`):** Initiator requests an interactive sharing session and includes a sanitized preview summary (`preview_files`, `total_files`, `total_bytes`) over the authenticated TLS 1.3 channel. Receiver verifies `zendropEnabled` and `allowIncomingRequests`, starts a 45-second expiry timer, and triggers the incoming frosted-glass & top-center water-ripple sequence (unless auto-accepted by explicit user trust configuration).
3. **`ConnectDecision` (`0x04`):** Receiver sends `{ "accepted": true|false }`. If accepted after previewing files, the receiver binds a single-use preview commitment so any bait-and-switch `TransferOffer` exceeding the previewed manifest is downgraded to an explicit consent prompt. If declined or expired, connection closes gracefully without showing any confirmation animation.
4. **`SessionConfirmed` (`0x05`):** Sent upon verified acceptance; triggers the synchronized top-center frosted-glass & water-ripple confirmation animation on **both** sender and receiver.
5. **`TransferOffer` (`0x10`) / `TransferDecision` (`0x11`):** Sender transmits authenticated manifest (`rel_path`, `size`, `sha256`, optional `"dir": true` for empty directories; up to `10,000` entries / `2 MiB` JSON manifest). Receiver validates canonical destination containment and `255`-byte UTF-8 `NAME_MAX` limits (`SafeFs`), checks free disk space (`statvfs`), creates validated empty directories (`0755`), computes verified `.part` prefix SHA-256 offsets for resume, and prompts for user consent + conflict policy (`keep_both`, `skip`, or explicit-confirmation `replace`).
6. **`ChunkData` (`0x12`):** Multiplexed binary frame `[uint8 tidLen][tid utf8][uint32_be fileIndex][uint64_be offset][data...]` using `64 KiB` streaming chunks (`16`-chunk / `1 MiB` bounded TCP backpressure pump).
7. **`FileComplete` (`0x13`) & `TransferComplete` (`0x14`):** Receiver finalizes incremental `EVP_sha256()` digest, compares against manifest `sha256`, `fsync`s, atomically renames `.part` into destination, and returns `{ "verified": true }`. Completion ripple triggers **only** after SHA-256 verification succeeds.
8. **`TransferCancel` (`0x15`), `FileRequest` (`0x16`), `TransferPause` (`0x17`), `TransferResume` (`0x18`), `Disconnect` (`0x20`), `Error` (`0x7F`):** Clean cancellation (deleting partial `.part` files on explicit user cancel while preserving `.part` files on unexpected transport interruption for pinned prefix-SHA256 reconnect resume), live TLS wire pause/resume flow control, polite local-picker prompt (zero remote filesystem browsing), and graceful teardown.

## 4. Authenticated QR Pairing URI

```text
zendrop://pair/v1?id=<32-hex>&fp=<64-hex-spki-sha256>&name=<urlencoded>&host=<lan-ip>&port=<tcp-port>&tok=<32-hex-ephemeral>&v=1
```

## 5. Optional Remote Sharing Protocol (Magic Wormhole v1 Wire Specification)

When the user initiates a **Remote** transfer, `WormholeEngine` lazily loads `libsodium` and executes the upstream open-source Magic Wormhole File Transfer protocol (`appid = "lothar.com/wormhole/text-or-file-xfer"`):

1. **Rendezvous Mailbox & One-Time PGP Code:** Connects over RFC 6455 WebSocket (`wss://` / `ws://`), binds a random 64-bit `side` hex ID, allocates a numeric `nameplate`, and appends 2–4 cryptographically random PGP alternating even/odd words (`<channel>-<even>-<odd>`). Nameplate is released immediately upon pairing so one-time codes cannot be reused.
2. **`SPAKE2-Symmetric` (Ed25519) & Phase Key Derivation:** Exchanges 33-byte `'S' || point` messages using `ParamsEd25519` (`S = 6f00dae8...`), rejects reflection (`ourElem == peerElem`) and invalid curve points, and derives `masterKey = SHA-256(SHA-256(pw) || SHA-256(appid) || min(m1,m2) || max(m1,m2) || K)`. Per-phase NaCl `XSalsa20-Poly1305` SecretBox keys are derived via `HKDF-SHA256(masterKey, 32, "wormhole:phase:" || SHA-256(side) || SHA-256(phase))`.
3. **Protocol Event 1 — Mutual PAKE Key Confirmation & File Offer:** Both sides verify `"version"` SecretBox MACs and derive a human-verifiable 6-hex confirmation code (`HKDF("wormhole:verifier")`). Sender transmits encrypted `"0"` (`transit` hints) and `"1"` (`offer` metadata: single `file` or `zipfile/deflated` `directory` bundle). **Zero file content bytes** are transmitted prior to acceptance; **both** sender and receiver trigger the signature frosted-glass water ripple and descend the top-center floating dropdown panel.
4. **Protocol Event 2 — Explicit Acceptance & Transit Establishment:** Only when the recipient clicks `Accept` does the receiver send encrypted `"0"` (`transit`) and `"1"` (`{"answer": {"file_ack": "ok"}}`). Parallel Direct P2P TCP (`direct-tcp-v1`) candidates race first with a 180 ms head start before Encrypted Transit Relay (`relay-v1`: `"please relay <token> for side <side>\n"` -> `"ok\n"`) fallback. Both peers verify `"transit sender <hex> ready\n\n"` / `"transit receiver <hex> ready\n\n"` and `"go\n"`, triggering **one** confirmation ripple + upward panel retraction on **both** endpoints.
5. **Encrypted Record Pipe & Independent SHA-256 Verification:** File bytes stream inside `[uint32_be len][24B big-endian sequential counter nonce][XSalsa20-Poly1305 ciphertext+16B MAC]` records using directional `transit_record_sender_key` / `transit_record_receiver_key` subkeys. Receiver verifies sequential nonces, Poly1305 MACs, `SafeFs` symlink/traversal containment, and streaming `EVP_sha256()` digest before returning `{"ack": "ok", "sha256": "<hex>"}` over the encrypted pipe.
