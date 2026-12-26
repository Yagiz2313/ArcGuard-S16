#include "nilm_engine.h"
#include <algorithm>
#include <cmath>

namespace arcguard {

NilmEngine::NilmEngine() {
    reset();
}

void NilmEngine::reset() {
    smooth_p_ = 0.0f;
    smooth_q_ = 0.0f;
    smooth_thd_ = 0.0f;
    smooth_h3_ratio_ = 0.0f;
    smooth_h5_ratio_ = 0.0f;
    smooth_pf_ = 1.0f;
    initialized_ = false;
}

NilmSnapshot NilmEngine::update(const CycleMetrics& m) {
    NilmSnapshot snap{};
    if (m.i_rms < 0.15f) {
        reset();
        return snap;
    }

    // Use absolute additive harmonic currents (I_h3, I_h5) and reactive power Q
    // so parallel large resistive loads (kettle/oven) do not dilute SMPS/motor signatures!
    float h3_a = m.harmonics_i[3];
    float h5_a = m.harmonics_i[5];

    if (!initialized_) {
        smooth_p_ = m.p_active_w;
        smooth_q_ = m.q_reactive_var;
        smooth_thd_ = m.thd_i_pct;
        smooth_h3_ratio_ = h3_a;
        smooth_h5_ratio_ = h5_a;
        smooth_pf_ = m.power_factor;
        initialized_ = true;
    } else {
        constexpr float a = 0.25f;
        smooth_p_ = (1.0f - a) * smooth_p_ + a * m.p_active_w;
        smooth_q_ = (1.0f - a) * smooth_q_ + a * m.q_reactive_var;
        smooth_thd_ = (1.0f - a) * smooth_thd_ + a * m.thd_i_pct;
        smooth_h3_ratio_ = (1.0f - a) * smooth_h3_ratio_ + a * h3_a;
        smooth_h5_ratio_ = (1.0f - a) * smooth_h5_ratio_ + a * h5_a;
        smooth_pf_ = (1.0f - a) * smooth_pf_ + a * m.power_factor;
    }

    float rem_p = std::max(0.0f, smooth_p_);
    int idx = 0;

    auto addLoad = [&](const char* id, const char* name_tr, const char* cat,
                       float est_w, float conf, bool anomaly, const char* note) {
        if (idx >= NilmSnapshot::MAX_APPLIANCES || est_w < 25.0f) return;
        float actual_w = std::min(est_w, rem_p);
        if (actual_w < 20.0f) return;
        snap.appliances[idx++] = {id, name_tr, cat, actual_w, conf, true, anomaly, note};
        snap.total_disaggregated_w += actual_w;
        rem_p = std::max(0.0f, rem_p - actual_w);
    };

    // 1. Detect Non-Linear SMPS / PC / Inverter load from additive 3rd & 5th harmonic currents
    if (smooth_h3_ratio_ > 0.35f && smooth_h5_ratio_ > 0.12f && rem_p > 120.0f) {
        float smps_est = std::min(rem_p, std::max(280.0f, smooth_h3_ratio_ * 420.0f));
        addLoad("smps_pc", "Bilgisayar / Inverter SMPS", "Elektronik",
                smps_est, 0.92f, false, "Harmonik akım imzası normal (H3/H5)");
    }

    // 2. Detect Phase-Cut Dimmer from periodic shoulder + sharp di/dt + low chaos
    if (m.shoulder_flatness > 0.30f && m.cycle_chaos_index < 0.18f && m.di_dt_impulse > 0.18f && rem_p > 80.0f) {
        addLoad("triac_dimmer", "TRIAC Dimmer Aydınlatma", "Aydınlatma",
                std::min(rem_p, 350.0f), 0.94f, false, "Periyodik faz kesme (Güvenli)");
    }

    // 3. Detect Brushed Universal Motor (Vacuum / Drill) from continuous crest HF
    if (m.hf_energy_ratio > 0.05f && m.shoulder_flatness < 0.18f && m.hf_zero_cross_ratio < 0.42f && rem_p > 500.0f) {
        addLoad("vacuum_drill", "Fırçalı Motor (Süpürge / Matkap)", "Ev Aleti",
                std::min(rem_p, 1400.0f), 0.94f, false, "Komütatör fırça kıvılcımı filtrelendi");
    }

    // 4. Detect Inductive Compressor / Fridge (or Locked Rotor Anomaly!) from additive reactive power Q
    if (smooth_q_ > 110.0f && rem_p > 140.0f) {
        bool locked_rotor = (smooth_q_ > 700.0f && smooth_pf_ < 0.68f);
        if (locked_rotor) {
            snap.motor_health_alert = true;
            addLoad("fridge_comp", "Kompresör / Motor (ARIZA RİSKİ)", "Soğutma",
                    std::min(rem_p, 950.0f), 0.93f, true, "Anormal reaktif akım / rotor sıkışması!");
        } else {
            addLoad("fridge_comp", "Buzdolabı Kompresörü", "Soğutma",
                    std::min(rem_p, 230.0f), 0.89f, false, "Endüktif faz açısı normal");
        }
    }

    // 5. Detect Heavy Resistive Heater / Kettle / Oven
    if (rem_p > 2200.0f && smooth_pf_ > 0.94f) {
        addLoad("oven_ev", "Fırın / EV Şarj İstasyonu", "Yüksek Güç",
                std::min(rem_p, 2400.0f), 0.92f, false, "Dengeli yüksek omik yük");
    }
    if (rem_p > 1100.0f && smooth_pf_ > 0.90f) {
        addLoad("kettle_heater", "Kettle / Rezistanslı Isıtıcı", "Isıtma",
                std::min(rem_p, 1850.0f), 0.95f, false, "Saf omik yük (cos φ ~ 1.0)");
    }

    // 6. Residual standby / ambient lighting
    if (rem_p > 30.0f && idx < NilmSnapshot::MAX_APPLIANCES) {
        addLoad("base_load", "Aydınlatma / Bekleme Yükü", "Genel",
                rem_p, 0.82f, false, "Taban tüketim");
    }

    snap.active_count = idx;
    snap.unidentified_w = rem_p;
    return snap;
}

}  // namespace arcguard
