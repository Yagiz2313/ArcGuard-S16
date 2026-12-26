#pragma once

#include "dsp_pipeline.h"
#include <array>
#include <cstdint>

namespace arcguard {

struct DetectedAppliance {
    const char* id = "";
    const char* name_tr = "";
    const char* category = "";
    float estimated_w = 0.0f;
    float confidence = 0.0f;
    bool active = false;
    bool anomaly = false;
    const char* health_note = "Normal";
};

struct NilmSnapshot {
    static constexpr int MAX_APPLIANCES = 6;
    std::array<DetectedAppliance, MAX_APPLIANCES> appliances{};
    int active_count = 0;
    float total_disaggregated_w = 0.0f;
    float unidentified_w = 0.0f;
    bool motor_health_alert = false;
};

class NilmEngine {
public:
    NilmEngine();
    void reset();

    // Disaggregates real-time active loads using P, Q, PF, THD and 3rd/5th/7th harmonic signatures
    NilmSnapshot update(const CycleMetrics& m);

private:
    float smooth_p_ = 0.0f;
    float smooth_q_ = 0.0f;
    float smooth_thd_ = 0.0f;
    float smooth_h3_ratio_ = 0.0f;
    float smooth_h5_ratio_ = 0.0f;
    float smooth_pf_ = 1.0f;
    bool initialized_ = false;
};

}  // namespace arcguard
