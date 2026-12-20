#include "dsp/filters.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nesdr {

std::vector<float> designLowpass(int taps, float cutoffNorm) {
    if (taps < 3) {
        taps = 3;
    }
    if ((taps % 2) == 0) {
        ++taps;
    }
    cutoffNorm = std::clamp(cutoffNorm, 0.001f, 0.49f);
    std::vector<float> h(static_cast<size_t>(taps));
    const int m = taps / 2;
    float sum = 0.0f;
    for (int i = 0; i < taps; ++i) {
        const int k = i - m;
        float sinc;
        if (k == 0) {
            sinc = 2.0f * cutoffNorm;
        } else {
            const float x = 2.0f * std::numbers::pi_v<float> * cutoffNorm * static_cast<float>(k);
            sinc = std::sin(x) / (std::numbers::pi_v<float> * static_cast<float>(k));
        }
        const float w = 0.54f - 0.46f * std::cos(2.0f * std::numbers::pi_v<float> *
                                                 static_cast<float>(i) / static_cast<float>(taps - 1));
        h[static_cast<size_t>(i)] = sinc * w;
        sum += h[static_cast<size_t>(i)];
    }
    if (std::abs(sum) > 1e-12f) {
        for (float& v : h) {
            v /= sum;
        }
    }
    return h;
}

std::vector<Complex> designComplexBandpass(int taps, float centerNorm, float cutoffNorm) {
    auto lp = designLowpass(taps, cutoffNorm);
    std::vector<Complex> h(lp.size());
    const int m = static_cast<int>(lp.size()) / 2;
    for (size_t i = 0; i < lp.size(); ++i) {
        const float n = static_cast<float>(static_cast<int>(i) - m);
        const float ang = 2.0f * std::numbers::pi_v<float> * centerNorm * n;
        h[i] = Complex(lp[i] * std::cos(ang), lp[i] * std::sin(ang));
    }
    return h;
}

void FirFilter::setTaps(const std::vector<float>& taps) {
    taps_ = taps;
    hist_.assign(taps_.size(), 0.0f);
    pos_ = 0;
}

void FirFilter::reset() {
    std::fill(hist_.begin(), hist_.end(), 0.0f);
    pos_ = 0;
}

float FirFilter::process(float x) {
    if (taps_.empty()) {
        return x;
    }
    hist_[pos_] = x;
    float acc = 0.0f;
    size_t idx = pos_;
    for (size_t i = 0; i < taps_.size(); ++i) {
        acc += taps_[i] * hist_[idx];
        idx = (idx == 0) ? hist_.size() - 1 : idx - 1;
    }
    pos_ = (pos_ + 1) % hist_.size();
    return acc;
}

void FirFilter::process(const float* in, float* out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        out[i] = process(in[i]);
    }
}

void ComplexFirFilter::setTapsReal(const std::vector<float>& taps) {
    taps_.resize(taps.size());
    for (size_t i = 0; i < taps.size(); ++i) {
        taps_[i] = Complex(taps[i], 0.0f);
    }
    hist_.assign(taps_.size(), Complex(0.0f, 0.0f));
    pos_ = 0;
}

void ComplexFirFilter::setTapsComplex(const std::vector<Complex>& taps) {
    taps_ = taps;
    hist_.assign(taps_.size(), Complex(0.0f, 0.0f));
    pos_ = 0;
}

void ComplexFirFilter::reset() {
    std::fill(hist_.begin(), hist_.end(), Complex(0.0f, 0.0f));
    pos_ = 0;
}

void ComplexFirFilter::push(Complex x) {
    if (hist_.empty()) {
        return;
    }
    hist_[pos_] = x;
    pos_ = (pos_ + 1) % hist_.size();
}

Complex ComplexFirFilter::compute() const {
    if (taps_.empty() || hist_.empty()) {
        return Complex(0.0f, 0.0f);
    }
    Complex acc(0.0f, 0.0f);
    size_t idx = (pos_ == 0) ? hist_.size() - 1 : pos_ - 1;
    for (size_t i = 0; i < taps_.size(); ++i) {
        acc += taps_[i] * hist_[idx];
        idx = (idx == 0) ? hist_.size() - 1 : idx - 1;
    }
    return acc;
}

Complex ComplexFirFilter::process(Complex x) {
    if (taps_.empty()) {
        return x;
    }
    push(x);
    return compute();
}

void ComplexFirFilter::process(const Complex* in, Complex* out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        out[i] = process(in[i]);
    }
}

void ComplexDecimator::configure(int factor, float cutoffNorm, int taps) {
    factor_ = std::max(1, factor);
    phase_ = 0;
    if (factor_ == 1) {
        fir_.setTapsReal({1.0f});
    } else {
        fir_.setTapsReal(designLowpass(taps, cutoffNorm));
    }
}

void ComplexDecimator::reset() {
    phase_ = 0;
    fir_.reset();
}

size_t ComplexDecimator::process(const Complex* in, size_t n, Complex* out) {
    size_t produced = 0;
    for (size_t i = 0; i < n; ++i) {
        fir_.push(in[i]);
        if (phase_ == 0) {
            out[produced++] = fir_.compute();
        }
        phase_ = (phase_ + 1) % factor_;
    }
    return produced;
}

void RealDecimator::configure(int factor, float cutoffNorm, int taps) {
    factor_ = std::max(1, factor);
    phase_ = 0;
    if (factor_ == 1) {
        fir_.setTaps({1.0f});
    } else {
        fir_.setTaps(designLowpass(taps, cutoffNorm));
    }
}

void RealDecimator::reset() {
    phase_ = 0;
    fir_.reset();
}

size_t RealDecimator::process(const float* in, size_t n, float* out) {
    size_t produced = 0;
    for (size_t i = 0; i < n; ++i) {
        const float y = fir_.process(in[i]);
        if (phase_ == 0) {
            out[produced++] = y;
        }
        phase_ = (phase_ + 1) % factor_;
    }
    return produced;
}

void DcBlocker::reset() {
    x1_ = 0.0f;
    y1_ = 0.0f;
}

float DcBlocker::process(float x, float r) {
    const float y = x - x1_ + r * y1_;
    x1_ = x;
    y1_ = y;
    return y;
}

void Nco::setFrequency(double freqHz, double sampleRate) {
    if (sampleRate <= 0.0) {
        dphase_ = 0.0;
        return;
    }
    dphase_ = -2.0 * std::numbers::pi * freqHz / sampleRate;
}

void Nco::reset() {
    phase_ = 0.0;
}

Complex Nco::mix(Complex x) {
    const Complex lo(static_cast<float>(std::cos(phase_)), static_cast<float>(std::sin(phase_)));
    phase_ += dphase_;
    if (phase_ > std::numbers::pi) {
        phase_ -= 2.0 * std::numbers::pi;
    } else if (phase_ < -std::numbers::pi) {
        phase_ += 2.0 * std::numbers::pi;
    }
    return x * lo;
}

void Nco::mix(Complex* data, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        data[i] = mix(data[i]);
    }
}

void FractionalResampler::configure(double inRate, double outRate) {
    if (outRate <= 0.0) {
        step_ = 1.0;
    } else {
        step_ = inRate / outRate;
    }
    reset();
}

void FractionalResampler::reset() {
    pos_ = 0.0;
    prev_ = 0.0f;
    havePrev_ = false;
}

size_t FractionalResampler::process(const float* in, size_t n, float* out, size_t outCap) {
    size_t produced = 0;
    for (size_t i = 0; i < n && produced < outCap; ++i) {
        const float cur = in[i];
        if (!havePrev_) {
            prev_ = cur;
            havePrev_ = true;
            continue;
        }
        while (pos_ < 1.0 && produced < outCap) {
            const float t = static_cast<float>(pos_);
            out[produced++] = prev_ + (cur - prev_) * t;
            pos_ += step_;
        }
        pos_ -= 1.0;
        prev_ = cur;
    }
    return produced;
}

void Deemphasis::configure(double sampleRate, double tauSeconds) {
    if (sampleRate <= 0.0 || tauSeconds <= 0.0) {
        alpha_ = 1.0f;
        return;
    }
    const double dt = 1.0 / sampleRate;
    alpha_ = static_cast<float>(dt / (tauSeconds + dt));
    reset();
}

void Deemphasis::reset() {
    y_ = 0.0f;
}

float Deemphasis::process(float x) {
    y_ += alpha_ * (x - y_);
    return y_;
}

void AudioAgc::configure(double sampleRate) {
    sampleRate_ = sampleRate;
    setSpeed(speed_);
    reset();
}

void AudioAgc::setSpeed(float speed) {
    speed_ = std::clamp(speed, 0.0f, 1.0f);
    const float fs = static_cast<float>(std::max(1.0, sampleRate_));
    const float attackSec = 0.020f - speed_ * 0.017f;
    const float releaseSec = 0.200f - speed_ * 0.160f;
    attack_ = 1.0f - std::exp(-1.0f / (attackSec * fs));
    release_ = 1.0f - std::exp(-1.0f / (releaseSec * fs));
}

void AudioAgc::reset() {
    env_ = 0.1f;
    gain_ = 1.0f;
}

float AudioAgc::process(float x) {
    if (!enabled_) {
        return x;
    }
    const float a = std::abs(x);
    const float coeff = (a > env_) ? attack_ : release_;
    env_ += coeff * (a - env_);
    const float desired = target_ / std::max(env_, 1.0e-4f);
    gain_ += 0.01f * (desired - gain_);
    gain_ = std::clamp(gain_, 0.05f, 50.0f);
    return std::clamp(x * gain_, -1.0f, 1.0f);
}

void Squelch::configure(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    hangSamples_ = static_cast<int>(0.15 * sampleRate_);
    reset();
}

void Squelch::reset() {
    hangLeft_ = 0;
    open_ = !enabled_;
}

bool Squelch::update(float signalDb) {
    if (!enabled_) {
        open_ = true;
        return true;
    }
    if (signalDb >= thresholdDb_) {
        hangLeft_ = hangSamples_;
        open_ = true;
    } else if (hangLeft_ > 0) {
        --hangLeft_;
        open_ = true;
    } else {
        open_ = false;
    }
    return open_;
}

void Squelch::apply(float* audio, size_t n) {
    if (!open_) {
        std::fill(audio, audio + n, 0.0f);
    }
}

float powerDb(const Complex* x, size_t n) {
    if (n == 0) {
        return -120.0f;
    }
    double acc = 0.0;
    for (size_t i = 0; i < n; ++i) {
        acc += static_cast<double>(std::norm(x[i]));
    }
    const double p = acc / static_cast<double>(n);
    return static_cast<float>(10.0 * std::log10(p + 1.0e-20));
}

float magDb(float mag) {
    return 20.0f * std::log10(std::max(mag, 1.0e-12f));
}

}  // namespace nesdr
