# ZenDrop v1.0 User Guide

## 1. First Launch & Privacy Defaults

On first launch, ZenDrop creates a local ECDSA P-256 cryptographic identity (`~/.local/share/zendrop/identity/`, permissions `0700`/`0600`) and presents a minimal setup screen:

- **Device Display Name:** Defaults to `"Linux Device"` so your personal Linux username is never broadcast automatically.
- **Discoverability:** **Off by default.** Toggle **Receive Files** in the Nearby view (or enable Discoverability in Settings) whenever you want nearby ZenDrop devices on your LAN to see you.
- **No Accounts or Internet Required:** ZenDrop works completely offline over local Wi-Fi, Ethernet, or a mobile/laptop hotspot.

## 2. Discovering & Connecting to Nearby Devices

1. Open ZenDrop on both Linux computers on the same local network and enable **Receive Files** on the target computer.
2. Switch freely between the **Animated Radar** view and the **Compact Accessible List** view in the top-right header.
3. Click a discovered device (or use **Connect via Local IP** / **QR Pairing Code** if guest Wi-Fi blocks multicast).
4. **Signature Frosted Liquid-Glass & Water-Ripple Arrival (`Signature 2.05s`):**
   - **0–400 ms (Frosted Glass Formation):** When an authenticated TLS 1.3 connection request arrives, the receiver's display gradually softens into translucent frosted liquid glass while underlying window shapes remain legible.
   - **400–1,700 ms (Solitary Top-Center Water Ripple):** Exactly one radial refractive wavefront spreads outward from the top-center `(0.50, 0.00)` of the display, gently bending the frosted desktop pixels across the screen and past both bottom corners.
   - **1,700–2,050 ms (Clarity Restoration & Request Card):** The frosted glass smoothly dissolves back to crystal-clear live desktop clarity and reveals the undistorted **Incoming Request** card with the sender's name, sanitized file-list preview, total transfer size, and 6-digit TLS 1.3 **Security Code**.
   - **Click & Window-Change Safety:** Clicking or scrolling anywhere on the desktop during the 2-second frozen-snapshot transition — or switching windows, workspaces, or monitors — immediately dismisses the visual wave and keeps your desktop responsive without stealing keyboard focus.
5. Once accepted and mutually authenticated over TLS 1.3, **both** computers display the confirmed-connection fluid wave and enter the **Send & Session** view.

## 3. Sending, Requesting & Receiving Files

- **Drag & Drop, Native Pickers, Text Notes & Explicit Clipboard:** Drop any files or entire folders (including nested hierarchies, empty files, and empty subdirectories) into **Send Files**, or click **+ Files**, **+ Folder**, **+ Text** (up to `1 MiB` UTF-8), or **+ Clipboard** (one-shot explicit read — ZenDrop **never** monitors your clipboard in the background).
- **Multiple Recipients & Transfer Queue:** Toggle one or more discovered/connected nearby devices in the **Recipients** bar to fan out a payload across multiple authorized recipients, governed by a bounded outgoing transfer queue (`maxConcurrentTransfers`, default `2`).
- **Transfer Controls (`Pause`, `Resume`, `Cancel`, `Retry`, `New Code`):**
  - **Nearby (TLS 1.3):** Supports live wire `Pause` / `Resume`, explicit `Cancel` (which deletes temporary `.part` files), and `Retry` after network interruptions (resuming from the verified `.part` prefix-SHA256 byte offset while strictly verifying the pinned peer ECDSA P-256 SPKI fingerprint).
  - **Remote (Magic Wormhole):** Supports live TCP flow-control `Pause` / `Resume` while the encrypted Transit pipe is connected. Because Magic Wormhole PAKE codes are strictly single-use by protocol specification, interrupted or cancelled remote sessions offer **New Code** to re-stage the payload and generate a fresh cryptographic invitation code.
- **Thunar Right-Click Integration:** Right-click any single file, multiple files, or folders in Thunar and select **Send Nearby with ZenDrop** (`zendrop send -- %F` safely handles spaces, Unicode, quotes, and leading-dash filenames).
- **Bidirectional Sharing & Polite File Requests:** Either connected user can send files or click **Request Files** (which displays a polite banner/notification asking the peer to choose local files — never exposing remote folders).
- **Conflict Protection:** When receiving a file whose name already exists, choose **Keep both** (default, e.g. `report (1).pdf`), **Skip**, or **Replace** (which requires ticking an explicit overwrite confirmation checkbox when destination conflicts are detected).
- **Integrity, Trusted Device Renaming & Searchable History:** Every byte is verified end-to-end (`SHA-256` + TLS 1.3 AEAD / NaCl SecretBox) before atomic move out of `.zendrop-tmp/`. Pinned peers in **Trusted Devices** can be given custom local display aliases (`Rename`) or revoked (`Revoke`) at any time, and **Transfers -> History** provides instant search and filtering across Nearby/Remote transport, Direct/Encrypted Relay route, SHA-256 badges, and one-click `Open Folder` / `Copy Text`.

## 4. Operating States (`ZenDrop On / Off` & Background Receiving)

ZenDrop clearly distinguishes five operating states in **Settings & Privacy** and the System Tray:

1. **ZenDrop Disabled (`ZenDrop Off`):** Immediately stops all discovery, unbinds the TCP/TLS listener (`0` open network sockets), and drops all active sessions.
2. **Completely Closed (Default when Background Receiving is Off):** Closing the ZenDrop window terminates the process completely (`0` resident processes, `0` RAM).
3. **Background Receiving Active (Opt-In):** Closing the window hides ZenDrop to the lightweight system tray (`~22.9 MiB` PSS, `0.0%` idle CPU) so nearby or trusted devices can still request connections. Use **Tray -> Quit ZenDrop** to exit completely.
4. **Discoverable (`Everyone Nearby`):** Actively advertises `_zendrop._tcp` on your local network.
5. **Contacts / Hidden (`Trusted Devices Only`):** Stops advertising public discovery beacons while still accepting direct TLS 1.3 connections from pinned trusted devices (when **Allow incoming requests** is enabled).

## 5. Remote Sharing (Magic Wormhole One-Time Codes)

When sharing with a computer outside your local LAN:

1. Open the **Remote** tab in ZenDrop.
2. **Sender (`Send Files`):** Select or drop files/folders and click **Generate Secure Code**. Share the one-time code (for example `7-guitarist-revenge`) with your recipient.
3. **Receiver (`Receive with Code`):** Enter the one-time code (PGP word autocomplete chips assist typing) and click **Connect**.
4. **Synchronized Connection & Top-Center Dropdown Panel:**
   - Once the one-time code is cryptographically verified via `SPAKE2`, **both** computers play the frosted-glass top-center water ripple and smoothly lower the floating top-center ZenDrop connection panel (`Pending Recipient Approval` on the sender; file preview + `Accept` / `Decline` on the receiver).
   - When the recipient clicks **Accept** and the encrypted Direct P2P (or Transit Relay) data channel confirms, **both** computers play one confirmation ripple, smoothly retract the top-center panel upward, and stream the SHA-256 verified transfer.
5. **Custom Relay Infrastructure:** Configure your own Magic Wormhole Mailbox WebSocket URL (`ws://` or `wss://`) and Transit Relay (`tcp:host:port`), toggle Direct P2P or Relay Fallback, and adjust one-time invitation expiry in **Settings -> Remote Sharing**.
