Name:           zendrop
Version:        1.1.0
Release:        1%{?dist}
Summary:        Universal Linux nearby (TLS 1.3) and remote (Magic Wormhole) file sharing

License:        Apache-2.0 AND MIT AND CC0-1.0
URL:            https://github.com/Aabidak/ZenDrop
Source0:        https://github.com/Aabidak/ZenDrop/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.22
BuildRequires:  ninja-build
BuildRequires:  gcc-c++
BuildRequires:  pkgconfig
BuildRequires:  desktop-file-utils
BuildRequires:  libappstream-glib
BuildRequires:  qt6-qtbase-devel >= 6.5
BuildRequires:  qt6-qtdeclarative-devel >= 6.5
BuildRequires:  qt6-qtshadertools-devel >= 6.5
BuildRequires:  qt6-qtsvg-devel >= 6.5
BuildRequires:  openssl-devel >= 3.0
BuildRequires:  libsodium-devel
BuildRequires:  sqlite-devel
BuildRequires:  zlib-devel
BuildRequires:  pkgconfig(x11)
BuildRequires:  pkgconfig(xfixes)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  wayland-devel
BuildRequires:  pulseaudio-libs-devel

Requires:       hicolor-icon-theme
Requires:       qt6-qtbase >= 6.5
Requires:       qt6-qtdeclarative >= 6.5
Requires:       qt6-qtsvg >= 6.5
Requires:       qt6-qtwayland >= 6.5
Recommends:     avahi-tools
Recommends:     layer-shell-qt
Recommends:     pulseaudio-libs
Recommends:     libsodium
Suggests:       wl-clipboard
Suggests:       xclip

%description
ZenDrop is a lightweight, standalone Linux desktop and CLI file-sharing
application combining mutually authenticated local-network TLS 1.3 transfers
with optional open-source Magic Wormhole one-time-code remote transfers
(SPAKE2-Ed25519 + XSalsa20-Poly1305 SecretBox, Direct P2P with encrypted
transit relay fallback) and streaming SHA-256 integrity verification.

ZenDrop adapts cleanly across Wayland and X11 desktop environments (Xfce,
Hyprland, KDE Plasma, GNOME, Sway, i3, MATE, Cinnamon, LXQt, LXDE, COSMIC,
Enlightenment, and headless CLI), requires zero accounts or telemetry, and
integrates cleanly with nine native Linux file managers.

%prep
%autosetup -n %{name}-%{version}

%build
%cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
%cmake_build

%install
%cmake_install

%check
%ctest
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.zendrop.ZenDrop.desktop
appstream-util validate-relax --nonet %{buildroot}%{_datadir}/metainfo/io.github.zendrop.ZenDrop.metainfo.xml

%files
%license LICENSE THIRD_PARTY_NOTICES.md
%doc README.md CHANGELOG.md PRIVACY.md SECURITY.md THIRD_PARTY_NOTICES.md
%{_bindir}/zendrop
%dir %{_libdir}/zendrop
%{_libdir}/zendrop/libzendrop_ui.so
%{_datadir}/applications/io.github.zendrop.ZenDrop.desktop
%{_datadir}/metainfo/io.github.zendrop.ZenDrop.metainfo.xml
%{_datadir}/icons/hicolor/*/apps/io.github.zendrop.ZenDrop.png
%{_datadir}/icons/hicolor/*/apps/zendrop.png
%{_datadir}/icons/hicolor/scalable/apps/io.github.zendrop.ZenDrop.svg
%{_datadir}/icons/hicolor/scalable/apps/zendrop.svg
%{_datadir}/icons/hicolor/symbolic/apps/io.github.zendrop.ZenDrop-symbolic.svg
%dir %{_datadir}/zendrop
%dir %{_datadir}/zendrop/thunar
%{_datadir}/zendrop/thunar/install-thunar-action.sh
%{_datadir}/zendrop/thunar/uninstall-thunar-action.sh
%{_mandir}/man1/zendrop.1*

%changelog
* Thu Dec 24 2026 ZenDrop Packaging Team <packaging@zendrop.invalid> - 1.1.0-1
- Universal Linux desktop compatibility across 12 desktops and headless CLI
- Optional Magic Wormhole remote sharing and nine file-manager integrations
- Multi-architecture x86_64 and aarch64 native RPM packaging
