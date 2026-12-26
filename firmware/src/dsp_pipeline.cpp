#include "dsp_pipeline.h"
#include <algorithm>
#include <cmath>

namespace arcguard {

namespace {
constexpr float PI_F = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.28318530717958647692f;

inline float clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}
}  // namespace

DspPipeline::DspPipeline() {
    for (int i = 0; i < HF_FFT_SIZE; ++i) {
        hann_window_[i] = 0.5f * (1.0f - std::cos(TWO_PI_F * static_cast<float>(i) / static_cast<float>(HF_FFT_SIZE - 1)));
    }
    reset();
}

void DspPipeline::reset() {
    cycle_counter_ = 0;
    prev_hf_rms_.fill(0.0f);
    prev_reign_phase_.fill(0.0f);
    prev_i_norm_.fill(0.0f);
    prev_i_rms_ = 0.0f;
    has_prev_cycle_ = false;
    hist_idx_ = 0;
    hist_count_ = 0;
}

void DspPipeline::computeRadix2Fft(float* real, float* imag, int n) const {
    // Bit-reversal permutation
    int j = 0;
    for (int i = 0; i < n; ++i) {
        if (i < j) {
            std::swap(real[i], real[j]);
            std::swap(imag[i], imag[j]);
        }
        int m = n >> 1;
        while (m >= 1 && j >= m) {
            j -= m;
            m >>= 1;
        }
        j += m;
    }

    // Cooley-Tukey iterative FFT
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -TWO_PI_F / static_cast<float>(len);
        float wlen_r = std::cos(ang);
        float wlen_i = std::sin(ang);
        int half = len >> 1;
        for (int i = 0; i < n; i += len) {
            float wr = 1.0f;
            float wi = 0.0f;
            for (int k = 0; k < half; ++k) {
                int u = i + k;
                int v = u + half;
                float tr = real[v] * wr - imag[v] * wi;
                float ti = real[v] * wi + imag[v] * wr;
                real[v] = real[u] - tr;
                imag[v] = imag[u] - ti;
                real[u] += tr;
                imag[u] += ti;
                float next_wr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = next_wr;
            }
        }
    }
}

float DspPipeline::computeSpectralEntropy(const float* i_hf_samples, int num_samples) const {
    std::array<float, HF_FFT_SIZE> re{};
    std::array<float, HF_FFT_SIZE> im{};

    int offset = std::max(0, (num_samples - HF_FFT_SIZE) / 2);
    for (int i = 0; i < HF_FFT_SIZE; ++i) {
        float s = (offset + i < num_samples) ? i_hf_samples[offset + i] : 0.0f;
        re[i] = s * hann_window_[i];
        im[i] = 0.0f;
    }

    computeRadix2Fft(re.data(), im.data(), HF_FFT_SIZE);

    // Frequency resolution = 40000 / 512 = 78.125 Hz/bin.
    // Analyze 2.4 kHz (bin 31) to 18.0 kHz (bin 230) -> 200 bins of HF arc spectrum
    constexpr int BIN_START = 31;
    constexpr int BIN_END = 230;
    constexpr int NUM_BINS = BIN_END - BIN_START + 1;

    float total_power = 0.0f;
    std::array<float, NUM_BINS> psd{};
    for (int b = BIN_START; b <= BIN_END; ++b) {
        float p = re[b] * re[b] + im[b] * im[b];
        psd[b - BIN_START] = p;
        total_power += p;
    }

    if (total_power < 1e-6f) {
        return 0.0f;
    }

    // Normalized Shannon spectral entropy: 1.0 = broadband white plasma noise,
    // low (<0.5) = narrowband switching tone or damped TRIAC ringing.
    float entropy = 0.0f;
    for (int k = 0; k < NUM_BINS; ++k) {
        float pk = psd[k] / total_power;
        if (pk > 1e-12f) {
            entropy -= pk * std::log(pk);
        }
    }
    float max_entropy = std::log(static_cast<float>(NUM_BINS));
    return clamp01(entropy / max_entropy);
}

CycleMetrics DspPipeline::processCycle(const float* v_samples,
                                       const float* i_lf_samples,
                                       const float* i_hf_samples,
                                       const float* rcd_samples,
                                       int num_samples) {
    CycleMetrics m{};
    m.cycle_index = ++cycle_counter_;
    m.frequency_hz = MAINS_FREQ_HZ;

    if (num_samples <= 0) {
        return m;
    }

    const int N = num_samples;
    const float inv_n = 1.0f / static_cast<float>(N);

    // 1. True RMS, Active Power, Peak Current, Half-Cycle Asymmetry, and RCD RMS
    double sum_v2 = 0.0;
    double sum_i2 = 0.0;
    double sum_p = 0.0;
    double sum_hf2 = 0.0;
    double sum_rcd2 = 0.0;
    double sum_i_pos2 = 0.0;
    double sum_i_neg2 = 0.0;
    float i_peak = 0.0f;
    float hf_peak = 0.0f;

    for (int n = 0; n < N; ++n) {
        float v = v_samples[n];
        float i = i_lf_samples[n];
        float hf = i_hf_samples[n];
        float rcd = rcd_samples[n];

        sum_v2 += static_cast<double>(v) * v;
        sum_i2 += static_cast<double>(i) * i;
        sum_p += static_cast<double>(v) * i;
        sum_hf2 += static_cast<double>(hf) * hf;
        sum_rcd2 += static_cast<double>(rcd) * rcd;

        if (n < N / 2) {
            sum_i_pos2 += static_cast<double>(i) * i;
        } else {
            sum_i_neg2 += static_cast<double>(i) * i;
        }

        float abs_i = std::fabs(i);
        if (abs_i > i_peak) i_peak = abs_i;
        float abs_hf = std::fabs(hf);
        if (abs_hf > hf_peak) hf_peak = abs_hf;
    }

    m.v_rms = static_cast<float>(std::sqrt(sum_v2 * inv_n));
    m.i_rms = static_cast<float>(std::sqrt(sum_i2 * inv_n));
    m.i_peak = i_peak;
    m.p_active_w = static_cast<float>(sum_p * inv_n);
    m.s_apparent_va = m.v_rms * m.i_rms;
    float q2 = std::max(0.0f, m.s_apparent_va * m.s_apparent_va - m.p_active_w * m.p_active_w);
    m.q_reactive_var = std::sqrt(q2);
    m.power_factor = (m.s_apparent_va > 1.0f) ? clamp01(std::fabs(m.p_active_w) / m.s_apparent_va) : 1.0f;
    m.hf_rms_a = static_cast<float>(std::sqrt(sum_hf2 * inv_n));
    m.rcd_ma = static_cast<float>(std::sqrt(sum_rcd2 * inv_n));

    float i_pos_rms = static_cast<float>(std::sqrt(sum_i_pos2 * (2.0 * inv_n)));
    float i_neg_rms = static_cast<float>(std::sqrt(sum_i_neg2 * (2.0 * inv_n)));
    m.half_cycle_asymmetry = (m.i_rms > 0.3f)
        ? clamp01(std::fabs(i_pos_rms - i_neg_rms) / m.i_rms)
        : 0.0f;

    // 2. Zero-Leakage Single-Cycle Harmonic DFT (1st..31st harmonics)
    float sum_harm_i2 = 0.0f;
    float v_h1 = 0.0f;
    float sum_harm_v2 = 0.0f;

    for (int h = 1; h <= MAX_HARMONICS; ++h) {
        double cos_i = 0.0, sin_i = 0.0;
        double cos_v = 0.0, sin_v = 0.0;
        const float step = TWO_PI_F * static_cast<float>(h) * inv_n;
        for (int n = 0; n < N; ++n) {
            float angle = step * static_cast<float>(n);
            float c = std::cos(angle);
            float s = std::sin(angle);
            cos_i += static_cast<double>(i_lf_samples[n]) * c;
            sin_i += static_cast<double>(i_lf_samples[n]) * s;
            if (h <= 9) {
                cos_v += static_cast<double>(v_samples[n]) * c;
                sin_v += static_cast<double>(v_samples[n]) * s;
            }
        }
        // RMS amplitude of harmonic h = (sqrt(2) / N) * mag
        float mag_i = static_cast<float>(std::sqrt(cos_i * cos_i + sin_i * sin_i)) * (1.41421356f * inv_n);
        m.harmonics_i[h] = mag_i;
        if (h >= 2) {
            sum_harm_i2 += mag_i * mag_i;
        }
        if (h <= 9) {
            float mag_v = static_cast<float>(std::sqrt(cos_v * cos_v + sin_v * sin_v)) * (1.41421356f * inv_n);
            if (h == 1) v_h1 = mag_v;
            else sum_harm_v2 += mag_v * mag_v;
        }
    }
    m.thd_i_pct = (m.harmonics_i[1] > 0.1f) ? (100.0f * std::sqrt(sum_harm_i2) / m.harmonics_i[1]) : 0.0f;
    m.thd_v_pct = (v_h1 > 10.0f) ? (100.0f * std::sqrt(sum_harm_v2) / v_h1) : 0.0f;

    // 3. AFDD Physics Feature Extraction
    const float i_denom = std::max(m.i_rms, 0.5f);
    m.hf_energy_ratio = m.hf_rms_a / i_denom;
    m.hf_burst_crest = (m.hf_rms_a > 0.01f) ? (hf_peak / m.hf_rms_a) : 0.0f;
    m.hf_spectral_entropy = computeSpectralEntropy(i_hf_samples, N);

    // 3a. Current "Shoulder" Flatness around zero-crossings + Re-ignition phase detection
    // In a 50Hz pure sine, |i(t)| < 0.08 * I_peak happens for only ~5.1% of the cycle.
    // In an electric arc (extinction/re-ignition gap), current dwells flat near zero for 15%-45% of the cycle!
    int flat_samples = 0;
    float max_di_dt = 0.0f;
    int first_reign_sample = 0;
    bool found_reign = false;
    double hf_near_zc_e = 0.0;
    double hf_near_crest_e = 0.0;

    const float flat_thresh = std::max(0.06f * i_peak, 0.08f);
    const float flat_slope_thresh = std::max(0.012f * i_peak, 0.02f);

    for (int n = 1; n < N; ++n) {
        float di = std::fabs(i_lf_samples[n] - i_lf_samples[n - 1]);
        if (di > max_di_dt) max_di_dt = di;

        // Check zero-crossing dwell zones (within +-35% of each half-cycle start)
        int phase_in_half = n % (N / 2);
        bool in_zc_zone = (phase_in_half < static_cast<int>(0.28f * (N / 2))) ||
                          (phase_in_half > static_cast<int>(0.88f * (N / 2)));

        if (std::fabs(i_lf_samples[n]) < flat_thresh && di < flat_slope_thresh) {
            flat_samples++;
        } else if (!found_reign && n < N / 2 && std::fabs(i_lf_samples[n]) > 0.25f * i_peak) {
            first_reign_sample = n;
            found_reign = true;
        }

        // Partition HF energy: near zero-cross/re-ignition zone vs sine peak crest zone
        // Brushed motors (vacuum/drill) spark most strongly across the sine crest (30%..75% of half-cycle).
        // Electric arcs produce strong HF bursts at re-ignition & extinction shoulders!
        float hf2 = i_hf_samples[n] * i_hf_samples[n];
        if (in_zc_zone) {
            hf_near_zc_e += hf2;
        } else {
            hf_near_crest_e += hf2;
        }
    }

    // Subtract ideal sine zero-crossing dwell (~0.045) so pure sine scores ~0.0
    float raw_flat = static_cast<float>(flat_samples) * inv_n;
    m.shoulder_flatness = clamp01((raw_flat - 0.045f) * 2.4f);

    // Normalized di/dt impulse relative to smooth 50Hz sine peak slope (I_peak * 2*pi/N)
    float ideal_sine_di = std::max(i_peak * (TWO_PI_F * inv_n), 0.005f);
    m.di_dt_impulse = clamp01((max_di_dt / ideal_sine_di - 1.5f) / 28.0f);

    double hf_total_e = hf_near_zc_e + hf_near_crest_e;
    m.hf_zero_cross_ratio = (hf_total_e > 1e-6)
        ? clamp01(static_cast<float>(hf_near_zc_e / hf_total_e))
        : 0.0f;

    // 3b. Cycle-to-Cycle Stochastic Chaos Index (Separates chaotic plasma arcs from periodic TRIAC dimmers & SMPS!)
    float reign_phase = static_cast<float>(first_reign_sample) / static_cast<float>(N / 2);

    // Normalized waveform difference against previous cycle (L1 norm)
    // Skip clean turn-on transients (when previous cycle had near-zero current)
    float wave_diff_l1 = 0.0f;
    if (has_prev_cycle_ && m.i_rms > 0.3f && prev_i_rms_ > 0.3f) {
        for (int n = 0; n < std::min(N, SAMPLES_PER_CYCLE); ++n) {
            float cur_norm = i_lf_samples[n] / i_denom;
            wave_diff_l1 += std::fabs(cur_norm - prev_i_norm_[n]);
        }
        wave_diff_l1 *= inv_n;
    }

    for (int n = 0; n < std::min(N, SAMPLES_PER_CYCLE); ++n) {
        prev_i_norm_[n] = (m.i_rms > 0.3f) ? (i_lf_samples[n] / i_denom) : 0.0f;
    }
    prev_i_rms_ = m.i_rms;
    has_prev_cycle_ = true;

    // Rolling variance of HF RMS and re-ignition phase across last 8 cycles
    prev_hf_rms_[hist_idx_] = m.hf_rms_a;
    prev_reign_phase_[hist_idx_] = reign_phase;
    hist_idx_ = (hist_idx_ + 1) % HISTORY_LEN;
    if (hist_count_ < HISTORY_LEN) hist_count_++;

    float hf_cv = 0.0f;
    float phase_jitter = 0.0f;
    if (hist_count_ >= 3) {
        float mean_hf = 0.0f, mean_ph = 0.0f;
        for (int k = 0; k < hist_count_; ++k) {
            mean_hf += prev_hf_rms_[k];
            mean_ph += prev_reign_phase_[k];
        }
        mean_hf /= static_cast<float>(hist_count_);
        mean_ph /= static_cast<float>(hist_count_);

        float var_hf = 0.0f, var_ph = 0.0f;
        for (int k = 0; k < hist_count_; ++k) {
            float dh = prev_hf_rms_[k] - mean_hf;
            float dp = prev_reign_phase_[k] - mean_ph;
            var_hf += dh * dh;
            var_ph += dp * dp;
        }
        float std_hf = std::sqrt(var_hf / static_cast<float>(hist_count_));
        float std_ph = std::sqrt(var_ph / static_cast<float>(hist_count_));
        hf_cv = (mean_hf > 0.04f) ? (std_hf / mean_hf) : 0.0f;
        phase_jitter = (mean_hf > 0.04f) ? (std_ph * 18.0f) : 0.0f;
    }

    // Physical arc chaos requires actual HF plasma energy above the AFE noise floor
    float hf_gate = clamp01((m.hf_rms_a - 0.03f) / 0.09f);
    m.cycle_chaos_index = hf_gate * clamp01(wave_diff_l1 * 2.6f + hf_cv * 1.4f + phase_jitter * 0.9f);

    return m;
}

}  // namespace arcguard
