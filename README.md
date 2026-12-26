<p align="center">
  <img src="assets/icons/io.github.zendrop.ZenDrop.svg" width="96" height="96" alt="ZenDrop Logo" />
</p>

<h1 align="center">ZenDrop</h1>

<p align="center">
  <strong>Share seamlessly.</strong><br/>
  Universal, ultralight Linux nearby (TLS 1.3 LAN) and remote (Magic Wormhole) file sharing with a 144 Hz liquid-glass connection experience across Wayland, X11, and Headless CLI.
</p>

<p align="center">
  <a href="https://github.com/Aabidak/ZenDrop/releases/tag/v1.1.0"><img src="https://img.shields.io/badge/release-v1.1.0-38bdf8?style=flat-square" alt="Release v1.1.0" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-Apache--2.0-22c55e?style=flat-square" alt="Apache-2.0 License" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-0284c7?style=flat-square" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6.5%2B%20%2F%20QML-41cd52?style=flat-square" alt="Qt 6 / QML" />
  <img src="https://img.shields.io/badge/background%20RAM-~15%20MiB%20PSS-10b981?style=flat-square" alt="~15 MiB Background PSS" />
  <img src="https://img.shields.io/badge/tests-255%2F255%20passing-22c55e?style=flat-square" alt="255/255 Tests Passing" />
</p>

---

## Table of Contents

1. [Overview & Key Features](#1-overview--key-features)
2. [Architecture & Desktop Compatibility](#2-architecture--desktop-compatibility)
3. [When ZenDrop Is Not Suitable (Unsupported Systems & Use Cases)](#3-when-zendrop-is-not-suitable-unsupported-systems--use-cases)
4. [Installation Guide](#4-installation-guide)
   - [Option A: One-Command Universal Installer (Recommended)](#option-a-one-command-universal-installer-recommended)
   - [Option B: Prebuilt Native Packages (Kali, Debian, Ubuntu, Arch, Fedora)](#option-b-prebuilt-native-packages-kali-debian-ubuntu-arch-fedora)
   - [Option C: Build & Install from Source](#option-c-build--install-from-source)
5. [Initial Setup & Always-On Background Receiver (`~15 MiB` RAM)](#5-initial-setup--always-on-background-receiver-15-mib-ram)
6. [Network & Firewall Setup](#6-network--firewall-setup)
7. [How to Use ZenDrop (GUI, File Manager & CLI)](#7-how-to-use-zendrop-gui-file-manager--cli)
   - [Nearby LAN Sharing (Files, Folders, Text & Clipboard)](#a-nearby-lan-sharing-files-folders-text--clipboard)
   - [QR Code & Direct Local IP Pairing](#b-qr-code--direct-local-ip-pairing)
   - [Remote Internet Sharing (Magic Wormhole One-Time Codes)](#c-remote-internet-sharing-magic-wormhole-one-time-codes)
   - [Right-Click File Manager Integration ("Share with ZenDrop")](#d-right-click-file-manager-integration-share-with-zendrop)
   - [Headless & Terminal CLI Reference](#e-headless--terminal-cli-reference)
8. [Security & Privacy Model](#8-security--privacy-model)
9. [Troubleshooting](#9-troubleshooting)
10. [Uninstallation](#10-uninstallation)
11. [Documentation Index & License](#11-documentation-index--license)

---

## 1. Overview & Key Features

**ZenDrop** is a standalone, native C++20 and Qt 6 / QML file-sharing application built for Linux desktops and servers — zero Electron, zero embedded browsers, zero cloud accounts, and zero telemetry.

- **Nearby Local Network Sharing (`ZDRP v1` over Mutual TLS 1.3):**
  - Automatic zero-config LAN discovery via mDNS/DNS-SD (`_zendrop._tcp`) + multi-NIC physical LAN UDP multicast fallback (`239.255.77.88:41927`).
  - OpenSSL 3+ **TLS 1.3 mutual certificate authentication**, ECDSA P-256 SPKI SHA-256 fingerprint pinning, 6-digit RFC 8446 **Security Verification Code (SAS)**, and instant **QR Code pairing** (`zendrop://pair/v1`).
- **Remote Internet Sharing (Wire-Compatible Magic Wormhole):**
  - Native C++20 Magic Wormhole implementation (`SPAKE2-Ed25519` + `HKDF-SHA256` + `XSalsa20-Poly1305` NaCl SecretBox) lazy-loaded via `dlopen("libsodium.so.*")` only when Remote mode is opened.
  - Share across different networks using human-readable one-time codes (e.g., `7-guitarist-revenge`) with **Direct P2P TCP** where NAT allows and **Encrypted Transit Relay** fallback.
- **Ultralight Always-On Background Receiver (`~15 MiB` PSS):**
  - Splits core networking (`zendrop`) from lazy QML presentation (`libzendrop_ui.so`).
  - When running in `--background` mode (`zendrop.service`), ZenDrop consumes only **`~15–21 MiB` PSS** (`0.0%` idle CPU, discrete GPU stays suspended) and pops up a top-center frosted-glass **Accept / Decline** notification whenever someone sends you files — **without needing to open the main application window**.
- **Signature 144 Hz Liquid-Glass Connection Experience:**
  - Synchronized single top-center `(0.50, 0.00)` refractive water-ripple shader (`Qt RHI / QSB`) + smooth 26 px adaptive frosted-glass dropdown notification on supported compositors, with adjustable **Frosted Blur Strength (`0%–150%`)**, **Reduced Motion**, and **Animations Off** controls.
- **Universal 12-Desktop + Headless CLI Support:**
  - Works seamlessly across **Hyprland, Xfce, KDE Plasma, GNOME, Sway, i3, MATE, Cinnamon, LXQt, LXDE, COSMIC, Enlightenment**, and **Headless SSH / Server CLI**.
- **9 Native File-Manager Right-Click Integrations:**
  - Adds `"Share with ZenDrop"` to **Thunar, Dolphin, Nautilus, Nemo, Caja, PCManFM, PCManFM-Qt, COSMIC Files**, and **Enlightenment File Manager**.

---

## 2. Architecture & Desktop Compatibility

```mermaid
flowchart LR
    CLI["Headless CLI (zendrop)"] --> Core["Core Engine (C++20 / OpenSSL 3 / SQLite)"]
    Daemon["Background Receiver (~15 MiB PSS)"] --> Core
    UI["Lazy Qt 6 / QML UI (libzendrop_ui.so)"] --> Core
    Overlay["Short-Lived Overlay Worker (--overlay-worker)"] --> Core

    Core --> Nearby["Nearby LAN: TLS 1.3 mTLS + mDNS / UDP Beacon"]
    Core --> Remote["Remote WAN: SPAKE2 + XSalsa20-Poly1305 (libsodium)"]
    Core --> SafeFS["SafeFs: O_NOFOLLOW + Streaming SHA-256 + .part Atomic Write"]
```

### Visual Capability Tiers (Auto-Detected at Runtime)

ZenDrop never fakes unsupported compositor features. Run `zendrop status` to inspect your active tier:

| Tier | Desktops / Compositors | Incoming Connection Presentation |
| :--- | :--- | :--- |
| **`TIER_A`** | **Hyprland**, **Sway**, **Labwc**, Composited **X11** (`Xfce`, `i3+picom`, `MATE`, `Cinnamon`, `KDE X11`) | Event-scoped frosted desktop snapshot + single top-center refractive water ripple + floating frosted-glass **Accept / Decline** panel |
| **`TIER_B`** | **KDE Plasma Wayland** (`KWin`), **COSMIC** (`cosmic-comp`) | Top-center floating frosted-glass **Accept / Decline** panel via `zwlr_layer_shell_v1` (with native KWin blur where advertised) |
| **`TIER_C`** | **GNOME Wayland** (`Mutter`), Uncomposited **X11** (`LXDE`, bare `i3`) | Native `org.freedesktop.Notifications` desktop alert + accessible ZenDrop consent window |
| **`CLI`** | **Headless Linux Server / SSH** | Pure terminal consent prompt & live progress bar (`0` QML or GPU allocations) |

---

## 3. When ZenDrop Is Not Suitable (Unsupported Systems & Use Cases)

Before installing, review where ZenDrop **is not suitable** so you can choose the right tool for your environment:

### A. Unsupported Operating Systems, Distros & Hardware
- **Non-Linux Platforms (`Windows`, `macOS`, `Android`, `iOS`, `*BSD`):** ZenDrop `v1.1.0` is strictly Linux-native (built on Linux `SO_PEERCRED` sockets, XDG, Wayland/X11, and D-Bus). Note: in **Remote** mode, ZenDrop speaks standard wire-compatible **Magic Wormhole**, so non-Linux peers can still exchange single files using a standard `magic-wormhole` client, whereas **Nearby LAN (`ZDRP v1`)** is Linux-to-Linux only.
- **Proprietary Ecosystem Drop Protocols:** ZenDrop is **not compatible** with Apple AirDrop, Google/Android Quick Share, Windows Nearby Sharing, or SHAREit.
- **Older Linux Distributions Below `Qt 6.5` / `OpenSSL 3.0`:**
  - **Not supported on:** Debian 12 (`bookworm`, Qt 6.4.2), Ubuntu 24.04 LTS (`noble`, Qt 6.4.2), Ubuntu 22.04 LTS (`jammy`), Linux Mint 21/22, or RHEL / Rocky / AlmaLinux 8 & 9.
  - *Why:* ZenDrop relies on native Qt 6.5+ `QtQuick.Effects` (`MultiEffect`), Qt 6 RHI `.qsb` shaders, and modern C++20 APIs. Do not force-mix unstable repositories onto older LTS distributions.
- **32-bit Legacy Architectures (`i386`, `armv7l` / `armhf`):** Tested and packaged strictly for 64-bit `x86_64` (`amd64`) and `aarch64` (`arm64`).

### B. Workloads Where ZenDrop Is Not the Right Fit
| Not Suitable For | Why | Recommended Alternative |
| :--- | :--- | :--- |
| **Continuous Folder Sync or Cloud Backup** | ZenDrop is built for intentional, interactive peer-to-peer transfers with explicit consent — not continuous background folder mirroring. | `Syncthing`, `Nextcloud`, `restic` |
| **Unattended Automated Server / Cron Pipelines** | Every transfer enforces interactive authentication (TLS 1.3 mTLS SAS/trust or one-time SPAKE2 codes) and recipient consent by default. | `rsync` over SSH, `sftp`, `rclone` |
| **Multi-Hundred-GB WAN Transfers via Public Relays** | Default community Magic Wormhole relays (`transit.magic-wormhole.io`) are volunteer-run with **no uptime SLA or unlimited bandwidth guarantee**. | Direct LAN (`Nearby`), self-hosted Wormhole relay, or `rsync`/` croc`/S3 |
| **IP-Anonymous / Darknet File Sharing** | Payloads and filenames are end-to-end encrypted, **but** LAN peers and transit relay servers necessarily observe connecting IP addresses and encrypted byte volume. | `OnionShare` over Tor |
| **Fullscreen Water-Ripple Refraction (`Tier A`) on GNOME Wayland** | GNOME `Mutter` intentionally omits `zwlr_layer_shell_v1` and `zwlr_screencopy_manager_v1`; ZenDrop falls back cleanly to `Tier C` native notifications instead of faking overlays. | `Hyprland`, `Sway`, or composited `Xfce` for full `Tier A` optical effects |

---

## 4. Installation Guide

> **System Requirements:** Linux (`x86_64` / `amd64` or `aarch64` / `arm64`), `Qt >= 6.5`, and `OpenSSL >= 3.0` (e.g., Kali Rolling, Debian 13 `trixie`+, Ubuntu 26.04 LTS+, Arch Linux, Fedora 42+).

### Option A: One-Command Universal Installer (Recommended)

Clone the repository and run `./install.sh`. It automatically installs the verified native release package for your distro (or compiles cleanly from source if your local Qt ABI differs):

```bash
git clone https://github.com/Aabidak/ZenDrop.git
cd ZenDrop

# 1) Standard privacy-first installation (discoverability & background service opt-in):
./install.sh

# OR 2) Full desktop setup (enables ~15 MiB always-on background receiver + file-manager right-click menus):
./install.sh --enable-background --integrate-fm

# OR 3) Rootless user-space installation into ~/.local (no sudo needed once Qt6 libs are present):
./install.sh --user --from-source
```

---

### Option B: Prebuilt Native Packages (Kali, Debian, Ubuntu, Arch, Fedora)

Download prebuilt packages and `SHA256SUMS` from [**GitHub Releases (`v1.1.0`)**](https://github.com/Aabidak/ZenDrop/releases/tag/v1.1.0):

#### Kali Linux Rolling (`amd64`)
```bash
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop_1.1.0-1kali1_amd64.deb
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
grep "zendrop_1.1.0-1kali1_amd64.deb" SHA256SUMS | sha256sum -c -
sudo apt update && sudo apt install -y ./zendrop_1.1.0-1kali1_amd64.deb
```

#### Debian 13 `trixie` (`amd64` or `arm64`)
```bash
# For amd64 (replace amd64 with arm64 on 64-bit ARM systems):
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop_1.1.0-1.deb13u1_amd64.deb
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
grep "zendrop_1.1.0-1.deb13u1_amd64.deb" SHA256SUMS | sha256sum -c -
sudo apt update && sudo apt install -y ./zendrop_1.1.0-1.deb13u1_amd64.deb
```

#### Ubuntu 26.04 LTS (`amd64`)
```bash
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
grep "zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb" SHA256SUMS | sha256sum -c -
sudo apt update && sudo apt install -y ./zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb
```

#### Arch Linux / EndeavourOS / Manjaro (`x86_64`)
```bash
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop-1.1.0-1-x86_64.pkg.tar.zst
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
grep "zendrop-1.1.0-1-x86_64.pkg.tar.zst" SHA256SUMS | sha256sum -c -
sudo pacman -U zendrop-1.1.0-1-x86_64.pkg.tar.zst
```

#### Fedora Workstation (`x86_64`)
```bash
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop-1.1.0-1.fc45.x86_64.rpm
curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
grep "zendrop-1.1.0-1.fc45.x86_64.rpm" SHA256SUMS | sha256sum -c -
sudo dnf install -y ./zendrop-1.1.0-1.fc45.x86_64.rpm
```

---

### Option C: Build & Install from Source

#### 1. Install Build & Runtime Dependencies

- **Kali / Debian 13+ / Ubuntu 26.04+:**
  ```bash
  sudo apt update
  sudo apt install -y build-essential cmake ninja-build pkgconf \
      qt6-base-dev qt6-base-dev-tools qt6-declarative-dev qt6-declarative-dev-tools \
      qt6-shadertools-dev qt6-svg-dev qt6-wayland \
      qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
      qml6-module-qtquick-window qml6-module-qtquick-dialogs qml6-module-qtquick-effects \
      libssl-dev libsqlite3-dev zlib1g-dev libx11-dev libxfixes-dev \
      libwayland-dev libwayland-bin avahi-utils liblayershellqtinterface6 libsodium26
  ```
- **Arch Linux:**
  ```bash
  sudo pacman -S --needed base-devel cmake ninja pkgconf \
      qt6-base qt6-declarative qt6-shadertools qt6-svg qt6-wayland \
      openssl sqlite zlib libx11 libxfixes wayland avahi libsodium layer-shell-qt hicolor-icon-theme
  ```
- **Fedora (`42+`):**
  ```bash
  sudo dnf install -y cmake ninja-build gcc-c++ pkgconfig \
      qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtshadertools-devel \
      qt6-qtsvg-devel qt6-qtwayland openssl-devel sqlite-devel zlib-devel \
      libX11-devel libXfixes-devel wayland-devel avahi-tools libsodium layer-shell-qt
  ```

#### 2. Compile, Test & Install
```bash
git clone https://github.com/Aabidak/ZenDrop.git
cd ZenDrop

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j2
ctest --test-dir build --output-on-failure
sudo cmake --install build
```

---

## 5. Initial Setup & Always-On Background Receiver (`~15 MiB` RAM)

### Standard First Launch (GUI)
Launch **ZenDrop** from your desktop application launcher or run:
```bash
zendrop
```
On first run, ZenDrop generates your local ECDSA P-256 identity keypair (`~/.local/share/zendrop/identity/`, mode `0700`/`0600`) and walks through a one-screen setup:
1. Choose your **Device Display Name** (defaults to `"Linux Device"` — never leaks your OS username) and **Avatar**.
2. Choose your **Downloads Folder** (defaults to `~/Downloads/ZenDrop`).
3. Toggle **Visible to Nearby Devices** and **Background Receiving** if you want other devices to discover you anytime.

### Enabling Always-On Background Receiving (Receive Without Opening ZenDrop)

If you didn't pass `--enable-background` during `./install.sh`, you can turn on always-on background receiving at any time either in **ZenDrop → Settings → General** (*Background Receiving* + *Launch at Login* + *Visible to Nearby Devices*), or from the terminal:

```bash
# 1. Set your device name and enable background receiving + LAN visibility
zendrop settings set deviceName "My-Laptop"
zendrop settings set onboardingCompleted true
zendrop settings set discoverable true
zendrop settings set backgroundReceiving true
zendrop settings set autoStart true

# 2. Install & start the lightweight systemd user service (~15 MiB PSS, 0% idle CPU)
mkdir -p ~/.config/systemd/user
cp packaging/systemd/zendrop.service ~/.config/systemd/user/zendrop.service
systemctl --user daemon-reload
systemctl --user enable --now zendrop.service

# 3. Verify live status
zendrop status
```

> **Window Manager Autostart Note (Hyprland / Sway / i3):**
> Standard desktop environments (KDE, GNOME, XFCE, MATE, Cinnamon) automatically start `graphical-session.target` and `~/.config/autostart/*.desktop`. On standalone compositors without systemd session integration, add one line to your WM config:
> - **Hyprland (`hyprland.conf`):** `exec-once = zendrop --background`
> - **Hyprland Lua (`hyprland.lua`):** `hl.exec_cmd("systemctl --user restart zendrop.service")`
> - **Sway / i3 (`config`):** `exec --no-startup-id zendrop --background`

---

## 6. Network & Firewall Setup

- **Remote Internet Sharing (Magic Wormhole)** requires **zero inbound firewall ports** — it uses outbound WebSocket (`443`) and outbound/P2P TCP (`4001`).
- **Nearby LAN Sharing** uses mDNS (`5353/udp`), ZenDrop LAN multicast (`41927/udp`), and a TLS 1.3 TCP listener. If you run a strict local firewall (`ufw` or `firewalld`), pin a fixed TCP port and allow LAN traffic:

```bash
# Pin ZenDrop's local TLS 1.3 listener to TCP port 44550
zendrop settings set listenPort 44550
systemctl --user restart zendrop.service 2>/dev/null || true

# UFW (Debian / Ubuntu / Kali):
sudo ufw allow 5353/udp comment 'ZenDrop mDNS'
sudo ufw allow 41927/udp comment 'ZenDrop LAN Beacon'
sudo ufw allow 44550/tcp comment 'ZenDrop TLS 1.3 Transfer'

# OR firewalld (Fedora / RHEL):
sudo firewall-cmd --permanent --add-service=mdns
sudo firewall-cmd --permanent --add-port=41927/udp --add-port=44550/tcp
sudo firewall-cmd --reload
```

---

## 7. How to Use ZenDrop (GUI, File Manager & CLI)

### A. Nearby LAN Sharing (Files, Folders, Text & Clipboard)
1. Connect both computers to the same Wi-Fi, Ethernet, or phone hotspot.
2. Ensure the receiver has **Visible to Nearby Devices** enabled (or `zendrop.service` / `zendrop receive` running).
3. On the sender, open **ZenDrop → Nearby** (or drag-and-drop files onto the window):
   - Add **Files**, **Entire Folders** (nested hierarchy preserved), a **Text Snippet**, or a one-shot **Clipboard** snapshot.
   - Click the target device (or select multiple recipients for queued multi-peer delivery).
4. Both screens display the 6-digit **Security Verification Code (SAS)**.
5. On the receiver, the top-center frosted-glass panel glides down — click **Accept**. Files stream into `.zendrop-tmp/*.part`, verify end-to-end via `SHA-256`, and atomically appear in `~/Downloads/ZenDrop` with safe `0644` permissions.

### B. QR Code & Direct Local IP Pairing
On corporate or guest Wi-Fi where multicast discovery (`mDNS`) is blocked between clients:
- **QR / URI Pairing:** On the receiver, click **Nearby → Pair via QR Code** (or run `zendrop pair --qr` in a terminal). Paste the `zendrop://pair/v1?...` URI into the sender (`Nearby → Pair URI` or `zendrop pair "<URI>"`) to connect directly and cryptographically pin the peer's certificate fingerprint.
- **Direct IP:** Use **Nearby → Connect via Local IP** (`HOST:PORT` shown by `zendrop status` on the receiver).

### C. Remote Internet Sharing (Magic Wormhole One-Time Codes)
Share files across cities or behind NAT/AP-isolated networks with zero accounts:
1. **Sender:** Open **ZenDrop → Remote → Send Files**, add files or folders, and click **Generate Secure Code** (e.g. `7-guitarist-revenge`).
2. **Receiver:** Open **ZenDrop → Remote → Receive with Code**, enter the code (with live PGP word autocomplete), and click **Connect**.
3. Once SPAKE2 authentication succeeds, both computers play the synchronized liquid-glass ripple; the receiver inspects the file preview and clicks **Accept** to begin encrypted streaming (`Direct P2P` or `Encrypted Relay` fallback).

> **Self-Hosted Enterprise / Lab Relays:** You can configure your own `magic-wormhole-mailbox-server` and `magic-wormhole-transit-relay` URLs in **Settings → Remote Sharing** (or via `zendrop settings set remoteMailboxUrl ...`).

### D. Right-Click File Manager Integration (`"Share with ZenDrop"`)
Enable native context-menu sharing across **Thunar, Dolphin, Nautilus, Nemo, Caja, PCManFM, PCManFM-Qt, COSMIC Files**, and **EFM**:
```bash
zendrop integrate install --fm auto
zendrop integrate status
```

### E. Headless & Terminal CLI Reference

Every feature works over SSH or in a pure terminal without launching a GUI:

```bash
# Check environment, visual tier, listening port, and LAN IP
zendrop status
zendrop status --json

# Discover nearby ZenDrop devices on the local network
zendrop discover --timeout 4

# Listen for incoming nearby files in the terminal
zendrop receive

# Send files, entire folders, text, or clipboard to one or more peers
zendrop send --to 192.168.1.25:44550 -- ./report.pdf ./project_folder/
zendrop send --to 192.168.1.25:44550 --text "Meeting link & notes"
zendrop send --to 192.168.1.25:44550 --clipboard

# Remote Internet sharing via one-time Magic Wormhole code
zendrop remote send -- ./dataset.tar.zst
zendrop remote receive 7-guitarist-revenge

# Display terminal UTF-8 QR pairing code & URI, or pair with a peer URI
zendrop pair --qr
zendrop pair "zendrop://pair/v1?id=...&fp=...&host=...&port=...&tok=..."

# Manage trusted devices, active queue, history, and settings
zendrop trust list
zendrop trust rename <device-id> "Studio-Workstation"
zendrop trust revoke <device-id>
zendrop transfers
zendrop history
zendrop settings get
zendrop settings set frostedBlurStrength 1.15
```

---

## 8. Security & Privacy Model

| Layer | Implementation |
| :--- | :--- |
| **Local Transport (`ZDRP v1`)** | OpenSSL 3+ **TLS 1.3** with mandatory mutual certificate authentication (`SSL_VERIFY_PEER \| SSL_VERIFY_FAIL_IF_NO_PEER_CERT`), ECDSA P-256 keys (`0700`/`0600`), RFC 8446 exporter 6-digit SAS verification, and SQLite SPKI SHA-256 fingerprint pinning (anti-TOFU-overwrite). |
| **Remote Transport** | `SPAKE2-Symmetric` (`Ed25519`) PAKE + `HKDF-SHA256` subkeys + `XSalsa20-Poly1305` (NaCl SecretBox) end-to-end AEAD via `libsodium`. Mailbox & transit relays never hold decryption keys. |
| **Explicit Consent Gate** | Zero file payload bytes are sent before explicit recipient approval. Received files are never automatically executed. |
| **Filesystem Hardening (`SafeFs`)** | Rejects `..`, absolute paths, NUL/control bytes, `NAME_MAX` overflows, and symlink chains (`O_NOFOLLOW` + per-component `lstat`). Streams into `.zendrop-tmp/*.part`, verifies streaming `EVP_sha256()`, checks free disk space, never overwrites existing files silently (`keep_both` default), and finalizes atomically with `0644` permissions. |
| **Local IPC & Lockscreen Privacy** | Single-instance UNIX socket enforces `SO_PEERCRED` UID check + `0600` 256-bit session token (`~/.local/share/zendrop/ipc.token`). Desktop refraction snapshots remain strictly in local GPU/process memory (never transmitted), fail closed on locked screens, and release all textures immediately on dismissal. |

---

## 9. Troubleshooting

- **Device not showing up in Nearby list?**
  1. Confirm the receiver has **Visible to Nearby Devices** turned **On** (`zendrop status` should show `"discoverable": true` and `"running": true`).
  2. Check that `avahi-daemon` is active (`systemctl status avahi-daemon`) or UDP port `41927/udp` is open in your firewall.
  3. On guest/office Wi-Fi with AP Client Isolation, use **QR Pairing** (`zendrop pair --qr`) or **Remote** mode.
- **Remote mode says `libsodium` is unavailable?**
  Install `libsodium26` / `libsodium23` (Debian/Ubuntu/Kali) or `libsodium` (Arch/Fedora).
- **Tray icon doesn't appear on vanilla GNOME or COSMIC?**
  GNOME and COSMIC omit system-tray hosts by default; ZenDrop automatically runs trayless in the background and provides full **ZenDrop On/Off** and **Quit** controls inside the app sidebar and `zendrop` CLI.
- **File manager `"Share with ZenDrop"` menu not visible right after enabling?**
  Run `thunar -q` (or `nautilus -q` / `nemo -q` / `caja -q`) once so the file manager reloads its actions directory.

See [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) for detailed diagnostics.

---

## 10. Uninstallation

```bash
# Cleanly stop service, remove file-manager menus, and uninstall binary/package
# (Preserves ~/Downloads/ZenDrop received files and local identity):
./uninstall.sh

# Or also wipe ~/.config/zendrop, ~/.local/share/zendrop, and ~/.cache/zendrop
# (~/Downloads/ZenDrop received files are still preserved):
./uninstall.sh --purge-data
```

---

## 11. Documentation Index & License

- [Installation, Lifecycle & Uninstallation Guide](docs/INSTALLATION.md)
- [User Guide (Nearby, Remote, QR Pairing & Accessibility)](docs/USER_GUIDE.md)
- [CLI Command Reference (`zendrop(1)`)](docs/CLI_REFERENCE.md)
- [Developer Build & Multi-Distro Packaging Guide](docs/BUILDING.md)
- [Architecture & Design Decisions](docs/ARCHITECTURE.md)
- [Wire Protocol & Cryptography Specification](docs/PROTOCOL.md)
- [STRIDE Threat Model & Security Controls](docs/THREAT_MODEL.md)
- [Troubleshooting Guide](docs/TROUBLESHOOTING.md)
- [Privacy Policy](PRIVACY.md) · [Security Policy](SECURITY.md) · [Third-Party Notices](THIRD_PARTY_NOTICES.md) · [Changelog](CHANGELOG.md)

> **Independent Project Notice:** ZenDrop is an independent open-source Linux project and is not affiliated with Kali Linux, Offensive Security, Debian, Canonical, Apple Inc., SHAREit, Zendrop LLC (`zendrop.com`), or Magic Wormhole maintainers.

Licensed under the **Apache License 2.0** (`SPDX-License-Identifier: Apache-2.0`). See [LICENSE](LICENSE).
