#!/usr/bin/env python3
"""
ZenDrop Bounded Stability & Resource-Invariance Assurance Harness.
- Self-terminating (zero permanent monitoring daemon).
- Supports both `--hours 4.0` wall-clock endurance soak and `--accelerated-cycles N`
  high-churn transfer + 144 Hz GPU RHI notification soak.
- Records PSS, RSS, Private_Dirty, CPU time, context-switch wakeups, NVIDIA dGPU state,
  open file descriptors, open sockets, temp .part/.zip cleanup, and 144 Hz presentation metrics.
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


def dgpu_snapshot() -> dict:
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
        return {
            "pstate": p[0],
            "gpu_util_pct": int(p[1]),
            "vram_mib": int(p[2]),
            "zendrop_on_dgpu": "zendrop" in procs.lower()
        }
    except Exception:
        return {"pstate": "N/A", "gpu_util_pct": 0, "vram_mib": 0, "zendrop_on_dgpu": False}


def make_isolated_env(home_dir: str, rt_dir: str) -> dict:
    os.makedirs(os.path.join(home_dir, "config"), exist_ok=True)
    os.makedirs(rt_dir, exist_ok=True)
    os.chmod(rt_dir, 0o700)
    env = os.environ.copy()
    env["ZENDROP_HOME"] = home_dir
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
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default="/home/kali/Projects/ZenDrop/build/zendrop")
    ap.add_argument("--output", required=True)
    ap.add_argument("--hours", type=float, default=0.0, help="Wall-clock soak duration in hours (e.g. 4.0)")
    ap.add_argument("--accelerated-cycles", type=int, default=50, help="Number of back-to-back encrypted transfer cycles")
    ap.add_argument("--overlay-cycles", type=int, default=10, help="Number of live 144 Hz GPU RHI overlay lifecycles")
    args = ap.parse_args()

    clk_tck = os.sysconf(os.sysconf_names["SC_CLK_TCK"])
    root = tempfile.mkdtemp(prefix="zd_soak_")
    start_iso = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    t_start = time.monotonic()

    try:
        rx_home = os.path.join(root, "rx_home")
        rx_rt = os.path.join(root, "rx_rt")
        rx_env = make_isolated_env(rx_home, rx_rt)
        rx_out = os.path.join(rx_home, "received")
        os.makedirs(rx_out, exist_ok=True)

        tx_home = os.path.join(root, "tx_home")
        tx_rt = os.path.join(root, "tx_rt")
        tx_env = make_isolated_env(tx_home, tx_rt)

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

        payload_path = os.path.join(root, "soak_payload_512k.bin")
        payload_bytes = os.urandom(512 * 1024)
        with open(payload_path, "wb") as f:
            f.write(payload_bytes)
        exp_sha = hashlib.sha256(payload_bytes).hexdigest()

        rx_proc = subprocess.Popen([args.binary, "--background"], env=rx_env,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.8)
        rx_port = json.loads(subprocess.check_output([args.binary, "status", "--json"], env=rx_env, text=True))["live"]["listenPort"]

        samples = []
        overlay_runs = []
        transfers_ok = 0
        transfers_failed = 0

        def record_sample(phase_label: str, cycle_num: int):
            sr = parse_smaps_rollup(rx_proc.pid)
            part_rem = [fn for fn in os.listdir(rx_out) if fn.endswith(".part")]
            samples.append({
                "t_sec": round(time.monotonic() - t_start, 2),
                "phase": phase_label,
                "cycle": cycle_num,
                "pss_mib": round(sr.get("Pss", 0) / 1024.0, 2),
                "rss_mib": round(sr.get("Rss", 0) / 1024.0, 2),
                "private_dirty_mib": round(sr.get("Private_Dirty", 0) / 1024.0, 2),
                "open_fds": count_fds(rx_proc.pid),
                "open_sockets": count_sockets(rx_proc.pid),
                "orphan_part_files": len(part_rem),
                "cpu_ticks": proc_cpu_ticks(rx_proc.pid),
                "ctxt_switches": proc_ctxt_switches(rx_proc.pid)
            })

        record_sample("baseline_idle", 0)

        overlay_every = max(1, args.accelerated_cycles // max(1, args.overlay_cycles))
        for c in range(1, args.accelerated_cycles + 1):
            t_cycle0 = time.monotonic()
            r = subprocess.run(
                [args.binary, "send", "--to", f"127.0.0.1:{rx_port}", "--", payload_path],
                env=tx_env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=20
            )
            dst_file = os.path.join(rx_out, "soak_payload_512k.bin")
            if r.returncode == 0 and os.path.exists(dst_file):
                h = hashlib.sha256(open(dst_file, "rb").read()).hexdigest()
                if h == exp_sha:
                    transfers_ok += 1
                else:
                    transfers_failed += 1
            else:
                transfers_failed += 1

            if c % overlay_every == 0 and len(overlay_runs) < args.overlay_cycles:
                subprocess.run([args.binary, "--ipc-cmd", '{"action":"preview_wave","mode":1}'],
                               env=rx_env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=5)
                time.sleep(4.2)
                raw_m = subprocess.check_output(
                    [args.binary, "--ipc-cmd", '{"action":"overlay_metrics"}'],
                    env=rx_env, text=True, timeout=5
                ).strip()
                if raw_m:
                    om = json.loads(raw_m)
                    om["cycle"] = c
                    overlay_runs.append(om)
            else:
                # Respect TransferEngine's 24 new-TCP-handshakes / 60s anti-DoS rate limiter (~2.6s spacing)
                rem_wait = 2.62 - (time.monotonic() - t_cycle0)
                if rem_wait > 0:
                    time.sleep(rem_wait)

            if c % 5 == 0 or c == 1 or c == args.accelerated_cycles:
                record_sample("transfer_churn", c)

        # Optional extended wall-clock idle/periodic endurance tail if --hours > 0
        target_sec = args.hours * 3600.0
        while (time.monotonic() - t_start) < target_sec:
            time.sleep(min(60.0, max(1.0, target_sec - (time.monotonic() - t_start))))
            record_sample("wall_clock_soak", transfers_ok)

        # Final idle settle sample (3s quiescence check)
        c0 = proc_ctxt_switches(rx_proc.pid)
        cpu0 = proc_cpu_ticks(rx_proc.pid)
        time.sleep(4.0)
        c1 = proc_ctxt_switches(rx_proc.pid)
        cpu1 = proc_cpu_ticks(rx_proc.pid)
        record_sample("post_soak_quiescent", transfers_ok)

        dgpu_end = dgpu_snapshot()
        rx_proc.terminate()
        rx_proc.wait(timeout=5)

        elapsed_s = round(time.monotonic() - t_start, 2)
        total_cpu_s = round((samples[-1]["cpu_ticks"] - samples[0]["cpu_ticks"]) / float(clk_tck), 3)
        quiescent_cpu_pct = round(((cpu1 - cpu0) / float(clk_tck)) / 4.0 * 100.0, 3)
        quiescent_wakeups_hz = round((c1 - c0) / 4.0, 2)

        pss_vals = [s["pss_mib"] for s in samples]
        fd_vals = [s["open_fds"] for s in samples]

        summary = {
            "mode": "4h_wall_clock" if args.hours >= 4.0 else "accelerated_high_churn_endurance_soak",
            "started_at": start_iso,
            "completed_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
            "wall_clock_seconds": elapsed_s,
            "transfers_attempted": args.accelerated_cycles,
            "transfers_verified_sha256": transfers_ok,
            "transfers_failed": transfers_failed,
            "overlay_144hz_cycles": len(overlay_runs),
            "initial_pss_mib": samples[0]["pss_mib"],
            "final_pss_mib": samples[-1]["pss_mib"],
            "min_pss_mib": min(pss_vals),
            "max_pss_mib": max(pss_vals),
            "net_pss_delta_mib": round(samples[-1]["pss_mib"] - samples[0]["pss_mib"], 2),
            "initial_fds": samples[0]["open_fds"],
            "final_fds": samples[-1]["open_fds"],
            "max_fds": max(fd_vals),
            "net_fd_delta": samples[-1]["open_fds"] - samples[0]["open_fds"],
            "final_orphan_part_files": samples[-1]["orphan_part_files"],
            "total_daemon_cpu_sec": total_cpu_s,
            "post_soak_idle_cpu_pct": quiescent_cpu_pct,
            "post_soak_idle_wakeups_per_sec": quiescent_wakeups_hz,
            "dgpu_final": dgpu_end,
            "overlay_runs": overlay_runs,
            "samples": samples
        }

        with open(args.output, "w") as f:
            json.dump(summary, f, indent=2)
        print(json.dumps({k: v for k, v in summary.items() if k != "samples"}, indent=2))
    finally:
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    main()
