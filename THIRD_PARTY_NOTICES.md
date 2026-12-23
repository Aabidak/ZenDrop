# Third-Party Notices, Dependency Inventory & Branding Review

## Runtime & Build Dependency Inventory

ZenDrop dynamically links against standard distribution-packaged libraries and uses zero vendored proprietary code or telemetry SDKs.

| Component | Usage | License (SPDX) | Linking |
| :--- | :--- | :--- | :--- |
| **Qt 6** (`Core`, `Gui`, `Widgets`, `Qml`, `Quick`, `QuickControls2`, `Network`, `DBus`, `Svg`) | Native GUI, QML scene graph, networking, D-Bus, SVG | `LGPL-3.0-only OR GPL-3.0-only` | Dynamic (`.so`) |
| **OpenSSL 3.x** (`libssl`, `libcrypto`) | TLS 1.3 mTLS, ECDSA P-256, X.509v3, RFC 8446 exporter, SHA-256 | `Apache-2.0` | Dynamic (`.so`) |
| **SQLite 3** (`libsqlite3`) | Local trusted-device pin store & transfer history | `blessing` (Public Domain) | Dynamic (`.so`) |
| **libX11 & libXfixes** | X11 composited detection (`_NET_WM_CM_S0`) and input-shape click-through | `MIT` | Dynamic (`.so`) |
| **LayerShellQt** (`libLayerShellQtInterface.so.6`) | Optional Wayland `zwlr_layer_shell_v1` overlay surface | `LGPL-3.0-or-later` | Optional runtime `dlopen` |
| **Avahi CLI tools** (`avahi-publish-service`, `avahi-browse`) | Optional mDNS/DNS-SD peer discovery | `LGPL-2.1-or-later` | External subprocess (optional) |
| **Qt Shader Baker** (`qsb`) | Build-time GLSL shader compilation (`shaders/fluid_wave.frag`) | `GPL-3.0-only WITH Qt-GPL-exception-1.0` | Build-time tool only |

### License Compatibility Assessment

ZenDrop's own source code and original assets (SVG logo, GLSL fragment shader, QML views, C++20 engine, pure-C++ QR encoder) are licensed under **Apache-2.0**, which is compatible with dynamic linking against LGPL-3.0 (Qt 6, LayerShellQt), Apache-2.0 (OpenSSL 3), MIT (X11/XFixes), and Public Domain (SQLite 3).

---

## Pre-Launch Branding & Trademark Investigation

A pre-release web and Linux package namespace audit was conducted for the name **"ZenDrop"** (`io.github.zendrop.ZenDrop`, package `zendrop`):

1. **Linux Ecosystem Check:** No existing official Debian, Kali Linux, Ubuntu, Arch AUR, Flatpak/Flathub, or Snap nearby file-sharing package named `zendrop` was found at audit time.
2. **Existing Third-Party Commercial / Mobile Trademarks Identified:**
   - **Zendrop (`zendrop.com`):** Active commercial e-commerce / dropshipping platform holding brand presence under "Zendrop".
   - **ZenDrop (Android / Google Play):** Existing mobile digital-wellbeing / screen-time app using the name "ZenDrop".
3. **Recommendation Prior to Public Launch:** While the software categories differ (Linux LAN file transfer vs. e-commerce dropshipping and mobile screen-time), maintainers should perform a formal trademark clearance check (USPTO / EUIPO / WIPO Nice Class 9) or consider a distinct Linux-specific namespace/qualifier before wide commercial or app-store distribution.
4. **Non-Affiliation:** ZenDrop is an independent open-source project and claims no affiliation with or endorsement by Kali Linux, Apple, SHAREit, Zendrop LLC, or any other third party. All artwork, icons, UI layouts, and procedural GPU shaders in this repository are 100% original creations.
