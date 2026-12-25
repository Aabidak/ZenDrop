# ZenDrop CLI Command Reference

All `zendrop` CLI subcommands run in pure headless `QCoreApplication` mode (`~15.3 MiB` PSS, `0` QML/QtWidgets/GPU libraries mapped) and work identically over SSH, Linux TTY consoles, and graphical terminals.

## Synopsis

```bash
zendrop [--background] [--tab N] [--] [PATHS...]
zendrop <subcommand> [options] [--] [arguments...]
zendrop --help | --version
```

> **POSIX `--` Filename Safety:** Always pass `--` before arbitrary or user-supplied paths (for example `zendrop send --to 192.168.1.20:42100 -- "$file"`) so filenames starting with `-` are never interpreted as CLI flags.

---

## Subcommands

### 1. `discover` & `devices`
Scan the local LAN via Avahi mDNS (`_zendrop._tcp`) and admin-scoped UDP multicast (`239.255.77.88:41927`).
```bash
zendrop discover --timeout 4
zendrop discover --timeout 3 --json
zendrop devices --json
```

### 2. `receive` (Nearby TLS 1.3 Receiver)
Run a foreground mutually authenticated TLS 1.3 receiver.
```bash
zendrop receive
zendrop receive --port 44550 --auto-accept-trusted
```

### 3. `send` (Nearby TLS 1.3 Sender / GUI Preload)
- With `--to HOST:PORT` (repeatable for multi-recipient fan-out) or `--qr <zendrop://pair/v1?...>`, transfers payloads directly from the terminal.
- Without `--to` or `--qr` (used by file-manager context menus: `zendrop send -- %F`), opens or activates the desktop GUI with the selected files preloaded.
```bash
zendrop send --to 192.168.1.25:43210 -- ./report.pdf ./dataset_folder/
zendrop send --to 192.168.1.25:43210 --to 192.168.1.42:53317 -- ./release.tar.gz
zendrop send --to 192.168.1.25:43210 --text "SHA-256 verified"
zendrop send --to 192.168.1.25:43210 --clipboard
```

### 4. `remote send` & `remote receive` (Magic Wormhole Remote Sharing)
End-to-end encrypted (`SPAKE2-Ed25519` + `XSalsa20-Poly1305` SecretBox) one-time-code transfer across different networks. `--mailbox` and `--relay` apply strictly to the current invocation without modifying saved settings.
```bash
zendrop remote send -- ./assessment-report.pdf
zendrop remote send --text "Encrypted handover note" --json
zendrop remote receive 7-guitarist-revenge
zendrop remote receive 7-guitarist-revenge --yes --conflict keep_both --json
zendrop remote send --mailbox wss://relay.example.org/v1 --relay tcp:transit.example.org:4001 -- ./archive.tar.zst
```

### 5. `pair` (QR & URI Identity Pairing)
Display a terminal UTF-8 half-block QR code and `zendrop://pair/v1` URI (containing local IP, port, device ID, SPKI SHA-256 fingerprint, and single-use token), or pair directly with a peer's URI.
```bash
zendrop pair --qr
zendrop pair --json
zendrop pair "zendrop://pair/v1?id=...&fp=...&host=192.168.1.25&port=43210&tok=..."
```

### 6. `trust` (Trusted Peer Pin Management)
Inspect, locally rename, or revoke pinned ECDSA P-256 peer certificates.
```bash
zendrop trust list
zendrop trust list --json
zendrop trust rename <device-id> "Lab Laptop"
zendrop trust revoke <device-id>
```

### 7. `transfers`, `pause`, `resume`, `cancel`, `retry`
Inspect or control live transfers in a running ZenDrop instance over `SO_PEERCRED` + 256-bit-token authenticated local IPC.
```bash
zendrop transfers --json
zendrop pause <transfer-id>
zendrop resume <transfer-id>
zendrop cancel <transfer-id>
zendrop retry <transfer-id>
```

### 8. `history`
Query, filter (`all`, `send`, `receive`, `nearby`, `remote`, `completed`, `failed`), search, or clear the local SQLite transfer history.
```bash
zendrop history
zendrop history --filter remote --search report --json
zendrop history --clear
```

### 9. `integrate` (File-Manager Context Menus)
Manage `"Share with ZenDrop"` integration across `thunar`, `dolphin`, `nautilus`, `caja`, `nemo`, `pcmanfm`, `pcmanfm-qt`, `cosmic-files`, and `efm`.
```bash
zendrop integrate status --json
zendrop integrate install --fm auto
zendrop integrate install --fm dolphin
zendrop integrate uninstall --fm all
```

### 10. `settings` & `status`
```bash
zendrop status
zendrop status --json
zendrop settings get
zendrop settings set discoverable true
zendrop settings set frostedBlurStrength 1.15
zendrop settings set themeMode system
```

---

## Exit Codes

| Exit Code | Meaning |
| :--- | :--- |
| `0` | Command succeeded (`SHA-256` verified on transfers). |
| `1` | Network, TLS/PAKE authentication, filesystem, or IPC error. |
| `2` | Invalid arguments or remote recipient explicitly declined the request. |
