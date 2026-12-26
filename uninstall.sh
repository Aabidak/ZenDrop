#!/usr/bin/env bash
# ==============================================================================
# ZenDrop v1.1.0 — Clean Reversible Uninstaller
# Repository: https://github.com/Aabidak/ZenDrop
# ==============================================================================
set -euo pipefail

PURGE_DATA=0
USER_MODE=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --purge-data) PURGE_DATA=1 ;;
    --user)       USER_MODE=1 ;;
    -h|--help)
      cat <<'EOF'
Usage: ./uninstall.sh [--user] [--purge-data]

  --user         Remove user-space installation from ~/.local
  --purge-data   Also delete ~/.config/zendrop, ~/.local/share/zendrop, and ~/.cache/zendrop
                 (Note: ~/Downloads/ZenDrop received files are NEVER deleted)
EOF
      exit 0
      ;;
    *) echo "[ERROR] Unknown flag: $1" >&2; exit 2 ;;
  esac
  shift
done

ZD_BIN="$(command -v zendrop || true)"
[[ -z "$ZD_BIN" && -x "$HOME/.local/bin/zendrop" ]] && ZD_BIN="$HOME/.local/bin/zendrop"

if command -v systemctl >/dev/null 2>&1; then
  systemctl --user disable --now zendrop.service 2>/dev/null || true
fi
rm -f "$HOME/.config/systemd/user/zendrop.service" \
      "$HOME/.config/autostart/io.github.zendrop.ZenDrop.desktop"
systemctl --user daemon-reload 2>/dev/null || true

if [[ -n "$ZD_BIN" && -x "$ZD_BIN" ]]; then
  "$ZD_BIN" integrate uninstall --fm all 2>/dev/null || true
fi

if [[ "$USER_MODE" -eq 1 ]]; then
  rm -f "$HOME/.local/bin/zendrop" \
        "$HOME/.local/share/applications/io.github.zendrop.ZenDrop.desktop" \
        "$HOME/.local/share/metainfo/io.github.zendrop.ZenDrop.metainfo.xml" \
        "$HOME/.local/share/man/man1/zendrop.1"
  rm -rf "$HOME/.local/lib/"*/zendrop "$HOME/.local/lib/zendrop" "$HOME/.local/share/zendrop/thunar"
  find "$HOME/.local/share/icons/hicolor" -name '*ZenDrop*' -o -name 'zendrop.*' 2>/dev/null | xargs -r rm -f
else
  if command -v dpkg >/dev/null 2>&1 && dpkg -s zendrop >/dev/null 2>&1; then
    sudo apt-get remove -y zendrop
  elif command -v pacman >/dev/null 2>&1 && pacman -Qi zendrop >/dev/null 2>&1; then
    sudo pacman -Rns --noconfirm zendrop
  elif command -v rpm >/dev/null 2>&1 && rpm -q zendrop >/dev/null 2>&1; then
    sudo dnf remove -y zendrop
  elif [[ -f /usr/bin/zendrop ]]; then
    sudo rm -f /usr/bin/zendrop \
               /usr/share/applications/io.github.zendrop.ZenDrop.desktop \
               /usr/share/metainfo/io.github.zendrop.ZenDrop.metainfo.xml \
               /usr/share/man/man1/zendrop.1 /usr/share/man/man1/zendrop.1.gz
    sudo rm -rf /usr/lib/*/zendrop /usr/lib/zendrop /usr/share/zendrop /usr/share/doc/zendrop
    sudo find /usr/share/icons/hicolor -name '*ZenDrop*' -o -name 'zendrop.*' 2>/dev/null | sudo xargs -r rm -f
  fi
fi

if [[ "$PURGE_DATA" -eq 1 ]]; then
  rm -rf "$HOME/.config/zendrop" "$HOME/.local/share/zendrop" "$HOME/.cache/zendrop"
  echo "[OK] Removed ZenDrop and purged local configuration/identity/history (~/Downloads/ZenDrop preserved)."
else
  echo "[OK] Removed ZenDrop. User received files (~/Downloads/ZenDrop) and local identity (~/.local/share/zendrop) were preserved."
fi
