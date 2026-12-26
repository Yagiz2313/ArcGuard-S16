#pragma once

#include <cstdint>

namespace arcguard {

// === Sampling & Mains Timing (IEC 62606 / 50Hz Grid) ===
constexpr uint32_t SAMPLE_RATE_HZ = 40000;       // 40 kHz simultaneous V/I/HF/RCD DMA sampling
constexpr float MAINS_FREQ_HZ = 50.0f;           // 50 Hz (Turkey / EU)
constexpr int SAMPLES_PER_CYCLE = 800;           // 40000 / 50 = 800 samples per 20ms cycle
constexpr int HF_FFT_SIZE = 512;                 // 512-pt FFT on 40kHz HF channel (78.125 Hz/bin)
constexpr int MAX_HARMONICS = 31;                // 1st..31st harmonics (50Hz..1550Hz)
constexpr float CYCLE_DURATION_MS = 20.0f;       // 20.0 ms per 50Hz mains cycle

// === ESP32-S3-WROOM-1 Hardware Pin Map (Matches hardware/kicad/arcguard_s16.net) ===
namespace pins {
constexpr int ADC_I_LF = 1;         // GPIO1  -> ADC1_CH0 (CT1 LF Precision Channel)
constexpr int ADC_I_HF = 2;         // GPIO2  -> ADC1_CH1 (CT1 2.4-18kHz HF Arc Band)
constexpr int ADC_V_MAINS = 3;      // GPIO3  -> ADC1_CH2 (AMC1301 Isolated Voltage)
constexpr int ADC_RCD_30MA = 4;     // GPIO4  -> ADC1_CH3 (ZCT Type-A Residual Current)
constexpr int ISR_ZERO_CROSS = 5;   // GPIO5  -> H11AA1 Zero-Crossing Optocoupler
constexpr int CTRL_TRIAC_GATE = 6;  // GPIO6  -> MOC3023M BTA41-800BRG Commutation Gate
constexpr int CTRL_RELAY_SET = 7;   // GPIO7  -> DRV8837 IN1 (Latching Relay Close)
constexpr int CTRL_RELAY_RST = 8;   // GPIO8  -> DRV8837 IN2 (Latching Relay Open)
constexpr int BTN_TEST_RESET = 9;   // GPIO9  -> IEC 62606 Self-Test / Manual Reset
constexpr int WDT_HEARTBEAT = 10;   // GPIO10 -> TPS3823 External Hardware Watchdog
constexpr int I2C_OLED_SDA = 11;    // GPIO11 -> 0.91" OLED SDA
constexpr int I2C_OLED_SCL = 12;    // GPIO12 -> 0.91" OLED SCL
constexpr int LED_RED = 13;         // GPIO13 -> Trip / Danger Lightpipe
constexpr int LED_GREEN = 14;       // GPIO14 -> Safe / Armed Lightpipe
constexpr int LED_AMBER = 15;       // GPIO15 -> Pre-Arc / Loose Terminal Warning
}  // namespace pins

// === Protection Thresholds (IEC 62606 + IEC 61009 + IEC 60898) ===
enum class BreakerCurve : uint8_t {
    B16 = 0,  // Magnetic instant trip 3-5x In (80A peak equiv), residential lighting/sockets
    C16 = 1   // Magnetic instant trip 5-10x In (128A peak equiv), inductive motors/HVAC
};

struct ProtectionConfig {
    float rated_current_a = 16.0f;          // In = 16 A nominal
    BreakerCurve curve = BreakerCurve::B16; // B16 or C16
    float rcd_trip_ma = 30.0f;              // Type-A 30 mA residual current limit
    float overvoltage_v = 258.0f;           // Sustained overvoltage trip threshold
    float undervoltage_v = 185.0f;          // Deep brownout protection threshold
    bool afdd_enabled = true;               // IEC 62606 Arc Fault Detection enabled
    bool rcd_enabled = true;                // IEC 61009 Type-A RCD enabled
    bool auto_trip_enabled = true;          // If false, monitor-only audit mode
    float afdd_sensitivity = 1.0f;          // 0.8 (relaxed) .. 1.2 (strict)
};

enum class TripReason : uint8_t {
    NONE = 0,
    SERIES_ARC = 1,
    PARALLEL_ARC = 2,
    RCD_EARTH_LEAKAGE = 3,
    OVERCURRENT_THERMAL = 4,
    SHORT_CIRCUIT_MAGNETIC = 5,
    OVERVOLTAGE_SURGE = 6,
    UNDERVOLTAGE_BROWNOUT = 7,
    MANUAL_REMOTE_OFF = 8,
    SELF_TEST_TRIP = 9
};

enum class ArcClass : uint8_t {
    NORMAL_SAFE = 0,
    LOOSE_TERMINAL_WARNING = 1,
    SERIES_ARC_FAULT = 2,
    PARALLEL_ARC_FAULT = 3
};

inline const char* tripReasonToString(TripReason reason) {
    switch (reason) {
        case TripReason::NONE: return "NONE";
        case TripReason::SERIES_ARC: return "SERIES_ARC";
        case TripReason::PARALLEL_ARC: return "PARALLEL_ARC";
        case TripReason::RCD_EARTH_LEAKAGE: return "RCD_EARTH_LEAKAGE";
        case TripReason::OVERCURRENT_THERMAL: return "OVERCURRENT_THERMAL";
        case TripReason::SHORT_CIRCUIT_MAGNETIC: return "SHORT_CIRCUIT_MAGNETIC";
        case TripReason::OVERVOLTAGE_SURGE: return "OVERVOLTAGE_SURGE";
        case TripReason::UNDERVOLTAGE_BROWNOUT: return "UNDERVOLTAGE_BROWNOUT";
        case TripReason::MANUAL_REMOTE_OFF: return "MANUAL_REMOTE_OFF";
        case TripReason::SELF_TEST_TRIP: return "SELF_TEST_TRIP";
    }
    return "UNKNOWN";
}

inline const char* arcClassToString(ArcClass cls) {
    switch (cls) {
        case ArcClass::NORMAL_SAFE: return "NORMAL_SAFE";
        case ArcClass::LOOSE_TERMINAL_WARNING: return "LOOSE_TERMINAL_WARNING";
        case ArcClass::SERIES_ARC_FAULT: return "SERIES_ARC_FAULT";
        case ArcClass::PARALLEL_ARC_FAULT: return "PARALLEL_ARC_FAULT";
    }
    return "UNKNOWN";
}

}  // namespace arcguard
