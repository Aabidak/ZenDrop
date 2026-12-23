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
4. **Signature Four-Stage Fluid Arrival:**
   - The receiver's display gently softens (**Stage A**), gathers diffuse light at the left edge (**Stage B**), sweeps a broad organic liquid-light wave across the screen (**Stage C**), and reveals the **Incoming Request** card in the top-right corner (**Stage D**) with the 6-digit TLS 1.3 **Security Code**.
   - Outside the compact request card, your entire desktop remains 100% click-through and never steals keyboard focus from active typing.
5. Once accepted and mutually authenticated over TLS 1.3, **both** computers display the confirmed-connection fluid wave and enter the **Send & Session** view.

## 3. Sending, Requesting & Receiving Files

- **Drag & Drop or Native Pickers:** Drop any files or entire folders into **Send & Session**, or click **+ Files** / **+ Folder**.
- **Thunar Right-Click Integration:** Right-click any single file, multiple files, or folders in Thunar and select **Send Nearby with ZenDrop**.
- **Bidirectional Sharing & Polite File Requests:** Either connected user can send files or click **Request Files** (which displays a polite banner/notification asking the peer to choose local files — never exposing remote folders).
- **Conflict Protection:** When receiving a file whose name already exists, choose **Keep both** (default, e.g. `report (1).pdf`), **Skip**, or **Replace**.
- **Integrity & Resume:** Every byte is encrypted with TLS 1.3 and verified with streaming SHA-256 before moving out of `.zendrop-tmp/` into your Received folder. Interrupted large transfers automatically verify existing partial `.part` hashes on resume.

## 4. Background Receiving vs. Closed States

ZenDrop clearly distinguishes four operating states in **Settings & Privacy**:

1. **Completely Closed (Default when Background Receiving is Off):** Closing the ZenDrop window terminates the process completely (`0` background listeners, `0` RAM). A terminated app cannot receive requests.
2. **Background Receiving Active (Opt-In):** Closing the window hides ZenDrop to the system tray so trusted or nearby colleagues can still request connections. Use **Tray -> Quit ZenDrop** to exit completely.
3. **Discoverable:** Actively advertises `_zendrop._tcp` on your local network.
4. **Hidden (Trusted Devices Only):** Stops advertising discovery beacons while still accepting direct connections from previously pinned trusted devices.
