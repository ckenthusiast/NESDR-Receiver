#include "dsp/cleanup.hpp"

#include "dsp/fft.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace nesdr {

float adaptiveIfBandwidth(DemodMode mode, float snrDb, bool adjacentSplash, float nominalHz) {
    float bw = nominalHz;
    switch (mode) {
        case DemodMode::WFM:
            if (snrDb >= 24.0f && !adjacentSplash) bw = 200000.0f;
            else if (snrDb >= 14.0f && !adjacentSplash) bw = 150000.0f;
            else bw = 110000.0f;
            if (adjacentSplash && bw > 110000.0f) bw = std::min(bw, 150000.0f);
            if (adjacentSplash && snrDb < 18.0f) bw = 110000.0f;
            break;
        case DemodMode::NFM:
            bw = (snrDb < 12.0f || adjacentSplash) ? 8000.0f : 12500.0f;
            break;
        case DemodMode::AM:
            bw = (snrDb < 12.0f || adjacentSplash) ? 6000.0f : 10000.0f;
            break;
        default:
            bw = nominalHz > 0.0f ? nominalHz : 2700.0f;
            break;
    }
    return bw;
}

float adaptiveHiCutHz(float snrDb, DemodMode mode) {
    if (mode != DemodMode::WFM && mode != DemodMode::NFM) return 15000.0f;
    const float t = std::clamp((snrDb - 6.0f) / 22.0f, 0.0f, 1.0f);
    const float lo = mode == DemodMode::WFM ? 4000.0f : 2800.0f;
    const float hi = mode == DemodMode::WFM ? 15000.0f : 4500.0f;
    return lo + t * (hi - lo);
}

float clipGuardGainDb(float gainDb, float clipFraction, float signalDb, float minDb, float maxDb) {
    float g = gainDb;
    if (clipFraction > 0.012f) g -= 2.0f;
    else if (clipFraction < 0.0005f && signalDb < -28.0f && gainDb < maxDb) g += 1.0f;
    return std::clamp(g, minDb, maxDb);
}

void IqNoiseBlanker::reset() {
    avg_ = 0.05f;
    last_ = Complex(0.0f, 0.0f);
}

void IqNoiseBlanker::process(Complex* iq, size_t n) {
    if (!iq || n == 0) return;
    for (size_t i = 0; i < n; ++i) {
        const float mag = std::abs(iq[i]);
        const bool spike = mag > std::max(0.35f, avg_ * 7.5f) && mag > 0.55f;
        if (spike) {
            iq[i] = last_;
        } else {
            avg_ = 0.995f * avg_ + 0.005f * mag;
            last_ = iq[i];
        }
    }
}

void AdaptiveHiCut::configure(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    setCutoff(cutoffHz_);
    reset();
}

void AdaptiveHiCut::setCutoff(float hz) {
    cutoffHz_ = std::clamp(hz, 1500.0f, 18000.0f);
    const float x = std::exp(-2.0f * std::numbers::pi_v<float> * cutoffHz_ / static_cast<float>(sampleRate_));
    alpha_ = x;
}

void AdaptiveHiCut::reset() { y_ = 0.0f; }

float AdaptiveHiCut::process(float x) {
    y_ = (1.0f - alpha_) * x + alpha_ * y_;
    return y_;
}

void AudioNoiseReducer::configure(double) { reset(); }

void AudioNoiseReducer::reset() {
    pending_.assign(256, 0.0f);
    ola_.assign(256, 0.0f);
    noise_.assign(129, 1.0e-4f);
    window_.resize(256);
    for (int i = 0; i < 256; ++i) {
        window_[static_cast<size_t>(i)] =
            0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / 255.0f);
    }
    hopFill_ = 0;
    ready_.clear();
}

void AudioNoiseReducer::processHop() {
    Fft fft(256);
    std::vector<Complex> spec(256);
    for (int i = 0; i < 256; ++i) spec[static_cast<size_t>(i)] = Complex(pending_[static_cast<size_t>(i)] * window_[static_cast<size_t>(i)], 0.0f);
    fft.transform(spec, false);
    float over = 1.1f;
    if (mode_ == NrMode::Light) over = 0.6f;
    else if (mode_ == NrMode::Medium) over = 1.2f;
    else if (mode_ == NrMode::Strong) over = 1.8f;
    else over = std::clamp(1.6f - snrDb_ / 40.0f, 0.5f, 1.5f);
    std::vector<float> mags(129);
    for (int k = 0; k <= 128; ++k) mags[static_cast<size_t>(k)] = std::abs(spec[static_cast<size_t>(k)]);
    std::vector<float> ordered = mags;
    std::nth_element(ordered.begin(), ordered.begin() + 40, ordered.end());
    const float noiseMag = std::max(ordered[40], 1.0e-6f);
    for (int k = 0; k <= 128; ++k) {
        const float mag = mags[static_cast<size_t>(k)];
        float& nf = noise_[static_cast<size_t>(k)];
        nf = 0.85f * nf + 0.15f * std::min(mag, noiseMag * 1.4f);
        const float power = mag * mag;
        const float np = nf * nf;
        float gain = power / (power + over * np + 1.0e-12f);
        // Keep tonal peaks intact and only pull down bins close to the noise floor.
        if (mag > noiseMag * 3.0f) gain = std::max(gain, 0.92f);
        else gain = std::max(gain, mode_ == NrMode::Strong ? 0.12f : 0.22f);
        spec[static_cast<size_t>(k)] *= gain;
        if (k > 0 && k < 128) spec[static_cast<size_t>(256 - k)] *= gain;
    }
    fft.transform(spec, true);
    for (int i = 0; i < 256; ++i) {
        ola_[static_cast<size_t>(i)] += spec[static_cast<size_t>(i)].real();
    }
}

void AudioNoiseReducer::process(float* audio, size_t n, float snrDb) {
    if (!audio || n == 0 || mode_ == NrMode::Off) return;
    if (pending_.size() != 256) reset();
    snrDb_ = snrDb;
    for (size_t i = 0; i < n; ++i) {
        std::move(pending_.begin() + 1, pending_.end(), pending_.begin());
        pending_.back() = audio[i];
        ++hopFill_;
        if (hopFill_ >= 128) {
            hopFill_ = 0;
            processHop();
            ready_.insert(ready_.end(), ola_.begin(), ola_.begin() + 128);
            std::move(ola_.begin() + 128, ola_.end(), ola_.begin());
            std::fill(ola_.end() - 128, ola_.end(), 0.0f);
        }
        if (!ready_.empty()) {
            audio[i] = ready_.front();
            ready_.erase(ready_.begin());
        } else {
            audio[i] = 0.0f;
        }
    }
}

void SoftSquelch::configure(double sampleRate) {
    const double fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    // 30 ms fade sits inside the requested 20-40 ms window.
    step_ = static_cast<float>(1.0 / (0.030 * fs));
    hang_ = static_cast<int>(0.12 * fs);
    reset();
}

void SoftSquelch::reset() {
    open_ = !enabled_;
    gain_ = open_ ? 1.0f : 0.0f;
    target_ = gain_;
    hangLeft_ = 0;
}

void SoftSquelch::update(float signalDb) {
    if (!enabled_) {
        open_ = true;
        target_ = 1.0f;
        return;
    }
    if (signalDb >= thresholdDb_) {
        hangLeft_ = hang_;
        open_ = true;
    } else if (signalDb < thresholdDb_ - 3.0f) {
        open_ = hangLeft_ > 0;
    }
    target_ = open_ ? 1.0f : 0.0f;
}

void SoftSquelch::apply(float* audio, size_t n) {
    if (!audio) return;
    for (size_t i = 0; i < n; ++i) {
        if (!open_ && hangLeft_ > 0) {
            --hangLeft_;
            if (hangLeft_ == 0 && enabled_) target_ = 0.0f;
        }
        if (gain_ < target_) gain_ = std::min(target_, gain_ + step_);
        else if (gain_ > target_) gain_ = std::max(target_, gain_ - step_);
        audio[i] *= gain_;
    }
}

const char* nrModeName(NrMode mode) {
    switch (mode) {
        case NrMode::Off: return "Off";
        case NrMode::Auto: return "Auto";
        case NrMode::Light: return "Light";
        case NrMode::Medium: return "Med";
        case NrMode::Strong: return "Strong";
    }
    return "Auto";
}

std::string cleanBadge(const CleanStatus& st) {
    char buf[96];
    if (st.ifHz >= 1000.0f) {
        std::snprintf(buf, sizeof(buf), "Clean: IF %.0fk · Hi-Cut %.0fk · NR %s", st.ifHz / 1000.0f,
                      st.hiCutHz / 1000.0f, nrModeName(st.nr));
    } else {
        std::snprintf(buf, sizeof(buf), "Clean: IF %.0f · Hi-Cut %.0fk · NR %s", st.ifHz, st.hiCutHz / 1000.0f,
                      nrModeName(st.nr));
    }
    return buf;
}

}  // namespace nesdr
