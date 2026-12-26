// ArcGuard AI — Automated IEC 62606 (AFDD) & IEC 61009 (RCD) Compliance Verification Suite
// Tests the exact production C++17 DSP, Edge-AI MLP Classifier, NILM, and Hybrid Breaker firmware
// across 13 real-world safety & false-trip immunity scenarios.

#include "arcguard_config.h"
#include "dsp_pipeline.h"
#include "arc_classifier.h"
#include "nilm_engine.h"
#include "hybrid_breaker.h"
#include "grid_physics_sim.h"

#include <array>
#include <cstdio>
#include <iostream>
#include <string>

using namespace arcguard;

namespace {

struct ScenarioOutcome {
    bool tripped = false;
    TripReason reason = TripReason::NONE;
    float trip_time_ms = 0.0f;
    bool early_warning = false;
    bool motor_alert = false;
    float max_arc_prob = 0.0f;
    float avg_hf_ratio = 0.0f;
    float avg_shoulder = 0.0f;
    float avg_chaos = 0.0f;
};

ScenarioOutcome runScenario(const LoadSwitches& loads, FaultScenario fault, int max_cycles, uint32_t seed) {
    GridPhysicsSimulator physics(seed);
    DspPipeline dsp;
    ArcClassifier classifier;
    NilmEngine nilm;
    HybridBreaker breaker;
    ProtectionConfig cfg{};

    std::array<float, SAMPLES_PER_CYCLE> v{}, i_lf{}, i_hf{}, rcd{};
    ScenarioOutcome out{};

    // Warm up 10 normal cycles before fault injection (realistic steady-state grid)
    for (int c = 0; c < 10; ++c) {
        physics.generateCycle(loads, FaultScenario::NONE, true, 230.0f,
                              v.data(), i_lf.data(), i_hf.data(), rcd.data(), SAMPLES_PER_CYCLE);
        auto m = dsp.processCycle(v.data(), i_lf.data(), i_hf.data(), rcd.data(), SAMPLES_PER_CYCLE);
        auto arc = classifier.evaluate(m, cfg);
        nilm.update(m);
        breaker.stepCycle(m, arc, cfg, v.data(), i_lf.data(), i_hf.data(), SAMPLES_PER_CYCLE);
    }

    int measured = 0;
    for (int c = 1; c <= max_cycles; ++c) {
        bool closed = (breaker.state() == BreakerState::CLOSED);
        physics.generateCycle(loads, fault, closed, 230.0f,
                              v.data(), i_lf.data(), i_hf.data(), rcd.data(), SAMPLES_PER_CYCLE);
        auto m = dsp.processCycle(v.data(), i_lf.data(), i_hf.data(), rcd.data(), SAMPLES_PER_CYCLE);
        auto arc = classifier.evaluate(m, cfg);
        auto nilm_snap = nilm.update(m);
        auto brk = breaker.stepCycle(m, arc, cfg, v.data(), i_lf.data(), i_hf.data(), SAMPLES_PER_CYCLE);

        out.max_arc_prob = std::max(out.max_arc_prob, std::max(arc.prob_series_arc, arc.prob_parallel_arc));
        out.avg_hf_ratio += m.hf_energy_ratio;
        out.avg_shoulder += m.shoulder_flatness;
        out.avg_chaos += m.cycle_chaos_index;
        measured++;

        if (arc.early_warning) out.early_warning = true;
        if (nilm_snap.motor_health_alert) out.motor_alert = true;

        if (brk.state == BreakerState::TRIPPED_LOCKOUT) {
            out.tripped = true;
            out.reason = brk.last_trip_reason;
            out.trip_time_ms = static_cast<float>(c) * CYCLE_DURATION_MS + 11.4f;
            break;
        }
    }
    if (measured > 0) {
        out.avg_hf_ratio /= static_cast<float>(measured);
        out.avg_shoulder /= static_cast<float>(measured);
        out.avg_chaos /= static_cast<float>(measured);
    }
    return out;
}

}  // namespace

int main() {
    std::printf("==================================================================================\n");
    std::printf("  ArcGuard AI — IEC 62606 (AFDD) & IEC 61009 (RCD) Firmware Verification Suite\n");
    std::printf("==================================================================================\n");

    int passed = 0;
    int total = 0;

    auto verify = [&](const char* name, bool cond, const ScenarioOutcome& o, const char* req) {
        total++;
        if (cond) passed++;
        std::printf("  [%s] %-36s | Trip:%-3s (%-20s) %6.1fms | ArcP:%.2f Chs:%.2f Sh:%.2f | %s\n",
                    cond ? "PASS" : "FAIL",
                    name,
                    o.tripped ? "YES" : "NO",
                    tripReasonToString(o.reason),
                    o.trip_time_ms,
                    o.max_arc_prob,
                    o.avg_chaos,
                    o.avg_shoulder,
                    req);
    };

    // === PART A: FALSE-TRIP IMMUNITY TESTS (MUST NOT TRIP!) ===
    {
        LoadSwitches l{true, true, false, false, false, false};
        auto o = runScenario(l, FaultScenario::NONE, 100, 101);
        verify("1. Normal Resistive + Fridge", !o.tripped, o, "0 False Trips");
    }
    {
        LoadSwitches l{false, false, true, false, false, false};
        auto o = runScenario(l, FaultScenario::NONE, 100, 102);
        verify("2. Non-Linear SMPS / PC Load", !o.tripped, o, "0 False Trips");
    }
    {
        LoadSwitches l{false, false, false, true, false, false};
        auto o = runScenario(l, FaultScenario::NONE, 120, 103);
        verify("3. IEC 62606 TRIAC Phase Dimmer", !o.tripped, o, "0 False Trips");
    }
    {
        LoadSwitches l{false, false, false, false, true, false};
        auto o = runScenario(l, FaultScenario::NONE, 120, 104);
        verify("4. IEC 62606 Brushed Vacuum/Drill", !o.tripped, o, "0 False Trips");
    }
    {
        LoadSwitches l{true, true, true, true, true, false};
        auto o = runScenario(l, FaultScenario::NONE, 100, 105);
        verify("5. Combined Mixed Household Loads", !o.tripped, o, "0 False Trips");
    }

    // === PART B: PREDICTIVE EARLY-WARNING TESTS ===
    {
        LoadSwitches l{true, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::LOOSE_TERMINAL_PRE_ARC, 60, 201);
        verify("6. Loose Terminal Pre-Arc Warning", o.early_warning && !o.tripped, o, "Warn, No Trip");
    }
    {
        LoadSwitches l{false, true, false, false, false, false};
        auto o = runScenario(l, FaultScenario::COMPRESSOR_LOCKED_ROTOR, 40, 202);
        verify("7. NILM Locked-Rotor Motor Alert", o.motor_alert && !o.tripped, o, "Motor Alert");
    }

    // === PART C: MANDATORY IEC 62606 ARC FAULT TRIP TESTS ===
    {
        LoadSwitches l{false, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::SERIES_ARC_2_5A, 60, 301);
        verify("8. IEC 62606 Series Arc 2.5A", o.tripped && o.reason == TripReason::SERIES_ARC && o.trip_time_ms <= 1000.0f, o, "<= 1000ms");
    }
    {
        LoadSwitches l{false, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::SERIES_ARC_5A, 40, 302);
        verify("9. IEC 62606 Series Arc 5.0A", o.tripped && o.reason == TripReason::SERIES_ARC && o.trip_time_ms <= 500.0f, o, "<= 500ms");
    }
    {
        LoadSwitches l{false, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::SERIES_ARC_10A, 25, 303);
        verify("10. IEC 62606 Series Arc 10.0A", o.tripped && o.reason == TripReason::SERIES_ARC && o.trip_time_ms <= 250.0f, o, "<= 250ms");
    }
    {
        LoadSwitches l{true, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::PARALLEL_ARC_42A, 10, 304);
        verify("11. IEC 62606 Parallel Arc 42A", o.tripped && o.reason == TripReason::PARALLEL_ARC && o.trip_time_ms <= 120.0f, o, "<= 120ms");
    }

    // === PART D: RCD, THERMAL OVERLOAD & OVERVOLTAGE TESTS ===
    {
        LoadSwitches l{true, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::RCD_EARTH_LEAKAGE_38MA, 10, 401);
        verify("12. IEC 61009 Type-A RCD 38mA", o.tripped && o.reason == TripReason::RCD_EARTH_LEAKAGE && o.trip_time_ms <= 40.0f, o, "<= 40ms");
    }
    {
        LoadSwitches l{true, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::OVERVOLTAGE_SURGE_268V, 15, 402);
        verify("13. Grid Surge Overvoltage 268V", o.tripped && o.reason == TripReason::OVERVOLTAGE_SURGE && o.trip_time_ms <= 200.0f, o, "<= 200ms");
    }
    {
        LoadSwitches l{false, false, false, false, false, false};
        auto o = runScenario(l, FaultScenario::THERMAL_OVERLOAD_28A, 80, 403);
        verify("14. B16 Thermal I2t Overload 28A", o.tripped && o.reason == TripReason::OVERCURRENT_THERMAL, o, "I2t Trip");
    }

    std::printf("==================================================================================\n");
    std::printf("  VERIFICATION SUMMARY: %d / %d TESTS PASSED\n", passed, total);
    std::printf("==================================================================================\n");
    return (passed == total) ? 0 : 1;
}
