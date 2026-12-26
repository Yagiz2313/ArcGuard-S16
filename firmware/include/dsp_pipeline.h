#pragma once

#include "arcguard_config.h"
#include <array>
#include <cstdint>

namespace arcguard {

// Complete cycle-by-cycle metrology & AFDD physics feature vector (computed every 20 ms)
struct CycleMetrics {
    uint64_t cycle_index = 0;

    // --- Power Quality & Metrology ---
    float v_rms = 0.0f;
    float i_rms = 0.0f;
    float i_peak = 0.0f;
    float p_active_w = 0.0f;
    float s_apparent_va = 0.0f;
    float q_reactive_var = 0.0f;
    float power_factor = 1.0f;
    float frequency_hz = 50.0f;
    float rcd_ma = 0.0f;

    // --- Exact Zero-Leakage Harmonics (1st..31st via Single-Cycle DFT) ---
    std::array<float, MAX_HARMONICS + 1> harmonics_i{};  // index 1 = fundamental (50Hz)
    float thd_i_pct = 0.0f;
    float thd_v_pct = 0.0f;

    // --- AFDD Physical Arc Signature Features (Inputs to Spectral Arc Classifier) ---
    float hf_rms_a = 0.0f;              // High-frequency (2.4-18kHz) current RMS equivalent
    float hf_energy_ratio = 0.0f;       // HF RMS / max(I_rms, 0.5A)
    float shoulder_flatness = 0.0f;     // Fraction of zero-crossing zone with flat near-zero current (0..1)
    float di_dt_impulse = 0.0f;         // Normalized peak |di/dt| step at re-ignition
    float hf_spectral_entropy = 0.0f;   // Broadband plasma noise entropy (0..1, 1=white chaos)
    float cycle_chaos_index = 0.0f;     // Cycle-to-cycle stochastic non-stationarity (separates arc from TRIAC dimmer!)
    float half_cycle_asymmetry = 0.0f;  // |I_pos_rms - I_neg_rms| / I_rms (even-harmonic burn asymmetry)
    float hf_burst_crest = 0.0f;        // HF peak-to-RMS crest factor (high in impulsive arcs, lower in steady brush noise)
    float hf_zero_cross_ratio = 0.0f;   // HF energy localized near re-ignition vs peak (separates arc from vacuum brushes!)
};

class DspPipeline {
public:
    DspPipeline();

    void reset();

    // Process one full 50Hz mains cycle (SAMPLES_PER_CYCLE = 800 samples at 40kHz)
    // v_samples: isolated mains voltage [V]
    // i_lf_samples: LF precision current channel [A]
    // i_hf_samples: HF bandpass (2.4-18kHz) channel calibrated in [A_hf equiv]
    // rcd_samples: ZCT residual current channel [mA]
    CycleMetrics processCycle(const float* v_samples,
                              const float* i_lf_samples,
                              const float* i_hf_samples,
                              const float* rcd_samples,
                              int num_samples);

private:
    static constexpr int HISTORY_LEN = 8;
    uint64_t cycle_counter_ = 0;

    // Rolling history for cycle-to-cycle stochastic chaos detection
    std::array<float, HISTORY_LEN> prev_hf_rms_{};
    std::array<float, HISTORY_LEN> prev_reign_phase_{};
    std::array<float, SAMPLES_PER_CYCLE> prev_i_norm_{};
    float prev_i_rms_ = 0.0f;
    bool has_prev_cycle_ = false;
    int hist_idx_ = 0;
    int hist_count_ = 0;

    // Precomputed Hann window for 512-pt Radix-2 FFT
    std::array<float, HF_FFT_SIZE> hann_window_{};

    void computeRadix2Fft(float* real, float* imag, int n) const;
    float computeSpectralEntropy(const float* i_hf_samples, int num_samples) const;
};

}  // namespace arcguard
