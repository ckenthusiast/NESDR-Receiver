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

    const float lpfCut = std::min(0.45f, 15000.0f / static_cast<float>(ifRate_));
    mpxLpf_.setTaps(designLowpass(127, lpfCut));
    mpxLpf_.reset();
    hiCut_.configure(kAudioRate);
    nr_.configure(kAudioRate);
    softSql_.configure(kAudioRate);
    softSql_.setThresholdDb(cfg_.squelchDb);
    softSql_.setEnabled(cfg_.squelchEnabled);
    blanker_.reset();

    resampler_.configure(ifRate_, kAudioRate);
    setVfoOffset(vfoOffset_);
}

void Demodulator::setClean(const CleanConfig& cfg) {
    clean_ = cfg;
    nr_.setMode(clean_.autoClean ? clean_.nr : NrMode::Off);
    softSql_.setEnabled(cfg_.squelchEnabled && clean_.autoClean && clean_.softSquelch);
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
    const Complex* src = iq;
    if (clean_.autoClean && clean_.noiseBlanker) {
        blanked_.assign(iq, iq + n);
        blanker_.process(blanked_.data(), n);
        src = blanked_.data();
    }
    mixed_.resize(n);
    for (size_t i = 0; i < n; ++i) {
        mixed_[i] = nco_.mix(src[i]);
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
        float audio = (cfg_.mode == DemodMode::WFM) ? deemph_.process(raw) : raw;
        if (cfg_.mode == DemodMode::WFM && clean_.autoClean && clean_.mpxLowpass) {
            audio = mpxLpf_.process(audio);
        }
        demod_[i] = audio;
    }

    resampled_.resize(audioCap);
    const size_t na = resampler_.process(demod_.data(), nd, resampled_.data(), audioCap);
    decoderAudio_.assign(resampled_.begin(), resampled_.begin() + static_cast<std::ptrdiff_t>(na));
    const bool cleaning = clean_.autoClean;
    float hiCut = clean_.manualHiCutHz;
    if (cleaning && clean_.adaptiveHiCut) hiCut = adaptiveHiCutHz(snrDb_, cfg_.mode);
    hiCut_.setCutoff(hiCut);
    nr_.setMode(cleaning ? clean_.nr : NrMode::Off);
    for (size_t i = 0; i < na; ++i) {
        float s = resampled_[i];
        if (cleaning && clean_.adaptiveHiCut) s = hiCut_.process(s);
        resampled_[i] = s;
    }
    if (cleaning) nr_.process(resampled_.data(), na, snrDb_);
    for (size_t i = 0; i < na; ++i) {
        float s = agc_.process(resampled_[i]);
        if (cfg_.mute) {
            s = 0.0f;
        } else {
            s *= cfg_.volume;
        }
        audioOut[i] = s;
    }
    if (cleaning && clean_.softSquelch && cfg_.squelchEnabled) {
        softSql_.setThresholdDb(cfg_.squelchDb);
        softSql_.update(signalDb_);
        softSql_.apply(audioOut, na);
    } else {
        squelch_.apply(audioOut, na);
    }
    cleanStatus_.ifHz = cfg_.bandwidthHz;
    cleanStatus_.hiCutHz = hiCut;
    cleanStatus_.nr = cleaning ? clean_.nr : NrMode::Off;
    cleanStatus_.blanker = cleaning && clean_.noiseBlanker;
    cleanStatus_.softSquelch = cleaning && clean_.softSquelch;
    cleanStatus_.badge = cleaning ? cleanBadge(cleanStatus_) : "Clean: off";
    return na;
}

}  // namespace nesdr
