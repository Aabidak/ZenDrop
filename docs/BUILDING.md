# Building & Packaging ZenDrop (`v1.1.0`)

## 1. Resource-Friendly Build Defaults

To keep workstation temperatures low and preserve desktop responsiveness, default builds use **2 parallel workers (`-j2`)** and disk-backed build directories (avoiding RAM-backed `tmpfs` `/tmp`).

```bash
export CMAKE_BUILD_PARALLEL_LEVEL=2
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

---

## 2. Build Dependencies by Distribution

### Kali Linux Rolling / Debian 13 (`trixie`) / Ubuntu 26.04 LTS (`resolute`)
```bash
sudo apt install build-essential debhelper devscripts lintian cmake ninja-build pkgconf \
    qt6-base-dev qt6-base-dev-tools qt6-declarative-dev qt6-declarative-dev-tools \
    qt6-shadertools-dev qt6-svg-dev qt6-wayland \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
    qml6-module-qtquick-window qml6-module-qtquick-dialogs qml6-module-qtquick-effects \
    libssl-dev libsqlite3-dev zlib1g-dev libx11-dev libxfixes-dev \
    libwayland-dev libwayland-bin
```

### Arch Linux
```bash
sudo pacman -S --needed base-devel cmake ninja pkgconf \
    qt6-base qt6-declarative qt6-shadertools qt6-svg qt6-wayland \
    openssl sqlite zlib libx11 libxfixes wayland hicolor-icon-theme
```

### Fedora Linux (`42+`)
```bash
sudo dnf install rpm-build cmake ninja-build gcc-c++ pkgconfig \
    desktop-file-utils libappstream-glib \
    qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtshadertools-devel \
    qt6-qtsvg-devel qt6-qtwayland openssl-devel sqlite-devel zlib-devel \
    libX11-devel libXfixes-devel wayland-devel
```

*(Minimum supported library versions: C++20 compiler (`GCC >= 12` / `Clang >= 15`), `CMake >= 3.22`, `Qt >= 6.5`, `OpenSSL >= 3.0`, `SQLite >= 3.38`, `zlib >= 1.2.11`, `libwayland-client >= 1.20`.)*

---

## 3. Native Multi-Distribution Package Builds

### A. Debian / Kali / Ubuntu Source & Binary Packages (`dpkg-buildpackage`)
```bash
# Create upstream orig tarball matching 3.0 (quilt)
export SOURCE_DATE_EPOCH=1798051200
tar --sort=name --mtime="@${SOURCE_DATE_EPOCH}" --owner=0 --group=0 --numeric-owner \
    --exclude='./build*' --exclude='./dist' --exclude='./.*' --exclude='./debian' \
    --transform='s,^\.,zendrop-1.1.0,' -czf ../zendrop_1.1.0.orig.tar.gz .

# Build unsigned source (.dsc) + binary (.deb) with bounded 2 workers
DEB_BUILD_OPTIONS="parallel=2" dpkg-buildpackage -us -uc -J2

# Validate Debian policy compliance
lintian -i -I ../zendrop_1.1.0-1_*.changes
```

### B. ARM64 (`aarch64`) Native or Container Build
In a clean `arm64` Debian 13 / Kali / Ubuntu 26.04 chroot or container (`--platform linux/arm64` with `--cpus=2.0 --memory=2g`):
```bash
DEB_BUILD_OPTIONS="parallel=2" dpkg-buildpackage -us -uc -b -J2
```

### C. Arch Linux (`makepkg`)
```bash
cd packaging/arch
MAKEFLAGS="-j2" makepkg -cf --noconfirm
makepkg --printsrcinfo > .SRCINFO
```

### D. Fedora Linux (`rpmbuild`)
```bash
rpmbuild -ba packaging/fedora/zendrop.spec \
    --define "_smp_build_ncpus 2"
```
