#!/usr/bin/env bash
# ==============================================================================
# ZenDrop v1.1.0 — Universal Linux Installer (System & User-Space)
# Repository: https://github.com/Aabidak/ZenDrop
# License: Apache-2.0
# ==============================================================================
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VERSION="1.1.0"
RELEASE_BASE="https://github.com/Aabidak/ZenDrop/releases/download/v${VERSION}"

USER_MODE=0
FROM_SOURCE=0
ENABLE_BACKGROUND=0
INTEGRATE_FM=0
DRY_RUN=0
JOBS=2

usage() {
  cat <<'EOF'
ZenDrop v1.1.0 Universal Linux Installer

Usage:
  ./install.sh [options]

Options:
  --enable-background   Enable & start the ~15 MiB always-on background receiver
                        (zendrop.service + XDG autostart + LAN discoverability)
  --integrate-fm        Enable "Share with ZenDrop" right-click menus for installed
                        Linux file managers (Thunar, Dolphin, Nautilus, Nemo, etc.)
  --user                Install into ~/.local (no sudo required for binary install)
  --from-source         Compile directly from local C++20/Qt6 source via CMake
  --jobs <N>            Max parallel CMake compile workers (default: 2)
  --dry-run             Show planned actions without modifying the system
  -h, --help            Show this help text

Examples:
  ./install.sh                                      # Standard privacy-first install
  ./install.sh --enable-background --integrate-fm   # Full always-on desktop setup
  ./install.sh --user --from-source                 # Rootless ~/.local source build
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --enable-background) ENABLE_BACKGROUND=1 ;;
    --integrate-fm)      INTEGRATE_FM=1 ;;
    --user)              USER_MODE=1 ;;
    --from-source)       FROM_SOURCE=1 ;;
    --jobs)              shift; JOBS="${1:-2}" ;;
    --dry-run)           DRY_RUN=1 ;;
    -h|--help)           usage; exit 0 ;;
    *) echo "[ERROR] Unknown argument: $1" >&2; usage; exit 2 ;;
  esac
  shift
done

info() { printf '\033[1;34m[INFO]\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m[ OK ]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[WARN]\033[0m %s\n' "$*"; }
err()  { printf '\033[1;31m[ERR ]\033[0m %s\n' "$*" >&2; }

ARCH="$(uname -m)"
DISTRO_ID=""
DISTRO_LIKE=""
if [[ -r /etc/os-release ]]; then
  # shellcheck disable=SC1091
  . /etc/os-release
  DISTRO_ID="${ID:-}"
  DISTRO_LIKE="${ID_LIKE:-}"
fi

PREFIX="/usr"
if [[ "$USER_MODE" -eq 1 ]]; then
  PREFIX="$HOME/.local"
fi

if [[ "$DRY_RUN" -eq 1 ]]; then
  info "Dry-run summary:"
  echo "  Detected OS : ${DISTRO_ID:-unknown} (like: ${DISTRO_LIKE:-none}), arch: ${ARCH}"
  echo "  Install mode: $( [[ "$USER_MODE" -eq 1 ]] && echo "User-space ($PREFIX)" || echo "System ($PREFIX)" )"
  echo "  Build mode  : $( [[ "$FROM_SOURCE" -eq 1 ]] && echo "Compile from local source (-j${JOBS})" || echo "Prebuilt release package with CMake source fallback" )"
  echo "  Background  : $( [[ "$ENABLE_BACKGROUND" -eq 1 ]] && echo "Enable zendrop.service + XDG autostart + discoverability" || echo "Opt-in (not enabled by default)" )"
  echo "  File manager: $( [[ "$INTEGRATE_FM" -eq 1 ]] && echo "Enable 'Share with ZenDrop' context menus" || echo "Unchanged (run 'zendrop integrate install --fm auto' anytime)" )"
  exit 0
fi

install_build_deps() {
  if [[ "$USER_MODE" -eq 1 ]]; then
    warn "--user mode active: skipping sudo package-manager dependency installation."
    return 0
  fi
  if command -v apt-get >/dev/null 2>&1; then
    info "Installing Qt 6 & C++20 build/runtime dependencies via apt..."
    sudo apt-get update -qq
    sudo DEBIAN_FRONTEND=noninteractive apt-get install -y \
      build-essential cmake ninja-build pkgconf \
      qt6-base-dev qt6-base-dev-tools qt6-declarative-dev qt6-declarative-dev-tools \
      qt6-shadertools-dev qt6-svg-dev qt6-wayland \
      qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
      qml6-module-qtquick-window qml6-module-qtquick-dialogs qml6-module-qtquick-effects \
      libssl-dev libsqlite3-dev zlib1g-dev libx11-dev libxfixes-dev \
      libwayland-dev libwayland-bin avahi-utils
    sudo DEBIAN_FRONTEND=noninteractive apt-get install -y \
      liblayershellqtinterface6 libsodium26 2>/dev/null || \
      sudo DEBIAN_FRONTEND=noninteractive apt-get install -y libsodium23 2>/dev/null || true
  elif command -v pacman >/dev/null 2>&1; then
    info "Installing Qt 6 & C++20 build/runtime dependencies via pacman..."
    sudo pacman -S --needed --noconfirm \
      base-devel cmake ninja pkgconf \
      qt6-base qt6-declarative qt6-shadertools qt6-svg qt6-wayland \
      openssl sqlite zlib libx11 libxfixes wayland avahi libsodium hicolor-icon-theme
    sudo pacman -S --needed --noconfirm layer-shell-qt 2>/dev/null || true
  elif command -v dnf >/dev/null 2>&1; then
    info "Installing Qt 6 & C++20 build/runtime dependencies via dnf..."
    sudo dnf install -y \
      cmake ninja-build gcc-c++ pkgconfig \
      qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtshadertools-devel \
      qt6-qtsvg-devel qt6-qtwayland openssl-devel sqlite-devel zlib-devel \
      libX11-devel libXfixes-devel wayland-devel avahi-tools libsodium
    sudo dnf install -y layer-shell-qt 2>/dev/null || true
  else
    warn "Unrecognized package manager; ensure CMake >= 3.22, Qt >= 6.5, OpenSSL >= 3.0, SQLite3, zlib, X11, and Wayland dev headers are installed."
  fi
}

try_prebuilt_install() {
  [[ "$FROM_SOURCE" -eq 0 && "$USER_MODE" -eq 0 ]] || return 1
  command -v curl >/dev/null 2>&1 || return 1
  command -v sha256sum >/dev/null 2>&1 || return 1

  local pkg_file=""
  if [[ "$ARCH" == "x86_64" || "$ARCH" == "amd64" ]]; then
    if [[ "$DISTRO_ID" == "kali" ]] && command -v apt-get >/dev/null 2>&1; then
      pkg_file="zendrop_1.1.0-1kali1_amd64.deb"
    elif [[ "$DISTRO_ID" == "debian" ]] && command -v apt-get >/dev/null 2>&1; then
      pkg_file="zendrop_1.1.0-1.deb13u1_amd64.deb"
    elif [[ "$DISTRO_ID" == "ubuntu" ]] && command -v apt-get >/dev/null 2>&1; then
      pkg_file="zendrop_1.1.0-1ubuntu1.26.04.1_amd64.deb"
    elif command -v pacman >/dev/null 2>&1; then
      pkg_file="zendrop-1.1.0-1-x86_64.pkg.tar.zst"
    elif command -v dnf >/dev/null 2>&1; then
      pkg_file="zendrop-1.1.0-1.fc45.x86_64.rpm"
    fi
  elif [[ "$ARCH" == "aarch64" || "$ARCH" == "arm64" ]]; then
    if command -v apt-get >/dev/null 2>&1; then
      pkg_file="zendrop_1.1.0-1.deb13u1_arm64.deb"
    fi
  fi

  [[ -n "$pkg_file" ]] || return 1

  local stage
  stage="$(mktemp -d "${TMPDIR:-/var/tmp}/zendrop-pkg.XXXXXX")"
  info "Attempting verified native package download: ${pkg_file}..."
  if ! curl -fsSL "${RELEASE_BASE}/SHA256SUMS" -o "${stage}/SHA256SUMS" 2>/dev/null || \
     ! curl -fsSL "${RELEASE_BASE}/${pkg_file}" -o "${stage}/${pkg_file}" 2>/dev/null; then
    rm -rf "$stage"
    return 1
  fi

  if ! (cd "$stage" && grep "  ${pkg_file}\$" SHA256SUMS | sha256sum -c - >/dev/null 2>&1); then
    warn "SHA-256 verification did not match for ${pkg_file}; falling back to local source build."
    rm -rf "$stage"
    return 1
  fi

  local rc=0
  if [[ "$pkg_file" == *.deb ]]; then
    sudo apt-get update -qq || true
    sudo DEBIAN_FRONTEND=noninteractive apt-get install --reinstall -y "${stage}/${pkg_file}" || rc=$?
  elif [[ "$pkg_file" == *.pkg.tar.zst ]]; then
    sudo pacman -U --noconfirm "${stage}/${pkg_file}" || rc=$?
  elif [[ "$pkg_file" == *.rpm ]]; then
    sudo dnf reinstall -y "${stage}/${pkg_file}" 2>/dev/null || sudo dnf install -y "${stage}/${pkg_file}" || rc=$?
  fi
  rm -rf "$stage"

  if [[ "$rc" -eq 0 ]] && /usr/bin/zendrop --version >/dev/null 2>&1; then
    ok "Installed verified prebuilt package (${pkg_file})"
    return 0
  fi

  warn "Prebuilt package ABI differed from local system Qt libraries; building natively from source..."
  return 1
}

build_and_install_from_source() {
  install_build_deps
  local bdir="${TMPDIR:-/var/tmp}/zendrop-cmake-build-$$"
  info "Configuring ZenDrop v${VERSION} (Release, prefix=${PREFIX})..."
  cmake -S "$REPO_DIR" -B "$bdir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX"
  info "Compiling ZenDrop (-j${JOBS})..."
  cmake --build "$bdir" -j "$JOBS"
  info "Running CTest verification suite..."
  ctest --test-dir "$bdir" --output-on-failure
  if [[ "$USER_MODE" -eq 1 ]]; then
    cmake --install "$bdir"
    if [[ -f "$HOME/.local/share/applications/io.github.zendrop.ZenDrop.desktop" ]]; then
      sed -i "s|^Exec=zendrop|Exec=$HOME/.local/bin/zendrop|g" \
        "$HOME/.local/share/applications/io.github.zendrop.ZenDrop.desktop"
    fi
  else
    sudo cmake --install "$bdir"
  fi
  rm -rf "$bdir"
  ok "Compiled, tested, and installed ZenDrop into ${PREFIX}"
}

if ! try_prebuilt_install; then
  build_and_install_from_source
fi

ZD_BIN="${PREFIX}/bin/zendrop"
if [[ ! -x "$ZD_BIN" ]]; then
  ZD_BIN="$(command -v zendrop || true)"
fi

if [[ -z "$ZD_BIN" || ! -x "$ZD_BIN" ]]; then
  err "ZenDrop binary not found after installation."
  exit 1
fi

# Install systemd --user unit template (not started unless --enable-background is passed)
mkdir -p "$HOME/.config/systemd/user" "$HOME/Downloads/ZenDrop"
if [[ -f "$REPO_DIR/packaging/systemd/zendrop.service" ]]; then
  cp -a "$REPO_DIR/packaging/systemd/zendrop.service" "$HOME/.config/systemd/user/zendrop.service"
fi

if [[ "$INTEGRATE_FM" -eq 1 ]]; then
  info "Enabling 'Share with ZenDrop' file-manager context menus..."
  "$ZD_BIN" integrate install --fm auto || true
fi

if [[ "$ENABLE_BACKGROUND" -eq 1 ]]; then
  info "Configuring always-on ~15 MiB background receiver & LAN discoverability..."
  "$ZD_BIN" settings set onboardingCompleted true
  "$ZD_BIN" settings set zendropEnabled true
  "$ZD_BIN" settings set allowIncomingRequests true
  "$ZD_BIN" settings set discoverable true
  "$ZD_BIN" settings set backgroundReceiving true
  "$ZD_BIN" settings set autoStart true

  mkdir -p "$HOME/.config/autostart"
  cat > "$HOME/.config/autostart/io.github.zendrop.ZenDrop.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=ZenDrop
Comment=ZenDrop Nearby File Sharing (Lightweight Background Receiver)
Exec=${ZD_BIN} --background
Icon=io.github.zendrop.ZenDrop
Terminal=false
X-GNOME-Autostart-enabled=true
EOF

  if command -v systemctl >/dev/null 2>&1 && systemctl --user daemon-reload 2>/dev/null; then
    systemctl --user enable --now zendrop.service 2>/dev/null || true
    ok "zendrop.service enabled and running in background"
  else
    info "XDG autostart configured (~/.config/autostart/io.github.zendrop.ZenDrop.desktop) for next login."
  fi
fi

echo ""
ok "ZenDrop $( "$ZD_BIN" --version ) is ready!"
echo "  Launch GUI        : zendrop"
echo "  Check Status      : zendrop status"
echo "  File Manager Menu : zendrop integrate install --fm auto"
echo "  Always-On Service : systemctl --user enable --now zendrop.service"
