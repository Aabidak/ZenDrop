# ZenDrop Installation, Lifecycle & Uninstallation Guide

## 1. Supported Linux Distributions & Minimum Versions

| Distribution | Tested Release | Architectures | Minimum Qt / OpenSSL | Package Format | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Kali Linux** | Rolling (`2026.4`) | `amd64`, `arm64` | Qt `6.11.2`, OpenSSL `3.6.5` | Native `.deb` (`1.1.0-1kali1`) | Verified |
| **Debian Stable** | `13` (`trixie`) | `amd64`, `arm64` | Qt `6.8.2`, OpenSSL `3.5.10` | Native `.deb` (`1.1.0-1~deb13u1`) | Verified |
| **Ubuntu LTS** | `26.04.1 LTS` (`resolute`) | `amd64`, `arm64` | Qt `6.10.2`, OpenSSL `3.5.5` | Native `.deb` (`1.1.0-1ubuntu1~26.04.1`) | Verified |
| **Arch Linux** | Rolling | `x86_64` (`aarch64` spec) | Qt `6.12.1`, OpenSSL `4.1.1` | `PKGBUILD` / `.pkg.tar.zst` | Verified |
| **Fedora Linux** | `42` & `45` | `x86_64` (`aarch64` spec) | Qt `6.8–6.12`, OpenSSL `3.2–4.0` | Native `.rpm` (`1.1.0-1.fc*`) | Verified |

> **Minimum Release Note (`Qt >= 6.5`):** ZenDrop requires `Qt >= 6.5` (for `QtQuick.Effects` `MultiEffect` and `QStyleHints::colorScheme`) and `OpenSSL >= 3.0`. Legacy releases shipping Qt 6.4 (such as Debian 12 `bookworm` or Ubuntu 24.04 `noble`) are below the minimum Qt 6.5 baseline; do not mix unstable or cross-distro repositories onto those systems.

---

## 2. Standard Installation Experience

### A. Debian, Kali Linux & Ubuntu LTS (Signed APT Repository)

Once an authorized ZenDrop APT repository is configured with a repository-scoped `Signed-By` keyring (never global `apt-key`):

```bash
# 1. Install the repository signing keyring package (or place the public .gpg key in /usr/share/keyrings/)
sudo install -d -m 0755 /usr/share/keyrings
sudo cp zendrop-archive-keyring.gpg /usr/share/keyrings/zendrop-archive-keyring.gpg
sudo chmod 0644 /usr/share/keyrings/zendrop-archive-keyring.gpg

# 2. Add a repository-scoped DEB822 source definition (replace SUITE with kali-rolling, trixie, or resolute)
sudo tee /etc/apt/sources.list.d/zendrop.sources >/dev/null <<'EOF'
Types: deb
URIs: https://apt.example.invalid/zendrop
Suites: trixie
Components: main
Architectures: amd64 arm64
Signed-By: /usr/share/keyrings/zendrop-archive-keyring.gpg
EOF

# 3. Update package index and install ZenDrop
sudo apt update
sudo apt install zendrop
```

### B. Direct Local `.deb` Installation

```bash
sha256sum -c SHA256SUMS
sudo apt install ./zendrop_1.1.0-1_amd64.deb
```

### C. Arch Linux (`makepkg` / Pacman)

```bash
cd packaging/arch
makepkg -si
```

### D. Fedora Linux (`dnf` / RPM)

```bash
sudo dnf install ./zendrop-1.1.0-1.fc45.x86_64.rpm
```

---

## 3. First Launch & Privacy-First Lifecycle

After installation:

```bash
zendrop
```

- **Zero Post-Install Listeners or Daemons:** Installing the `zendrop` package starts **zero** systemd services, registers **zero** autostart entries, and opens **zero** network sockets.
- **Accessible First-Launch Onboarding:** Launching `zendrop` for the first time opens the keyboard- and screen-reader-accessible onboarding screen (`Device display name`, `Device icon`, `Received files folder`, opt-in `Make this device discoverable`, and `Liquid-glass connection animation`). No TCP or UDP network listener is opened until you click **Start Using ZenDrop** (or explicitly run `zendrop receive`).
- **Desktop Menu Discovery:** ZenDrop appears immediately in standard XDG application launchers (`Network` / `FileTransfer`) with the **Negative-Space Z** icon.
- **Optional File Manager Context Menus (`"Share with ZenDrop"`):**
  ```bash
  # Enable for all detected file managers on your system:
  zendrop integrate install --fm auto

  # Check status across all 9 supported file managers:
  zendrop integrate status
  ```
- **Background Receiving & Autostart (Strictly Opt-In):**
  - By default (`backgroundReceiving = false`), closing the ZenDrop window exits completely (`0` resident processes, `0` RAM).
  - Enabling **Background Receiving** in Settings keeps a lightweight `~20–28 MiB` PSS listener running (zero QML loaded while closed).
  - Enabling **Launch at Login** creates `~/.config/autostart/io.github.zendrop.ZenDrop.desktop` (`zendrop --background`).

---

## 4. Upgrading ZenDrop

Upgrading via `sudo apt upgrade`, `sudo pacman -U`, or `sudo dnf upgrade`:

- Replaces only package-managed system files under `/usr/`.
- **Preserves** all user settings (`~/.config/zendrop/settings.json`), local ECDSA P-256 identity keys (`~/.local/share/zendrop/identity/`), pinned trusted devices & transfer history (`~/.local/share/zendrop/zendrop.sqlite`, migrating SQLite schema versions idempotently), and custom user file-manager actions.

---

## 5. Reversible Uninstallation

### Step 1 (Optional): Remove User File-Manager Context Menus

```bash
zendrop integrate uninstall --fm all
```
*(Removes only the `"Share with ZenDrop"` entry while preserving all unrelated custom actions in Thunar `uca.xml`, COSMIC Files `context_actions`, Dolphin, Nautilus, Caja, Nemo, PCManFM, PCManFM-Qt, and EFM.)*

### Step 2: Remove the System Package

- **Debian / Kali / Ubuntu:** `sudo apt remove zendrop` (or `sudo apt purge zendrop`)
- **Arch Linux:** `sudo pacman -Rns zendrop`
- **Fedora Linux:** `sudo dnf remove zendrop`

Per Linux packaging policy, removing or purging the system package **never deletes user home-directory data** or received files (`~/Downloads/ZenDrop`).

### Step 3 (Optional): Delete Local User Identity, Settings & History

Only run this if you permanently want to erase your local cryptographic identity, pinned peers, and transfer history:

```bash
rm -rf ~/.config/zendrop \
       ~/.local/share/zendrop \
       ~/.cache/zendrop \
       ~/.config/autostart/io.github.zendrop.ZenDrop.desktop
```
