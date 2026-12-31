#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
DIST_DIR="${ROOT_DIR}/dist"
STAGE_DIR="${DIST_DIR}/pkg_stage"
VERSION="1.1.0"
ARCH="$(dpkg --print-architecture)"
DEB_NAME="zendrop_${VERSION}_${ARCH}.deb"
SRC_TAR="zendrop-${VERSION}-src.tar.gz"
SBOM_FILE="zendrop-${VERSION}.spdx.json"

export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1798051200}"

echo "[1/5] Ensuring clean Release build & passing CTest suite..."
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "${BUILD_DIR}" -j"${ZENDROP_BUILD_JOBS:-2}"
ctest --test-dir "${BUILD_DIR}" --output-on-failure

echo "[2/5] Staging FHS package tree..."
rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}/DEBIAN"
DESTDIR="${STAGE_DIR}" cmake --install "${BUILD_DIR}"
strip --strip-debug "${STAGE_DIR}/usr/bin/zendrop"
find "${STAGE_DIR}/usr/lib" -name 'libzendrop_ui.so' -exec strip --strip-unneeded {} +

mkdir -p "${STAGE_DIR}/usr/share/doc/zendrop"
cp -p "${ROOT_DIR}/debian/copyright" "${STAGE_DIR}/usr/share/doc/zendrop/copyright"
gzip -9 -n -c "${ROOT_DIR}/CHANGELOG.md" > "${STAGE_DIR}/usr/share/doc/zendrop/changelog.gz"

INSTALLED_KB="$(du -sk "${STAGE_DIR}/usr" | awk '{print $1}')"

cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: zendrop
Version: ${VERSION}
Section: net
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_KB}
Depends: libc6, libstdc++6, libqt6core6t64 | libqt6core6, libqt6gui6, libqt6widgets6, libqt6qml6, libqt6quick6, libqt6quickcontrols2-6, libqt6network6, libqt6dbus6, libqt6svg6, qt6-wayland, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-window, qml6-module-qtquick-dialogs, qml6-module-qtquick-effects, libssl3t64 | libssl3, libsqlite3-0, zlib1g, libx11-6, libxfixes3, libwayland-client0
Recommends: avahi-utils, liblayershellqtinterface6, libpulse0, libsodium28 | libsodium27 | libsodium26 | libsodium23
Maintainer: ZenDrop Maintainers <maintainers@zendrop.invalid>
Homepage: https://github.com/Aabidak/ZenDrop
Description: Universal Linux-native nearby (TLS 1.3) and remote (Magic Wormhole) file sharing
 ZenDrop enables fast, mutually authenticated TLS 1.3 file and folder sharing
 across Linux desktops (Xfce, Hyprland, KDE Plasma, GNOME, Sway, i3, MATE,
 Cinnamon, LXQt, LXDE, COSMIC, Enlightenment, and headless CLI) plus optional
 open-source Magic Wormhole one-time-code remote transfers without accounts,
 telemetry, or paid infrastructure. Includes capability-adaptive frosted-glass
 water-ripple & floating connection panels with graceful desktop fallbacks.
EOF

find "${STAGE_DIR}" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} +
chmod 0755 "${STAGE_DIR}/DEBIAN" "${STAGE_DIR}/usr/bin/zendrop" \
           "${STAGE_DIR}/usr/share/zendrop/thunar/install-thunar-action.sh" \
           "${STAGE_DIR}/usr/share/zendrop/thunar/uninstall-thunar-action.sh"
chmod 0644 "${STAGE_DIR}/DEBIAN/control"

echo "[3/5] Building reproducible .deb via fakeroot dpkg-deb..."
mkdir -p "${DIST_DIR}"
fakeroot dpkg-deb --root-owner-group -Zxz --build "${STAGE_DIR}" "${DIST_DIR}/${DEB_NAME}"
rm -rf "${STAGE_DIR}"

echo "[4/5] Creating deterministic source tarball..."
tar --sort=name --mtime="@${SOURCE_DATE_EPOCH}" --owner=0 --group=0 --numeric-owner \
    --exclude='./build*' --exclude='./dist' --exclude='./.*' \
    -czf "${DIST_DIR}/${SRC_TAR}" -C "${ROOT_DIR}" .

echo "[5/5] Generating SPDX 2.3 SBOM & SHA256SUMS..."
DEB_SHA="$(sha256sum "${DIST_DIR}/${DEB_NAME}" | awk '{print $1}')"
SRC_SHA="$(sha256sum "${DIST_DIR}/${SRC_TAR}" | awk '{print $1}')"

cat > "${DIST_DIR}/${SBOM_FILE}" <<EOF
{
  "spdxVersion": "SPDX-2.3",
  "dataLicense": "CC0-1.0",
  "SPDXID": "SPDXRef-DOCUMENT",
  "name": "ZenDrop-${VERSION}",
  "documentNamespace": "https://zendrop.invalid/spdx/zendrop-${VERSION}",
  "creationInfo": {
    "created": "2026-12-24T00:00:00Z",
    "creators": ["Tool: zendrop-build-deb-1.0"]
  },
  "packages": [
    {
      "name": "zendrop",
      "SPDXID": "SPDXRef-Package-zendrop",
      "versionInfo": "${VERSION}",
      "downloadLocation": "NOASSERTION",
      "filesAnalyzed": false,
      "licenseConcluded": "Apache-2.0 AND MIT AND CC0-1.0",
      "licenseDeclared": "Apache-2.0 AND MIT AND CC0-1.0",
      "checksums": [
        { "algorithm": "SHA256", "checksumValue": "${DEB_SHA}" }
      ]
    },
    {
      "name": "qt6-base-declarative",
      "SPDXID": "SPDXRef-Dep-Qt6",
      "versionInfo": "6.11.2",
      "downloadLocation": "NOASSERTION",
      "licenseConcluded": "LGPL-3.0-only"
    },
    {
      "name": "openssl",
      "SPDXID": "SPDXRef-Dep-OpenSSL",
      "versionInfo": "3.6.5",
      "downloadLocation": "NOASSERTION",
      "licenseConcluded": "Apache-2.0"
    },
    {
      "name": "sqlite3",
      "SPDXID": "SPDXRef-Dep-SQLite3",
      "versionInfo": "3.54.1",
      "downloadLocation": "NOASSERTION",
      "licenseConcluded": "blessing"
    },
    {
      "name": "libx11-libxfixes",
      "SPDXID": "SPDXRef-Dep-X11",
      "versionInfo": "1.8.14",
      "downloadLocation": "NOASSERTION",
      "licenseConcluded": "MIT"
    },
    {
      "name": "layer-shell-qt",
      "SPDXID": "SPDXRef-Dep-LayerShellQt",
      "versionInfo": "6.x",
      "downloadLocation": "NOASSERTION",
      "licenseConcluded": "LGPL-3.0-or-later"
    }
  ]
}
EOF

if [[ -f "${DIST_DIR}/SHA256SUMS" && ! -f "${DIST_DIR}/SHA256SUMS_v1.0.0" ]]; then
    cp -p "${DIST_DIR}/SHA256SUMS" "${DIST_DIR}/SHA256SUMS_v1.0.0"
fi
(cd "${DIST_DIR}" && sha256sum "${DEB_NAME}" "${SRC_TAR}" "${SBOM_FILE}" > "SHA256SUMS_v${VERSION}" && cp -p "SHA256SUMS_v${VERSION}" SHA256SUMS)
echo "Packaging complete:"
cat "${DIST_DIR}/SHA256SUMS_v${VERSION}"
