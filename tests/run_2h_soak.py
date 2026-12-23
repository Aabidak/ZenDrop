#!/usr/bin/env python3
"""ZenDrop v1.0 Section 10 Bounded 2-Hour (120-Minute) Low-Overhead Stability & Desktop Preservation Soak."""

import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

REPO = "/home/kali/Projects/ZenDrop"
BIN = f"{REPO}/build/zendrop"
DURATION_MIN = float(sys.argv[1]) if len(sys.argv) > 1 else 120.0
INTERVAL_SEC = float(sys.argv[2]) if len(sys.argv) > 2 else 180.0
OUT_JSON = sys.argv[3] if len(sys.argv) > 3 else "/home/kali/.gemini/antigravity/brain/11e47141-538f-4ee3-8611-7f544e71f9f6/scratch/soak_2h_results.json"
CLK_TCK = os.sysconf(os.sysconf_names["SC_CLK_TCK"])


def proc_stats(pid):
    if not pid or not os.path.exists(f"/proc/{pid}"):
        return {"alive": False, "pss_mib": 0.0, "rss_mib": 0.0, "threads": 0, "fds": 0, "cpu_ticks": 0}
    pss_kb = rss_kb = threads = fds = ticks = 0
    try:
        with open(f"/proc/{pid}/smaps_rollup") as f:
            for ln in f:
                if ln.startswith("Pss:"): pss_kb = int(ln.split()[1])
                elif ln.startswith("Rss:"): rss_kb = int(ln.split()[1])
    except OSError:
        pass
    try:
        with open(f"/proc/{pid}/status") as f:
            for ln in f:
                if ln.startswith("Threads:"): threads = int(ln.split()[1])
    except OSError:
        pass
    try:
        fds = len(os.listdir(f"/proc/{pid}/fd"))
    except OSError:
        pass
    try:
        with open(f"/proc/{pid}/stat") as f:
            st = f.read().rsplit(")", 1)[1].split()
            ticks = int(st[11]) + int(st[12])
    except OSError:
        pass
    return {
        "alive": True,
        "pss_mib": round(pss_kb / 1024.0, 2),
        "rss_mib": round(rss_kb / 1024.0, 2),
        "threads": threads,
        "fds": fds,
        "cpu_ticks": ticks,
    }


def find_pid_by_comm(comm_substr):
    for e in os.listdir("/proc"):
        if not e.isdigit():
            continue
        try:
            cmd = open(f"/proc/{e}/cmdline", "rb").read().decode("utf-8", "ignore").replace("\x00", " ")
            if comm_substr in cmd:
                return int(e)
        except OSError:
            pass
    return 0


def gpu_and_desktop_health(qs_pid):
    amd_vram_mib = 0.0
    amd_busy = 0
    for card in glob.glob("/sys/class/drm/card*/device"):
        vp = os.path.join(card, "mem_info_vram_used")
        bp = os.path.join(card, "gpu_busy_percent")
        if os.path.exists(vp) and os.path.exists(bp):
            try:
                amd_vram_mib = round(int(open(vp).read().strip()) / (1024.0 * 1024.0), 2)
                amd_busy = int(open(bp).read().strip())
            except OSError:
                pass

    nv_util = 0
    nv_vram = 0.0
    try:
        r = subprocess.run(["nvidia-smi", "--query-gpu=utilization.gpu,memory.used", "--format=csv,noheader,nounits"],
                           capture_output=True, text=True, timeout=2)
        if r.returncode == 0 and r.stdout.strip():
            p = [x.strip() for x in r.stdout.strip().splitlines()[0].split(",")]
            nv_util = int(p[0]); nv_vram = float(p[1])
    except Exception:
        pass

    t0 = time.monotonic()
    r_hyp = subprocess.run(["hyprctl", "clients", "-j"], capture_output=True, text=True, timeout=3)
    hypr_ipc_ms = round((time.monotonic() - t0) * 1000.0, 2)
    client_count = len(json.loads(r_hyp.stdout)) if r_hyp.returncode == 0 else -1

    r_lay = subprocess.run(["hyprctl", "layers"], capture_output=True, text=True, timeout=3)
    caelestia_layers = r_lay.stdout.count("caelestia-") if r_lay.returncode == 0 else 0
    zendrop_leak_layers = r_lay.stdout.count("zendrop-") if r_lay.returncode == 0 else 0

    qs = proc_stats(qs_pid)
    pw_alive = find_pid_by_comm("pipewire") > 0
    bt_alive = os.path.exists("/home/kali/.local/bin/caelestia-bt-devices")

    return {
        "amd_igpu_busy_pct": amd_busy,
        "amd_vram_mib": amd_vram_mib,
        "nvidia_dgpu_busy_pct": nv_util,
        "nvidia_vram_mib": nv_vram,
        "hypr_ipc_ms": hypr_ipc_ms,
        "user_windows_count": client_count,
        "caelestia_layers": caelestia_layers,
        "zendrop_residual_layers": zendrop_leak_layers,
        "quickshell_alive": qs["alive"],
        "quickshell_pss_mib": qs["pss_mib"],
        "pipewire_audio_alive": pw_alive,
        "earbud_telemetry_helper_present": bt_alive,
    }


def main():
    tmp = tempfile.mkdtemp(prefix="zd_2h_soak_")
    qs_pid = find_pid_by_comm("quickshell")
    start_wall = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    t_begin = time.monotonic()
    target_sec = DURATION_MIN * 60.0

    # Isolated Xvfb :96 so repeated 3-minute GPU/QML wave transitions never flash on the sleeping user's monitor!
    xvfb = subprocess.Popen(
        ["Xvfb", ":96", "-screen", "0", "1280x720x24", "+extension", "RANDR", "+extension", "RENDER", "+extension", "Composite"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
    )
    time.sleep(0.6)
    env_x = dict(os.environ)
    env_x.pop("WAYLAND_DISPLAY", None)
    env_x.pop("HYPRLAND_INSTANCE_SIGNATURE", None)
    env_x.update({
        "DISPLAY": ":96",
        "XDG_SESSION_TYPE": "x11",
        "XDG_CURRENT_DESKTOP": "XFCE",
        "QT_QPA_PLATFORM": "xcb",
        "ZENDROP_HOME": os.path.join(tmp, "wave_home"),
    })
    xfwm = subprocess.Popen(["xfwm4", "--compositor=on"], env=env_x, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    subprocess.run([BIN, "settings", "set", "onboardingCompleted", "true"], env=env_x, check=True)
    subprocess.run([BIN, "settings", "set", "backgroundReceiving", "true"], env=env_x, check=True)
    subprocess.run([BIN, "settings", "set", "respectDnd", "false"], env=env_x, check=True)
    subprocess.run([BIN, "settings", "set", "respectFullscreen", "false"], env=env_x, check=True)

    # Persistent live Wayland background tray instance + persistent TLS 1.3 receiver
    bg_home = os.path.join(tmp, "wayland_bg")
    recv_home = os.path.join(tmp, "tls_recv")
    send_home = os.path.join(tmp, "tls_send")
    recv_dir = os.path.join(tmp, "recv_files")
    os.makedirs(recv_dir, exist_ok=True)
    env_bg = dict(os.environ, ZENDROP_HOME=bg_home)
    env_r = dict(os.environ, ZENDROP_HOME=recv_home)
    env_s = dict(os.environ, ZENDROP_HOME=send_home)

    subprocess.run([BIN, "settings", "set", "onboardingCompleted", "true"], env=env_bg, check=True)
    subprocess.run([BIN, "settings", "set", "backgroundReceiving", "true"], env=env_bg, check=True)
    subprocess.run([BIN, "settings", "set", "deviceName", "Soak-Wayland-Tray"], env=env_bg, check=True)

    subprocess.run([BIN, "settings", "set", "deviceName", "Soak-TLS-Receiver"], env=env_r, check=True)
    subprocess.run([BIN, "settings", "set", "receiveDir", recv_dir], env=env_r, check=True)
    subprocess.run([BIN, "settings", "set", "conflictPolicy", "replace"], env=env_r, check=True)
    subprocess.run([BIN, "settings", "set", "deviceName", "Soak-TLS-Sender"], env=env_s, check=True)

    p_bg = subprocess.Popen([BIN, "--background"], env=env_bg, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    p_rec = subprocess.Popen([BIN, "receive"], env=env_r, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    pair_uri = ""
    for _ in range(15):
        ln = p_rec.stdout.readline()
        if ln.startswith("Pair URI: "):
            pair_uri = ln.split("Pair URI: ", 1)[1].strip()
            break
    time.sleep(1.0)

    payload_file = os.path.join(tmp, "soak_payload_256k.bin")
    payload_bytes = os.urandom(256 * 1024)
    exp_sha = hashlib.sha256(payload_bytes).hexdigest()
    with open(payload_file, "wb") as f:
        f.write(payload_bytes)

    samples = []
    transfers_attempted = 0
    transfers_verified = 0
    waves_exercised = 0
    settings_toggled = 0
    error_count = 0

    try:
        cycle = 0
        prev_bg_ticks = proc_stats(p_bg.pid)["cpu_ticks"]
        prev_rec_ticks = proc_stats(p_rec.pid)["cpu_ticks"]
        prev_ts = time.monotonic()

        while True:
            elapsed_sec = time.monotonic() - t_begin
            cycle += 1

            # 1. Controlled TLS 1.3 file transfer + SHA-256 verification + cleanup (bounded disk usage!)
            transfers_attempted += 1
            p_rec.stdin.write("y\ny\n")
            p_rec.stdin.flush()
            # Re-fetch rotating 5-minute QR pair URI via fresh engine or use host:port directly with pinned ID!
            # Note: QR pair_token rotates every 300s, whereas `--to 127.0.0.1:<port>` exercises full mTLS + SAS handshake every cycle across 2 hours!
            m_port = re.search(r"port=(\d+)", pair_uri)
            rec_port = m_port.group(1) if m_port else "0"
            r_tx = subprocess.run([BIN, "send", "--to", f"127.0.0.1:{rec_port}", "--", payload_file],
                                  env=env_s, capture_output=True, text=True, timeout=20)
            dst_f = os.path.join(recv_dir, "soak_payload_256k.bin")
            tx_ok = False
            if r_tx.returncode == 0 and os.path.exists(dst_f):
                if hashlib.sha256(open(dst_f, "rb").read()).hexdigest() == exp_sha:
                    tx_ok = True
                    transfers_verified += 1
            if not tx_ok:
                error_count += 1

            # 2. Exercise full QML/GPU wave allocation & release inside isolated :96 composited X11
            presets = ["signature", "elegant", "cinematic"]
            cur_preset = presets[cycle % len(presets)]
            subprocess.run([BIN, "settings", "set", "animationPreset", cur_preset], env=env_x, check=False)
            settings_toggled += 1
            rw = subprocess.run(["timeout", "6", BIN, "--background", "--preview-wave", "1"],
                                env=env_x, capture_output=True, text=True)
            if '"frames":' in rw.stdout:
                waves_exercised += 1
            else:
                error_count += 1

            # 3. Periodically toggle discoverability & history cleanup on persistent Wayland bg instance
            disc_flag = "true" if (cycle % 2 == 1) else "false"
            subprocess.run([BIN, "settings", "set", "discoverable", disc_flag], env=env_bg, check=False)
            settings_toggled += 1
            if cycle % 5 == 0:
                subprocess.run([BIN, "history", "--clear", "--json"], env=env_r, check=False)

            # 4. Sample process, GPU & Caelestia desktop preservation metrics
            now_m = time.monotonic()
            dt = max(0.1, now_m - prev_ts)
            st_bg = proc_stats(p_bg.pid)
            st_rec = proc_stats(p_rec.pid)
            bg_cpu = round(((st_bg["cpu_ticks"] - prev_bg_ticks) / CLK_TCK) / dt * 100.0, 3) if cycle > 1 else 0.0
            rec_cpu = round(((st_rec["cpu_ticks"] - prev_rec_ticks) / CLK_TCK) / dt * 100.0, 3) if cycle > 1 else 0.0
            prev_bg_ticks = st_bg["cpu_ticks"]
            prev_rec_ticks = st_rec["cpu_ticks"]
            prev_ts = now_m

            desk = gpu_and_desktop_health(qs_pid)
            part_dir = os.path.join(recv_dir, ".zendrop-tmp")
            orphan_parts = len([x for x in os.listdir(part_dir) if x.endswith(".part")]) if os.path.exists(part_dir) else 0

            sample = {
                "cycle": cycle,
                "elapsed_min": round(elapsed_sec / 60.0, 2),
                "timestamp": time.strftime("%H:%M:%S"),
                "tx_ok": tx_ok,
                "wayland_bg_pss_mib": st_bg["pss_mib"],
                "wayland_bg_fds": st_bg["fds"],
                "wayland_bg_threads": st_bg["threads"],
                "wayland_bg_cpu_pct": bg_cpu,
                "tls_recv_pss_mib": st_rec["pss_mib"],
                "tls_recv_fds": st_rec["fds"],
                "tls_recv_threads": st_rec["threads"],
                "tls_recv_cpu_pct": rec_cpu,
                "orphan_part_files": orphan_parts,
                **desk,
            }
            samples.append(sample)

            # Persist checkpoint incrementally so progress is observable & crash-safe
            interim = {
                "status": "RUNNING",
                "started_at": start_wall,
                "target_duration_min": DURATION_MIN,
                "elapsed_min": sample["elapsed_min"],
                "transfers_attempted": transfers_attempted,
                "transfers_verified": transfers_verified,
                "waves_exercised": waves_exercised,
                "settings_toggled": settings_toggled,
                "error_count": error_count,
                "samples": samples,
            }
            with open(OUT_JSON + ".tmp", "w") as f:
                json.dump(interim, f, indent=2)
            os.replace(OUT_JSON + ".tmp", OUT_JSON)
            print(f"[SOAK {sample['elapsed_min']:6.2f}m / {DURATION_MIN:.0f}m] "
                  f"bg_pss={st_bg['pss_mib']}MiB fds={st_bg['fds']} | "
                  f"recv_pss={st_rec['pss_mib']}MiB fds={st_rec['fds']} | "
                  f"tx={transfers_verified}/{transfers_attempted} waves={waves_exercised} | "
                  f"qs_pss={desk['quickshell_pss_mib']}MiB nv={desk['nvidia_dgpu_busy_pct']}%", flush=True)

            if elapsed_sec >= target_sec:
                break

            sleep_rem = min(INTERVAL_SEC, max(1.0, target_sec - (time.monotonic() - t_begin)))
            time.sleep(sleep_rem)

    finally:
        p_bg.terminate()
        _, bg_stderr = p_bg.communicate(timeout=5)
        p_rec.terminate()
        _, rec_stderr = p_rec.communicate(timeout=5)
        xfwm.terminate(); xfwm.wait(timeout=3)
        xvfb.terminate(); xvfb.wait(timeout=3)
        shutil.rmtree(tmp, ignore_errors=True)

    s0 = samples[0] if samples else {}
    sN = samples[-1] if samples else {}
    final = {
        "status": "COMPLETED" if error_count == 0 else "COMPLETED_WITH_ERRORS",
        "started_at": start_wall,
        "finished_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "actual_duration_min": round((time.monotonic() - t_begin) / 60.0, 2),
        "sample_count": len(samples),
        "transfers_attempted": transfers_attempted,
        "transfers_verified": transfers_verified,
        "waves_exercised": waves_exercised,
        "settings_toggled": settings_toggled,
        "error_count": error_count,
        "wayland_bg_pss_start_mib": s0.get("wayland_bg_pss_mib", 0),
        "wayland_bg_pss_end_mib": sN.get("wayland_bg_pss_mib", 0),
        "wayland_bg_pss_delta_mib": round(sN.get("wayland_bg_pss_mib", 0) - s0.get("wayland_bg_pss_mib", 0), 2),
        "wayland_bg_fd_delta": sN.get("wayland_bg_fds", 0) - s0.get("wayland_bg_fds", 0),
        "wayland_bg_thread_delta": sN.get("wayland_bg_threads", 0) - s0.get("wayland_bg_threads", 0),
        "tls_recv_pss_start_mib": s0.get("tls_recv_pss_mib", 0),
        "tls_recv_pss_end_mib": sN.get("tls_recv_pss_mib", 0),
        "tls_recv_pss_delta_mib": round(sN.get("tls_recv_pss_mib", 0) - s0.get("tls_recv_pss_mib", 0), 2),
        "tls_recv_fd_delta": sN.get("tls_recv_fds", 0) - s0.get("tls_recv_fds", 0),
        "quickshell_pss_start_mib": s0.get("quickshell_pss_mib", 0),
        "quickshell_pss_end_mib": sN.get("quickshell_pss_mib", 0),
        "bg_stderr_lines": len([x for x in bg_stderr.splitlines() if x.strip()]),
        "rec_stderr_lines": len([x for x in rec_stderr.splitlines() if x.strip()]),
        "samples": samples,
    }
    with open(OUT_JSON, "w") as f:
        json.dump(final, f, indent=2)
    print(f"\n=== 2-HOUR SOAK FINISHED: {transfers_verified}/{transfers_attempted} transfers, {waves_exercised} waves, {error_count} errors ===")
    sys.exit(0 if error_count == 0 else 1)


if __name__ == "__main__":
    main()
