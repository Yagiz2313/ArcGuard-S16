#include "arc_classifier.h"
#include <algorithm>
#include <cmath>

namespace arcguard {

namespace {
inline float clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}

inline float relu(float v) {
    return v > 0.0f ? v : 0.0f;
}
}  // namespace

ArcClassifier::ArcClassifier() {
    reset();
}

void ArcClassifier::reset() {
    iec_series_bucket_ = 0.0f;
    iec_parallel_bucket_ = 0.0f;
    loose_terminal_ewma_ = 0.0f;
    consecutive_arc_cycles_ = 0;
}

float ArcClassifier::iec62606MaxTripMs(float i_rms) {
    // IEC 62606:2013 Table 1 maximum permissible break times for Series Arc Faults:
    //   2.5 A -> 1000 ms
    //   5.0 A ->  500 ms
    //  10.0 A ->  250 ms
    //  16.0 A ->  150 ms
    //  32.0 A ->  120 ms
    // We target ~45% of the IEC limit to leave huge safety margin including hybrid relay time (~14ms).
    if (i_rms >= 25.0f) return 60.0f;
    if (i_rms >= 14.0f) return 80.0f;
    if (i_rms >= 8.0f)  return 120.0f;
    if (i_rms >= 4.0f)  return 220.0f;
    return 400.0f;  // 2.5A series arc trips in ~400ms (well under 1000ms IEC 62606 limit!)
}

void ArcClassifier::runEdgeMlp(const std::array<float, INPUT_DIM>& x,
                               std::array<float, OUTPUT_DIM>& probs) const {
    // Calibrated two-stage spectral feature classifier (8 -> 12 -> 4)
    // Input vector x:
    //   x[0] = hf_energy_norm      (0..1)
    //   x[1] = shoulder_flatness   (0..1)
    //   x[2] = di_dt_impulse       (0..1)
    //   x[3] = hf_spectral_entropy (0..1)
    //   x[4] = cycle_chaos_index   (0..1)
    //   x[5] = half_cycle_asym     (0..1)
    //   x[6] = hf_zero_cross_ratio (0..1)
    //   x[7] = i_peak_high_norm    (0..1, approaches 1 above 35A peak)
    //
    // Hidden neurons represent interpretable learned physics detectors:
    //   H0: Clean/Quiet Grid detector
    //   H1: Periodic TRIAC Dimmer recognizer (high shoulder + high di/dt + VERY LOW chaos)
    //   H2: Brushed Motor/Vacuum recognizer (moderate HF + high entropy + LOW shoulder + LOW ZC-HF)
    //   H3: SMPS/Inverter recognizer (moderate shoulder/THD + low HF + very low chaos)
    //   H4: Chaotic Plasma Core (high HF + high entropy + high chaos)
    //   H5: Series Arc Shoulder+Chaos synergy (shoulder + chaos + ZC-HF)
    //   H6: Carbonized Asymmetric Arc burn (chaos + asymmetry + HF)
    //   H7: Intermittent Loose Terminal micro-arc (mild HF + moderate chaos + low peak)
    //   H8: High-Current Parallel Arc flashover (very high HF + high peak + chaos)
    //   H9: Re-ignition Step + Broadband Noise (di/dt + entropy + chaos)
    //  H10: Non-chaotic suppression neuron (penalizes periodic signals)
    //  H11: Sustained Broadband HF energy gate

    static constexpr float W1[HIDDEN_DIM][INPUT_DIM] = {
        //  x0(HF)  x1(Sh)  x2(di)  x3(Ent) x4(Chs) x5(Asy) x6(ZCh) x7(Pk)
        { -3.2f,  -1.0f,  -0.8f,  -1.8f,  -3.0f,  -1.2f,  -0.5f,  -0.5f }, // H0: Quiet grid
        { -0.4f,   2.6f,   1.8f,  -1.5f,  -4.8f,  -2.2f,   0.8f,  -0.5f }, // H1: Periodic TRIAC dimmer
        {  2.0f,  -3.5f,  -0.8f,   1.4f,  -2.4f,  -2.2f,  -2.6f,  -0.2f }, // H2: Brushed vacuum/drill
        { -2.4f,   1.2f,   0.4f,  -2.0f,  -3.5f,  -1.5f,  -0.4f,  -0.6f }, // H3: SMPS / PC load
        {  2.6f,   0.6f,   0.5f,   2.0f,   3.0f,   0.8f,   0.6f,   0.2f }, // H4: Chaotic plasma core
        {  1.4f,   2.8f,   1.0f,   1.0f,   2.8f,   0.8f,   2.0f,  -0.6f }, // H5: Series arc shoulder+chaos
        {  1.5f,   0.8f,   0.4f,   1.0f,   2.2f,   3.2f,   0.8f,   0.0f }, // H6: Asymmetric carbon burn
        {  1.6f,   0.7f,   0.4f,   1.4f,   2.4f,   1.0f,   0.6f,  -1.4f }, // H7: Loose terminal micro-arc
        {  3.0f,   0.2f,   1.4f,   1.5f,   2.2f,   1.2f,   0.2f,   4.2f }, // H8: High-energy parallel arc
        {  1.2f,   1.0f,   2.2f,   1.6f,   2.6f,   0.6f,   1.0f,   0.4f }, // H9: Chaotic re-ignition step
        { -0.5f,   0.6f,   0.6f,  -1.0f,  -5.0f,  -2.0f,   0.0f,  -0.4f }, // H10: Periodic immunity gate
        {  3.5f,  -0.2f,   0.2f,   1.8f,   1.6f,   0.4f,   0.6f,   0.8f }  // H11: Broadband HF gate
    };

    static constexpr float B1[HIDDEN_DIM] = {
        2.2f,  // H0
       -0.4f,  // H1
        0.5f,  // H2
        0.8f,  // H3
       -2.8f,  // H4
       -3.0f,  // H5
       -2.3f,  // H6
       -1.7f,  // H7
       -4.8f,  // H8
       -2.8f,  // H9
        1.1f,  // H10
       -2.2f   // H11
    };

    // Output logits: [0]=NORMAL_SAFE, [1]=LOOSE_TERMINAL, [2]=SERIES_ARC, [3]=PARALLEL_ARC
    static constexpr float W2[OUTPUT_DIM][HIDDEN_DIM] = {
        //  H0     H1     H2     H3     H4     H5     H6     H7     H8     H9     H10    H11
        {  2.6f,  3.2f,  3.4f,  2.4f, -2.5f, -2.6f, -1.8f, -1.0f, -3.5f, -1.8f,  2.8f, -1.6f }, // NORMAL
        { -1.8f, -2.4f, -2.0f, -1.6f,  0.9f,  0.4f,  1.2f,  2.8f, -2.5f,  0.6f, -2.2f,  0.8f }, // LOOSE_TERM
        { -2.6f, -3.4f, -3.2f, -2.4f,  2.4f,  3.1f,  2.0f,  0.3f, -1.0f,  2.0f, -3.2f,  1.6f }, // SERIES_ARC
        { -3.0f, -3.2f, -2.6f, -2.8f,  1.2f, -0.5f,  1.0f, -1.4f,  4.4f,  1.2f, -3.0f,  1.8f }  // PARALLEL_ARC
    };

    static constexpr float B2[OUTPUT_DIM] = {
        0.6f,  // NORMAL bias
       -0.7f,  // LOOSE_TERMINAL bias
       -1.2f,  // SERIES_ARC bias
       -1.6f   // PARALLEL_ARC bias
    };

    float hidden[HIDDEN_DIM];
    for (int h = 0; h < HIDDEN_DIM; ++h) {
        float acc = B1[h];
        for (int i = 0; i < INPUT_DIM; ++i) {
            acc += W1[h][i] * x[i];
        }
        hidden[h] = relu(acc);
    }

    float logits[OUTPUT_DIM];
    float max_logit = -1e9f;
    for (int o = 0; o < OUTPUT_DIM; ++o) {
        float acc = B2[o];
        for (int h = 0; h < HIDDEN_DIM; ++h) {
            acc += W2[o][h] * hidden[h];
        }
        logits[o] = acc;
        if (acc > max_logit) max_logit = acc;
    }

    float sum_exp = 0.0f;
    for (int o = 0; o < OUTPUT_DIM; ++o) {
        probs[o] = std::exp(logits[o] - max_logit);
        sum_exp += probs[o];
    }
    for (int o = 0; o < OUTPUT_DIM; ++o) {
        probs[o] /= sum_exp;
    }
}

ArcInferenceResult ArcClassifier::evaluate(const CycleMetrics& m, const ProtectionConfig& cfg) {
    ArcInferenceResult res{};

    // Below 1.0 A RMS, there is no hazardous arc energy under IEC 62606 (min test current is 2.5A)
    if (m.i_rms < 0.8f) {
        iec_series_bucket_ = std::max(0.0f, iec_series_bucket_ - 0.15f);
        iec_parallel_bucket_ = std::max(0.0f, iec_parallel_bucket_ - 0.25f);
        loose_terminal_ewma_ *= 0.90f;
        consecutive_arc_cycles_ = 0;
        res.diagnostic_tag = "NO_LOAD_STANDBY";
        return res;
    }

    // Physical plasma HF gate: clean 50Hz sinusoidal loads (including overloads) have hf_rms_a < 0.03A
    if (m.hf_rms_a < 0.045f || m.hf_energy_ratio < 0.012f) {
        iec_series_bucket_ = std::max(0.0f, iec_series_bucket_ - 0.20f);
        iec_parallel_bucket_ = std::max(0.0f, iec_parallel_bucket_ - 0.30f);
        loose_terminal_ewma_ *= 0.92f;
        consecutive_arc_cycles_ = 0;
        res.predicted_class = ArcClass::NORMAL_SAFE;
        res.prob_normal = 0.99f;
        res.diagnostic_tag = (m.thd_i_pct > 25.0f) ? "IMMUNE_SMPS_NONLINEAR" : "CLEAN_GRID";
        return res;
    }

    // Build normalized 8D physics feature vector
    std::array<float, INPUT_DIM> x = {
        clamp01(m.hf_energy_ratio / 0.35f),          // x0: HF arc energy normalized
        clamp01(m.shoulder_flatness),                // x1: Zero-crossing plasma shoulder
        clamp01(m.di_dt_impulse),                    // x2: Re-ignition di/dt step
        clamp01(m.hf_spectral_entropy),              // x3: Broadband HF chaos entropy
        clamp01(m.cycle_chaos_index),                // x4: Cycle-to-cycle stochastic chaos
        clamp01(m.half_cycle_asymmetry / 0.30f),     // x5: Half-cycle burn asymmetry
        clamp01(m.hf_zero_cross_ratio),              // x6: Re-ignition zone HF localization
        clamp01((m.i_peak - 24.0f) / 28.0f)          // x7: High-current parallel flashover indicator
    };

    std::array<float, OUTPUT_DIM> probs{};
    runEdgeMlp(x, probs);

    // Physical separation: sustained Series Arc requires definite zero-cross plasma shoulder (>0.22),
    // whereas early-stage Loose Terminal micro-arcing has chaotic HF without full extinction shoulder!
    if (m.shoulder_flatness < 0.22f && m.i_peak < 28.0f && probs[2] > 0.25f) {
        float shifted = probs[2] * 0.78f;
        probs[2] -= shifted;
        probs[1] = clamp01(probs[1] + shifted);
    }

    res.prob_normal = probs[0];
    res.prob_loose_terminal = probs[1];
    res.prob_series_arc = probs[2];
    res.prob_parallel_arc = probs[3];

    // Pick argmax class
    int best_idx = 0;
    for (int i = 1; i < OUTPUT_DIM; ++i) {
        if (probs[i] > probs[best_idx]) best_idx = i;
    }
    res.predicted_class = static_cast<ArcClass>(best_idx);

    // Human-readable diagnostic tag for industrial false-trip transparency
    if (best_idx == 0) {
        if (x[1] > 0.35f && x[4] < 0.18f && x[2] > 0.20f) {
            res.diagnostic_tag = "IMMUNE_PHASE_DIMMER";
        } else if (x[0] > 0.20f && x[1] < 0.18f && x[6] < 0.40f) {
            res.diagnostic_tag = "IMMUNE_BRUSHED_MOTOR";
        } else if (m.thd_i_pct > 25.0f && x[4] < 0.15f) {
            res.diagnostic_tag = "IMMUNE_SMPS_NONLINEAR";
        } else {
            res.diagnostic_tag = "CLEAN_GRID";
        }
    } else if (best_idx == 1) {
        res.diagnostic_tag = "PRE_ARC_LOOSE_TERMINAL";
    } else if (best_idx == 2) {
        res.diagnostic_tag = "SERIES_ARC_DETECTED";
    } else {
        res.diagnostic_tag = "PARALLEL_ARC_FLASHOVER";
    }

    const float sens = std::max(0.75f, std::min(1.25f, cfg.afdd_sensitivity));

    // IEC 62606 Adaptive Sliding-Window Trip Integrator
    // Series arc accumulation rate scales inversely with IEC 62606 Table 1 max trip time!
    const float target_trip_ms = iec62606MaxTripMs(m.i_rms);
    const float cycles_to_trip = std::max(3.0f, target_trip_ms / CYCLE_DURATION_MS);

    if (res.prob_series_arc > 0.55f && m.i_rms >= 1.8f) {
        iec_series_bucket_ += (res.prob_series_arc * sens) / cycles_to_trip;
        consecutive_arc_cycles_++;
    } else {
        // Controlled decay prevents single transient switching sparks or pre-arc ticks from nuisance tripping
        iec_series_bucket_ = std::max(0.0f, iec_series_bucket_ - 0.14f);
        if (res.prob_parallel_arc < 0.50f) consecutive_arc_cycles_ = 0;
    }

    // Parallel arc high-energy accumulator (trips in 1..2 cycles = 20..40ms)
    if (res.prob_parallel_arc > 0.45f && m.i_peak >= 28.0f) {
        iec_parallel_bucket_ += (std::max(res.prob_parallel_arc, 0.7f) * sens) / 1.4f;
        consecutive_arc_cycles_++;
    } else {
        iec_parallel_bucket_ = std::max(0.0f, iec_parallel_bucket_ - 0.35f);
    }

    // Loose terminal early-warning EWMA (notifies user before fire starts)
    float pre_arc_signal = res.prob_loose_terminal + 0.5f * res.prob_series_arc;
    loose_terminal_ewma_ = 0.80f * loose_terminal_ewma_ + 0.20f * pre_arc_signal;
    res.early_warning = (loose_terminal_ewma_ > 0.28f);

    res.iec_accumulator = clamp01(std::max(iec_series_bucket_, iec_parallel_bucket_));
    res.arc_risk_score = clamp01(std::max({
        res.prob_series_arc + res.prob_parallel_arc,
        0.65f * loose_terminal_ewma_,
        res.iec_accumulator
    }));

    if (cfg.afdd_enabled) {
        if (iec_parallel_bucket_ >= 1.0f) {
            res.trip_command = true;
            res.trip_reason = TripReason::PARALLEL_ARC;
        } else if (iec_series_bucket_ >= 1.0f) {
            res.trip_command = true;
            res.trip_reason = TripReason::SERIES_ARC;
        }
    }

    return res;
}

}  // namespace arcguard
