#!/usr/bin/env python3
"""
ZenDrop Bounded 4-Hour Stability & Resource-Invariance Assurance Harness.
- Self-terminating (zero permanent monitoring daemon).
- Supports isolated `--offscreen-x11` (Xvfb + xfwm4 --compositor=on) + private D-Bus session
  so 4-hour monitoring never flashes overlays, tray icons, or toasts onto the user's live desktop.
- Spreads periodic TLS 1.3 transfers and composited overlay notifications across the full
  4-hour wall-clock window while writing atomic 60-second JSON telemetry checkpoints.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import sqlite3
import subprocess
import tempfile
import time


def parse_smaps_rollup(pid: int) -> dict:
    res = {}
    try:
        with open(f"/proc/{pid}/smaps_rollup") as f:
            for line in f:
                m = re.match(r"^([A-Za-z_]+):\s+(\d+)\s+kB", line)
                if m:
                    res[m.group(1)] = int(m.group(2))
    except Exception:
        pass
    return res


def proc_cpu_ticks(pid: int) -> int:
    try:
        parts = open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()
        return int(parts[11]) + int(parts[12])
    except Exception:
        return 0


def proc_ctxt_switches(pid: int) -> int:
    total = 0
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith(("voluntary_ctxt_switches:", "nonvoluntary_ctxt_switches:")):
                    total += int(line.split()[1])
    except Exception:
        pass
    return total


def count_fds(pid: int) -> int:
    try:
        return len(os.listdir(f"/proc/{pid}/fd"))
    except Exception:
        return 0


def count_sockets(pid: int) -> int:
    cnt = 0
    try:
        for fd in os.listdir(f"/proc/{pid}/fd"):
            target = os.readlink(f"/proc/{pid}/fd/{fd}")
            if target.startswith("socket:"):
                cnt += 1
    except Exception:
        pass
    return cnt


def gpu_snapshot() -> dict:
    snap = {
        "igpu_busy_pct": 0,
        "igpu_vram_mib": 0.0,
        "dgpu_pstate": "N/A",
        "dgpu_util_pct": 0,
        "dgpu_vram_mib": 0,
        "zendrop_on_dgpu": False
    }
    try:
        if os.path.exists("/sys/class/drm/card0/device/gpu_busy_percent"):
            snap["igpu_busy_pct"] = int(open("/sys/class/drm/card0/device/gpu_busy_percent").read().strip())
        if os.path.exists("/sys/class/drm/card0/device/mem_info_vram_used"):
            snap["igpu_vram_mib"] = round(int(open("/sys/class/drm/card0/device/mem_info_vram_used").read().strip()) / 1048576.0, 2)
    except Exception:
        pass
    try:
        out = subprocess.check_output(
            ["nvidia-smi", "--query-gpu=pstate,utilization.gpu,memory.used", "--format=csv,noheader,nounits"],
            text=True, timeout=3
        ).strip()
        procs = subprocess.check_output(
            ["nvidia-smi", "--query-compute-apps=pid,process_name", "--format=csv,noheader"],
            text=True, timeout=3
        ).strip()
        p = [x.strip() for x in out.split(",")]
        snap["dgpu_pstate"] = p[0]
        snap["dgpu_util_pct"] = int(p[1])
        snap["dgpu_vram_mib"] = int(p[2])
        snap["zendrop_on_dgpu"] = "zendrop" in procs.lower()
    except Exception:
        pass
    return snap


def atomic_write_json(path: str, data: dict):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    os.replace(tmp, path)


def start_isolated_dbus(root_dir: str):
    empty_svc = os.path.join(root_dir, "empty_dbus_services")
    os.makedirs(empty_svc, exist_ok=True)
    conf_path = os.path.join(root_dir, "isolated_dbus.conf")
    with open(conf_path, "w", encoding="utf-8") as f:
        f.write(f"""<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir={root_dir}</listen>
  <servicedir>{empty_svc}</servicedir>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
""")
    proc = subprocess.Popen(
        ["dbus-daemon", "--config-file", conf_path, "--nofork", "--print-address=1"],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True
    )
    addr = proc.stdout.readline().strip()
    return proc, addr


def make_isolated_env(home_dir: str, rt_dir: str, x11_display: str = "", dbus_addr: str = "") -> dict:
    os.makedirs(os.path.join(home_dir, "config"), exist_ok=True)
    os.makedirs(rt_dir, exist_ok=True)
    os.chmod(rt_dir, 0o700)
    env = os.environ.copy()
    env["ZENDROP_HOME"] = home_dir
    env["NO_AT_BRIDGE"] = "1"
    env["ZENDROP_MUTE_AUDIO"] = "1"
    if dbus_addr:
        env["DBUS_SESSION_BUS_ADDRESS"] = dbus_addr
    if x11_display:
        env["DISPLAY"] = x11_display
        env["QT_QPA_PLATFORM"] = "xcb"
        env.pop("WAYLAND_DISPLAY", None)
        env.pop("HYPRLAND_INSTANCE_SIGNATURE", None)
        env.pop("XDG_CURRENT_DESKTOP", None)
    else:
        orig_rt = env.get("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}")
        wl = env.get("WAYLAND_DISPLAY", "wayland-1")
        for item in [wl, f"{wl}.lock", "bus", "hypr"]:
            src = os.path.join(orig_rt, item)
            dst = os.path.join(rt_dir, item)
            if os.path.exists(src) and not os.path.exists(dst):
                os.symlink(src, dst)
    env["XDG_RUNTIME_DIR"] = rt_dir
    return env


def main():
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default=os.path.join(repo_root, "build", "zendrop"))
    ap.add_argument("--output", required=True)
    ap.add_argument("--hours", type=float, default=0.0, help="Bounded wall-clock soak duration in hours (e.g. 4.0)")
    ap.add_argument("--accelerated-cycles", type=int, default=50, help="Transfers when --hours == 0")
    ap.add_argument("--overlay-cycles", type=int, default=10, help="Overlays when --hours == 0")
    ap.add_argument("--offscreen-x11", action="store_true", help="Isolate inside offscreen Xvfb + xfwm4 compositor")
    ap.add_argument("--x11-display", default=":98")
    ap.add_argument("--sample-interval-sec", type=float, default=60.0)
    ap.add_argument("--transfer-every-sec", type=float, default=120.0)
    ap.add_argument("--overlay-every-sec", type=float, default=600.0)
    args = ap.parse_args()

    clk_tck = os.sysconf(os.sysconf_names["SC_CLK_TCK"])
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    base_tmp = os.environ.get("ZENDROP_SCRATCH_DIR", tempfile.gettempdir())
    os.makedirs(base_tmp, exist_ok=True)
    root = tempfile.mkdtemp(prefix="zd_soak_run_", dir=base_tmp)
    start_iso = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    t_start = time.monotonic()

    dbus_proc = None
    xvfb_proc = None
    xfwm_proc = None
    rx_proc = None

    try:
        dbus_addr = ""
        x_disp = ""
        if args.offscreen_x11:
            dbus_proc, dbus_addr = start_isolated_dbus(root)
            x_disp = args.x11_display
            xvfb_proc = subprocess.Popen(
                ["Xvfb", x_disp, "-screen", "0", "1920x1080x24", "+extension", "COMPOSITE", "+extension", "RENDER", "+extension", "GLX"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
            )
            time.sleep(0.6)
            wm_env = os.environ.copy()
            wm_env["DISPLAY"] = x_disp
            wm_env["DBUS_SESSION_BUS_ADDRESS"] = dbus_addr
            wm_env.pop("WAYLAND_DISPLAY", None)
            xfwm_proc = subprocess.Popen(
                ["xfwm4", "--compositor=on", "--daemon"],
                env=wm_env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
            )
            for _ in range(30):
                time.sleep(0.15)
                try:
                    cm = subprocess.check_output(["xprop", "-display", x_disp, "-root", "_NET_WM_CM_S0"],
                                                 text=True, stderr=subprocess.DEVNULL, timeout=2)
                    if "0x" in cm and "0x0" not in cm.strip().split()[-1]:
                        break
                except Exception:
                    pass

        rx_home = os.path.join(root, "rx_home")
        rx_rt = os.path.join(root, "rx_rt")
        rx_env = make_isolated_env(rx_home, rx_rt, x_disp, dbus_addr)
        rx_out = os.path.join(rx_home, "received")
        rx_tmp_part = os.path.join(rx_out, ".zendrop-tmp")
        os.makedirs(rx_out, exist_ok=True)

        tx_home = os.path.join(root, "tx_home")
        tx_rt = os.path.join(root, "tx_rt")
        tx_env = make_isolated_env(tx_home, tx_rt, x_disp, dbus_addr)

        tx_st = json.loads(subprocess.check_output([args.binary, "status", "--json"], env=tx_env, text=True))
        subprocess.check_output([args.binary, "status", "--json"], env=rx_env, text=True)

        tx_pub = subprocess.check_output([
            "openssl", "x509", "-in", os.path.join(tx_home, "data/identity/device.crt"), "-pubkey", "-noout"
        ])
        spki_der = subprocess.check_output(["openssl", "pkey", "-pubin", "-outform", "DER"], input=tx_pub)
        tx_fp = hashlib.sha256(spki_der).hexdigest()

        with open(os.path.join(rx_home, "config/settings.json"), "w") as f:
            json.dump({
                "deviceName": "Soak-Receiver",
                "onboardingCompleted": True,
                "receiveDir": rx_out,
                "requireRequestConfirm": False,
                "requireTransferConfirm": False,
                "animationsEnabled": True,
                "respectDnd": False,
                "respectFullscreen": False,
                "backgroundReceiving": True,
                "zendropEnabled": True,
                "conflictPolicy": "replace"
            }, f)

        con = sqlite3.connect(os.path.join(rx_home, "data/zendrop.sqlite"))
        con.execute(
            "INSERT OR REPLACE INTO trusted_peers (device_id, fingerprint, display_name, avatar_id, auto_accept, added_at, last_seen) VALUES (?,?,?,?,?,?,?)",
            (tx_st["deviceId"], tx_fp, "Soak-Sender", "wave", 1, int(time.time()), int(time.time()))
        )
        con.commit()
        con.close()

        payload_path = os.path.join(root, "soak_payload_1m.bin")
        payload_bytes = os.urandom(1024 * 1024)
        with open(payload_path, "wb") as f:
            f.write(payload_bytes)
        exp_sha = hashlib.sha256(payload_bytes).hexdigest()

        rx_proc = subprocess.Popen([args.binary, "--background"], env=rx_env,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.8)
        rx_port = json.loads(subprocess.check_output([args.binary, "status", "--json"], env=rx_env, text=True))["live"]["listenPort"]

        samples = []
        overlay_runs = []
        transfers_attempted = 0
        transfers_ok = 0
        transfers_failed = 0

        last_sample_t = time.monotonic()
        last_cpu_ticks = proc_cpu_ticks(rx_proc.pid)
        last_ctxt = proc_ctxt_switches(rx_proc.pid)

        def count_temp_parts() -> int:
            c1 = len([fn for fn in os.listdir(rx_out) if fn.endswith(".part")]) if os.path.isdir(rx_out) else 0
            c2 = len([fn for fn in os.listdir(rx_tmp_part) if fn.endswith(".part")]) if os.path.isdir(rx_tmp_part) else 0
            return c1 + c2

        def build_summary(in_progress: bool) -> dict:
            elapsed_s = round(time.monotonic() - t_start, 2)
            total_cpu_s = round((samples[-1]["cpu_ticks"] - samples[0]["cpu_ticks"]) / float(clk_tck), 3) if samples else 0.0
            pss_vals = [s["pss_mib"] for s in samples] or [0.0]
            rss_vals = [s["rss_mib"] for s in samples] or [0.0]
            fd_vals = [s["open_fds"] for s in samples] or [0]
            sock_vals = [s["open_sockets"] for s in samples] or [0]
            return {
                "mode": "4h_bounded_wall_clock" if args.hours >= 3.99 else "bounded_endurance_soak",
                "in_progress": in_progress,
                "isolated_offscreen_x11": args.offscreen_x11,
                "started_at": start_iso,
                "updated_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                "completed_at": "" if in_progress else time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                "target_hours": args.hours,
                "wall_clock_seconds": elapsed_s,
                "wall_clock_hours": round(elapsed_s / 3600.0, 4),
                "sample_count": len(samples),
                "transfers_attempted": transfers_attempted,
                "transfers_verified_sha256": transfers_ok,
                "transfers_failed": transfers_failed,
                "overlay_cycles": len(overlay_runs),
                "initial_pss_mib": samples[0]["pss_mib"] if samples else 0.0,
                "final_pss_mib": samples[-1]["pss_mib"] if samples else 0.0,
                "min_pss_mib": min(pss_vals),
                "max_pss_mib": max(pss_vals),
                "net_pss_delta_mib": round((samples[-1]["pss_mib"] - samples[0]["pss_mib"]), 2) if samples else 0.0,
                "initial_rss_mib": samples[0]["rss_mib"] if samples else 0.0,
                "final_rss_mib": samples[-1]["rss_mib"] if samples else 0.0,
                "max_rss_mib": max(rss_vals),
                "initial_fds": samples[0]["open_fds"] if samples else 0,
                "final_fds": samples[-1]["open_fds"] if samples else 0,
                "max_fds": max(fd_vals),
                "net_fd_delta": (samples[-1]["open_fds"] - samples[0]["open_fds"]) if samples else 0,
                "initial_sockets": samples[0]["open_sockets"] if samples else 0,
                "final_sockets": samples[-1]["open_sockets"] if samples else 0,
                "max_sockets": max(sock_vals),
                "final_orphan_part_files": samples[-1]["orphan_part_files"] if samples else 0,
                "total_daemon_cpu_sec": total_cpu_s,
                "mean_daemon_cpu_pct": round((total_cpu_s / max(1.0, elapsed_s)) * 100.0, 4),
                "gpu_final": samples[-1]["gpu"] if samples else gpu_snapshot(),
                "overlay_runs": overlay_runs,
                "samples": samples
            }

        def record_sample(phase_label: str):
            nonlocal last_sample_t, last_cpu_ticks, last_ctxt
            now_t = time.monotonic()
            dt = max(0.05, now_t - last_sample_t)
            cur_cpu = proc_cpu_ticks(rx_proc.pid)
            cur_ctxt = proc_ctxt_switches(rx_proc.pid)
            cpu_pct = round((((cur_cpu - last_cpu_ticks) / float(clk_tck)) / dt) * 100.0, 3) if samples else 0.0
            wakeups_hz = round((cur_ctxt - last_ctxt) / dt, 2) if samples else 0.0
            last_sample_t = now_t
            last_cpu_ticks = cur_cpu
            last_ctxt = cur_ctxt

            sr = parse_smaps_rollup(rx_proc.pid)
            samples.append({
                "t_sec": round(now_t - t_start, 2),
                "wall_iso": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                "phase": phase_label,
                "transfers_done": transfers_ok,
                "overlays_done": len(overlay_runs),
                "pss_mib": round(sr.get("Pss", 0) / 1024.0, 2),
                "rss_mib": round(sr.get("Rss", 0) / 1024.0, 2),
                "private_dirty_mib": round(sr.get("Private_Dirty", 0) / 1024.0, 2),
                "open_fds": count_fds(rx_proc.pid),
                "open_sockets": count_sockets(rx_proc.pid),
                "orphan_part_files": count_temp_parts(),
                "cpu_ticks": cur_cpu,
                "cpu_pct_interval": max(0.0, cpu_pct),
                "wakeups_per_sec": max(0.0, wakeups_hz),
                "gpu": gpu_snapshot()
            })
            atomic_write_json(args.output, build_summary(in_progress=True))

        def do_one_transfer():
            nonlocal transfers_attempted, transfers_ok, transfers_failed
            transfers_attempted += 1
            dst_file = os.path.join(rx_out, "soak_payload_1m.bin")
            try:
                if os.path.exists(dst_file):
                    os.remove(dst_file)
                r = subprocess.run(
                    [args.binary, "send", "--to", f"127.0.0.1:{rx_port}", "--", payload_path],
                    env=tx_env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=35
                )
                if r.returncode == 0 and os.path.exists(dst_file):
                    h = hashlib.sha256(open(dst_file, "rb").read()).hexdigest()
                    if h == exp_sha:
                        transfers_ok += 1
                    else:
                        transfers_failed += 1
                else:
                    transfers_failed += 1
            except Exception:
                transfers_failed += 1

        def do_one_overlay(tag_num: int):
            try:
                subprocess.run([args.binary, "--ipc-cmd", '{"action":"preview_wave","mode":1}'],
                               env=rx_env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=8)
                time.sleep(8.2)
                raw_m = subprocess.check_output(
                    [args.binary, "--ipc-cmd", '{"action":"overlay_metrics"}'],
                    env=rx_env, text=True, timeout=8
                ).strip()
                if raw_m:
                    om = json.loads(raw_m)
                    om["index"] = tag_num
                    om["t_sec"] = round(time.monotonic() - t_start, 2)
                    overlay_runs.append(om)
            except Exception as exc:
                overlay_runs.append({"index": tag_num, "t_sec": round(time.monotonic() - t_start, 2), "error": str(exc)})

        record_sample("baseline_idle")

        if args.hours > 0.0:
            target_sec = args.hours * 3600.0
            next_sample = t_start + args.sample_interval_sec
            next_xfer = t_start + min(15.0, args.transfer_every_sec)
            next_ov = t_start + min(30.0, args.overlay_every_sec)

            while True:
                now = time.monotonic()
                elapsed = now - t_start
                if elapsed >= target_sec:
                    break
                if rx_proc.poll() is not None:
                    raise RuntimeError(f"Background receiver exited unexpectedly with code {rx_proc.returncode}")

                if now >= next_xfer:
                    do_one_transfer()
                    next_xfer = time.monotonic() + args.transfer_every_sec

                if now >= next_ov and (target_sec - (time.monotonic() - t_start)) > 12.0:
                    do_one_overlay(len(overlay_runs) + 1)
                    next_ov = time.monotonic() + args.overlay_every_sec

                now = time.monotonic()
                if now >= next_sample:
                    record_sample("periodic_4h_monitor")
                    next_sample = now + args.sample_interval_sec

                wake_at = min(t_start + target_sec, next_sample, next_xfer, next_ov)
                sleep_dur = max(0.2, min(5.0, wake_at - time.monotonic()))
                time.sleep(sleep_dur)
        else:
            overlay_every = max(1, args.accelerated_cycles // max(1, args.overlay_cycles))
            for c in range(1, args.accelerated_cycles + 1):
                t0 = time.monotonic()
                do_one_transfer()
                if c % overlay_every == 0 and len(overlay_runs) < args.overlay_cycles:
                    do_one_overlay(c)
                else:
                    rem = 2.62 - (time.monotonic() - t0)
                    if rem > 0:
                        time.sleep(rem)
                if c % 5 == 0 or c == 1 or c == args.accelerated_cycles:
                    record_sample("transfer_churn")

        time.sleep(3.0)
        record_sample("post_soak_quiescent")

        rx_proc.terminate()
        rx_proc.wait(timeout=5)
        rx_proc = None

        final_summary = build_summary(in_progress=False)
        atomic_write_json(args.output, final_summary)
        print(json.dumps({k: v for k, v in final_summary.items() if k != "samples"}, indent=2))
    finally:
        for p in (rx_proc, xfwm_proc, xvfb_proc, dbus_proc):
            if p is not None and p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=3)
                except Exception:
                    p.kill()
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    main()
