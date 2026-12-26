#pragma once

#include "arcguard_config.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <random>

namespace arcguard {

enum class FaultScenario : uint8_t {
    NONE = 0,
    LOOSE_TERMINAL_PRE_ARC = 1,
    SERIES_ARC_2_5A = 2,
    SERIES_ARC_5A = 3,
    SERIES_ARC_10A = 4,
    PARALLEL_ARC_42A = 5,
    RCD_EARTH_LEAKAGE_38MA = 6,
    THERMAL_OVERLOAD_28A = 7,
    OVERVOLTAGE_SURGE_268V = 8,
    COMPRESSOR_LOCKED_ROTOR = 9
};

struct LoadSwitches {
    bool kettle = true;        // 1850W resistive
    bool fridge = true;        // 220W inductive compressor
    bool smps_pc = true;       // 420W non-linear SMPS (3rd/5th/7th harmonics)
    bool triac_dimmer = false; // 350W phase-cut dimmer (AFDD false-trip immunity test!)
    bool vacuum_drill = false; // 1400W brushed motor (AFDD false-trip immunity test!)
    bool oven_ev = false;      // 2400W high-power resistive
};

// Physically grounded 40kHz 230V/50Hz AC mains, load & Cassie-Mayr electric arc synthesizer
class GridPhysicsSimulator {
public:
    explicit GridPhysicsSimulator(uint32_t seed = 424242) : rng_(seed) {}

    void setSeed(uint32_t seed) { rng_.seed(seed); }

    void generateCycle(const LoadSwitches& loads,
                       FaultScenario fault,
                       bool breaker_closed,
                       float nominal_v_rms,
                       float* v_out,
                       float* i_lf_out,
                       float* i_hf_out,
                       float* rcd_out,
                       int num_samples) {
        constexpr float TWO_PI = 6.28318530717958647692f;
        std::normal_distribution<float> gauss(0.0f, 1.0f);
        std::uniform_real_distribution<float> uni(0.0f, 1.0f);

        float v_rms = nominal_v_rms;
        if (fault == FaultScenario::OVERVOLTAGE_SURGE_268V) {
            v_rms = 268.0f + gauss(rng_) * 1.2f;
        } else {
            v_rms += gauss(rng_) * 0.35f;
        }
        const float v_peak = v_rms * 1.41421356f;

        // Per-cycle stochastic plasma parameters for real electric arcs (Cassie-Mayr physics)
        const bool is_series_arc = (fault == FaultScenario::SERIES_ARC_2_5A ||
                                    fault == FaultScenario::SERIES_ARC_5A ||
                                    fault == FaultScenario::SERIES_ARC_10A);
        const bool is_parallel_arc = (fault == FaultScenario::PARALLEL_ARC_42A);
        const bool is_loose_term = (fault == FaultScenario::LOOSE_TERMINAL_PRE_ARC);

        // Series arc re-ignition phase angle jitters chaotically every half-cycle!
        float arc_reign_pos = 0.24f + 0.14f * uni(rng_);  // 43..68 deg
        float arc_reign_neg = 0.20f + 0.16f * uni(rng_);  // Asymmetric negative burn
        float arc_amp_pos = 0.78f + 0.42f * uni(rng_);    // Cycle-to-cycle amplitude chaos
        float arc_amp_neg = 0.62f + 0.38f * uni(rng_);    // Half-cycle burn asymmetry
        float hf_burst_scale = 0.65f + 0.85f * uni(rng_); // Chaotic HF burst energy
        bool loose_burst_active = is_loose_term && (uni(rng_) < 0.52f);

        // Parallel arc stochastic flashover window
        float par_start = 0.08f + 0.22f * uni(rng_);
        float par_amp = (34.0f + 22.0f * uni(rng_)) * 1.41421356f;

        // Base series arc load current when testing specific IEC 62606 currents
        float series_arc_rms = 0.0f;
        if (fault == FaultScenario::SERIES_ARC_2_5A) series_arc_rms = 2.5f;
        else if (fault == FaultScenario::SERIES_ARC_5A) series_arc_rms = 5.0f;
        else if (fault == FaultScenario::SERIES_ARC_10A) series_arc_rms = 10.0f;

        // Low-pass filter state for slight realistic cable inductance slew
        float prev_i_dimmer = 0.0f;

        for (int n = 0; n < num_samples; ++n) {
            float frac = static_cast<float>(n) / static_cast<float>(num_samples);
            float wt = TWO_PI * frac;
            float half_frac = (frac < 0.5f) ? (frac * 2.0f) : ((frac - 0.5f) * 2.0f);
            bool pos_half = (frac < 0.5f);

            // Grid voltage (always present on line side of AMC1301!)
            float v = v_peak * (std::sin(wt) - 0.011f * std::sin(3.0f * wt) + 0.005f * std::sin(5.0f * wt))
                      + gauss(rng_) * 0.45f;
            v_out[n] = v;

            if (!breaker_closed) {
                i_lf_out[n] = gauss(rng_) * 0.004f;
                i_hf_out[n] = gauss(rng_) * 0.002f;
                rcd_out[n] = gauss(rng_) * 0.12f;
                continue;
            }

            float i_lf = 0.0f;
            float i_hf = gauss(rng_) * 0.008f;  // Baseline AFE thermal noise floor
            float rcd = gauss(rng_) * 0.35f;    // Baseline ZCT noise (<0.4mA)

            // === 1. Normal / False-Trip Immunity Loads ===
            if (loads.kettle) {
                float i_pk = (1850.0f / v_rms) * 1.41421356f;
                i_lf += i_pk * std::sin(wt);
            }
            if (loads.oven_ev) {
                float i_pk = (2400.0f / v_rms) * 1.41421356f;
                i_lf += i_pk * std::sin(wt);
            }
            if (loads.fridge) {
                if (fault == FaultScenario::COMPRESSOR_LOCKED_ROTOR) {
                    // Locked rotor: high current (~6.5A) with severe inductive lag (PF ~ 0.55)
                    i_lf += 9.2f * std::sin(wt - 0.99f) + 0.45f * std::sin(3.0f * wt);
                } else {
                    // Healthy 220W fridge compressor (PF ~ 0.79, 38 deg lag)
                    float i_pk = (220.0f / (v_rms * 0.79f)) * 1.41421356f;
                    i_lf += i_pk * std::sin(wt - 0.66f);
                }
            }
            if (loads.smps_pc) {
                // Diode bridge + bulk cap: clean, perfectly periodic current pulses near voltage peaks
                float s = std::sin(wt);
                float abs_s = std::fabs(s);
                if (abs_s > 0.62f) {
                    float pulse = std::pow((abs_s - 0.62f) / 0.38f, 1.35f) * 5.8f;
                    i_lf += (s >= 0.0f ? pulse : -pulse);
                }
                // Narrowband SMPS ripple (periodic, very low entropy)
                i_hf += 0.025f * std::sin(200.0f * wt);
            }
            if (loads.triac_dimmer) {
                // Phase-cut TRIAC dimmer: fires at EXACTLY 38% of every half-cycle (68.4 deg)!
                // Produces high shoulder & sharp di/dt, but ZERO cycle-to-cycle chaos and narrow damped LC ringing!
                float target = 0.0f;
                if (half_frac >= 0.38f && half_frac <= 0.98f) {
                    target = 3.2f * std::sin(wt);
                }
                prev_i_dimmer += 0.55f * (target - prev_i_dimmer);
                i_lf += prev_i_dimmer;
                // Deterministic LC snubber ringing right at turn-on (4.2 kHz single tone -> low spectral entropy!)
                float dt_fire = half_frac - 0.38f;
                if (dt_fire >= 0.0f && dt_fire < 0.08f) {
                    i_hf += 0.38f * std::exp(-dt_fire * 65.0f) * std::sin(dt_fire * 2.0f * 3.14159f * 42.0f);
                }
            }
            if (loads.vacuum_drill) {
                // Brushed universal motor (1400W): continuous commutator brush sparking across active crest!
                // Key physical facts: NO zero-cross shoulder, HF peaks near sine crest (not zero-cross), steady cycle-to-cycle!
                float s = std::sin(wt - 0.35f);
                i_lf += 9.6f * s + 0.45f * std::sin(3.0f * wt - 0.35f);
                // Brush sparking envelope tracks |sin(wt)| crest smoothly
                float brush_env = std::pow(std::fabs(s), 1.4f);
                // Deterministic commutator bar frequency + moderate broadband brush hash
                float comm_tone = 0.35f * std::sin(110.0f * wt) + 0.25f * std::sin(220.0f * wt);
                i_hf += brush_env * (0.48f * gauss(rng_) + comm_tone);
            }

            // === 2. Fault Injections ===
            if (fault == FaultScenario::THERMAL_OVERLOAD_28A) {
                i_lf += 28.0f * 1.41421356f * std::sin(wt - 0.15f);
            }

            if (fault == FaultScenario::RCD_EARTH_LEAKAGE_38MA) {
                // Type-A pulsed + sinusoidal 38mA earth leakage
                float leak = 38.0f * 1.41421356f * std::sin(wt);
                rcd += (leak > 0.0f ? leak * 1.15f : leak * 0.85f);
            }

            if (is_loose_term) {
                // Intermittent loose terminal pre-arc: micro-gaps + modest chaotic HF on ~52% of cycles
                if (loose_burst_active) {
                    float reign = pos_half ? 0.15f : 0.11f;
                    if (half_frac < reign) {
                        i_lf *= 0.22f;  // Partial shoulder distortion
                    } else {
                        float asym = pos_half ? 1.08f : 0.86f;
                        i_lf *= asym;
                        float edge = std::exp(-std::fabs(half_frac - reign) * 14.0f);
                        i_hf += (0.28f + 0.65f * edge) * hf_burst_scale * gauss(rng_);
                    }
                }
            }

            if (is_series_arc) {
                // Real Cassie-Mayr Series Arc model in series with load (overrides into arcing branch)
                float branch_peak = series_arc_rms * 1.41421356f;
                float reign = pos_half ? arc_reign_pos : arc_reign_neg;
                float ext = 0.91f;
                float asym_amp = pos_half ? arc_amp_pos : arc_amp_neg;

                float i_arc = 0.0f;
                if (half_frac >= reign && half_frac <= ext) {
                    // Plasma conducts after re-ignition voltage is exceeded, with chaotic high-freq turbulence
                    float s_raw = std::sin(wt);
                    float step_ramp = std::min(1.0f, (half_frac - reign) / 0.012f);
                    i_arc = branch_peak * asym_amp * step_ramp * s_raw;

                    // Intense broadband plasma HF burst concentrated right after re-ignition & extinction
                    float reign_burst = std::exp(-(half_frac - reign) * 10.0f);
                    float ext_burst = std::exp(-(ext - half_frac) * 14.0f);
                    float plasma_noise = (0.35f + 1.45f * reign_burst + 0.85f * ext_burst) *
                                         hf_burst_scale * (0.25f * branch_peak) * gauss(rng_);
                    i_arc += plasma_noise * 0.22f;
                    i_hf += plasma_noise;
                } else {
                    // Zero-current shoulder while arc plasma is extinguished!
                    i_arc = gauss(rng_) * 0.015f;
                    i_hf += gauss(rng_) * 0.03f;
                }
                // Replace baseline load with series-arcing circuit (or dominate the branch)
                i_lf = i_arc;
            }

            if (is_parallel_arc) {
                // Phase-to-Neutral crushed cable flashover: high-current violent chaotic plasma pulses!
                if (half_frac >= par_start && half_frac <= 0.86f) {
                    float asym = pos_half ? 1.15f : 0.72f;
                    float flash = par_amp * asym * std::sin(wt) * (0.75f + 0.35f * uni(rng_));
                    float plasma_hf = (3.8f + 4.5f * hf_burst_scale) * gauss(rng_);
                    i_lf += flash + plasma_hf * 0.4f;
                    i_hf += plasma_hf;
                }
            }

            i_lf_out[n] = i_lf;
            i_hf_out[n] = i_hf;
            rcd_out[n] = rcd;
        }
    }

private:
    std::mt19937 rng_;
};

}  // namespace arcguard
