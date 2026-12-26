#pragma once

#include "arcguard_config.h"
#include "dsp_pipeline.h"
#include "arc_classifier.h"
#include <array>
#include <cstdint>

namespace arcguard {

enum class BreakerState : uint8_t {
    CLOSED = 0,              // Latching relay closed, TRIAC off (0.38W conduction loss)
    COMMUTATING_TRIAC = 1,   // TRIAC fired to divert arc energy during relay opening
    OPENING_RELAY = 2,       // Latching relay RESET coil energized (arcless contact separation)
    TRIPPED_LOCKOUT = 3,     // Galvanically isolated after fault trip; requires reset
    MANUALLY_OPEN = 4        // Opened by user remotely or via front toggle
};

inline const char* breakerStateToString(BreakerState s) {
    switch (s) {
        case BreakerState::CLOSED: return "CLOSED";
        case BreakerState::COMMUTATING_TRIAC: return "COMMUTATING_TRIAC";
        case BreakerState::OPENING_RELAY: return "OPENING_RELAY";
        case BreakerState::TRIPPED_LOCKOUT: return "TRIPPED_LOCKOUT";
        case BreakerState::MANUALLY_OPEN: return "MANUALLY_OPEN";
    }
    return "UNKNOWN";
}

// Forensic Black-Box Capture (4x downsampled cycle = 200 pts/cycle for 3 pre-trip + trip cycle)
struct BlackBoxRecord {
    static constexpr int CAPTURE_POINTS = 200;
    uint64_t incident_id = 0;
    uint64_t cycle_index = 0;
    TripReason reason = TripReason::NONE;
    float trip_time_ms = 0.0f;
    float peak_current_a = 0.0f;
    float rms_current_a = 0.0f;
    float rms_voltage_v = 0.0f;
    float arc_confidence = 0.0f;
    float hf_energy_ratio = 0.0f;
    float shoulder_flatness = 0.0f;
    float cycle_chaos = 0.0f;
    float rcd_ma = 0.0f;
    std::array<float, CAPTURE_POINTS> v_wave{};
    std::array<float, CAPTURE_POINTS> i_wave{};
    std::array<float, CAPTURE_POINTS> hf_wave{};
    bool valid = false;
};

struct BreakerTelemetry {
    BreakerState state = BreakerState::CLOSED;
    TripReason last_trip_reason = TripReason::NONE;
    float thermal_i2t_pct = 0.0f;      // 0..100% thermal overload memory
    float estimated_temp_c = 34.0f;    // Internal busbar/relay temperature [C]
    float last_trip_latency_ms = 0.0f; // Measured fault-to-isolation latency [ms]
    uint32_t total_trips = 0;
    uint32_t arcless_cycles_saved = 0; // Contact operations performed arcless via TRIAC
    bool triac_conducting = false;
    bool latching_relay_closed = true;
    bool new_blackbox_available = false;
};

class HybridBreaker {
public:
    HybridBreaker();
    void resetAll();

    // Close breaker (clears TRIPPED_LOCKOUT or MANUALLY_OPEN)
    void closeBreaker();
    // Manually open breaker (arcless zero-cross sequence)
    void manualOpen();
    // IEC 62606 §9.16 mandatory self-test trip
    void triggerSelfTest();

    // Evaluates all protection layers (Arc, RCD, Magnetic, Thermal I2t, OV/UV) every 20ms cycle
    BreakerTelemetry stepCycle(const CycleMetrics& m,
                               const ArcInferenceResult& arc,
                               const ProtectionConfig& cfg,
                               const float* raw_v,
                               const float* raw_i,
                               const float* raw_hf,
                               int num_samples);

    const BlackBoxRecord& latestBlackBox() const { return latest_blackbox_; }
    BreakerState state() const { return state_; }

private:
    BreakerState state_ = BreakerState::CLOSED;
    TripReason last_trip_reason_ = TripReason::NONE;
    float thermal_i2t_ = 0.0f;        // Normalized 0..1.0
    float internal_temp_c_ = 34.0f;
    float last_trip_latency_ms_ = 0.0f;
    int ov_cycles_ = 0;
    int uv_cycles_ = 0;
    int rcd_cycles_ = 0;
    int arc_onset_cycles_ = 0;
    uint32_t total_trips_ = 0;
    uint32_t arcless_ops_ = 0;
    uint64_t incident_counter_ = 0;

    BlackBoxRecord latest_blackbox_{};

    void executeArclessTrip(TripReason reason,
                            float latency_ms,
                            const CycleMetrics& m,
                            const ArcInferenceResult& arc,
                            const float* raw_v,
                            const float* raw_i,
                            const float* raw_hf,
                            int num_samples);
};

}  // namespace arcguard
