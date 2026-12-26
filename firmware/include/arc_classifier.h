#pragma once

#include "arcguard_config.h"
#include "dsp_pipeline.h"
#include <array>

namespace arcguard {

struct ArcInferenceResult {
    ArcClass predicted_class = ArcClass::NORMAL_SAFE;
    float prob_normal = 1.0f;
    float prob_loose_terminal = 0.0f;
    float prob_series_arc = 0.0f;
    float prob_parallel_arc = 0.0f;

    float arc_risk_score = 0.0f;        // 0.0 .. 1.0 combined fire/arc risk
    float iec_accumulator = 0.0f;       // 0.0 .. 1.0 normalized IEC 62606 trip energy bucket
    bool trip_command = false;          // True when IEC 62606 trip threshold reached
    TripReason trip_reason = TripReason::NONE;
    bool early_warning = false;         // True when loose terminal / pre-arc detected
    const char* diagnostic_tag = "CLEAN_GRID";
};

class ArcClassifier {
public:
    ArcClassifier();

    void reset();

    // Runs quantized/float Edge-AI MLP inference + IEC 62606 adaptive trip-time accumulator
    // Execution time on ESP32-S3 @ 240MHz: < 120 microseconds per 20ms cycle!
    ArcInferenceResult evaluate(const CycleMetrics& m, const ProtectionConfig& cfg);

private:
    static constexpr int INPUT_DIM = 8;
    static constexpr int HIDDEN_DIM = 12;
    static constexpr int OUTPUT_DIM = 4;

    float iec_series_bucket_ = 0.0f;
    float iec_parallel_bucket_ = 0.0f;
    float loose_terminal_ewma_ = 0.0f;
    int consecutive_arc_cycles_ = 0;

    // Edge-AI feature normalization & lightweight 2-layer MLP forward pass
    void runEdgeMlp(const std::array<float, INPUT_DIM>& x,
                    std::array<float, OUTPUT_DIM>& probs) const;

    // IEC 62606 Table 1 maximum permissible trip time [ms] as a function of arc current
    static float iec62606MaxTripMs(float i_rms);
};

}  // namespace arcguard
