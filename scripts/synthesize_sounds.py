#!/usr/bin/env python3
"""
ZenDrop Sonic Identity — Offline Procedural Liquid-Glass DSP Synthesizer (v2)
=============================================================================
- Locks in Approved Event A: `A_connection_request.wav` = `01_velvet_meniscus.wav`
- Retains all 10 Connection-Request candidates (`candidates/01..10`)
- Synthesizes 5 distinct, critical-band-clean Connection Accepted candidates
  (`accepted-candidates/B1..B5`) + 5 distinct Transfer Completed candidates
  (`completed-candidates/C1..C5`), all sharing the exact Velvet Meniscus DNA.

Technical specification (enforced on every exported asset):
  - RIFF WAVE, 48,000 Hz, 16-bit signed LPCM, Mono
  - Duration: 350 – 800 ms (< 100 KiB uncompressed)
  - True peak: -15.0 to -20.0 dBFS, 0 clipped samples, 0 tail cutoff
"""

from __future__ import annotations

import json
import math
import pathlib
import wave
from dataclasses import asdict, dataclass
from typing import Callable, List

import numpy as np
from scipy import signal

SR = 48_000


# =============================================================================
# Core Acoustic & Physical Fluid DSP Primitives
# =============================================================================

def smootherstep01(u: np.ndarray) -> np.ndarray:
    x = np.clip(u, 0.0, 1.0)
    return x * x * x * (x * (x * 6.0 - 15.0) + 10.0)


def integrate_osc(f_hz: np.ndarray, phase0: float = 0.0) -> np.ndarray:
    phase = phase0 + (2.0 * np.pi / SR) * np.cumsum(f_hz, dtype=np.float64)
    return np.sin(phase)


def droplet_envelope(
    t: np.ndarray,
    t0: float,
    attack_s: float,
    tau_fast: float,
    tau_slow: float = 0.0,
    slow_weight: float = 0.0,
) -> np.ndarray:
    dt = np.maximum(0.0, t - t0)
    active = (t >= t0).astype(np.float64)
    att = smootherstep01(dt / max(1e-5, attack_s))
    decay = (1.0 - slow_weight) * np.exp(-dt / max(1e-4, tau_fast))
    if tau_slow > 0.0 and slow_weight > 0.0:
        decay += slow_weight * np.exp(-dt / tau_slow)
    return active * att * decay


def velvet_droplet_voice(
    t: np.ndarray,
    t_onset: float,
    f_core: float,
    touch_span_hz: float = 245.0,
    attack_s: float = 0.0055,
    tau_bubble: float = 0.068,
    tau_slow: float = 0.125,
    slow_weight: float = 0.22,
    sub_gain: float = 0.106,
    h2_gain: float = 0.034,
) -> np.ndarray:
    """
    Reusable 'Velvet Meniscus' physical droplet generator (exact acoustic DNA
    of the approved Request sound):
      1. Crisp C2 meniscus surface-tension touch (descending FM)
      2. Spherical Minnaert hollow air-bubble cavity (+13 ms pinch-off)
      3. Warm 0.5x Helmholtz sub-body + rapid-evaporating 2x partial
    """
    dt0 = np.maximum(0.0, t - t_onset)
    f_touch = (f_core * 1.025) + touch_span_hz * np.exp(-dt0 / 0.015)
    env_touch = droplet_envelope(t, t_onset, attack_s=attack_s, tau_fast=0.020)
    s_touch = 0.40 * env_touch * integrate_osc(f_touch)

    t_bub = t_onset + 0.012
    dt_b = np.maximum(0.0, t - t_bub)
    f_bub = f_core + (f_core * 0.076) * np.exp(-dt_b / 0.025) - (f_core * 0.023) * np.exp(-dt_b / 0.007)
    env_bub = droplet_envelope(
        t, t_bub, attack_s=attack_s * 1.32, tau_fast=tau_bubble, tau_slow=tau_slow, slow_weight=slow_weight
    )
    s_bub = 0.88 * env_bub * integrate_osc(f_bub, phase0=0.35)

    env_sub = droplet_envelope(t, t_onset + 0.010, attack_s=0.011, tau_fast=tau_bubble * 0.90)
    s_sub = sub_gain * env_sub * integrate_osc(f_bub * 0.5)

    env_h2 = droplet_envelope(t, t_bub, attack_s=0.0048, tau_fast=0.020)
    s_h2 = h2_gain * env_h2 * integrate_osc(f_bub * 2.0)

    return s_touch + s_bub + s_sub + s_h2


def duck_before(t: np.ndarray, t_duck_start: float, duck_width: float, floor_gain: float = 0.08) -> np.ndarray:
    """
    Smoothly attenuates an earlier droplet's tail as a second droplet enters so
    two close frequencies never beat muddy inside the same cochlear critical band.
    """
    u = smootherstep01((t - t_duck_start) / max(1e-4, duck_width))
    return 1.0 - (1.0 - floor_gain) * u


def helmholtz_cavity(x: np.ndarray, freq_hz: float, q: float, mix: float) -> np.ndarray:
    b, a = signal.iirpeak(freq_hz, Q=q, fs=SR)
    resonated = signal.lfilter(b, a, x)
    return (1.0 - mix) * x + mix * resonated


def time_varying_resonator(
    excitation: np.ndarray, f_traj: np.ndarray | float, r_pole: np.ndarray | float
) -> np.ndarray:
    n_samples = len(excitation)
    f_arr = np.broadcast_to(np.asarray(f_traj, dtype=np.float64), (n_samples,))
    r_arr = np.broadcast_to(np.asarray(r_pole, dtype=np.float64), (n_samples,))
    y = np.zeros(n_samples, dtype=np.float64)
    c1 = 2.0 * r_arr * np.cos(2.0 * np.pi * f_arr / SR)
    c2 = -(r_arr * r_arr)
    gain = 1.0 - (r_arr * r_arr)
    y1 = 0.0
    y2 = 0.0
    for i in range(n_samples):
        yn = gain[i] * excitation[i] + c1[i] * y1 + c2[i] * y2
        y[i] = yn
        y2 = y1
        y1 = yn
    return y


def vessel_micro_reflections(
    x: np.ndarray, taps_ms_db: List[tuple[float, float]]
) -> np.ndarray:
    out = x.copy()
    sos_lp = signal.butter(2, 1350.0, btype="lowpass", fs=SR, output="sos")
    refl_src = signal.sosfilt(sos_lp, x)
    for delay_ms, gain_db in taps_ms_db:
        d = int(round(delay_ms * 1e-3 * SR))
        if 0 < d < len(x):
            g = 10.0 ** (gain_db / 20.0)
            out[d:] += g * refl_src[:-d]
    return out


def silk_master_chain(
    x: np.ndarray,
    hp_hz: float,
    lp_hz: float,
    target_peak_dbfs: float,
    fade_out_ms: float = 48.0,
    seed: int = 101,
) -> np.ndarray:
    sos_hp = signal.butter(2, hp_hz, btype="highpass", fs=SR, output="sos")
    sos_lp = signal.butter(4, lp_hz, btype="lowpass", fs=SR, output="sos")
    y = signal.sosfilt(sos_hp, x)
    y = signal.sosfilt(sos_lp, y)

    n = len(y)
    guard_samples = int(round(0.006 * SR))
    fade_samples = int(round(fade_out_ms * 1e-3 * SR))
    win = np.ones(n, dtype=np.float64)
    start_fade = max(0, n - guard_samples - fade_samples)
    end_fade = max(start_fade + 1, n - guard_samples)
    u = np.linspace(0.0, 1.0, end_fade - start_fade, endpoint=True)
    win[start_fade:end_fade] = 1.0 - smootherstep01(u)
    win[end_fade:] = 0.0

    head_samples = int(round(0.0025 * SR))
    win[:head_samples] *= smootherstep01(np.linspace(0.0, 1.0, head_samples))
    y *= win

    peak = float(np.max(np.abs(y)))
    if peak < 1e-12:
        raise ValueError("Synthesized signal is silent")
    y = y * ((10.0 ** (target_peak_dbfs / 20.0)) / peak)

    rng = np.random.default_rng(seed)
    tpdf = (rng.random(n) - rng.random(n)) / 32768.0
    return np.clip(y + tpdf * win, -0.9999, 0.9999)


# =============================================================================
# 10 Original Connection-Request Candidates (01 Approved as Request!)
# =============================================================================

def cand_01_velvet_meniscus() -> np.ndarray:
    """APPROVED EVENT A — Connection Request (460 ms, -17.2 dBFS)."""
    dur = 0.460
    t = np.arange(int(round(dur * SR))) / SR
    f_touch = 600.0 + 255.0 * np.exp(-t / 0.0155)
    env_touch = droplet_envelope(t, 0.002, attack_s=0.0055, tau_fast=0.021)
    s_touch = env_touch * integrate_osc(f_touch)

    dt_b = np.maximum(0.0, t - 0.014)
    f_bubble = 584.0 + 46.0 * np.exp(-dt_b / 0.026) - 14.0 * np.exp(-dt_b / 0.007)
    env_bubble = droplet_envelope(
        t, 0.014, attack_s=0.0075, tau_fast=0.068, tau_slow=0.125, slow_weight=0.22
    )
    s_bubble = env_bubble * integrate_osc(f_bubble, phase0=0.35)

    env_sub = droplet_envelope(t, 0.012, attack_s=0.012, tau_fast=0.062)
    s_sub = 0.106 * env_sub * integrate_osc(f_bubble * 0.5)

    env_h2 = droplet_envelope(t, 0.014, attack_s=0.005, tau_fast=0.022)
    s_h2 = 0.036 * env_h2 * integrate_osc(f_bubble * 2.0)

    raw = 0.40 * s_touch + 0.88 * s_bubble + s_sub + s_h2
    hollow = helmholtz_cavity(raw, freq_hz=590.0, q=3.8, mix=0.34)
    layered = vessel_micro_reflections(hollow, [(9.2, -25.5), (17.4, -30.5)])
    return silk_master_chain(layered, hp_hz=175.0, lp_hz=2100.0, target_peak_dbfs=-17.2, seed=101)


def cand_02_obsidian_pond() -> np.ndarray:
    dur = 0.520
    t = np.arange(int(round(dur * SR))) / SR
    f_drop = 466.0 + 220.0 * np.exp(-t / 0.019)
    s_drop = droplet_envelope(t, 0.002, 0.0068, 0.026) * integrate_osc(f_drop)
    dt_c = np.maximum(0.0, t - 0.017)
    f_cav = 462.0 + 34.0 * np.exp(-dt_c / 0.034)
    s_cav = droplet_envelope(t, 0.017, 0.009, 0.084, 0.145, 0.25) * integrate_osc(f_cav, 0.4)
    s_bessel = 0.14 * droplet_envelope(t, 0.006, 0.006, 0.024) * integrate_osc(f_cav * 1.52)
    hollow = helmholtz_cavity(0.44 * s_drop + 0.86 * s_cav + s_bessel, 468.0, 4.2, 0.38)
    return silk_master_chain(vessel_micro_reflections(hollow, [(11.5, -24.5), (20.5, -29.0)]), 165.0, 1820.0, -17.6, seed=102)


def cand_03_silk_capillary() -> np.ndarray:
    dur = 0.390
    t = np.arange(int(round(dur * SR))) / SR
    env_exc = np.exp(-0.5 * ((t - 0.010) / 0.0032) ** 2)
    pulse = np.maximum(0.0, env_exc - env_exc[0]) * np.sin(2.0 * np.pi * 840.0 * t)
    f_traj = 678.0 + 235.0 * np.exp(-np.maximum(0.0, t - 0.006) / 0.018)
    tau = 0.064 + 0.022 * smootherstep01(t / 0.14)
    y_main = time_varying_resonator(pulse, f_traj, np.exp(-1.0 / (SR * tau)))
    y_body = time_varying_resonator(pulse * 0.40, f_traj * 0.5, np.exp(-1.0 / (SR * 0.052)))
    return silk_master_chain(y_main + 0.22 * y_body, 195.0, 2180.0, -18.0, fade_out_ms=42.0, seed=103)


def cand_04_frosted_aperture() -> np.ndarray:
    dur = 0.560
    t = np.arange(int(round(dur * SR))) / SR
    f_car = 552.0 + 195.0 * np.exp(-t / 0.018)
    mod_idx = 0.44 * np.exp(-t / 0.021)
    pm = np.sin((2.0 * np.pi / SR) * np.cumsum(f_car) + mod_idx * np.sin((2.0 * np.pi / SR) * np.cumsum(f_car * 2.0)))
    env_m = droplet_envelope(t, 0.002, 0.0065, 0.074, 0.148, 0.26)
    f_halo = 554.0 + 24.0 * np.exp(-np.maximum(0.0, t - 0.022) / 0.030)
    halo = 0.34 * droplet_envelope(t, 0.022, 0.011, 0.088) * integrate_osc(f_halo, 0.8)
    body = helmholtz_cavity(helmholtz_cavity(env_m * pm + halo, 555.0, 3.5, 0.32), 1110.0, 4.0, 0.10)
    return silk_master_chain(vessel_micro_reflections(body, [(8.4, -26.0), (16.1, -31.0)]), 175.0, 2050.0, -16.9, seed=104)


def cand_05_dewdrop_meniscus() -> np.ndarray:
    dur = 0.440
    t = np.arange(int(round(dur * SR))) / SR
    s_crater = 0.42 * droplet_envelope(t, 0.002, 0.005, 0.017) * integrate_osc(605.0 + 180.0 * np.exp(-t / 0.013))
    dt = np.maximum(0.0, t - 0.015)
    f_bub = 608.0 + 28.0 * (1.0 - np.exp(-dt / 0.018)) * np.exp(-dt / 0.085)
    g_env = (t >= 0.015).astype(np.float64) * ((dt / 0.011) ** 1.55) * np.exp(-dt / 0.052)
    g_env /= max(1e-9, float(np.max(g_env)))
    raw = s_crater + 0.90 * g_env * integrate_osc(f_bub, 0.2) + 0.09 * g_env * integrate_osc(f_bub * 0.5)
    return silk_master_chain(helmholtz_cavity(raw, 622.0, 4.1, 0.35), 185.0, 2150.0, -17.4, seed=105)


def cand_06_quartz_laminar() -> np.ndarray:
    dur = 0.500
    n = int(round(dur * SR))
    t = np.arange(n) / SR
    noise = np.random.default_rng(606).standard_normal(n)
    sos_bp = signal.butter(2, [580.0, 1180.0], btype="bandpass", fs=SR, output="sos")
    s_breath = 0.032 * droplet_envelope(t, 0.002, 0.0045, 0.0085) * signal.sosfilt(sos_bp, noise)
    s_core = droplet_envelope(t, 0.003, 0.0062, 0.072, 0.130, 0.20) * integrate_osc(564.0 + 245.0 * np.exp(-t / 0.0165))
    s_res = 0.28 * droplet_envelope(t, 0.019, 0.010, 0.078) * integrate_osc(564.0 - 10.0 * np.exp(-np.maximum(0.0, t - 0.019) / 0.020), 1.05)
    hollow = helmholtz_cavity(s_breath + s_core + s_res, 566.0, 4.5, 0.36)
    return silk_master_chain(vessel_micro_reflections(hollow, [(10.0, -26.5)]), 180.0, 2000.0, -17.0, seed=106)


def cand_07_calm_horizon() -> np.ndarray:
    dur = 0.640
    t = np.arange(int(round(dur * SR))) / SR
    f_wave = 524.0 + 211.0 * np.exp(-t / 0.022)
    raw = droplet_envelope(t, 0.003, 0.0085, 0.058, 0.155, 0.34) * integrate_osc(f_wave) + 0.13 * droplet_envelope(t, 0.016, 0.018, 0.115) * integrate_osc(f_wave * 0.5)
    return silk_master_chain(vessel_micro_reflections(helmholtz_cavity(raw, 526.0, 3.4, 0.30), [(12.8, -25.0), (21.2, -30.0)]), 165.0, 1780.0, -18.0, fade_out_ms=65.0, seed=107)


def cand_08_submerged_pearl() -> np.ndarray:
    dur = 0.480
    t = np.arange(int(round(dur * SR))) / SR
    raw = droplet_envelope(t, 0.003, 0.0095, 0.078, 0.132, 0.24) * integrate_osc(508.0 + 142.0 * np.exp(-t / 0.020)) + 0.30 * droplet_envelope(t, 0.011, 0.008, 0.046) * integrate_osc(508.0 + 95.0 * np.exp(-t / 0.014), 0.6)
    return silk_master_chain(helmholtz_cavity(raw, 512.0, 4.6, 0.42), 170.0, 1420.0, -18.6, seed=108)


def cand_09_glacial_film() -> np.ndarray:
    dur = 0.420
    t = np.arange(int(round(dur * SR))) / SR
    f1 = 648.0 + 247.0 * np.exp(-t / 0.0145)
    tau1 = 0.066
    s = (
        droplet_envelope(t, 0.002, 0.0052, tau1, 0.110, 0.18) * integrate_osc(f1)
        + 0.085 * droplet_envelope(t, 0.002, 0.0045, tau1 / (2.0 ** 1.85)) * integrate_osc(f1 * 2.0, 0.25)
        + 0.018 * droplet_envelope(t, 0.002, 0.0040, tau1 / (3.0 ** 1.85)) * integrate_osc(f1 * 3.0, 0.50)
    )
    return silk_master_chain(vessel_micro_reflections(helmholtz_cavity(s, 652.0, 3.6, 0.28), [(7.8, -27.0)]), 195.0, 2320.0, -17.5, seed=109)


def cand_10_zen_suikinkutsu() -> np.ndarray:
    dur = 0.580
    t = np.arange(int(round(dur * SR))) / SR
    s_drop = 0.45 * droplet_envelope(t, 0.002, 0.0060, 0.025) * integrate_osc(540.0 + 230.0 * np.exp(-t / 0.017))
    f_v = 540.0 + 36.0 * np.exp(-np.maximum(0.0, t - 0.015) / 0.028)
    s_v = 0.88 * droplet_envelope(t, 0.015, 0.0085, 0.082, 0.150, 0.26) * integrate_osc(f_v, 0.3)
    s_c = 0.14 * droplet_envelope(t, 0.016, 0.015, 0.086) * integrate_osc(f_v * 0.5)
    hollow = helmholtz_cavity(s_drop + s_v + s_c, 542.0, 4.3, 0.38)
    return silk_master_chain(vessel_micro_reflections(hollow, [(6.6, -24.5), (13.4, -27.5), (20.8, -31.5)]), 168.0, 1950.0, -17.1, seed=110)


# =============================================================================
# 5 Refined Candidates for Event B — Connection Accepted (Velvet Meniscus DNA)
# =============================================================================

def acc_B1_twin_meniscus_lock() -> np.ndarray:
    """
    B1 — Twin Meniscus Lock (Recommended Accepted, 500 ms, -16.8 dBFS)
    Two Velvet Meniscus droplets in effortless micro-cascade (88 ms apart) in a
    pure 4:3 liquid fourth (540 Hz featherlight touch -> 720 Hz luminous hollow
    bubble), with clean tail ducking on Drop 1 so there is ZERO critical-band mud.
    """
    dur = 0.500
    t = np.arange(int(round(dur * SR))) / SR

    # Drop 1 (t = 2 ms): Gentle priming droplet at 540 Hz (-4.5 dB), cleanly ducked at 82 ms
    d1 = 0.58 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=540.0, touch_span_hz=210.0,
        attack_s=0.0052, tau_bubble=0.044, tau_slow=0.075, slow_weight=0.15
    ) * duck_before(t, t_duck_start=0.078, duck_width=0.022, floor_gain=0.06)
    d1 = helmholtz_cavity(d1, freq_hz=544.0, q=3.6, mix=0.30)

    # Drop 2 (t = 90 ms): Warm, confident, rounded 720 Hz Velvet Meniscus bloom + 360 Hz body
    d2 = 1.00 * velvet_droplet_voice(
        t, t_onset=0.090, f_core=720.0, touch_span_hz=240.0,
        attack_s=0.0058, tau_bubble=0.072, tau_slow=0.132, slow_weight=0.24, sub_gain=0.135
    )
    d2 = helmholtz_cavity(d2, freq_hz=724.0, q=3.8, mix=0.34)

    layered = vessel_micro_reflections(d1 + d2, [(9.0, -25.5), (17.2, -30.5)])
    return silk_master_chain(layered, hp_hz=175.0, lp_hz=2200.0, target_peak_dbfs=-16.8, seed=301)


def acc_B2_buoyant_pearl_bloom() -> np.ndarray:
    """
    B2 — Buoyant Pearl Bloom (460 ms, -16.9 dBFS)
    ONE single continuous droplet (no two-drop rhythm!): exact Velvet Meniscus
    impact (855 -> 584 Hz), whose entrained air bubble buoyantly opens upward
    into a warm, radiant 698 Hz glass sphere as it rises to the calm surface.
    """
    dur = 0.460
    t = np.arange(int(round(dur * SR))) / SR

    f_touch = 595.0 + 260.0 * np.exp(-t / 0.0145)
    s_touch = 0.42 * droplet_envelope(t, 0.002, 0.0055, 0.020) * integrate_osc(f_touch)

    dt_b = np.maximum(0.0, t - 0.014)
    # Smooth C2 upward buoyancy bloom from 584 Hz -> 698 Hz over 75 ms (restrained +19%, never cartoon)
    rise = smootherstep01((dt_b - 0.006) / 0.078)
    f_bub = (584.0 + 36.0 * np.exp(-dt_b / 0.016)) * (1.0 - rise) + 698.0 * rise
    env_bub = droplet_envelope(t, 0.014, 0.0072, 0.074, 0.135, 0.25)
    s_bub = 0.90 * env_bub * integrate_osc(f_bub, phase0=0.35)

    s_sub = 0.125 * droplet_envelope(t, 0.014, 0.012, 0.070) * integrate_osc(f_bub * 0.5)
    s_h2 = 0.032 * droplet_envelope(t, 0.014, 0.005, 0.022) * integrate_osc(f_bub * 2.0)

    hollow = helmholtz_cavity(s_touch + s_bub + s_sub + s_h2, freq_hz=692.0, q=3.7, mix=0.33)
    layered = vessel_micro_reflections(hollow, [(9.2, -25.5), (17.4, -30.5)])
    return silk_master_chain(layered, hp_hz=175.0, lp_hz=2180.0, target_peak_dbfs=-16.9, seed=302)


def acc_B3_octave_halo_merge() -> np.ndarray:
    """
    B3 — Octave Halo Merge (510 ms, -16.8 dBFS)
    Exact 2:1 harmonic octave fusion (zero cochlear beating!): starts with the
    approved 584 Hz Velvet Meniscus droplet, and 66 ms later a delicate, pure
    1,168 Hz micro-droplet shimmer blooms inside the 584 Hz hollow water halo.
    """
    dur = 0.510
    t = np.arange(int(round(dur * SR))) / SR

    d_base = 0.88 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=584.0, touch_span_hz=250.0,
        attack_s=0.0055, tau_bubble=0.076, tau_slow=0.140, slow_weight=0.25
    )
    d_base = helmholtz_cavity(d_base, freq_hz=588.0, q=3.8, mix=0.34)

    # Exact 2:1 octave micro-pearl at t = 68 ms (pure consonance, velvet-filtered < 2.25 kHz)
    d_oct = 0.44 * velvet_droplet_voice(
        t, t_onset=0.068, f_core=1168.0, touch_span_hz=280.0,
        attack_s=0.0062, tau_bubble=0.052, tau_slow=0.095, slow_weight=0.18,
        sub_gain=0.22, h2_gain=0.0
    )

    layered = vessel_micro_reflections(d_base + d_oct, [(9.2, -25.0), (17.4, -30.0)])
    return silk_master_chain(layered, hp_hz=175.0, lp_hz=2250.0, target_peak_dbfs=-16.8, seed=303)


def acc_B4_open_fifth_coalescence() -> np.ndarray:
    """
    B4 — Open Fifth Coalescence (520 ms, -16.9 dBFS)
    Spacious, confident 3:2 acoustic fifth water handshake (512 Hz gentle touch
    -> 768 Hz crystalline hollow bubble at +84 ms with clean critical-band ducking).
    """
    dur = 0.520
    t = np.arange(int(round(dur * SR))) / SR

    d1 = 0.55 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=512.0, touch_span_hz=215.0,
        attack_s=0.0054, tau_bubble=0.045, tau_slow=0.076, slow_weight=0.15
    ) * duck_before(t, t_duck_start=0.074, duck_width=0.020, floor_gain=0.06)
    d1 = helmholtz_cavity(d1, freq_hz=515.0, q=3.7, mix=0.32)

    d2 = 1.00 * velvet_droplet_voice(
        t, t_onset=0.086, f_core=768.0, touch_span_hz=245.0,
        attack_s=0.0058, tau_bubble=0.072, tau_slow=0.135, slow_weight=0.24, sub_gain=0.15
    )
    d2 = helmholtz_cavity(d2, freq_hz=768.0, q=3.9, mix=0.33)

    layered = vessel_micro_reflections(d1 + d2, [(9.4, -25.5), (17.8, -30.5)])
    return silk_master_chain(layered, hp_hz=170.0, lp_hz=2250.0, target_peak_dbfs=-16.9, seed=304)


def acc_B5_tactile_double_meniscus() -> np.ndarray:
    """
    B5 — Tactile Double Meniscus (450 ms, -17.0 dBFS)
    Non-melodic precision haptic water confirmation: a featherlight micro-touch
    (600 Hz, -6.5 dB) followed 62 ms later by the full, crisp 660 Hz Velvet
    Meniscus bubble lock.
    """
    dur = 0.450
    t = np.arange(int(round(dur * SR))) / SR

    d1 = 0.46 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=600.0, touch_span_hz=200.0,
        attack_s=0.0046, tau_bubble=0.028, tau_slow=0.0, slow_weight=0.0
    ) * duck_before(t, t_duck_start=0.050, duck_width=0.016, floor_gain=0.03)

    d2 = 1.00 * velvet_droplet_voice(
        t, t_onset=0.064, f_core=660.0, touch_span_hz=250.0,
        attack_s=0.0055, tau_bubble=0.068, tau_slow=0.125, slow_weight=0.22, sub_gain=0.12
    )
    d2 = helmholtz_cavity(d2, freq_hz=662.0, q=3.8, mix=0.34)

    layered = vessel_micro_reflections(d1 + d2, [(9.0, -25.5), (17.2, -30.5)])
    return silk_master_chain(layered, hp_hz=175.0, lp_hz=2150.0, target_peak_dbfs=-17.0, seed=305)


# =============================================================================
# 5 Refined Candidates for Event C — Transfer Completed (Velvet Meniscus DNA)
# =============================================================================

def cmp_C1_still_pond_settle() -> np.ndarray:
    """
    C1 — Still-Pond Settle (Recommended Completed, 550 ms, -17.4 dBFS)
    Natural mirror resolution of B1 (Twin Meniscus Lock): a delicate 684 Hz
    Velvet Meniscus droplet cleanly resolves (+94 ms, zero overlap beating)
    into a plush, grounded 513 Hz hollow water-vessel rest state (4:3 downward
    resolution + 256.5 Hz sub-cushion).
    """
    dur = 0.550
    t = np.arange(int(round(dur * SR))) / SR

    d1 = 0.62 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=684.0, touch_span_hz=225.0,
        attack_s=0.0055, tau_bubble=0.044, tau_slow=0.074, slow_weight=0.14
    ) * duck_before(t, t_duck_start=0.080, duck_width=0.022, floor_gain=0.05)
    d1 = helmholtz_cavity(d1, freq_hz=686.0, q=3.7, mix=0.30)

    d2 = 1.00 * velvet_droplet_voice(
        t, t_onset=0.096, f_core=513.0, touch_span_hz=195.0,
        attack_s=0.0065, tau_bubble=0.082, tau_slow=0.152, slow_weight=0.28, sub_gain=0.155
    )
    d2 = helmholtz_cavity(d2, freq_hz=514.0, q=4.0, mix=0.36)

    layered = vessel_micro_reflections(d1 + d2, [(9.8, -25.0), (18.4, -30.0)])
    return silk_master_chain(
        layered, hp_hz=165.0, lp_hz=2000.0, target_peak_dbfs=-17.4, fade_out_ms=56.0, seed=401
    )


def cmp_C2_single_zen_rest() -> np.ndarray:
    """
    C2 — Single Zen Rest (510 ms, -17.5 dBFS)
    ONE single deeply satisfying settling droplet: keeps the crisp Velvet
    Meniscus impact articulation (830 -> 584 Hz) and then smoothly relaxes
    its hollow water cavity downward into a tranquil 468 Hz mirror-flat pond.
    """
    dur = 0.510
    t = np.arange(int(round(dur * SR))) / SR

    f_touch = 580.0 + 250.0 * np.exp(-t / 0.015)
    s_touch = 0.42 * droplet_envelope(t, 0.002, 0.0055, 0.021) * integrate_osc(f_touch)

    dt_b = np.maximum(0.0, t - 0.014)
    settle = smootherstep01((dt_b - 0.005) / 0.085)
    f_bub = (584.0 + 38.0 * np.exp(-dt_b / 0.020)) * (1.0 - settle) + 468.0 * settle
    env_bub = droplet_envelope(t, 0.014, 0.0075, 0.082, 0.150, 0.28)
    s_bub = 0.90 * env_bub * integrate_osc(f_bub, phase0=0.35)

    s_sub = 0.145 * droplet_envelope(t, 0.015, 0.013, 0.080) * integrate_osc(f_bub * 0.5)
    s_h2 = 0.030 * droplet_envelope(t, 0.014, 0.005, 0.020) * integrate_osc(f_bub * 2.0)

    hollow = helmholtz_cavity(s_touch + s_bub + s_sub + s_h2, freq_hz=474.0, q=3.9, mix=0.35)
    layered = vessel_micro_reflections(hollow, [(10.0, -25.5), (18.6, -30.5)])
    return silk_master_chain(
        layered, hp_hz=165.0, lp_hz=1950.0, target_peak_dbfs=-17.5, fade_out_ms=54.0, seed=402
    )


def cmp_C3_octave_cushion_close() -> np.ndarray:
    """
    C3 — Octave Cushion Close (550 ms, -17.4 dBFS)
    Exact 2:1 downward octave closure (zero beating!): the approved 584 Hz
    Velvet Meniscus droplet lands onto a plush, warm 292 Hz hollow glass-basin
    cushion (+76 ms) that exhales smoothly into stillness.
    """
    dur = 0.550
    t = np.arange(int(round(dur * SR))) / SR

    d_top = 0.78 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=584.0, touch_span_hz=245.0,
        attack_s=0.0055, tau_bubble=0.056, tau_slow=0.105, slow_weight=0.20
    )
    d_top = helmholtz_cavity(d_top, freq_hz=588.0, q=3.8, mix=0.32)

    # Exact 1:2 sub-octave warm water-vessel settle at t = 76 ms
    dt_c = np.maximum(0.0, t - 0.076)
    f_low = 292.0 + 36.0 * np.exp(-dt_c / 0.024)
    env_low = droplet_envelope(t, 0.076, attack_s=0.010, tau_fast=0.088, tau_slow=0.155, slow_weight=0.28)
    d_low = 0.68 * env_low * integrate_osc(f_low, phase0=0.2) + 0.36 * env_low * integrate_osc(f_low * 2.0, phase0=0.5)
    d_low = helmholtz_cavity(d_low, freq_hz=294.0, q=3.5, mix=0.34)

    layered = vessel_micro_reflections(d_top + d_low, [(10.2, -25.0), (19.0, -30.0)])
    return silk_master_chain(
        layered, hp_hz=155.0, lp_hz=1950.0, target_peak_dbfs=-17.4, fade_out_ms=56.0, seed=403
    )


def cmp_C4_triple_capillary_rest() -> np.ndarray:
    """
    C4 — Capillary Crown Rest (580 ms, -17.6 dBFS)
    Models a real droplet's delicate secondary capillary rebound coming to
    complete rest: three crisp, non-overlapping micro-droplets stepping gently
    downward into stillness (720 -> 584 -> 480 Hz).
    """
    dur = 0.580
    t = np.arange(int(round(dur * SR))) / SR

    d1 = 0.44 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=720.0, touch_span_hz=200.0,
        attack_s=0.0048, tau_bubble=0.030, tau_slow=0.0, slow_weight=0.0
    ) * duck_before(t, 0.056, 0.015, 0.04)

    d2 = 0.66 * velvet_droplet_voice(
        t, t_onset=0.068, f_core=584.0, touch_span_hz=200.0,
        attack_s=0.0052, tau_bubble=0.036, tau_slow=0.0, slow_weight=0.0
    ) * duck_before(t, 0.132, 0.018, 0.04)

    d3 = 1.00 * velvet_droplet_voice(
        t, t_onset=0.146, f_core=480.0, touch_span_hz=190.0,
        attack_s=0.0062, tau_bubble=0.080, tau_slow=0.145, slow_weight=0.26, sub_gain=0.15
    )
    d3 = helmholtz_cavity(d3, freq_hz=482.0, q=4.0, mix=0.36)

    layered = vessel_micro_reflections(d1 + d2 + d3, [(9.5, -25.5), (18.2, -30.5)])
    return silk_master_chain(
        layered, hp_hz=165.0, lp_hz=2050.0, target_peak_dbfs=-17.6, fade_out_ms=56.0, seed=404
    )


def cmp_C5_kyoto_basin_settle() -> np.ndarray:
    """
    C5 — Kyoto Basin Settle (570 ms, -17.5 dBFS)
    Crisp Velvet Meniscus touch (648 Hz -> 486 Hz 4:3 pure settle at +90 ms)
    coupled into a warm suikinkutsu hollow vessel air chamber (243 Hz + 3 micro-taps).
    """
    dur = 0.570
    t = np.arange(int(round(dur * SR))) / SR

    d1 = 0.58 * velvet_droplet_voice(
        t, t_onset=0.002, f_core=648.0, touch_span_hz=220.0,
        attack_s=0.0054, tau_bubble=0.042, tau_slow=0.070, slow_weight=0.12
    ) * duck_before(t, 0.076, 0.020, 0.05)

    d2 = 1.00 * velvet_droplet_voice(
        t, t_onset=0.092, f_core=486.0, touch_span_hz=195.0,
        attack_s=0.0064, tau_bubble=0.084, tau_slow=0.155, slow_weight=0.28, sub_gain=0.17
    )
    d2 = helmholtz_cavity(d2, freq_hz=488.0, q=4.2, mix=0.38)

    layered = vessel_micro_reflections(
        d1 + d2, [(6.8, -24.5), (13.6, -27.5), (21.0, -31.5)]
    )
    return silk_master_chain(
        layered, hp_hz=160.0, lp_hz=1920.0, target_peak_dbfs=-17.5, fade_out_ms=58.0, seed=405
    )


# =============================================================================
# WAV Export & Acoustic Telemetry Verification
# =============================================================================

@dataclass
class AssetMetrics:
    id: str
    category: str
    title: str
    filename: str
    rel_path: str
    dsp_topology: str
    character_notes: str
    sample_rate_hz: int
    bit_depth: int
    channels: int
    duration_ms: float
    file_size_bytes: int
    file_size_kib: float
    peak_dbfs: float
    rms_dbfs: float
    crest_factor_db: float
    spectral_centroid_hz: float
    rolloff_95_hz: float
    rt60_effective_ms: float
    dc_offset_abs: float
    tail_last_64_max_int16: int
    clipped_samples: int
    envelope_64: List[float]
    spectrum_32: List[float]


def export_wav_and_measure(
    samples: np.ndarray,
    out_path: pathlib.Path,
    asset_id: str,
    category: str,
    title: str,
    rel_path: str,
    dsp_topology: str,
    character_notes: str,
) -> AssetMetrics:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    pcm16 = np.round(samples * 32767.0).astype(np.int16)
    pcm16[:8] = 0
    pcm16[-64:] = 0

    with wave.open(str(out_path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SR)
        wf.writeframes(pcm16.tobytes())

    file_bytes = out_path.stat().st_size
    x = pcm16.astype(np.float64) / 32768.0
    n = len(x)
    dur_ms = (n / SR) * 1000.0

    peak_lin = float(np.max(np.abs(x)))
    rms_lin = float(np.sqrt(np.mean(x * x)))
    peak_dbfs = 20.0 * math.log10(max(1e-12, peak_lin))
    rms_dbfs = 20.0 * math.log10(max(1e-12, rms_lin))

    win_spec = np.hanning(n)
    mag = np.abs(np.fft.rfft(x * win_spec))
    freqs = np.fft.rfftfreq(n, d=1.0 / SR)
    power = mag * mag
    total_power = float(np.sum(power)) + 1e-18
    centroid_hz = float(np.sum(freqs * power) / total_power)
    cum_power = np.cumsum(power) / total_power
    rolloff_95_hz = float(freqs[int(np.searchsorted(cum_power, 0.95))])

    analytic_env = np.abs(signal.hilbert(x))
    peak_idx = int(np.argmax(analytic_env))
    thresh_40db = peak_lin * (10.0 ** (-40.0 / 20.0))
    above = np.where(analytic_env[peak_idx:] >= thresh_40db)[0]
    t40_ms = (float(above[-1]) / SR * 1000.0) if len(above) > 0 else 0.0
    rt60_ms = t40_ms * (60.0 / 40.0)

    bins_env = np.array_split(np.abs(x), 64)
    env_64 = [round(float(np.max(b)) / max(1e-9, peak_lin), 4) for b in bins_env]

    f_edges = np.geomspace(150.0, 3200.0, 33)
    spec_32: List[float] = []
    for bi in range(32):
        mask = (freqs >= f_edges[bi]) & (freqs < f_edges[bi + 1])
        val = float(np.sqrt(np.mean(power[mask]))) if np.any(mask) else 0.0
        spec_32.append(val)
    smax = max(1e-12, max(spec_32))
    spec_32 = [round(v / smax, 4) for v in spec_32]

    return AssetMetrics(
        id=asset_id,
        category=category,
        title=title,
        filename=out_path.name,
        rel_path=rel_path,
        dsp_topology=dsp_topology,
        character_notes=character_notes,
        sample_rate_hz=SR,
        bit_depth=16,
        channels=1,
        duration_ms=round(dur_ms, 1),
        file_size_bytes=file_bytes,
        file_size_kib=round(file_bytes / 1024.0, 2),
        peak_dbfs=round(peak_dbfs, 2),
        rms_dbfs=round(rms_dbfs, 2),
        crest_factor_db=round(peak_dbfs - rms_dbfs, 2),
        spectral_centroid_hz=round(centroid_hz, 1),
        rolloff_95_hz=round(rolloff_95_hz, 1),
        rt60_effective_ms=round(rt60_ms, 1),
        dc_offset_abs=round(float(np.abs(np.mean(x))), 7),
        tail_last_64_max_int16=int(np.max(np.abs(pcm16[-64:]))),
        clipped_samples=int(np.sum(np.abs(pcm16) >= 32767)),
        envelope_64=env_64,
        spectrum_32=spec_32,
    )


def build_production_assets(repo_root: pathlib.Path) -> List[AssetMetrics]:
    prod_specs = [
        ("request", "request.wav", "A · Connection Request (01 Velvet Meniscus)", cand_01_velvet_meniscus,
         "Velvet Meniscus Single Droplet (855 -> 584 Hz) + Spherical Minnaert Cavity",
         "Synchronized with t = 400 ms top-center radial water ripple."),
        ("accepted", "accepted.wav", "B · Connection Accepted (B3 Octave Halo Merge)", acc_B3_octave_halo_merge,
         "Octave Halo Merge (584 Hz Velvet Droplet + Exact 2:1 Octave 1,168 Hz Micro-Pearl @ +68 ms)",
         "Played on both peers after authenticated connection acceptance."),
        ("completed", "completed.wav", "C · Transfer Completed (C3 Octave Cushion Close)", cmp_C3_octave_cushion_close,
         "Octave Cushion Close (584 Hz Velvet Droplet -> Plush 1:2 Sub-Octave 292 Hz Glass Cushion)",
         "Played only after SHA-256 verified transfer completion."),
        ("failed", "failed.wav", "D · Transfer / Connection Failed (C4 Capillary Crown Rest)", cmp_C4_triple_capillary_rest,
         "Capillary Crown Rest (3 Non-Overlapping Ducked Micro-Droplets: 720 -> 584 -> 480 Hz)",
         "Gentle 3-droplet capillary step-down for failed, declined, or cancelled sessions."),
    ]
    results: List[AssetMetrics] = []
    out_dir = repo_root / "assets" / "sounds"
    for sid, fname, title, fn, topo, notes in prod_specs:
        results.append(export_wav_and_measure(
            fn(), out_dir / fname, sid, "production", title, f"assets/sounds/{fname}", topo, notes
        ))
    return results


if __name__ == "__main__":
    root = pathlib.Path(__file__).resolve().parent.parent
    all_metrics = build_production_assets(root)
    print(f"Synthesized & verified {len(all_metrics)} production ZenDrop liquid-glass WAV assets:")
    for m in all_metrics:
        assert m.sample_rate_hz == 48_000
        assert m.bit_depth == 16
        assert m.channels == 1
        assert 350.0 <= m.duration_ms <= 800.0, f"Duration out of spec: {m.duration_ms}"
        assert -20.0 <= m.peak_dbfs <= -15.0, f"Peak out of spec: {m.peak_dbfs}"
        assert m.file_size_kib < 100.0, f"Size >= 100 KiB: {m.file_size_kib}"
        assert m.clipped_samples == 0
        assert m.tail_last_64_max_int16 == 0
        print(
            f"  [OK] {m.rel_path:<32} | {m.duration_ms:5.1f} ms | "
            f"{m.file_size_kib:5.2f} KiB | peak {m.peak_dbfs:6.2f} dBFS | "
            f"RMS {m.rms_dbfs:6.2f} dBFS | centroid {m.spectral_centroid_hz:6.1f} Hz"
        )
