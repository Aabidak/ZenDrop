# Third-Party Notices, Dependency Inventory & Project Name Review

## 1. Runtime & Build Dependency Licence Inventory

ZenDrop dynamically links against standard distribution system libraries and embeds **zero** vendored proprietary code, **zero** cloud analytics SDKs, and **zero** telemetry collectors.

| Component | Minimum Supported | Tested Versions (`Kali` / `Debian 13` / `Ubuntu 26.04` / `Arch` / `Fedora 45`) | Usage in ZenDrop | Verified SPDX Licence | Linking Model |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Qt 6** (`Core`, `Gui`, `Widgets`, `Qml`, `Quick`, `QuickControls2`, `Network`, `DBus`, `Svg`, `Wayland`) | `>= 6.5` | `6.11.2` / `6.8.2` / `6.10.2` / `6.12.1` / `6.12.1` | Native GUI, Qt Quick RHI scene graph, D-Bus, networking, SVG, Wayland QPA | `LGPL-3.0-only OR GPL-3.0-only` | Dynamic (`.so`) |
| **OpenSSL** (`libssl`, `libcrypto`) | `>= 3.0` | `3.6.5` / `3.5.10` / `3.5.5` / `4.1.1` / `4.0.4` | TLS 1.3 mutual authentication, ECDSA P-256, X.509v3, RFC 8446 SAS, HKDF, EVP SHA-256 | `Apache-2.0` | Dynamic (`.so`) |
| **SQLite 3** (`libsqlite3`) | `>= 3.38` | `3.54.1` / `3.46.1` / `3.46.1` / `3.55.0` / `3.54.1` | Local trusted-device SPKI pin database & transfer history (`WAL` mode) | `blessing` (Public Domain) | Dynamic (`.so`) |
| **zlib** (`libz` / `zlib-ng-compat`) | `>= 1.2.11` | `1.3.2` / `1.3.1` / `1.3.1` / `1.4` / `2.3.3-compat` | Deflate stream framing for multi-file/directory remote bundles | `Zlib` | Dynamic (`.so`) |
| **Wayland Client** (`libwayland-client`) | `>= 1.20` | `1.23–1.26` | Live `wl_registry` protocol probe & event-scoped `zwlr_screencopy_manager_v1` snapshot | `MIT` | Dynamic (`.so`) |
| **wlr-screencopy protocol XML** | `v1` | Bundled `protocols/wlr-screencopy-unstable-v1.xml` | Build-time `wayland-scanner` client header/code generation | `MIT` (`Expat`) | Build-time XML |
| **libX11 & libXfixes** | `>= 1.7` / `>= 6.0` | `1.8.13–1.8.14` / `6.0.0–6.0.2` | X11 compositing/EWMH detection, root snapshot & click-through input region | `MIT` | Dynamic (`.so`) |
| **LayerShellQt** (`libLayerShellQtInterface.so.6`) | `>= 6.0` (Optional) | `6.3.4–6.8.4` | Wayland `zwlr_layer_shell_v1` top-center overlay surface attachment | `LGPL-3.0-or-later` | Optional runtime `dlopen` |
| **libsodium** (`libsodium.so.23..28`) | `>= 1.0.18` (Optional) | `1.0.18–1.0.23` | Lazy Ed25519 subgroup math (`SPAKE2`) & `XSalsa20-Poly1305` SecretBox for Remote mode | `ISC` | Optional runtime `dlopen` |
| **Avahi CLI Utilities** (`avahi-utils` / `avahi`) | `>= 0.8` (Optional) | `0.8–0.9` | Optional mDNS / DNS-SD (`_zendrop._tcp`) peer discovery (UDP multicast fallback built in) | `LGPL-2.1-or-later` | Optional subprocess |
| **Qt Shader Baker** (`qsb`) | `>= 6.5` (Build-only) | `6.8.2–6.12.1` | Build-time GLSL-to-QSB compilation (`fluid_wave.frag`, `gaussian_blur.frag`) | `GPL-3.0-only WITH Qt-GPL-exception-1.0` | Build-time compiler |

### Magic Wormhole Protocol & Relay Fair-Use Notice
ZenDrop's optional **Remote Sharing** mode implements an independent C++20 client (`src/core/WormholeEngine.{h,cpp}`) interoperable with the open **Magic Wormhole** specification (Brian Warner and contributors, MIT License; public-domain PGP Word List). Public community relays (`relay.magic-wormhole.io`, `transit.magic-wormhole.io`) are community-run with no guarantee of unlimited bandwidth or uptime; ZenDrop loads the remote engine strictly on explicit user action (`0` idle sockets) and supports self-hosted mailbox and transit relays.

---

## 2. Project Name, Namespace & Brand Conflict Review (`ZenDrop` / `Zendrop`)

Per Stage 7 Section 12, a multi-channel audit of package archives, open-source repositories, application IDs, and commercial brands was conducted:

1. **Linux Distribution Package Namespaces (`CLEAR` at Audit Time):**
   - **Debian Stable (`trixie`) / Unstable & Kali Linux Rolling:** No package named `zendrop` exists in Debian `main`/`contrib`/`non-free` or Kali repositories.
   - **Ubuntu 26.04 LTS (`resolute`) / 24.04 LTS (`noble`):** No package named `zendrop` exists in official Ubuntu archives.
   - **Arch Linux Official Repos & AUR:** No official package or AUR package named `zendrop` was found at audit time.
   - **Fedora Linux (`dnf` / Pagure) & Flathub:** No RPM package `zendrop` or Flatpak ID `io.github.zendrop.ZenDrop` was found.
2. **GitHub & Open-Source Ecosystem (`LOW TECHNICAL COLLISION, MODERATE DISCOVERABILITY OVERLAP`):**
   - Existing GitHub mentions of `zendrop` predominantly reference e-commerce dropshipping lists or small integration libraries (e.g., `zendrop/laravel-jwt`), plus unrelated differently spelled tools (`OpenDrop`, `Snapdrop`, `PairDrop`, `Zendro`).
   - Application ID `io.github.zendrop.ZenDrop` must match the actual GitHub user/organization controlled by the project owner prior to Flathub or AppStream publication (e.g., `io.github.<owner>.ZenDrop`).
3. **Commercial Brand & Trademark Overlap (`MEANINGFUL COMMERCIAL BRAND EXISTS IN E-COMMERCE SAAS`):**
   - **Zendrop (`https://zendrop.com` — Zendrop LLC):** Prominent commercial e-commerce dropshipping, supplier fulfillment, and Shopify integration SaaS platform operating globally under the name **"Zendrop"** (including third-party desktop web-wrappers listed on WebCatalog).
   - **Mobile Apps:** Unrelated consumer mobile wellness/game listings have also used "ZenDrop".
   - **Important Legal Disclaimer:** Even though e-commerce order fulfillment (typically Nice Classes 35 / 42) differs from free open-source local-network Linux file-transfer software (Nice Class 9), search engine discoverability for `"Zendrop"` is heavily dominated by `zendrop.com`, and **this engineering review does NOT constitute legal counsel or formal trademark clearance**.
4. **Candidate Alternative Names (Presented for Operator Decision — No Automatic Rename Applied):**
   Per project rules, **ZenDrop's current name, Negative-Space `Z` logo, package name, and UI have been preserved intact**. If the project owner wishes to eliminate search-engine overlap with `zendrop.com` prior to Stage 8 public launch or Debian/Kali ITP filing, five clear Linux-native candidates with clean package namespaces are prepared for consideration:
   - **`VelaDrop`** (`veladrop`) — crisp nautical/optical wave identity, zero Debian/Kali/Arch/Fedora package collision.
   - **`KestrelDrop`** (`kestreldrop`) — fast, security-oriented Linux utility identity, clean distro & SaaS search namespace.
   - **`Meniscus`** / **`MeniscusDrop`** (`meniscus-share` / `meniscusdrop`) — directly tied to ZenDrop's physical water-meniscus refraction wave and Negative-Space `Z` geometry.
   - **`LumenShare`** (`lumenshare`) — emphasizes optical glass refraction and peer-to-peer clarity without `"Drop"` overlap.
   - **`ZephDrop`** (`zephdrop`) — preserves the existing Negative-Space **`Z`** monogram icon without alteration while disambiguating completely from `zendrop.com`.

---

## 3. Verbatim Bundled File Notices (`MIT` / `Expat` & `CC0-1.0`)

### A. `protocols/wlr-screencopy-unstable-v1.xml` (`MIT` / `Expat`)
```text
Copyright © 2018 Simon Ser
Copyright © 2019 Andri Yngvason

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

### B. `assets/metainfo/io.github.zendrop.ZenDrop.metainfo.xml` (`CC0-1.0`)
Dedicated to the public domain under Creative Commons Zero v1.0 Universal (`CC0-1.0`) per Freedesktop AppStream specification policy.
