# ZenDrop Troubleshooting Guide

## 1. Nearby Devices Do Not Appear on the Same Wi-Fi / LAN

- **Check Recipient Visibility:** Nearby discovery is **off by default** for privacy. On the receiving computer, complete first-launch onboarding, ensure **ZenDrop** is **On**, and toggle **Visible to Nearby Devices** (or run `zendrop receive`).
- **Guest / Enterprise Wi-Fi Client Isolation (AP Isolation):** Public, university, and guest Wi-Fi networks frequently block multicast (`224.0.0.251:5353` mDNS and `239.255.77.88:41927` UDP) or direct client-to-client packets.
  - If unicast LAN traffic is permitted but multicast is filtered, use **Connect via Local IP** or **QR Pairing** (`zendrop pair --qr`).
  - If full AP client isolation is enforced, switch to the **Remote** tab (Magic Wormhole one-time code), which falls back automatically to an encrypted TCP transit relay.
- **Local Host Firewall (`ufw` / `nftables` / `firewalld`):**
  - Allow UDP `5353/udp` (mDNS) and `41927/udp` (ZenDrop LAN multicast fallback) on your trusted LAN interface.
  - Configure a fixed listening port in `~/.config/zendrop/settings.json` (`"listenPort": 44550`) if you prefer opening a single deterministic TCP port instead of ephemeral ports.

---

## 2. Remote Sharing: Direct P2P vs. Encrypted Relay Fallback

- **Direct P2P Depends on Network Topology:** When both endpoints share a reachable route or permissive NAT mapping, `WormholeEngine` establishes a direct encrypted TCP socket (`Direct P2P`). Behind symmetric NAT, CGNAT, or strict outbound firewalls, direct TCP hole-punching/connection will time out cleanly and fall back to the configured **Encrypted Transit Relay** (`Encrypted Relay`).
- **Public Relay Availability & Fair-Use Limits:**
  - The default community Magic Wormhole mailbox (`wss://relay.magic-wormhole.io/v1`) and transit relay (`tcp:transit.magic-wormhole.io:4001`) are community-operated open-source services with **no SLA and no promise of unlimited bandwidth or uptime**.
  - For large datasets, frequent team transfers, or air-gapped enterprise/lab networks, deploy self-hosted `magic-wormhole-mailbox-server` and `magic-wormhole-transit-relay` instances and configure their endpoints in **Settings → Remote Sharing**.
- **`libsodium` Missing Error:** Remote Sharing loads `libsodium` on demand. Install `libsodium26` / `libsodium23` (Debian/Ubuntu/Kali) or `libsodium` (Arch/Fedora).

---

## 3. Visual Animation & Desktop Overlay Tiers (`TIER_A`, `TIER_B`, `TIER_C`)

Run `zendrop status` to inspect your session's detected visual tier:

- **Why is GNOME Wayland using `TIER_C` (in-app dialog + desktop notification)?**
  GNOME's `mutter` compositor intentionally omits the wlroots `zwlr_layer_shell_v1` protocol. Rather than faking broken overlays, ZenDrop uses native `org.freedesktop.Notifications` banners and its accessible in-window consent dialog.
- **Why is KDE Plasma Wayland or COSMIC using `TIER_B` (floating frosted-glass card without fullscreen wave)?**
  `kwin_wayland` and `cosmic-comp` support `zwlr_layer_shell_v1` for the top-center floating frosted-glass request card (`org_kde_kwin_blur_manager` on KWin), while omitting `zwlr_screencopy_manager_v1`.
- **Why was the Tier A desktop wave suppressed during a specific request?**
  ZenDrop automatically suppresses desktop snapshots whenever:
  1. The session is locked (or lock state cannot be authoritatively verified),
  2. Do Not Disturb (`respectDnd`) or a fullscreen window (`respectFullscreen`) is active, or
  3. **Reduced Motion** or **Animations Off** is configured in Settings.
- **Uncomposited X11 (`i3`, `Openbox`, `Xfce --compositor=off`):**
  Start a compositor such as `picom` (or `xfwm4 --compositor=on`) if you want translucent `TIER_A` floating glass on X11; otherwise ZenDrop automatically uses `TIER_C`.

---

## 4. System Tray Icon Not Shown (GNOME / COSMIC / Minimal WMs)

Vanilla GNOME and COSMIC do not ship a system tray host by default. ZenDrop automatically detects trayless desktops, skips loading legacy XEmbed tray widgets in background mode (saving ~28 MiB RAM), and exposes full equivalent lifecycle controls (**ZenDrop On/Off**, **Downloads**, **Quit ZenDrop**, `Ctrl+Q`) directly inside the main application sidebar and Settings.

---

## 5. File-Manager `"Share with ZenDrop"` Action Not Appearing

1. Run `zendrop integrate status` to verify the integration is `[ENABLED]` for your file manager.
2. Enable if needed: `zendrop integrate install --fm auto`.
3. Some file managers (`thunar -q`, `nautilus -q`, `caja -q`, `nemo -q`) cache script directories and pick up newly installed actions after closing all file-manager windows once.
