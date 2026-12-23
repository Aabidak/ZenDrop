#!/usr/bin/env python3
"""ZenDrop v1.0 Reproducible Acceptance, Performance & Bounded Stability Harness."""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

BIN = os.environ.get("ZENDROP_BIN", "/home/kali/Projects/ZenDrop/build/zendrop")
CTEST_BIN = os.environ.get("ZENDROP_TEST_BIN", "/home/kali/Projects/ZenDrop/build/zendrop_tests")
OUT_JSON = sys.argv[1] if len(sys.argv) > 1 else "/tmp/zendrop_metrics.json"
SHOT_DIR = sys.argv[2] if len(sys.argv) > 2 else "/tmp/zendrop_shots"
os.makedirs(SHOT_DIR, exist_ok=True)


def read_proc_metrics(pid):
    pss_kb = 0
    rss_kb = 0
    vol_ctxt = 0
    nonvol_ctxt = 0
    threads = 0
    fds = 0
    cpu_ticks = 0
    try:
        with open(f"/proc/{pid}/smaps_rollup") as f:
            for ln in f:
                if ln.startswith("Pss:"):
                    pss_kb = int(ln.split()[1])
                elif ln.startswith("Rss:"):
                    rss_kb = int(ln.split()[1])
    except OSError:
        pass
    try:
        with open(f"/proc/{pid}/status") as f:
            for ln in f:
                if ln.startswith("voluntary_ctxt_switches:"):
                    vol_ctxt = int(ln.split()[1])
                elif ln.startswith("nonvoluntary_ctxt_switches:"):
                    nonvol_ctxt = int(ln.split()[1])
                elif ln.startswith("Threads:"):
                    threads = int(ln.split()[1])
    except OSError:
        pass
    try:
        fds = len(os.listdir(f"/proc/{pid}/fd"))
    except OSError:
        pass
    try:
        with open(f"/proc/{pid}/stat") as f:
            st = f.read().rsplit(")", 1)[1].split()
            cpu_ticks = int(st[11]) + int(st[12])
    except OSError:
        pass
    return {
        "pss_mib": round(pss_kb / 1024.0, 2),
        "rss_mib": round(rss_kb / 1024.0, 2),
        "vol_ctxt": vol_ctxt,
        "nonvol_ctxt": nonvol_ctxt,
        "threads": threads,
        "fds": fds,
        "cpu_ticks": cpu_ticks,
    }


def main():
    metrics = {
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "binary": BIN,
        "binary_size_mib": round(os.path.getsize(BIN) / (1024.0 * 1024.0), 2),
    }

    # 1. Run full C++ core + TLS 1.3 mTLS suite
    t0 = time.monotonic()
    r_core = subprocess.run([CTEST_BIN], capture_output=True, text=True, timeout=60)
    metrics["core_suite_rc"] = r_core.returncode
    metrics["core_suite_sec"] = round(time.monotonic() - t0, 2)
    m_sum = re.search(r"Summary:\s*(\d+)\s*passed,\s*(\d+)\s*failed", r_core.stdout)
    metrics["core_passed"] = int(m_sum.group(1)) if m_sum else 0
    metrics["core_failed"] = int(m_sum.group(2)) if m_sum else -1
    m_tp = re.search(r"throughput=([0-9.]+)\s*MiB/s\s*\((\d+)\s*ms\)", r_core.stdout)
    metrics["core_64mib_throughput_mib_s"] = float(m_tp.group(1)) if m_tp else 0.0
    m_setup = re.search(r"setup=(\d+)ms", r_core.stdout)
    metrics["tls13_setup_ms"] = int(m_setup.group(1)) if m_setup else -1
    print(f"[CORE] rc={r_core.returncode} passed={metrics['core_passed']} failed={metrics['core_failed']} "
          f"64MiB={metrics['core_64mib_throughput_mib_s']} MiB/s setup={metrics['tls13_setup_ms']}ms")

    # 2. Update installed .desktop & verify 0 hints
    home = os.path.expanduser("~")
    desktop_dst = os.path.join(home, ".local/share/applications/io.github.zendrop.ZenDrop.desktop")
    shutil.copy2("/home/kali/Projects/ZenDrop/assets/desktop/io.github.zendrop.ZenDrop.desktop", desktop_dst)
    subprocess.run(["update-desktop-database", os.path.dirname(desktop_dst)], check=False)
    r_dv = subprocess.run(["desktop-file-validate", desktop_dst], capture_output=True, text=True)
    metrics["desktop_validate_rc"] = r_dv.returncode
    metrics["desktop_validate_warnings"] = (r_dv.stdout + r_dv.stderr).strip()

    tmp = tempfile.mkdtemp(prefix="zendrop_bench_")
    try:
        # 3. Measure live Wayland GUI startup, Idle CPU, PSS/RSS, wakeups/s, FD count (T81, T82, T83)
        gui_home = os.path.join(tmp, "gui_idle")
        env_gui = dict(os.environ, ZENDROP_HOME=gui_home)
        subprocess.run([BIN, "settings", "set", "deviceName", "ZenDrop-Bench"], env=env_gui, check=True)
        subprocess.run([BIN, "settings", "set", "onboardingCompleted", "true"], env=env_gui, check=True)
        subprocess.run([BIN, "settings", "set", "themeMode", "caelestia"], env=env_gui, check=True)

        clk_tck = os.sysconf(os.sysconf_names["SC_CLK_TCK"])
        t_start = time.monotonic()
        p_gui = subprocess.Popen([BIN, "--tab", "3"], env=env_gui, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        # Wait until SingleInstance responds to `status --json` -> authentic ready latency!
        ready_ms = -1
        for _ in range(100):
            r_st = subprocess.run([BIN, "status", "--json"], env=env_gui, capture_output=True, text=True)
            if r_st.returncode == 0 and '"guiInstanceRunning": true' in r_st.stdout:
                ready_ms = round((time.monotonic() - t_start) * 1000.0, 1)
                break
            time.sleep(0.05)
        metrics["gui_startup_ready_ms"] = ready_ms

        # Let GUI settle 3s, then sample 10s quiet idle window!
        time.sleep(3.0)
        m0 = read_proc_metrics(p_gui.pid)
        t_i0 = time.monotonic()
        time.sleep(10.0)
        m1 = read_proc_metrics(p_gui.pid)
        dt_idle = time.monotonic() - t_i0
        idle_cpu_pct = round(((m1["cpu_ticks"] - m0["cpu_ticks"]) / clk_tck) / dt_idle * 100.0, 3)
        idle_wakeups_s = round((m1["vol_ctxt"] - m0["vol_ctxt"]) / dt_idle, 2)
        metrics["gui_idle"] = {
            "cpu_pct": idle_cpu_pct,
            "pss_mib": m1["pss_mib"],
            "rss_mib": m1["rss_mib"],
            "wakeups_per_sec": idle_wakeups_s,
            "threads": m1["threads"],
            "fds": m1["fds"],
        }
        print("[GUI IDLE]", metrics["gui_idle"])
        p_gui.terminate()
        _, gui_err = p_gui.communicate(timeout=5)
        metrics["gui_stderr_lines"] = len([x for x in gui_err.splitlines() if x.strip()])
        print("[GUI STDERR LINES]", metrics["gui_stderr_lines"], gui_err.strip()[:200])

        # 4. Measure Background-only / CLI Receiver idle memory & 128 MiB streaming memory stability (T86, T87, T89)
        recv_home = os.path.join(tmp, "recv_128")
        send_home = os.path.join(tmp, "send_128")
        recv_dir = os.path.join(tmp, "recv_128_files")
        os.makedirs(recv_dir, exist_ok=True)
        env_r = dict(os.environ, ZENDROP_HOME=recv_home)
        env_s = dict(os.environ, ZENDROP_HOME=send_home)
        subprocess.run([BIN, "settings", "set", "deviceName", "Bench-Recv"], env=env_r, check=True)
        subprocess.run([BIN, "settings", "set", "receiveDir", recv_dir], env=env_r, check=True)
        subprocess.run([BIN, "settings", "set", "deviceName", "Bench-Send"], env=env_s, check=True)

        p_rec = subprocess.Popen([BIN, "receive"], env=env_r, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        pair_uri = None
        for _ in range(10):
            ln = p_rec.stdout.readline()
            if ln.startswith("Pair URI: "):
                pair_uri = ln.split("Pair URI: ", 1)[1].strip()
                break
        time.sleep(1.0)
        rec_before = read_proc_metrics(p_rec.pid)

        # Measure real live Avahi discovery latency (T84)
        td0 = time.monotonic()
        r_disc = subprocess.run([BIN, "discover", "--timeout", "2", "--json"], env=env_s, capture_output=True, text=True)
        peers_found = json.loads(r_disc.stdout) if r_disc.returncode == 0 else []
        metrics["discovery_peers_found"] = len(peers_found)
        metrics["discovery_window_ms"] = round((time.monotonic() - td0) * 1000.0, 1)
        metrics["discovery_host_resolved"] = peers_found[0]["host"] if peers_found else ""

        # Create real 128 MiB test payload
        big_file = os.path.join(tmp, "payload_128mib.bin")
        chunk1m = os.urandom(1024 * 1024)
        h_exp = hashlib.sha256()
        with open(big_file, "wb") as f:
            for _ in range(128):
                f.write(chunk1m)
                h_exp.update(chunk1m)
        exp_sha = h_exp.hexdigest()

        # Concurrent Hyprland IPC responsiveness measurement DURING 128 MiB encrypted transfer (T89)
        p_rec.stdin.write("y\ny\n")
        p_rec.stdin.flush()
        tx0 = time.monotonic()
        p_snd = subprocess.Popen([BIN, "send", big_file, "--qr", pair_uri], env=env_s, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        hypr_latencies = []
        peak_recv_pss = rec_before["pss_mib"]
        peak_send_pss = 0.0
        while p_snd.poll() is None:
            th0 = time.monotonic()
            subprocess.run(["hyprctl", "activewindow", "-j"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            hypr_latencies.append((time.monotonic() - th0) * 1000.0)
            mr = read_proc_metrics(p_rec.pid)
            ms = read_proc_metrics(p_snd.pid)
            peak_recv_pss = max(peak_recv_pss, mr["pss_mib"])
            peak_send_pss = max(peak_send_pss, ms["pss_mib"])
            time.sleep(0.05)
        tx_sec = time.monotonic() - tx0
        rec_after = read_proc_metrics(p_rec.pid)
        out_s, err_s = p_snd.communicate()
        dst_big = os.path.join(recv_dir, "payload_128mib.bin")
        h_act = hashlib.sha256()
        with open(dst_big, "rb") as f:
            while True:
                b = f.read(1024 * 1024)
                if not b:
                    break
                h_act.update(b)
        sha_match = (h_act.hexdigest() == exp_sha)
        metrics["transfer_128mib"] = {
            "rc": p_snd.returncode,
            "sha256_verified": sha_match,
            "elapsed_sec": round(tx_sec, 3),
            "throughput_mib_s": round(128.0 / max(0.01, tx_sec), 1),
            "receiver_pss_before_mib": rec_before["pss_mib"],
            "receiver_pss_peak_mib": peak_recv_pss,
            "receiver_pss_after_mib": rec_after["pss_mib"],
            "sender_pss_peak_mib": peak_send_pss,
            "hyprctl_ipc_avg_ms": round(sum(hypr_latencies) / max(1, len(hypr_latencies)), 2),
            "hyprctl_ipc_max_ms": round(max(hypr_latencies) if hypr_latencies else 0.0, 2),
        }
        print("[128 MiB STREAM]", metrics["transfer_128mib"])

        # 5. Bounded Stability Soak (T90): 12 consecutive transfers + FD/PSS/temp-file leak check!
        soak_fds_start = rec_after["fds"]
        soak_pss_start = rec_after["pss_mib"]
        soak_ok = 0
        small_f = os.path.join(tmp, "soak_256k.bin")
        with open(small_f, "wb") as f:
            f.write(os.urandom(256 * 1024))
        for i in range(12):
            p_rec.stdin.write("y\ny\n")
            p_rec.stdin.flush()
            r_it = subprocess.run([BIN, "send", small_f, "--qr", pair_uri], env=env_s, capture_output=True, text=True, timeout=15)
            if r_it.returncode == 0:
                soak_ok += 1
        time.sleep(0.5)
        soak_end = read_proc_metrics(p_rec.pid)
        tmp_dir_path = os.path.join(recv_dir, ".zendrop-tmp")
        leftover_parts = [x for x in os.listdir(tmp_dir_path) if x.endswith(".part")] if os.path.exists(tmp_dir_path) else []
        metrics["soak"] = {
            "iterations": 12,
            "succeeded": soak_ok,
            "fds_start": soak_fds_start,
            "fds_end": soak_end["fds"],
            "fd_delta": soak_end["fds"] - soak_fds_start,
            "pss_start_mib": soak_pss_start,
            "pss_end_mib": soak_end["pss_mib"],
            "pss_delta_mib": round(soak_end["pss_mib"] - soak_pss_start, 2),
            "leftover_part_files": len(leftover_parts),
        }
        print("[SOAK 12x]", metrics["soak"])
        p_rec.terminate()
        p_rec.wait(timeout=4)

        # 6. Live Wayland GPU Fluid Wave Overlay Frame-Timing (T40, T41, T42, T43, T46, T55, T88)
        wave_modes = {}
        for mode_id, name in [(1, "confirmed_wave"), (2, "complete_ripple")]:
            pw = subprocess.Popen([BIN, "--preview-wave", str(mode_id)], env=env_gui, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            time.sleep(2.9)
            pw.terminate()
            ow, ew = pw.communicate(timeout=4)
            m_js = re.search(r'(\{"overlayMetrics":.*\})', ow)
            if m_js:
                wave_modes[name] = json.loads(m_js.group(1))["overlayMetrics"]
            else:
                wave_modes[name] = {"raw": ow.strip(), "err": ew.strip()}
            time.sleep(0.2)
        layers_post = subprocess.check_output(["hyprctl", "layers"], text=True)
        metrics["wayland_overlay"] = wave_modes
        metrics["wayland_layers_cleaned"] = ("zendrop-overlay" not in layers_post)
        print("[WAYLAND OVERLAY METRICS]", wave_modes, "cleaned=", metrics["wayland_layers_cleaned"])

        # 7. Live Isolated XFCE/X11 Composited Fluid Wave Frame-Timing & Clean Screenshot (T39)
        xvfb = subprocess.Popen(["Xvfb", ":97", "-screen", "0", "1280x720x24", "+extension", "RANDR", "+extension", "RENDER", "+extension", "Composite"],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.8)
        env_x = dict(os.environ)
        env_x.pop("WAYLAND_DISPLAY", None)
        env_x.pop("HYPRLAND_INSTANCE_SIGNATURE", None)
        env_x.update({"DISPLAY": ":97", "XDG_SESSION_TYPE": "x11", "XDG_CURRENT_DESKTOP": "XFCE",
                      "QT_QPA_PLATFORM": "xcb", "ZENDROP_HOME": os.path.join(tmp, "x11_bench")})
        xfwm = subprocess.Popen(["xfwm4", "--compositor=on"], env=env_x, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
        subprocess.run([BIN, "settings", "set", "deviceName", "Kali-XFCE"], env=env_x, check=True)
        subprocess.run([BIN, "settings", "set", "onboardingCompleted", "true"], env=env_x, check=True)
        subprocess.run([BIN, "settings", "set", "discoverable", "true"], env=env_x, check=True)
        subprocess.run([BIN, "settings", "set", "themeMode", "dark"], env=env_x, check=True)

        px = subprocess.Popen([BIN, "--preview-wave", "1"], env=env_x, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        time.sleep(0.92)
        subprocess.run(["import", "-window", "root", os.path.join(SHOT_DIR, "10_xfce_x11_wave_clean.png")], env=env_x, check=True)
        time.sleep(3.0)
        px.terminate()
        ox, _ = px.communicate(timeout=4)
        mx = re.search(r'(\{"overlayMetrics":.*\})', ox)
        metrics["x11_overlay"] = json.loads(mx.group(1))["overlayMetrics"] if mx else {"raw": ox.strip()}
        print("[X11 OVERLAY METRICS]", metrics["x11_overlay"])

        xfwm.terminate(); xfwm.wait(timeout=4)
        xvfb.terminate(); xvfb.wait(timeout=4)

        # 8. Test Reduced Motion (T47) & Animations Disabled (T48)
        subprocess.run([BIN, "settings", "set", "animationsEnabled", "false"], env=env_gui, check=True)
        p_dis = subprocess.Popen([BIN, "--preview-wave", "1"], env=env_gui, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        time.sleep(1.0)
        layers_dis = subprocess.check_output(["hyprctl", "layers"], text=True)
        metrics["animations_disabled_no_overlay"] = ("zendrop-overlay" not in layers_dis)
        p_dis.terminate(); p_dis.wait(timeout=4)
        print("[ANIMATIONS DISABLED NO OVERLAY]", metrics["animations_disabled_no_overlay"])

    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    with open(OUT_JSON, "w") as f:
        json.dump(metrics, f, indent=2)
    print(f"\nSaved verified metrics to {OUT_JSON}")


if __name__ == "__main__":
    main()
