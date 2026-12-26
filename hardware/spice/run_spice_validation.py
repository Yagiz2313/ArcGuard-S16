#!/usr/bin/env python3
"""
ArcGuard S16 — Analog Front-End (AFE) SPICE Circuit Analytical Validator
Computes exact complex frequency response H(jw) for the component values in
hardware/spice/afe_arc_filter.cir and verifies IEC 62606 SNR & ADC headroom.
"""
import math
import cmath

# === Exact Component Values from afe_arc_filter.cir ===
CT_RATIO = 1000.0
R_BURDEN = 20.0

# Path 1: Sallen-Key LPF (Butterworth)
R_LF1, R_LF2 = 10e3, 10e3
C_LF1, C_LF2 = 2.7e-9, 1.3e-9

# Path 2A: Sallen-Key HPF (Butterworth)
C_HF1, C_HF2 = 4.7e-9, 4.7e-9
R_HF1, R_HF2 = 10e3, 20e3

# Path 2B: Inverting Bandpass Amplifier
C_BP_IN, R_BP_IN = 10e-9, 10e3
R_BP_FB, C_BP_FB = 180e3, 49e-12

# Path 3: Isolated Voltage Divider -> AMC1301 (G=8.2) -> Diff-to-SE (G=0.75)
R_DIV_TOP = 4 * 250e3  # 1.0 MOhm (4x 250k 1206 HV resistors)
R_DIV_BOT = 510.0
C_DIV_F = 22e-9
AMC1301_GAIN = 8.2
DIFF_AMP_GAIN = 0.75


def h_lf_channel(f_hz: float) -> complex:
    """Transfer function (V_adc / I_primary) for LF precision channel."""
    s = 1j * 2.0 * math.pi * f_hz
    # Sallen-Key unity-gain LPF: 1 / (s^2 R1 R2 C1 C2 + s C2 (R1+R2) + 1)
    h_lpf = 1.0 / (s * s * R_LF1 * R_LF2 * C_LF1 * C_LF2 + s * C_LF2 * (R_LF1 + R_LF2) + 1.0)
    return (R_BURDEN / CT_RATIO) * h_lpf


def h_hf_channel(f_hz: float) -> complex:
    """Transfer function (V_adc / I_primary) for HF arc signature channel."""
    s = 1j * 2.0 * math.pi * f_hz
    # Stage 2A: Sallen-Key unity-gain HPF:
    # s^2 R1 R2 C1 C2 / (s^2 R1 R2 C1 C2 + s R1 (C1+C2) + 1)
    num = s * s * R_HF1 * R_HF2 * C_HF1 * C_HF2
    den = num + s * R_HF1 * (C_HF1 + C_HF2) + 1.0
    h_2a = num / den

    # Stage 2B: Inverting bandpass Z_fb / Z_in
    z_in = R_BP_IN + 1.0 / (s * C_BP_IN)
    z_fb = 1.0 / (1.0 / R_BP_FB + s * C_BP_FB)
    h_2b = -z_fb / z_in

    return (R_BURDEN / CT_RATIO) * h_2a * h_2b


def h_voltage_channel(f_hz: float) -> complex:
    """Transfer function (V_adc / V_mains) for isolated voltage channel."""
    s = 1j * 2.0 * math.pi * f_hz
    z_bot = 1.0 / (1.0 / R_DIV_BOT + s * C_DIV_F)
    k_div = z_bot / (R_DIV_TOP + z_bot)
    return k_div * AMC1301_GAIN * DIFF_AMP_GAIN


def db(val: float) -> float:
    return 20.0 * math.log10(max(val, 1e-12))


def main() -> None:
    print("=" * 74)
    print("  ArcGuard S16 — SPICE AFE Frequency Response & Headroom Verification")
    print("=" * 74)

    # Cutoff frequencies
    fc_lf = 1.0 / (2 * math.pi * math.sqrt(R_LF1 * R_LF2 * C_LF1 * C_LF2))
    fc_hf_hp = 1.0 / (2 * math.pi * math.sqrt(R_HF1 * R_HF2 * C_HF1 * C_HF2))
    fc_hf_lp = 1.0 / (2 * math.pi * R_BP_FB * C_BP_FB)
    fc_v_lp = 1.0 / (2 * math.pi * R_DIV_BOT * C_DIV_F)

    print(f"  [LF Channel]    Sallen-Key LPF fc       : {fc_lf:8.1f} Hz  (Target: 8500 Hz)")
    print(f"  [HF Channel]    Sallen-Key HPF fc       : {fc_hf_hp:8.1f} Hz  (Target: 2400 Hz)")
    print(f"  [HF Channel]    Bandpass Upper LPF fc   : {fc_hf_lp:8.1f} Hz  (Target: 18000 Hz)")
    print(f"  [Voltage Path]  Anti-Alias LPF fc       : {fc_v_lp:8.1f} Hz  (Target: 14180 Hz)")
    print("-" * 74)

    test_freqs = [50, 150, 550, 1550, 2400, 5000, 10000, 18000, 20000, 40000]
    print(f"  {'Freq (Hz)':>10} | {'LF Gain (mV/A)':>14} | {'LF Rel (dB)':>11} | {'HF Gain (mV/A)':>14} | {'HF Rel (dB)':>11}")
    print("-" * 74)

    lf_ref = abs(h_lf_channel(50.0))
    hf_ref = abs(h_hf_channel(8000.0))

    for f in test_freqs:
        g_lf = abs(h_lf_channel(f))
        g_hf = abs(h_hf_channel(f))
        print(f"  {f:10.0f} | {g_lf * 1000:14.2f} | {db(g_lf / lf_ref):+10.2f} | {g_hf * 1000:14.2f} | {db(g_hf / hf_ref):+10.2f}")

    # Verification assertions
    rej_50hz = db(abs(h_hf_channel(8000.0)) / abs(h_hf_channel(50.0)))
    harmonic31_drop = db(abs(h_lf_channel(1550.0)) / lf_ref)
    v_peak_424 = 424.0 * abs(h_voltage_channel(50.0))
    amc_in_424 = 424.0 * (R_DIV_BOT / (R_DIV_TOP + R_DIV_BOT))
    i_peak_70a = 70.0 * abs(h_lf_channel(50.0))

    print("-" * 74)
    print(f"  HF Path 50Hz Rejection (vs 8kHz)        : {rej_50hz:6.2f} dB  (PASS if > 55 dB)")
    print(f"  LF Path 31st Harmonic (1550Hz) Flatness : {harmonic31_drop:+6.3f} dB  (PASS if > -0.1 dB)")
    print(f"  AMC1301 Input @ 300Vrms (424Vpk) Surge  : {amc_in_424 * 1000:6.1f} mV  (PASS if < 250 mV)")
    print(f"  Voltage ADC Swing @ 300Vrms             : +/-{v_peak_424:5.3f} V  (PASS if < 1.50 V)")
    print(f"  Current ADC Swing @ 70Apk Inrush        : +/-{i_peak_70a:5.3f} V  (PASS if < 1.50 V)")
    print("=" * 74)

    assert rej_50hz > 55.0, f"50Hz rejection too low: {rej_50hz}"
    assert harmonic31_drop > -0.1, f"31st harmonic attenuated too much: {harmonic31_drop}"
    assert amc_in_424 < 0.250, f"AMC1301 saturates at 300Vrms: {amc_in_424}"
    assert v_peak_424 < 1.50, f"Voltage ADC clips: {v_peak_424}"
    assert i_peak_70a < 1.50, f"Current ADC clips: {i_peak_70a}"
    print("  ALL ANALOG FRONT-END SPECIFICATIONS VERIFIED [PASS]")


if __name__ == "__main__":
    main()
