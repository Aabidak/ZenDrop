# ZenDrop v1.1.0 User Guide (Nearby, Remote, QR Pairing & Accessibility)

## 1. First Launch & Privacy-First Onboarding

When you run `zendrop` for the first time after installation:

- **Zero Pre-Consent Listeners:** ZenDrop generates your local ECDSA P-256 identity keypair (`~/.local/share/zendrop/identity/`, mode `0700`/`0600`) and displays the accessible **Welcome to ZenDrop** screen while keeping **all network listeners closed** until you click **Start Using ZenDrop**.
- **Privacy Defaults:** Your personal OS login name is never broadcast (`"Linux Device"` default), **Discoverability** is **Off** by default, **Background Receiving** is **Off** by default, and no account or registration is ever required.

---

## 2. Nearby Sharing Guide (Local LAN — TLS 1.3)

1. Connect both Linux computers to the same Wi-Fi, Ethernet, or mobile hotspot network.
2. On the receiving computer, open ZenDrop and toggle **Visible to Nearby Devices** (or run `zendrop receive` in a terminal).
3. On the sending computer, select files, entire nested folders, a text note (**+ Text**), or an explicit one-shot clipboard snapshot (**+ Clipboard** — ZenDrop never monitors clipboard content in the background).
4. Choose one or more discovered nearby recipients (or connect directly via **Local IP** / **QR Pairing**).
5. **Mutual TLS 1.3 & SAS Verification:** Both devices complete a TLS 1.3 mutual certificate handshake and display an identical 6-digit RFC 8446 **Security Verification Code** alongside the file count, total size, and sanitized filename preview.
6. No file content bytes are transmitted until the recipient explicitly clicks **Accept**. Every received file is verified with streaming `SHA-256` inside `.zendrop-tmp/` before atomic finalization with non-executable `0644` permissions.

---

## 3. QR Pairing Guide (Guest Wi-Fi & Instant Trust Pinning)

When multicast mDNS is filtered on guest or enterprise Wi-Fi (while local IP routing is permitted), or when you want one-step cryptographic identity pinning:

1. **Display QR / Pairing URI on Receiver:**
   - **GUI:** Open **Nearby → Pair via QR Code** to display the high-contrast vector QR code and `zendrop://pair/v1` URI.
   - **CLI:** Run `zendrop pair --qr` to render a UTF-8 terminal QR code and pairing URI.
2. **Connect & Pin on Sender:**
   - Paste or scan the `zendrop://pair/v1?...` URI into **Nearby → Pair / Connect URI** (or run `zendrop pair "<URI>"`).
   - Because the URI embeds the receiver's 64-hex ECDSA P-256 SPKI SHA-256 fingerprint and a single-use token, ZenDrop verifies the peer certificate cryptographically during the TLS 1.3 handshake and pins the trusted device in SQLite (`~/.local/share/zendrop/zendrop.sqlite`).
3. Manage pinned peers anytime in **Trusted Devices** (`Rename` local alias or `Revoke` trust) or via `zendrop trust`.

---

## 4. Remote Internet Sharing Guide & Relay Limitations (Magic Wormhole)

When sender and receiver are on different networks:

1. **Sender (`Remote → Send Files` or `zendrop remote send`):** Select files or folders and click **Generate Secure Code** to obtain a single-use code (e.g. `7-guitarist-revenge`, default 5-minute expiry).
2. **Receiver (`Remote → Receive with Code` or `zendrop remote receive <CODE>`):** Enter the code (assisted by PGP word autocomplete chips) and click **Connect**.
3. **End-to-End Authenticated Encryption:** Both peers derive a shared symmetric key via `SPAKE2-Symmetric` (Ed25519) + `HKDF-SHA256` and encrypt all metadata and file records using `XSalsa20-Poly1305` (NaCl SecretBox).
4. **Synchronized Connection Experience:** Once PAKE succeeds, both endpoints display the pending/request notification state; after explicit recipient **Accept** and authenticated Transit channel confirmation, both endpoints confirm the connection and stream SHA-256 verified file data.

### Important Direct P2P & Relay Limitations
- **Direct P2P Depends on Network Conditions:** ZenDrop exchanges candidate endpoints to establish a direct encrypted TCP socket (`Direct P2P`) whenever firewall and NAT topology permit. Behind symmetric NAT, carrier-grade NAT (CGNAT), or strict firewalls, direct P2P cannot complete and ZenDrop falls back to the configured **Encrypted Transit Relay** (`Encrypted Relay`).
- **Relay Privacy:** Neither the Rendezvous Mailbox nor the Transit Relay can decrypt filenames, device names, or file payloads; however, relay operators necessarily observe connecting client IP addresses, connection timestamps, and approximate encrypted byte volume.
- **No Promise of Unlimited Free Relay Capacity:** The default public Magic Wormhole community relays (`relay.magic-wormhole.io` and `transit.magic-wormhole.io`) are volunteer-maintained open-source infrastructure intended for human-initiated interactive transfers. They provide **no uptime SLA and no guarantee of unlimited bandwidth or file size**. For heavy, automated, or organization-internal workloads, host your own `magic-wormhole-mailbox-server` and `magic-wormhole-transit-relay` and configure them in **Settings → Remote Sharing**.

---

## 5. Accessibility, Scaling & Theme Documentation

- **Full Keyboard Navigation:** Navigate all tabs and dialogs without a mouse using `Tab` / `Shift+Tab`, `Space` / `Enter` activation, `Ctrl+1..6` view shortcuts, `Ctrl+R` discovery refresh, `Ctrl+Q` clean quit, and `Escape` to dismiss overlays or dialogs.
- **Screen-Reader Labels:** Controls, switches, onboarding fields, navigation buttons, and incoming consent actions expose `Accessible.role`, `Accessible.name`, and checked states via Qt 6 AT-SPI2 on Linux.
- **Themes & WCAG Contrast:** Choose **System**, **Dark**, **Light**, or **Wallpaper-Adaptive** themes, plus an explicit **High-Contrast** toggle (`Settings → Appearance`) providing AAA text contrast (`#000000` on `#ffffff` in Light; `#ffffff` on `#070c12` in Dark) and WCAG AA+ (`>= 4.5:1`) clamped accents. Semantic indicators remain invariant across all themes (**Green** = connected/completed, **Red** = failure/destructive, **Neutral** = pending/cancelled, **Amber** = verification warning).
- **Reduced Motion & Blur Control:** Adjust **Frosted Blur Strength** (`0%–150%`), enable **Reduced Motion**, or turn **Animations Off** to bypass fullscreen shader waves completely while preserving full transfer and consent functionality.
- **HiDPI & Small Screens:** Supports `100%–200%` fractional scaling (`1280×720` to `3840×2160`), collapsing the sidebar into a compact `70 px` icon rail automatically on narrow/high-scale viewports.
