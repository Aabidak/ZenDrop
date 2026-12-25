# Official Linux Repository Submission Readiness & APT Hosting Evaluation

> **Stage 7 Gate Notice:** This document prepares complete technical and policy materials for official Linux distribution review. **No package, ITP ticket, AUR push, COPR build, or public APT repository has been submitted externally.** Official repository inclusion always requires independent distribution maintainer review and cannot be guaranteed.

---

## 1. Kali Linux Tool Inclusion Readiness (`git.kali.org` / Kali Packaging Policy)

### A. Legitimate Cybersecurity, Lab & Educational Use Cases
ZenDrop addresses a practical everyday workflow gap on Kali Linux workstations (both default **Kali Xfce/X11** and **Kali Hyprland/Wayland**): moving artifacts securely between hosts without standing up unauthenticated HTTP servers (`python3 -m http.server`), copying SSH keys onto temporary targets, or uploading sensitive engagement data to third-party cloud drives:

1. **Secure Lab File Sharing:** Mutually authenticated TLS 1.3 transfer of VM snapshots, PCAP captures, firmware images, and configuration baselines across isolated lab subnets with zero internet dependency and streaming SHA-256 verification.
2. **CTF Team Collaboration:** Rapid multi-recipient sharing of challenge binaries, decompiler notes, exploit proof-of-concept scripts (never auto-executed; saved strictly `0644` with `O_NOFOLLOW` containment), and one-shot explicit clipboard snippets across teammates on local Wi-Fi or VLANs with 6-digit SAS / QR fingerprint pinning.
3. **Cybersecurity Classroom Environments:** Instructor-to-student distribution of lab exercises and virtual-lab handouts without requiring shared cloud accounts or central file servers.
4. **Authorized Assessment Report Exchange:** End-to-end encrypted (`SPAKE2-Ed25519` + `XSalsa20-Poly1305` SecretBox) Magic Wormhole handover of assessment deliverables across separate networks using single-use codes or self-hosted relay infrastructure.
5. **Local & Remote Transfer of Research Artifacts:** Headless `QCoreApplication` CLI (`15.33 MiB` PSS, zero GUI/GPU libraries) works identically on headless Kali Raspberry Pi / ARM64 sensors, SSH jump boxes, and graphical desktops.

### B. Differentiation from Existing Linux File-Sharing Tools

| Capability | ZenDrop `v1.1.0` | `python3 -m http.server` / `nc` | LocalSend | Warpinator | `magic-wormhole` CLI |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Native Stack & Idle RAM** | C++20 / Qt 6 (`~20.5 MiB` Wayland BG PSS, `0` when off) | Manual CLI (`0` auth, plaintext) | Flutter/Dart (`~110–160 MiB` RSS) | Python 3 / GTK (`~65–90 MiB` RSS) | Python/Twisted CLI only |
| **Local LAN Transport Security** | Mutual TLS 1.3 + ECDSA P-256 SPKI pinning + RFC 8446 6-digit SAS + QR token | None (plaintext HTTP / raw TCP) | Self-signed TLS without mandatory out-of-band SAS/QR pin workflow | Group-code shared key | N/A (requires rendezvous server) |
| **Remote Cross-Network Mode** | Built-in optional C++20 Magic Wormhole (Direct P2P + Encrypted Relay) | None | None (LAN only) | None (LAN/VPN only) | Yes (CLI only) |
| **GUI + Full Headless CLI Parity** | Single `/usr/bin/zendrop` binary (`0` QML loaded in CLI) | CLI only | GUI only | GUI only | CLI only |
| **Universal Desktop & FM Adapters** | 12 Linux DEs (Wayland + X11 Tier A/B/C) + 9 File Managers | Manual | Basic tray/window | Cinnamon-focused GTK | None |
| **First-Launch Network Posture** | `0` open ports until user completes onboarding / opts in | Immediate unauthenticated bind | Immediate LAN bind on launch | Immediate LAN bind on launch | Per-command |

### C. Kali Packaging Compliance Checklist
- Format: `3.0 (quilt)` Debian source package (`debian/control`, `debian/rules`, `debian/copyright` DEP-5, `debian/changelog`, `debian/watch`, `debian/install`, `debian/manpages`).
- Zero network access during build (`CMake` + `Ninja` + `qsb` + `wayland-scanner` use 100% packaged distribution libraries; zero `curl`/`pip`/`npm`/vendored downloads).
- For official `git.kali.org/packages/zendrop` submission, set `Maintainer: Kali Developers <devel@kali.org>`, `Uploaders: <Authorized Maintainer>`, and `kali-rolling` suite on branch `kali/master`.

---

## 2. Debian Official Archive Inclusion Readiness (WNPP ITP + `mentors.debian.net`)

1. **Pre-Submission Checks Verified:**
   - DFSG-compliant licenses across all files (`Apache-2.0` core/UI/shaders/icons, `Expat` Wayland screencopy XML, `CC0-1.0` AppStream XML).
   - `Standards-Version: 4.7.2`, `Rules-Requires-Root: no`, `debhelper-compat (= 13)`, full `hardening=+all` (`PIE`, `BINDNOW`, `RELRO`, `FORTIFY_SOURCE`).
   - Clean `lintian` verification and `autopkgtest` / `ctest` (`272/272` assertions) passing on `Debian 13 (trixie)` `amd64` and `arm64`.
2. **Draft WNPP ITP Template (Not Submitted):**
   ```text
   Package: wnpp
   Severity: wishlist
   Owner: <Authorized Maintainer Name> <email@example.org>
   X-Debbugs-Cc: debian-devel@lists.debian.org

   * Package name    : zendrop
     Version         : 1.1.0
     Upstream Contact: <Upstream Maintainer>
   * URL             : https://github.com/<org>/zendrop
   * License         : Apache-2.0, Expat, CC0-1.0
     Programming Lang: C++20, QML, GLSL
     Description     : universal Linux nearby (TLS 1.3) and remote (Magic Wormhole) file sharing
   ```
3. **Sponsorship Path:** Upload signed `.dsc` (`debsign` + `dput mentors zendrop_1.1.0-1_source.changes`) and file an `RFS` against `sponsorship-requests`.

---

## 3. Arch User Repository (AUR) Submission Readiness

- Prepared in `packaging/arch/PKGBUILD` and static `packaging/arch/.SRCINFO` (`makepkg --printsrcinfo`).
- Complies with Arch Package Guidelines: builds from pinned release archive with full 64-hex `sha256sums` (zero `SKIP`), runs `ctest` inside `check()`, installs `Apache-2.0` license under `/usr/share/licenses/zendrop/LICENSE`, and declares `x86_64` and `aarch64`.
- **Hold Status:** Ready for `git push ssh://aur@aur.archlinux.org/zendrop.git` once public upstream release tarball URL is live and approved.

---

## 4. Fedora Package Review Readiness

- Prepared in `packaging/fedora/zendrop.spec`.
- Uses strict Fedora SPDX license expression (`Apache-2.0 AND MIT AND CC0-1.0`), standard `%cmake` / `%cmake_build` / `%cmake_install` / `%ctest` macros, `%check` validation via `desktop-file-validate` and `appstream-util validate-relax --nonet`, and explicit directory ownership (`%dir %{_libdir}/zendrop`, `%dir %{_datadir}/zendrop`).
- **Hold Status:** Ready for Fedora Copr test build and Red Hat Bugzilla Package Review request upon Stage 8 approval.

---

## 5. Free Public APT Repository Hosting Feasibility Evaluation

Per Section 11, free hosting platforms impose concrete technical and Terms-of-Service constraints that must be respected:

| Hosting Option | Storage Limit | Per-File Limit | Bandwidth Limit | Build & Signing Model | Viability & Restrictions Assessment |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **openSUSE Build Service (OBS)** (`build.opensuse.org`) | Managed FOSS project quota (multi-arch `.deb` + `.rpm`) | Hundreds of MiB supported | Backed by openSUSE mirror network (no 100 GB soft cap) | Builds cleanly from source in isolated VMs & signs APT/RPM repos automatically | **Best Dedicated Free FOSS Repo Host** — strictly requires OSI-approved open-source licensing (Apache-2.0 qualifies). |
| **GitHub Pages** (Static APT Tree) | **1 GB** recommended repo & published site cap | **50 MB** warning / **100 MB** hard block | **100 GB / month** soft bandwidth limit | Offline GPG signing (`InRelease`) committed to `gh-pages` branch | **Viable for Small-to-Medium Rollouts Only** — ZenDrop's `.deb` is `~0.8 MiB` (`>120,000` downloads/month within 100 GB), but old binary versions must be pruned to stay well under 1 GB; commercial SaaS abuse prohibited by GitHub ToS. |
| **Cloudflare Pages** | `20,000` files per deployment | **25 MiB hard per-file limit** | Unmetered static web traffic, **but** ToS prohibits disproportionate non-website binary CDN usage | Static upload of pre-signed APT tree | **Conditional / Caution** — ZenDrop's `~0.8 MiB` `.deb` fits under 25 MiB today, but future debug-symbol (`-dbgsym`) or bundled packages >25 MiB will fail deployment, and pure binary hosting without a web frontend risks ToS enforcement. |
| **Launchpad PPA** | **8 GiB** default per PPA | Large `.deb` source/binary tarballs supported | Canonical-hosted Ubuntu mirrors | Builds from signed Debian source package (`dput ppa:...`) | **Ubuntu-Only (`resolute`)** — builds `amd64` and `arm64` cleanly for Ubuntu LTS, but should **not** be added directly to Debian Stable or Kali Rolling due to Qt/OpenSSL ABI skew. |
| **GitHub Releases** (Direct `.deb` / `.rpm` / `.tar.gz` assets) | No aggregate repo cap for release assets | **2 GiB** per release asset | Generous OSS release distribution | Manual or CI artifact upload + `SHA256SUMS.gpg` | **Best Companion to APT/OBS** — ideal for direct `.deb`/`.rpm`/source downloads and `uscan` watch tracking, though GitHub Releases URLs alone do not serve flat directory indexes for multi-suite `apt update` without a Pages/OBS metadata index. |
