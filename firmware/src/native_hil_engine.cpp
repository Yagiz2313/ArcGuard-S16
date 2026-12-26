// ArcGuard AI — Native Hardware-in-the-Loop (HIL) Real-Time Firmware Runtime
// Executes the EXACT production C++17 DSP, Edge-AI MLP Classifier, NILM, and Hybrid Breaker classes
// driven by the 40kHz AC grid & Cassie-Mayr arc physics model.
// Communicates via newline-delimited JSON on stdin/stdout with web/server.js.

#include "arcguard_config.h"
#include "dsp_pipeline.h"
#include "arc_classifier.h"
#include "nilm_engine.h"
#include "hybrid_breaker.h"
#include "grid_physics_sim.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace arcguard;

namespace {

struct EngineControlState {
    LoadSwitches loads{};
    FaultScenario fault = FaultScenario::NONE;
    ProtectionConfig cfg{};
    float nominal_voltage = 230.0f;
    bool pending_close = false;
    bool pending_manual_open = false;
    bool pending_self_test = false;
    bool pending_reset_energy = false;
};

std::mutex g_ctrl_mtx;
EngineControlState g_ctrl;
std::atomic<bool> g_running{true};

bool extractBoolField(const std::string& line, const std::string& key, bool& out) {
    std::string pattern = "\"" + key + "\":";
    auto pos = line.find(pattern);
    if (pos == std::string::npos) return false;
    pos += pattern.size();
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;
    if (line.compare(pos, 4, "true") == 0) { out = true; return true; }
    if (line.compare(pos, 5, "false") == 0) { out = false; return true; }
    return false;
}

bool extractFloatField(const std::string& line, const std::string& key, float& out) {
    std::string pattern = "\"" + key + "\":";
    auto pos = line.find(pattern);
    if (pos == std::string::npos) return false;
    pos += pattern.size();
    try {
        out = std::stof(line.substr(pos));
        return true;
    } catch (...) {
        return false;
    }
}

bool extractStringField(const std::string& line, const std::string& key, std::string& out) {
    std::string pattern = "\"" + key + "\":\"";
    auto pos = line.find(pattern);
    if (pos == std::string::npos) return false;
    pos += pattern.size();
    auto end = line.find('"', pos);
    if (end == std::string::npos) return false;
    out = line.substr(pos, end - pos);
    return true;
}

FaultScenario parseFaultName(const std::string& name) {
    if (name == "LOOSE_TERMINAL") return FaultScenario::LOOSE_TERMINAL_PRE_ARC;
    if (name == "SERIES_ARC_2_5A") return FaultScenario::SERIES_ARC_2_5A;
    if (name == "SERIES_ARC_5A") return FaultScenario::SERIES_ARC_5A;
    if (name == "SERIES_ARC_10A") return FaultScenario::SERIES_ARC_10A;
    if (name == "PARALLEL_ARC") return FaultScenario::PARALLEL_ARC_42A;
    if (name == "RCD_LEAKAGE") return FaultScenario::RCD_EARTH_LEAKAGE_38MA;
    if (name == "OVERLOAD") return FaultScenario::THERMAL_OVERLOAD_28A;
    if (name == "OVERVOLTAGE") return FaultScenario::OVERVOLTAGE_SURGE_268V;
    if (name == "COMPRESSOR_FAULT") return FaultScenario::COMPRESSOR_LOCKED_ROTOR;
    return FaultScenario::NONE;
}

const char* faultToName(FaultScenario f) {
    switch (f) {
        case FaultScenario::NONE: return "NONE";
        case FaultScenario::LOOSE_TERMINAL_PRE_ARC: return "LOOSE_TERMINAL";
        case FaultScenario::SERIES_ARC_2_5A: return "SERIES_ARC_2_5A";
        case FaultScenario::SERIES_ARC_5A: return "SERIES_ARC_5A";
        case FaultScenario::SERIES_ARC_10A: return "SERIES_ARC_10A";
        case FaultScenario::PARALLEL_ARC_42A: return "PARALLEL_ARC";
        case FaultScenario::RCD_EARTH_LEAKAGE_38MA: return "RCD_LEAKAGE";
        case FaultScenario::THERMAL_OVERLOAD_28A: return "OVERLOAD";
        case FaultScenario::OVERVOLTAGE_SURGE_268V: return "OVERVOLTAGE";
        case FaultScenario::COMPRESSOR_LOCKED_ROTOR: return "COMPRESSOR_FAULT";
    }
    return "NONE";
}

void stdinReaderThread() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        std::lock_guard<std::mutex> lk(g_ctrl_mtx);
        std::string cmd;
        if (extractStringField(line, "cmd", cmd)) {
            if (cmd == "close_breaker") {
                g_ctrl.pending_close = true;
                g_ctrl.fault = FaultScenario::NONE;
            } else if (cmd == "open_breaker") {
                g_ctrl.pending_manual_open = true;
            } else if (cmd == "self_test") {
                g_ctrl.pending_self_test = true;
            } else if (cmd == "clear_fault") {
                g_ctrl.fault = FaultScenario::NONE;
            } else if (cmd == "reset_energy") {
                g_ctrl.pending_reset_energy = true;
            } else if (cmd == "set_fault") {
                std::string fault_name;
                if (extractStringField(line, "fault", fault_name)) {
                    g_ctrl.fault = parseFaultName(fault_name);
                }
            } else if (cmd == "set_loads") {
                extractBoolField(line, "kettle", g_ctrl.loads.kettle);
                extractBoolField(line, "fridge", g_ctrl.loads.fridge);
                extractBoolField(line, "smps_pc", g_ctrl.loads.smps_pc);
                extractBoolField(line, "triac_dimmer", g_ctrl.loads.triac_dimmer);
                extractBoolField(line, "vacuum_drill", g_ctrl.loads.vacuum_drill);
                extractBoolField(line, "oven_ev", g_ctrl.loads.oven_ev);
            } else if (cmd == "set_config") {
                extractBoolField(line, "afdd_enabled", g_ctrl.cfg.afdd_enabled);
                extractBoolField(line, "rcd_enabled", g_ctrl.cfg.rcd_enabled);
                extractBoolField(line, "auto_trip_enabled", g_ctrl.cfg.auto_trip_enabled);
                extractFloatField(line, "afdd_sensitivity", g_ctrl.cfg.afdd_sensitivity);
                extractFloatField(line, "nominal_voltage", g_ctrl.nominal_voltage);
                std::string curve;
                if (extractStringField(line, "curve", curve)) {
                    g_ctrl.cfg.curve = (curve == "C16") ? BreakerCurve::C16 : BreakerCurve::B16;
                }
            }
        }
    }
    g_running.store(false);
}

void writeFloatArray(std::ostringstream& oss, const float* data, int count, int stride, int prec = 2) {
    oss << "[";
    char buf[32];
    const char* fmt = (prec == 3) ? "%.3f" : "%.2f";
    for (int i = 0; i < count; ++i) {
        if (i > 0) oss << ",";
        float val = data[i * stride];
        if (!std::isfinite(val)) val = 0.0f;
        std::snprintf(buf, sizeof(buf), fmt, val);
        oss << buf;
    }
    oss << "]";
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::thread reader(stdinReaderThread);

    GridPhysicsSimulator physics(20261226);
    DspPipeline dsp;
    ArcClassifier classifier;
    NilmEngine nilm;
    HybridBreaker breaker;

    std::array<float, SAMPLES_PER_CYCLE> v_buf{};
    std::array<float, SAMPLES_PER_CYCLE> i_lf_buf{};
    std::array<float, SAMPLES_PER_CYCLE> i_hf_buf{};
    std::array<float, SAMPLES_PER_CYCLE> rcd_buf{};

    double energy_kwh = 1.42;  // Simulated daily baseline so UI shows meaningful telemetry immediately
    int frame_divider = 0;

    while (g_running.load()) {
        auto t_start = std::chrono::steady_clock::now();

        EngineControlState snap;
        {
            std::lock_guard<std::mutex> lk(g_ctrl_mtx);
            if (g_ctrl.pending_close) {
                breaker.closeBreaker();
                classifier.reset();
                g_ctrl.pending_close = false;
            }
            if (g_ctrl.pending_manual_open) {
                breaker.manualOpen();
                g_ctrl.pending_manual_open = false;
            }
            if (g_ctrl.pending_self_test) {
                breaker.triggerSelfTest();
                g_ctrl.pending_self_test = false;
            }
            if (g_ctrl.pending_reset_energy) {
                energy_kwh = 0.0;
                g_ctrl.pending_reset_energy = false;
            }
            snap = g_ctrl;
        }

        // Run 1 real 50Hz mains cycle (20ms, 800 samples @ 40kHz)
        bool closed = (breaker.state() == BreakerState::CLOSED);
        physics.generateCycle(snap.loads, snap.fault, closed, snap.nominal_voltage,
                              v_buf.data(), i_lf_buf.data(), i_hf_buf.data(), rcd_buf.data(),
                              SAMPLES_PER_CYCLE);

        CycleMetrics m = dsp.processCycle(v_buf.data(), i_lf_buf.data(), i_hf_buf.data(), rcd_buf.data(), SAMPLES_PER_CYCLE);
        ArcInferenceResult arc = classifier.evaluate(m, snap.cfg);
        NilmSnapshot nilm_snap = nilm.update(m);
        BreakerTelemetry brk = breaker.stepCycle(m, arc, snap.cfg, v_buf.data(), i_lf_buf.data(), i_hf_buf.data(), SAMPLES_PER_CYCLE);

        if (brk.state == BreakerState::CLOSED) {
            // 20ms active power integration into kWh
            energy_kwh += (std::max(0.0f, m.p_active_w) * 0.020) / 3600000.0;
        }

        // Emit telemetry at 10 Hz (every 5 cycles = 100ms) OR immediately on trip event!
        frame_divider++;
        if (brk.new_blackbox_available || frame_divider >= 5) {
            frame_divider = 0;

            std::ostringstream oss;
            oss.setf(std::ios::fixed);
            oss.precision(3);

            oss << "{\"engine\":\"cpp17_esp32s3_core\",\"cycle\":" << m.cycle_index
                << ",\"fault\":\"" << faultToName(snap.fault) << "\""
                << ",\"loads\":{\"kettle\":" << (snap.loads.kettle ? "true" : "false")
                << ",\"fridge\":" << (snap.loads.fridge ? "true" : "false")
                << ",\"smps_pc\":" << (snap.loads.smps_pc ? "true" : "false")
                << ",\"triac_dimmer\":" << (snap.loads.triac_dimmer ? "true" : "false")
                << ",\"vacuum_drill\":" << (snap.loads.vacuum_drill ? "true" : "false")
                << ",\"oven_ev\":" << (snap.loads.oven_ev ? "true" : "false") << "}"
                << ",\"config\":{\"curve\":\"" << (snap.cfg.curve == BreakerCurve::C16 ? "C16" : "B16") << "\""
                << ",\"afdd_enabled\":" << (snap.cfg.afdd_enabled ? "true" : "false")
                << ",\"rcd_enabled\":" << (snap.cfg.rcd_enabled ? "true" : "false")
                << ",\"auto_trip_enabled\":" << (snap.cfg.auto_trip_enabled ? "true" : "false")
                << ",\"afdd_sensitivity\":" << snap.cfg.afdd_sensitivity << "}"
                << ",\"metrics\":{\"v_rms\":" << m.v_rms
                << ",\"i_rms\":" << m.i_rms
                << ",\"i_peak\":" << m.i_peak
                << ",\"p_active_w\":" << m.p_active_w
                << ",\"q_reactive_var\":" << m.q_reactive_var
                << ",\"s_apparent_va\":" << m.s_apparent_va
                << ",\"power_factor\":" << m.power_factor
                << ",\"frequency_hz\":" << m.frequency_hz
                << ",\"thd_i_pct\":" << m.thd_i_pct
                << ",\"thd_v_pct\":" << m.thd_v_pct
                << ",\"rcd_ma\":" << m.rcd_ma
                << ",\"energy_kwh\":" << energy_kwh
                << ",\"hf_rms_a\":" << m.hf_rms_a
                << ",\"hf_energy_ratio\":" << m.hf_energy_ratio
                << ",\"shoulder_flatness\":" << m.shoulder_flatness
                << ",\"di_dt_impulse\":" << m.di_dt_impulse
                << ",\"hf_spectral_entropy\":" << m.hf_spectral_entropy
                << ",\"cycle_chaos_index\":" << m.cycle_chaos_index
                << ",\"half_cycle_asymmetry\":" << m.half_cycle_asymmetry
                << ",\"hf_zero_cross_ratio\":" << m.hf_zero_cross_ratio << "}"
                << ",\"harmonics\":";
            writeFloatArray(oss, m.harmonics_i.data() + 1, MAX_HARMONICS, 1, 3);
            oss << ",\"ai\":{\"predicted_class\":\"" << arcClassToString(arc.predicted_class) << "\""
                << ",\"diagnostic_tag\":\"" << arc.diagnostic_tag << "\""
                << ",\"prob_normal\":" << arc.prob_normal
                << ",\"prob_loose_terminal\":" << arc.prob_loose_terminal
                << ",\"prob_series_arc\":" << arc.prob_series_arc
                << ",\"prob_parallel_arc\":" << arc.prob_parallel_arc
                << ",\"arc_risk_score\":" << arc.arc_risk_score
                << ",\"iec_accumulator\":" << arc.iec_accumulator
                << ",\"early_warning\":" << (arc.early_warning ? "true" : "false") << "}"
                << ",\"breaker\":{\"state\":\"" << breakerStateToString(brk.state) << "\""
                << ",\"last_trip_reason\":\"" << tripReasonToString(brk.last_trip_reason) << "\""
                << ",\"thermal_i2t_pct\":" << brk.thermal_i2t_pct
                << ",\"estimated_temp_c\":" << brk.estimated_temp_c
                << ",\"last_trip_latency_ms\":" << brk.last_trip_latency_ms
                << ",\"total_trips\":" << brk.total_trips
                << ",\"arcless_cycles_saved\":" << brk.arcless_cycles_saved
                << ",\"latching_relay_closed\":" << (brk.latching_relay_closed ? "true" : "false") << "}"
                << ",\"nilm\":{\"motor_health_alert\":" << (nilm_snap.motor_health_alert ? "true" : "false")
                << ",\"appliances\":[";
            for (int k = 0; k < nilm_snap.active_count; ++k) {
                const auto& ap = nilm_snap.appliances[k];
                if (k > 0) oss << ",";
                oss << "{\"id\":\"" << ap.id << "\",\"name\":\"" << ap.name_tr
                    << "\",\"category\":\"" << ap.category
                    << "\",\"watts\":" << ap.estimated_w
                    << ",\"confidence\":" << ap.confidence
                    << ",\"anomaly\":" << (ap.anomaly ? "true" : "false")
                    << ",\"note\":\"" << ap.health_note << "\"}";
            }
            oss << "]},\"waveform\":{\"v\":";
            // 200-pt cycle waveform (4x downsample of 800-pt 40kHz buffer -> clean 10kHz display fidelity)
            writeFloatArray(oss, v_buf.data(), 200, 4, 2);
            oss << ",\"i\":";
            writeFloatArray(oss, i_lf_buf.data(), 200, 4, 3);
            oss << ",\"hf\":";
            writeFloatArray(oss, i_hf_buf.data(), 200, 4, 3);
            oss << "}";

            if (brk.new_blackbox_available) {
                const auto& bb = breaker.latestBlackBox();
                oss << ",\"blackbox\":{\"incident_id\":" << bb.incident_id
                    << ",\"cycle_index\":" << bb.cycle_index
                    << ",\"reason\":\"" << tripReasonToString(bb.reason) << "\""
                    << ",\"trip_time_ms\":" << bb.trip_time_ms
                    << ",\"peak_current_a\":" << bb.peak_current_a
                    << ",\"rms_current_a\":" << bb.rms_current_a
                    << ",\"rms_voltage_v\":" << bb.rms_voltage_v
                    << ",\"arc_confidence\":" << bb.arc_confidence
                    << ",\"hf_energy_ratio\":" << bb.hf_energy_ratio
                    << ",\"shoulder_flatness\":" << bb.shoulder_flatness
                    << ",\"cycle_chaos\":" << bb.cycle_chaos
                    << ",\"rcd_ma\":" << bb.rcd_ma
                    << ",\"v\":";
                writeFloatArray(oss, bb.v_wave.data(), BlackBoxRecord::CAPTURE_POINTS, 1, 2);
                oss << ",\"i\":";
                writeFloatArray(oss, bb.i_wave.data(), BlackBoxRecord::CAPTURE_POINTS, 1, 3);
                oss << ",\"hf\":";
                writeFloatArray(oss, bb.hf_wave.data(), BlackBoxRecord::CAPTURE_POINTS, 1, 3);
                oss << "}";
            }
            oss << "}\n";
            std::cout << oss.str() << std::flush;
        }

        // Real-time 50Hz pacing (20 ms per mains cycle)
        auto elapsed = std::chrono::steady_clock::now() - t_start;
        auto target = std::chrono::milliseconds(20);
        if (elapsed < target) {
            std::this_thread::sleep_for(target - elapsed);
        }
    }

    if (reader.joinable()) reader.detach();
    return 0;
}
