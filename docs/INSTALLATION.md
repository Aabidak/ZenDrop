# ZenDrop Installation, Setup, Lifecycle & Uninstallation Guide

## 1. Linux Distribution Compatibility Matrix (Supported vs. Not Supported)

> **Minimum Baseline:** 64-bit Linux (`x86_64` / `amd64` or `aarch64` / `arm64`) with **`Qt >= 6.5`**, **`OpenSSL >= 3.0`**, and **`glibc`**.

| Distribution / OS | Version / Release | Architectures | Supported? | Package / Reason |
| :--- | :--- | :--- | :---: | :--- |
| **Kali Linux** | Rolling (`2025.x` / `2026.x+`) | `amd64`, `arm64` | ✅ **Supported** | Native `.deb` (`1.1.0-1kali1`) & `./install.sh` (`Qt 6.8–6.11+`) |
| **Debian** | `13` (`Trixie`) & `Testing` / `Sid` | `amd64`, `arm64` | ✅ **Supported** | Native `.deb` (`1.1.0-1.deb13u1`) & `./install.sh` (`Qt 6.8+`) |
| **Debian** | `12` (`Bookworm`), `11` (`Bullseye`) & older | All | ❌ **Not Supported** | Ships `Qt 6.4.2` / `Qt 5.15` — missing `Qt 6.5+` `MultiEffect` & RHI APIs |
| **Ubuntu** | `26.04 LTS` (`Resolute`) & newer | `amd64`, `arm64` | ✅ **Supported** | Native `.deb` (`1.1.0-1ubuntu1.26.04.1`) & `./install.sh` (`Qt 6.10+`) |
| **Ubuntu** | `24.10`, `25.04`, `25.10` (Interim) | `amd64`, `arm64` | ✅ **Supported** | `./install.sh --from-source` (`Qt 6.6–6.8+`) |
| **Ubuntu** | `24.04 LTS` (`Noble`), `22.04 LTS` (`Jammy`), `20.04` | All | ❌ **Not Supported** | Ships `Qt 6.4.2` / `Qt 6.2` — below minimum `Qt 6.5` baseline |
| **Arch Linux** *(+ EndeavourOS, Manjaro, CachyOS, Garuda)* | Rolling | `x86_64`, `aarch64` | ✅ **Supported** | `PKGBUILD` / `.pkg.tar.zst` & `./install.sh` (`Qt 6.8–6.12+`) |
| **Fedora Linux** *(Workstation & Spins)* | `40`, `41`, `42`, `43+` | `x86_64`, `aarch64` | ✅ **Supported** | Native `.rpm` / `rpmbuild` & `./install.sh` (`Qt 6.7–6.12+`) |
| **openSUSE Tumbleweed** | Rolling | `x86_64`, `aarch64` | ✅ **Supported** | `./install.sh --from-source` (`CMake` + `Ninja`, `Qt 6.8+`) |
| **openSUSE Leap** | `15.x` | All | ❌ **Not Supported** | Legacy Qt / compiler baseline below `Qt 6.5` / C++20 |
| **Linux Mint** | `22.x` (`Noble`), `21.x` (`Jammy`), `LMDE 6` (`Bookworm`) | All | ❌ **Not Supported** | Inherits `Qt 6.4.2` / `Qt 6.2` *(future `LMDE 7` / `Mint 23` will be supported)* |
| **Pop!_OS / Zorin OS / elementary OS** | `Pop!_OS 22.04 / 24.04`, `Zorin 17`, `elementary 8` | All | ❌ **Not Supported** | Based on Ubuntu `22.04` / `24.04` (`Qt < 6.5`) |
| **RHEL / Rocky / AlmaLinux / CentOS Stream** | `8` & `9` | All | ❌ **Not Supported** | Enterprise repositories ship `Qt < 6.5` or omit `QtQuick.Effects` |
| **NixOS** | `24.05+` / `unstable` | `x86_64`, `aarch64` | ⚠️ **Source Only** | Manual CMake source build supported; no official Nix flake bundled |
| **Alpine Linux / Void (`musl`)** | All `musl` builds | All | ❌ **Not Supported** | Prebuilt packages target `glibc`; `musl` is untested |
| **32-bit Linux OSes** *(e.g. 32-bit Raspberry Pi OS)* | `i386`, `i686`, `armv7l` / `armhf` | 32-bit | ❌ **Not Supported** | 64-bit (`amd64` / `x86_64` and `arm64` / `aarch64`) only |
| **Windows / macOS / Android / iOS / `*BSD`** | All versions | All | ❌ **Not Supported** | Strictly Linux-native (`Remote` mode interoperates with standard `magic-wormhole` clients; incompatible with AirDrop / Quick Share / SHAREit) |

- **Non-Target Workloads:** Not intended for continuous two-way folder sync (`Syncthing`), unattended cron/server backups (`rsync`/`sftp`), multi-hundred-GB WAN transfers over public volunteer Wormhole relays, or IP-anonymous darknet sharing (`OnionShare`).

---

## 2. Installation Methods

### A. One-Command Universal Installer (`install.sh`)

```bash
git clone https://github.com/Aabidak/ZenDrop.git
cd ZenDrop

# Standard privacy-first install (background listener remains opt-in):
./install.sh

# Full desktop setup (enables ~15 MiB always-on background receiver + file-manager menus):
./install.sh --enable-background --integrate-fm

# Rootless user-space install into ~/.local:
./install.sh --user --from-source
```

### B. Direct Prebuilt Release Packages (`v1.1.0`)

Download your distribution's package and `SHA256SUMS` from [GitHub Releases (`v1.1.0`)](https://github.com/Aabidak/ZenDrop/releases/tag/v1.1.0):

- **Kali Linux Rolling (`amd64`):**
  ```bash
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop_1.1.0-1kali1_amd64.deb
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
  grep "zendrop_1.1.0-1kali1_amd64.deb" SHA256SUMS | sha256sum -c -
  sudo apt update && sudo apt install -y ./zendrop_1.1.0-1kali1_amd64.deb
  ```
- **Debian 13 (`amd64` / `arm64`):**
  ```bash
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop_1.1.0-1.deb13u1_amd64.deb
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
  grep "zendrop_1.1.0-1.deb13u1_amd64.deb" SHA256SUMS | sha256sum -c -
  sudo apt update && sudo apt install -y ./zendrop_1.1.0-1.deb13u1_amd64.deb
  ```
- **Ubuntu 26.04 LTS (`amd64`):**
  ```bash
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/SHA256SUMS
  grep "zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb" SHA256SUMS | sha256sum -c -
  sudo apt update && sudo apt install -y ./zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb
  ```
- **Arch Linux (`x86_64`):**
  ```bash
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop-1.1.0-1-x86_64.pkg.tar.zst
  sudo pacman -U zendrop-1.1.0-1-x86_64.pkg.tar.zst
  ```
- **Fedora (`x86_64`):**
  ```bash
  curl -fLO https://github.com/Aabidak/ZenDrop/releases/download/v1.1.0/zendrop-1.1.0-1.fc45.x86_64.rpm
  sudo dnf install -y ./zendrop-1.1.0-1.fc45.x86_64.rpm
  ```

---

## 3. First Launch, Always-On Background Service & File Manager Menus

### Standard First Launch
```bash
zendrop
```
- **Zero Post-Install Listeners by Default:** Installing a `.deb`, `.rpm`, or `.pkg.tar.zst` package starts **zero** daemons and opens **zero** ports until you complete first-launch onboarding (or pass `--enable-background` to `./install.sh`).
- **Desktop Launcher:** ZenDrop registers under `Network` / `FileTransfer` with the **Negative-Space Z** icon.

### Always-On Lightweight Background Receiver (`~15–21 MiB` PSS)
To receive incoming nearby files anytime via the top-center frosted-glass **Accept / Decline** banner without opening the ZenDrop window:

```bash
zendrop settings set onboardingCompleted true
zendrop settings set discoverable true
zendrop settings set backgroundReceiving true
zendrop settings set autoStart true

mkdir -p ~/.config/systemd/user
cp packaging/systemd/zendrop.service ~/.config/systemd/user/zendrop.service
systemctl --user daemon-reload
systemctl --user enable --now zendrop.service
```

### File-Manager Right-Click Integration (`"Share with ZenDrop"`)
```bash
# Enable across detected file managers (Thunar, Dolphin, Nautilus, Nemo, Caja, PCManFM, PCManFM-Qt, COSMIC Files, EFM):
zendrop integrate install --fm auto

# Inspect status:
zendrop integrate status
```

---

## 4. Firewall Configuration (Optional — Strict Local Firewalls)

- **Remote Internet Sharing** works out of the box with zero inbound port rules.
- **Nearby LAN Sharing** uses mDNS (`5353/udp`), ZenDrop LAN multicast (`41927/udp`), and a local TLS 1.3 TCP port. To bind a deterministic TCP port (e.g. `44550`):
  ```bash
  zendrop settings set listenPort 44550
  systemctl --user restart zendrop.service 2>/dev/null || true
  sudo ufw allow 5353/udp
  sudo ufw allow 41927/udp
  sudo ufw allow 44550/tcp
  ```

---

## 5. Upgrading ZenDrop

Upgrading via `./install.sh`, `apt`, `pacman`, or `dnf` updates binaries under `/usr/` (or `~/.local/`) while preserving:
- `~/.config/zendrop/settings.json`
- `~/.local/share/zendrop/identity/` (local ECDSA P-256 keys)
- `~/.local/share/zendrop/zendrop.sqlite` (trusted peers & transfer history)
- `~/Downloads/ZenDrop` (received files)

---

## 6. Reversible Uninstallation

### Automated Uninstall
```bash
# Stop background service, remove file-manager context menus, and remove binary/package:
./uninstall.sh

# Optional: also delete ~/.config/zendrop, ~/.local/share/zendrop, and ~/.cache/zendrop:
./uninstall.sh --purge-data
```

### Manual Package Removal
1. `zendrop integrate uninstall --fm all`
2. `systemctl --user disable --now zendrop.service 2>/dev/null || true`
3. Remove package:
   - **Debian / Kali / Ubuntu:** `sudo apt remove zendrop`
   - **Arch Linux:** `sudo pacman -Rns zendrop`
   - **Fedora:** `sudo dnf remove zendrop`
