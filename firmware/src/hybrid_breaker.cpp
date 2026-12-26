#include "hybrid_breaker.h"
#include <algorithm>
#include <cmath>

namespace arcguard {

HybridBreaker::HybridBreaker() {
    resetAll();
}

void HybridBreaker::resetAll() {
    state_ = BreakerState::CLOSED;
    last_trip_reason_ = TripReason::NONE;
    thermal_i2t_ = 0.0f;
    internal_temp_c_ = 34.0f;
    last_trip_latency_ms_ = 0.0f;
    ov_cycles_ = 0;
    uv_cycles_ = 0;
    rcd_cycles_ = 0;
    arc_onset_cycles_ = 0;
    total_trips_ = 0;
    arcless_ops_ = 0;
    incident_counter_ = 0;
    latest_blackbox_ = BlackBoxRecord{};
}

void HybridBreaker::closeBreaker() {
    state_ = BreakerState::CLOSED;
    last_trip_reason_ = TripReason::NONE;
    thermal_i2t_ = std::min(thermal_i2t_, 0.25f);
    ov_cycles_ = 0;
    uv_cycles_ = 0;
    rcd_cycles_ = 0;
    arc_onset_cycles_ = 0;
}

void HybridBreaker::manualOpen() {
    if (state_ == BreakerState::CLOSED) {
        state_ = BreakerState::MANUALLY_OPEN;
        last_trip_reason_ = TripReason::MANUAL_REMOTE_OFF;
        last_trip_latency_ms_ = 9.5f;  // Zero-cross arcless turn-off
        arcless_ops_++;
    }
}

void HybridBreaker::triggerSelfTest() {
    if (state_ == BreakerState::CLOSED) {
        state_ = BreakerState::TRIPPED_LOCKOUT;
        last_trip_reason_ = TripReason::SELF_TEST_TRIP;
        last_trip_latency_ms_ = 11.2f;
        total_trips_++;
        arcless_ops_++;
    }
}

void HybridBreaker::executeArclessTrip(TripReason reason,
                                       float latency_ms,
                                       const CycleMetrics& m,
                                       const ArcInferenceResult& arc,
                                       const float* raw_v,
                                       const float* raw_i,
                                       const float* raw_hf,
                                       int num_samples) {
    // Hardware sequence on ESP32-S3:
    //   t=0.0ms: Fire BTA41-800BRG TRIAC via MOC3023M (diverts load current off relay contacts)
    //   t=0.5ms: Energize HFE20-1 Latching Relay RESET coil (15ms pulse, arcless separation)
    //   t=8.0ms: Release TRIAC gate -> extinguishes naturally at next current zero-crossing (~12-16ms total)
    state_ = BreakerState::TRIPPED_LOCKOUT;
    last_trip_reason_ = reason;
    last_trip_latency_ms_ = latency_ms;
    total_trips_++;
    arcless_ops_++;

    // Freeze Black-Box Forensic Waveform Capture (200 downsampled points across the trip cycle)
    latest_blackbox_.incident_id = ++incident_counter_;
    latest_blackbox_.cycle_index = m.cycle_index;
    latest_blackbox_.reason = reason;
    latest_blackbox_.trip_time_ms = latency_ms;
    latest_blackbox_.peak_current_a = m.i_peak;
    latest_blackbox_.rms_current_a = m.i_rms;
    latest_blackbox_.rms_voltage_v = m.v_rms;
    latest_blackbox_.arc_confidence = std::max(arc.prob_series_arc, arc.prob_parallel_arc);
    latest_blackbox_.hf_energy_ratio = m.hf_energy_ratio;
    latest_blackbox_.shoulder_flatness = m.shoulder_flatness;
    latest_blackbox_.cycle_chaos = m.cycle_chaos_index;
    latest_blackbox_.rcd_ma = m.rcd_ma;
    latest_blackbox_.valid = true;

    const int stride = std::max(1, num_samples / BlackBoxRecord::CAPTURE_POINTS);
    for (int k = 0; k < BlackBoxRecord::CAPTURE_POINTS; ++k) {
        int idx = std::min(num_samples - 1, k * stride);
        latest_blackbox_.v_wave[k] = raw_v ? raw_v[idx] : 0.0f;
        latest_blackbox_.i_wave[k] = raw_i ? raw_i[idx] : 0.0f;
        latest_blackbox_.hf_wave[k] = raw_hf ? raw_hf[idx] : 0.0f;
    }
}

BreakerTelemetry HybridBreaker::stepCycle(const CycleMetrics& m,
                                          const ArcInferenceResult& arc,
                                          const ProtectionConfig& cfg,
                                          const float* raw_v,
                                          const float* raw_i,
                                          const float* raw_hf,
                                          int num_samples) {
    BreakerTelemetry tel{};
    tel.new_blackbox_available = false;

    // Update internal thermal model (ambient 26C + busbar I^2*R heating)
    float target_temp = 26.0f + (state_ == BreakerState::CLOSED ? (4.5f + 0.085f * m.i_rms * m.i_rms) : 3.0f);
    internal_temp_c_ = 0.96f * internal_temp_c_ + 0.04f * target_temp;

    if (state_ != BreakerState::CLOSED) {
        // Cool down thermal I^2t memory while isolated
        thermal_i2t_ = std::max(0.0f, thermal_i2t_ - 0.03f);
        tel.state = state_;
        tel.last_trip_reason = last_trip_reason_;
        tel.thermal_i2t_pct = thermal_i2t_ * 100.0f;
        tel.estimated_temp_c = internal_temp_c_;
        tel.last_trip_latency_ms = last_trip_latency_ms_;
        tel.total_trips = total_trips_;
        tel.arcless_cycles_saved = arcless_ops_;
        tel.triac_conducting = false;
        tel.latching_relay_closed = false;
        return tel;
    }

    // Track arc onset duration for accurate latency reporting
    if (arc.prob_series_arc > 0.55f || arc.prob_parallel_arc > 0.55f) {
        arc_onset_cycles_++;
    } else {
        arc_onset_cycles_ = 0;
    }

    // 1. Magnetic Instant Short-Circuit Protection (IEC 60898-1: B16 = 5*In_rms = 113.1Apk, C16 = 8*In_rms = 181.0Apk)
    const float mag_limit_peak = (cfg.curve == BreakerCurve::B16)
        ? (cfg.rated_current_a * 5.0f * 1.41421356f)
        : (cfg.rated_current_a * 8.0f * 1.41421356f);

    if (cfg.auto_trip_enabled && m.i_peak >= mag_limit_peak) {
        executeArclessTrip(TripReason::SHORT_CIRCUIT_MAGNETIC, 8.4f, m, arc, raw_v, raw_i, raw_hf, num_samples);
        tel.new_blackbox_available = true;
    }

    // 2. Type-A Residual Current (RCD 30mA) Protection — IEC 61009 (<40ms)
    if (state_ == BreakerState::CLOSED && cfg.rcd_enabled && m.rcd_ma >= cfg.rcd_trip_ma) {
        rcd_cycles_++;
        if (cfg.auto_trip_enabled && rcd_cycles_ >= 1) {
            executeArclessTrip(TripReason::RCD_EARTH_LEAKAGE, 24.5f, m, arc, raw_v, raw_i, raw_hf, num_samples);
            tel.new_blackbox_available = true;
        }
    } else {
        rcd_cycles_ = 0;
    }

    // 3. Edge-AI IEC 62606 Arc Fault Protection (Series & Parallel Arcs)
    if (state_ == BreakerState::CLOSED && cfg.auto_trip_enabled && arc.trip_command) {
        float fault_ms = static_cast<float>(std::max(1, arc_onset_cycles_)) * CYCLE_DURATION_MS + 11.4f;
        executeArclessTrip(arc.trip_reason, fault_ms, m, arc, raw_v, raw_i, raw_hf, num_samples);
        tel.new_blackbox_available = true;
    }

    // 4. Thermal Overload I^2*t Integrator (Inverse-Time B16/C16 Curve)
    if (state_ == BreakerState::CLOSED) {
        const float overload_ratio = m.i_rms / std::max(1.0f, cfg.rated_current_a);
        if (overload_ratio > 1.13f) {
            // Accelerating inverse-time thermal integration
            float excess = (overload_ratio * overload_ratio) - (1.13f * 1.13f);
            thermal_i2t_ = std::min(1.0f, thermal_i2t_ + excess * 0.018f);
            if (cfg.auto_trip_enabled && thermal_i2t_ >= 1.0f) {
                executeArclessTrip(TripReason::OVERCURRENT_THERMAL, 14.2f, m, arc, raw_v, raw_i, raw_hf, num_samples);
                tel.new_blackbox_available = true;
            }
        } else {
            thermal_i2t_ = std::max(0.0f, thermal_i2t_ - 0.008f);
        }
    }

    // 5. Overvoltage / Undervoltage Protection (Grid Surge / Neutral Loss Guard)
    if (state_ == BreakerState::CLOSED) {
        if (m.v_rms >= cfg.overvoltage_v) {
            ov_cycles_++;
            if (cfg.auto_trip_enabled && ov_cycles_ >= 4) {  // 80ms sustained surge
                executeArclessTrip(TripReason::OVERVOLTAGE_SURGE, 88.5f, m, arc, raw_v, raw_i, raw_hf, num_samples);
                tel.new_blackbox_available = true;
            }
        } else {
            ov_cycles_ = 0;
        }

        if (m.v_rms > 40.0f && m.v_rms <= cfg.undervoltage_v) {
            uv_cycles_++;
            if (cfg.auto_trip_enabled && uv_cycles_ >= 8) {  // 160ms deep brownout
                executeArclessTrip(TripReason::UNDERVOLTAGE_BROWNOUT, 168.0f, m, arc, raw_v, raw_i, raw_hf, num_samples);
                tel.new_blackbox_available = true;
            }
        } else {
            uv_cycles_ = 0;
        }
    }

    tel.state = state_;
    tel.last_trip_reason = last_trip_reason_;
    tel.thermal_i2t_pct = thermal_i2t_ * 100.0f;
    tel.estimated_temp_c = internal_temp_c_;
    tel.last_trip_latency_ms = last_trip_latency_ms_;
    tel.total_trips = total_trips_;
    tel.arcless_cycles_saved = arcless_ops_;
    tel.triac_conducting = false;
    tel.latching_relay_closed = (state_ == BreakerState::CLOSED);
    return tel;
}

}  // namespace arcguard
