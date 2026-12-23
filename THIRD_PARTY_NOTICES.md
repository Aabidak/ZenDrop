# Third-Party Notices, Dependency Inventory & Branding Review

## 1. Runtime & Build Dependency Licence Inventory

ZenDrop dynamically links against standard Debian / Kali Linux system libraries and embeds **zero** vendored proprietary code, **zero** cloud SDKs, and **zero** telemetry collectors. All system licences were verified against `/usr/share/doc/<pkg>/copyright` on the build host.

| Component | Host Package / Version | Usage in ZenDrop | Verified SPDX Licence | Linking Model |
| :--- | :--- | :--- | :--- | :--- |
| **Qt 6** (`Core`, `Gui`, `Widgets`, `Qml`, `Quick`, `QuickControls2`, `Network`, `DBus`, `Svg`) | `6.11.2` (`libqt6*`) | Native desktop GUI, Qt Quick RHI scene graph, D-Bus, networking, SVG | `LGPL-3.0-only OR GPL-3.0-only` | Dynamic (`.so`) |
| **OpenSSL 3** (`libssl`, `libcrypto`) | `3.6.5` (`libssl3t64`) | TLS 1.3 mutual authentication, ECDSA P-256, X.509v3, RFC 8446 SAS exporter, EVP SHA-256 | `Apache-2.0` | Dynamic (`.so`) |
| **SQLite 3** (`libsqlite3`) | `3.54.1` (`libsqlite3-0`) | Local trusted-device SPKI pin database & transfer history (`WAL` mode) | `blessing` (Public Domain) | Dynamic (`.so`) |
| **Wayland Client** (`libwayland-client`) | `1.24.x` (`libwayland-client0`) | Event-scoped `zwlr_screencopy_manager_v1` single-frame desktop refraction snapshot | `MIT` | Dynamic (`.so`) |
| **wlr-screencopy protocol XML** | `wlr-protocols` | Wayland client header generation via `wayland-scanner` | `MIT` | Build-time XML |
| **libX11 & libXfixes** | `1.8.14` (`libx11-6`, `libxfixes3`) | X11 compositing detection (`_NET_WM_CM_S0`), root snapshot & input shape region | `MIT` | Dynamic (`.so`) |
| **LayerShellQt** (`libLayerShellQtInterface.so.6`) | `6.x` (`liblayershellqtinterface6`) | Wayland `zwlr_layer_shell_v1` overlay surface attachment | `LGPL-3.0-or-later` | Optional runtime `dlopen` |
| **Avahi CLI Utilities** (`avahi-publish-service`, `avahi-browse`) | `0.8` (`avahi-utils`) | Optional mDNS / DNS-SD (`_zendrop._tcp`) peer discovery | `LGPL-2.1-or-later` | Optional subprocess |
| **Qt Shader Baker** (`qsb`) | `6.11.2` (`qt6-shadertools-dev`) | Build-time GLSL-to-QSB compilation (`fluid_wave.frag`, `gaussian_blur.frag`) | `GPL-3.0-only WITH Qt-GPL-exception-1.0` | Build-time compiler |

### Licence Compatibility Assessment

ZenDrop's own source code, protocol specification, pure-C++ QR SVG encoder (`QrSvg.cpp`), GLSL shaders (`shaders/fluid_wave.frag`, `shaders/gaussian_blur.frag`), QML user interface, and original **Meniscus Drop** vector icon suite (`assets/icons/`, `assets/branding/`) are original works licensed under **Apache-2.0**, which is compatible with dynamic linking against `LGPL-3.0` (Qt 6, LayerShellQt), `Apache-2.0` (OpenSSL 3), `MIT` (Wayland client, X11, Xfixes), and Public Domain (`SQLite 3`).

---

## 2. Pre-Publication Name, Repository & Trademark Audit

An investigation of existing software products, open-source repositories, and commercial brand usage for **"ZenDrop"** (`io.github.zendrop.ZenDrop`, Debian package `zendrop`) identified:

1. **Linux Distribution & Open-Source File-Sharing Namespace:**
   - No official Debian, Kali Linux, Ubuntu, Arch Linux, Fedora, or Flathub nearby file-sharing desktop package named `zendrop` was found at audit time.
2. **Existing Unrelated Commercial & Repository Usage Identified:**
   - **Zendrop (`zendrop.com`):** Active commercial e-commerce order-fulfillment and dropshipping SaaS platform operating under the brand name "Zendrop" (along with related integration packages on GitHub/Packagist such as `zendrop/laravel-jwt`).
   - **Mobile Apps / Similarly Named Projects:** Unrelated mobile digital-wellbeing software ("ZenDrop") and an unrelated GraphQL data-warehouse framework ("Zendro").
3. **Publication Condition & Guidance:**
   - `ZenDrop` is retained as the working product identity per project specification. Before public commercial distribution, Flathub publication, or Debian/Kali main archive submission, the project owner should either obtain formal Nice Class 9 trademark clearance or adopt a disambiguated project/package qualifier if desired.
   - **Non-Affiliation:** ZenDrop claims no endorsement by or affiliation with Kali Linux, Offensive Security, Apple Inc., SHAREit, Zendrop LLC (`zendrop.com`), or any third party. Zero proprietary Apple or SHAREit code, artwork, icons, or shaders are used.
