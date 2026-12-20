#include "dsp/demodulator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nesdr {

void Demodulator::configure(double inputRate, const DemodConfig& cfg) {
    inputRate_ = inputRate > 0.0 ? inputRate : 2.4e6;
    cfg_ = cfg;
    rebuild();
}

void Demodulator::setConfig(const DemodConfig& cfg) {
    const bool rebuildNeeded =
        cfg.mode != cfg_.mode || std::abs(cfg.bandwidthHz - cfg_.bandwidthHz) > 1.0f ||
        std::abs(cfg.deemphasisUs - cfg_.deemphasisUs) > 0.1f;
    cfg_ = cfg;
    agc_.setEnabled(cfg_.agc);
    agc_.setSpeed(cfg_.agcSpeed);
    squelch_.setEnabled(cfg_.squelchEnabled);
    squelch_.setThresholdDb(cfg_.squelchDb);
    if (rebuildNeeded) {
        rebuild();
    }
}

void Demodulator::setVfoOffset(double offsetHz) {
    vfoOffset_ = offsetHz;
    double mixHz = vfoOffset_;
    if (cfg_.mode == DemodMode::CW) {
        mixHz -= static_cast<double>(cfg_.cwBfoHz);
    }
    nco_.setFrequency(mixHz, inputRate_);
}

void Demodulator::rebuild() {
    nco_.reset();
    fmPrev_ = Complex(1.0f, 0.0f);
    dc_.reset();
    deemph_.reset();
    agc_.configure(kAudioRate);
    agc_.setEnabled(cfg_.agc);
    agc_.setSpeed(cfg_.agcSpeed);
    squelch_.configure(kAudioRate);
    squelch_.setEnabled(cfg_.squelchEnabled);
    squelch_.setThresholdDb(cfg_.squelchDb);
    resampler_.configure(1.0, 1.0);

    double targetIf = kAudioRate;
    switch (cfg_.mode) {
        case DemodMode::WFM:
            targetIf = 480000.0;
            break;
        case DemodMode::NFM:
            targetIf = 96000.0;
            break;
        default:
            targetIf = 48000.0;
            break;
    }
    if (targetIf > inputRate_) {
        targetIf = inputRate_;
    }

    int factor = std::max(1, static_cast<int>(std::lround(inputRate_ / targetIf)));
    ifRate_ = inputRate_ / static_cast<double>(factor);
    const float decimCutoff = static_cast<float>(0.45 / static_cast<double>(factor));
    decim_.configure(factor, decimCutoff, 63);
    decim_.reset();

    const float bw = std::max(200.0f, cfg_.bandwidthHz);
    if (cfg_.mode == DemodMode::USB || cfg_.mode == DemodMode::CW) {
        const float center = (bw * 0.5f) / static_cast<float>(ifRate_);
        const float cutoff = (bw * 0.5f) / static_cast<float>(ifRate_);
        channel_.setTapsComplex(designComplexBandpass(95, center, std::min(0.45f, cutoff)));
    } else if (cfg_.mode == DemodMode::LSB) {
        const float center = -(bw * 0.5f) / static_cast<float>(ifRate_);
        const float cutoff = (bw * 0.5f) / static_cast<float>(ifRate_);
        channel_.setTapsComplex(designComplexBandpass(95, center, std::min(0.45f, cutoff)));
    } else {
        const float cutoff = std::min(0.45f, (bw * 0.5f) / static_cast<float>(ifRate_));
        channel_.setTapsReal(designLowpass(79, cutoff));
    }
    channel_.reset();

    if (cfg_.mode == DemodMode::WFM) {
        deemph_.configure(ifRate_, static_cast<double>(cfg_.deemphasisUs) * 1.0e-6);
    } else {
        deemph_.configure(ifRate_, 0.0);
    }

    resampler_.configure(ifRate_, kAudioRate);
    setVfoOffset(vfoOffset_);
}

float Demodulator::demodSample(Complex x) {
    switch (cfg_.mode) {
        case DemodMode::WFM:
        case DemodMode::NFM: {
            const Complex prod = std::conj(fmPrev_) * x;
            fmPrev_ = x;
            const float phase = std::atan2(prod.imag(), prod.real());
            const float deviation = (cfg_.mode == DemodMode::WFM) ? 75000.0f : 5000.0f;
            float audio = phase * static_cast<float>(ifRate_) /
                          (2.0f * std::numbers::pi_v<float> * deviation);
            return audio;
        }
        case DemodMode::AM: {
            const float env = std::abs(x);
            return dc_.process(env);
        }
        case DemodMode::USB:
        case DemodMode::LSB:
        case DemodMode::CW:
            return x.real();
    }
    return 0.0f;
}

size_t Demodulator::process(const Complex* iq, size_t n, float* audioOut, size_t audioCap) {
    if (n == 0 || audioCap == 0) {
        return 0;
    }
    mixed_.resize(n);
    for (size_t i = 0; i < n; ++i) {
        mixed_[i] = nco_.mix(iq[i]);
    }

    decimated_.resize(n);
    const size_t nd = decim_.process(mixed_.data(), n, decimated_.data());
    if (nd == 0) {
        return 0;
    }

    filtered_.resize(nd);
    channel_.process(decimated_.data(), filtered_.data(), nd);

    const float instDb = powerDb(filtered_.data(), nd);
    signalSmooth_ = 0.55f * signalSmooth_ + 0.45f * instDb;
    signalDb_ = signalSmooth_;
    squelch_.update(signalDb_);

    demod_.resize(nd);
    mpx_.resize(nd);
    for (size_t i = 0; i < nd; ++i) {
        const float raw = demodSample(filtered_[i]);
        mpx_[i] = raw;
        demod_[i] = (cfg_.mode == DemodMode::WFM) ? deemph_.process(raw) : raw;
    }

    resampled_.resize(audioCap);
    const size_t na = resampler_.process(demod_.data(), nd, resampled_.data(), audioCap);
    for (size_t i = 0; i < na; ++i) {
        float s = agc_.process(resampled_[i]);
        if (cfg_.mute) {
            s = 0.0f;
        } else {
            s *= cfg_.volume;
        }
        audioOut[i] = s;
    }
    squelch_.apply(audioOut, na);
    return na;
}

}  // namespace nesdr
