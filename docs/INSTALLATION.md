# ZenDrop Installation, Setup, Lifecycle & Uninstallation Guide

## 1. Supported Linux Distributions & Minimum Versions

| Distribution | Tested Release | Architectures | Minimum Qt / OpenSSL | Package Format | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Kali Linux** | Rolling (`2026.4`) | `amd64`, `arm64` | Qt `6.11.2`, OpenSSL `3.6.5` | Native `.deb` (`1.1.0-1kali1`) | Verified |
| **Debian Stable** | `13` (`trixie`) | `amd64`, `arm64` | Qt `6.8.2`, OpenSSL `3.5.10` | Native `.deb` (`1.1.0-1~deb13u1`) | Verified |
| **Ubuntu LTS** | `26.04.1 LTS` (`resolute`) | `amd64`, `arm64` | Qt `6.10.2`, OpenSSL `3.5.5` | Native `.deb` (`1.1.0-1ubuntu1~26.04.1`) | Verified |
| **Arch Linux** | Rolling | `x86_64` (`aarch64` spec) | Qt `6.12.1`, OpenSSL `4.1.1` | `PKGBUILD` / `.pkg.tar.zst` | Verified |
| **Fedora Linux** | `42` & `45` | `x86_64` (`aarch64` spec) | Qt `6.8–6.12`, OpenSSL `3.2–4.0` | Native `.rpm` (`1.1.0-1.fc*`) | Verified |

> **Minimum Baseline (`Qt >= 6.5`):** ZenDrop requires `Qt >= 6.5` (for `QtQuick.Effects` `MultiEffect` and `QStyleHints::colorScheme`) and `OpenSSL >= 3.0`.

### Not Suitable / Unsupported Environments
- **Non-Linux OSes:** Windows, macOS, Android, iOS, and `*BSD` are not supported natively (`Nearby` TLS 1.3 LAN is Linux-to-Linux; non-Linux peers can only interoperate via standard **Magic Wormhole** clients in `Remote` mode). Not compatible with Apple AirDrop, Android Quick Share, or Windows Nearby Sharing.
- **Older Linux Releases Below `Qt 6.5`:** Debian 12 (`bookworm`, Qt 6.4), Ubuntu 24.04 LTS (`noble`, Qt 6.4), Ubuntu 22.04 LTS (`jammy`), Linux Mint 21/22, and RHEL / Rocky / AlmaLinux 8 & 9 are **not suitable** — do not mix unstable repositories onto older LTS installations.
- **32-bit Architectures:** `i386` and `armv7l` / `armhf` are unsupported (`amd64` / `x86_64` and `arm64` / `aarch64` only).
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
