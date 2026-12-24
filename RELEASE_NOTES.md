# ZenDrop v1.0.0 — Official Release Notes

**Product:** ZenDrop — *Share seamlessly.*  
**Version:** `1.0.0` (`Protocol v1`)  
**License:** Apache License 2.0  
**Target Platforms:** Kali Linux (Hyprland / Wayland / Caelestia & XFCE / X11) and compatible Debian-family Linux desktops

---

## Highlights

1. **Authenticated Local TLS 1.3 File & Folder Sharing**
   - Mutual TLS 1.3 transport (`OpenSSL 3`, ECDSA P-256 certificates, RFC 8446 exporter 6-digit SAS confirmation code, and SQLite SPKI fingerprint pinning).
   - High-throughput 64 KiB bounded streaming engine (~285–315 MiB/s verified on local loopback) with incremental EVP SHA-256 verification, verified partial-transfer resume, safe collision policies (`keep_both`, `skip`, `replace`), and strict `O_NOFOLLOW` symlink/traversal containment.
2. **Signature Frosted Liquid-Glass Water-Ripple Transition**
   - Precompiled Qt RHI / QSB 2-stage separable Gaussian spatial frosted-glass diffusion (`0–400 ms`) followed by a single top-center `(0.50, 0.00)` compact-support $C^3$ radial water-droplet refraction wave (`400–1700 ms`) and smooth clarity restoration (`1700–2050 ms`) synchronized to native 60–144 Hz displays.
   - Instant safety dismissal upon user click/scroll or underlying window/workspace/monitor changes, plus zero permanent fullscreen framebuffers.
3. **Minimalist Native Qt 6 Desktop Application, Tray, CLI & Optional Remote Sharing**
   - Clean 6-view native Qt Quick interface (`Nearby`, `Remote`, `Send Files`, `Transfers`, `Trusted Devices`, `Settings`) with regenerated **Negative-Space `Z`** geometric brand identity, Caelestia wallpaper-adaptive theme integration, and a standalone ocean-glass dark/light palette for XFCE.
   - Optional open-source Magic Wormhole Remote Sharing (`SPAKE2-Ed25519` + `XSalsa20-Poly1305` SecretBox, one-time PGP word codes, Direct P2P + configurable encrypted relay fallback, and synchronized both-endpoint frosted-glass ripple + floating top-center dropdown connection panel).
   - Lightweight system tray (`Open ZenDrop`, `ZenDrop Enabled`, `Visible to Nearby Devices`, live transfer status, `Quit ZenDrop`) with lazy QML and lazy remote-backend loading.
   - Full headless CLI (`zendrop discover`, `send`, `receive`, `status`, `history`, `trust`, `settings`) and reversible Thunar context-menu integration (`Send Nearby with ZenDrop` using safe `zendrop send -- %F` argv passing).

---

## Installation (Debian / Kali `.deb`)

```bash
sudo apt install ./dist/zendrop_1.0.0_amd64.deb
# Verify checksum prior to installation:
(cd dist && sha256sum -c SHA256SUMS)
```

Optional user-level Thunar context-menu integration:
```bash
/usr/share/zendrop/thunar/install-thunar-action.sh
```

## Uninstallation

```bash
# Optional: remove user-level Thunar custom action first
/usr/share/zendrop/thunar/uninstall-thunar-action.sh

# Remove system package (preserves user configuration, identity keys & received files)
sudo apt remove zendrop
```

Per standard Linux/Debian policy, removing the `zendrop` package removes only ZenDrop-owned system binaries, icons, AppStream metadata, and `.desktop` entries while preserving user-received files (`~/Downloads/ZenDrop`) and user XDG state (`~/.config/zendrop`, `~/.local/share/zendrop`). To delete local ZenDrop state manually:
```bash
rm -rf ~/.config/zendrop ~/.local/share/zendrop ~/.cache/zendrop ~/.config/autostart/io.github.zendrop.ZenDrop.desktop
```

---

## Documented Conditions & Pre-Publication Notes

- **Physical Secondary Host & Hardware Matrix:** Validated live on Kali Linux Hyprland 0.57.2 / Wayland (AMD Ryzen 5 5600H, Radeon Vega iGPU, 144 Hz internal display) and inside isolated X11/XFCE composited and non-composited environments. Physical multi-machine Wi-Fi/Ethernet LAN testing and physical XFCE bare-metal sessions should be spot-checked when secondary hardware is available.
- **Name & Trademark Notice:** Third-party commercial services named "Zendrop" exist in unrelated domains (e-commerce dropshipping at `zendrop.com` and mobile digital-wellbeing software). Perform formal Nice Class 9 trademark clearance or apply a Linux-specific project qualifier prior to commercial or distribution-repository submission.
