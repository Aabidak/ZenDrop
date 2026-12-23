# Building & Packaging ZenDrop v1.0

## 1. Build Dependencies (Kali Linux / Debian / Ubuntu)

All required libraries are standard distribution packages:

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
    qt6-base-dev qt6-declarative-dev qt6-shadertools-dev qt6-svg-dev \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
    qml6-module-qtquick-window qml6-module-qtquick-dialogs \
    libssl-dev libsqlite3-dev libx11-dev libxfixes-dev \
    avahi-utils fakeroot dpkg-dev
```

*(Optional on Wayland/Hyprland)*: `liblayershellqtinterface6` (`layer-shell-qt`) is loaded dynamically at runtime via `dlopen` when present, enabling native `zwlr_layer_shell_v1` full-display overlays without making Wayland libraries a hard dependency on X11/XFCE systems.

## 2. Reproducible Release Build & Test Execution

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

# Run automated unit, crypto, SafeFs, fuzz, and dual-engine TLS 1.3 mTLS integration suite
ctest --test-dir build --output-on-failure -V
```

## 3. Building the Native `.deb` Package, Source Archive, Checksums & SBOM

Run the non-root reproducible packaging script:

```bash
./packaging/build_deb.sh
```

This produces under `dist/`:
- `zendrop_1.0.0_amd64.deb` — Native Debian/Kali binary package (zero root pre/postinst scripts, zero repository/service modifications, includes full `hicolor` SVG + 16–512 px PNG icon suite and AppStream `io.github.zendrop.ZenDrop.metainfo.xml`).
- `zendrop-1.0.0-src.tar.gz` — Deterministic source release tarball.
- `zendrop-1.0.0.spdx.json` — SPDX 2.3 Software Bill of Materials (SBOM).
- `SHA256SUMS` — Cryptographic installation checksums.

*(AppImage Note)*: To produce an optional portable AppImage on distributions with `linuxdeploy` + `linuxdeploy-plugin-qt` + `appimagetool` installed, stage `cmake --install build --prefix AppDir/usr` and run `QML_SOURCES_PATHS=src/qml linuxdeploy --appdir AppDir --plugin qt --output appimage`. On Kali/Debian/Ubuntu workstations, the native `.deb` package is recommended as it shares system-patched OpenSSL 3 and Wayland/Mesa drivers cleanly without bundling duplicate shared libraries.

## 4. Clean Installation & Complete Reversible Uninstall

```bash
# Install .deb package
sudo apt install ./dist/zendrop_1.0.0_amd64.deb

# Optional user-level Thunar context-menu integration
/usr/share/zendrop/thunar/install-thunar-action.sh

# Complete reversible removal
/usr/share/zendrop/thunar/uninstall-thunar-action.sh
sudo apt remove zendrop
# Optional: remove local user identity, trust DB, and settings
rm -rf ~/.config/zendrop ~/.local/share/zendrop ~/.cache/zendrop
```
