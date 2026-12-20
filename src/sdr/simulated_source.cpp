#include "sdr/simulated_source.hpp"

#include "decode/adsb_decoder.hpp"
#include "decode/aprs_decoder.hpp"
#include "decode/cw_decoder.hpp"
#include "decode/pocsag_decoder.hpp"
#include "decode/rtty_decoder.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <thread>

namespace nesdr {

SimulatedSource::SimulatedSource() {
    rebuildDefaultSignals();
}

void SimulatedSource::rebuildDefaultSignals() {
    signals_.clear();
    // Fixed carriers. Centre-relative tones used to move with every scan hop and
    // filled the history with phantom signals.
    signals_.push_back({DemodMode::AM, 198.0e3, 800.0, 0.28f});
    signals_.push_back({DemodMode::AM, 909.0e3, 700.0, 0.26f});
    signals_.push_back({DemodMode::LSB, 1.840e6, 900.0, 0.24f});
    signals_.push_back({DemodMode::LSB, 3.650e6, 1000.0, 0.24f});
    signals_.push_back({DemodMode::AM, 6.045e6, 800.0, 0.26f});
    signals_.push_back({DemodMode::AM, 9.650e6, 750.0, 0.24f});
    signals_.push_back({DemodMode::USB, 14.200e6, 1100.0, 0.22f});
    signals_.push_back({DemodMode::USB, 21.250e6, 1000.0, 0.22f});
    signals_.push_back({DemodMode::USB, 28.400e6, 1000.0, 0.20f});
    signals_.push_back({DemodMode::WFM, 100.2e6, 1000.0, 0.35f});
    signals_.push_back({DemodMode::NFM, 99.5e6, 800.0, 0.22f});
    signals_.push_back({DemodMode::AM, 100.4e6, 600.0, 0.28f});
    signals_.push_back({DemodMode::USB, 99.8e6, 1200.0, 0.20f});
    signals_.push_back({DemodMode::LSB, 100.6e6, 900.0, 0.20f});
    signals_.push_back({DemodMode::CW, 99.65e6, 0.0, 0.25f});
    signals_.push_back({DemodMode::WFM, 101.1e6, 440.0, 0.18f});
    signals_.push_back({DemodMode::NFM, 145.5e6, 1000.0, 0.30f});
    signals_.push_back({DemodMode::NFM, 146.52e6, 700.0, 0.22f});
    signals_.push_back({DemodMode::AM, 119.1e6, 1000.0, 0.25f});
    signals_.push_back({DemodMode::AM, 121.5e6, 800.0, 0.20f});
    signals_.push_back({DemodMode::NFM, 156.8e6, 900.0, 0.24f});
    signals_.push_back({DemodMode::NFM, 162.55e6, 600.0, 0.26f});
    signals_.push_back({DemodMode::NFM, 446.00625e6, 1000.0, 0.22f});
    signals_.push_back({DemodMode::NFM, 433.5e6, 800.0, 0.20f});
    signals_.push_back({DemodMode::NFM, 433.92e6, 600.0, 0.18f});
    phases_.assign(signals_.size(), 0.0);
    tonePhases_.assign(signals_.size(), 0.0);
    rds_.assign(signals_.size(), RdsEncoder{});
    for (size_t i = 0; i < signals_.size(); ++i) {
        if (signals_[i].mode != DemodMode::WFM) continue;
        if (std::abs(signals_[i].frequencyHz - 100.2e6) < 1.0) {
            rds_[i].setPs("SIM FM 1");
            rds_[i].setRadioText("NESDR simulated broadcast");
            rds_[i].setPi(0x51A7);
        } else {
            rds_[i].setPs("SIM FM 2");
            rds_[i].setRadioText("Second simulated FM station");
            rds_[i].setPi(0x51A8);
        }
    }
}

void SimulatedSource::rebuildDigital() {
    digital_.clear();
    digitalRate_ = sampleRate_;
    const double fs = 48000.0;
    auto addAudio = [&](DigitalEmitter::Kind kind, double hz, std::vector<float> audio, float amp) {
        DigitalEmitter e;
        e.kind = kind;
        e.frequencyHz = hz;
        e.amplitude = amp;
        e.audio = std::move(audio);
        digital_.push_back(std::move(e));
    };
    auto keyed = [&](const std::vector<float>& tone) {
        std::vector<float> key(tone.size(), 0.0f);
        const int win = 80;
        for (size_t i = 0; i < tone.size(); ++i) {
            float peak = 0.0f;
            const size_t a = i > static_cast<size_t>(win) ? i - static_cast<size_t>(win) : 0;
            const size_t b = std::min(tone.size(), i + static_cast<size_t>(win));
            for (size_t k = a; k < b; ++k) peak = std::max(peak, std::fabs(tone[k]));
            key[i] = peak > 0.08f ? 1.0f : 0.0f;
        }
        return key;
    };
    addAudio(DigitalEmitter::Kind::Cw, 7.030e6, keyed(encodeMorse("CQ NESDR", fs, 20.0, 700.0)), 0.32f);
    addAudio(DigitalEmitter::Kind::Cw, 14.060e6, keyed(encodeMorse("CQ NESDR", fs, 20.0, 700.0)), 0.30f);
    addAudio(DigitalEmitter::Kind::Rtty, 14.085e6, encodeRtty("RYRY NESDR", fs), 0.34f);
    auto aprs = buildAx25Ui("APRS", "NESDR-1", "!5150.00N/00010.00W-Sim APRS");
    auto aprsAudio = modulateAprs(aprs, fs);
    addAudio(DigitalEmitter::Kind::NfmAudio, 144.800e6, aprsAudio, 0.36f);
    addAudio(DigitalEmitter::Kind::NfmAudio, 144.390e6, aprsAudio, 0.34f);
    auto poc = modulatePocsag(encodePocsagAlpha(123456, "NESDR PAGER"), fs, 1200);
    addAudio(DigitalEmitter::Kind::NfmAudio, 153.350e6, poc, 0.34f);
    addAudio(DigitalEmitter::Kind::NfmAudio, 466.075e6, poc, 0.30f);
    addAudio(DigitalEmitter::Kind::NfmAudio, 929.612e6, poc, 0.30f);
    DigitalEmitter adsb;
    adsb.kind = DigitalEmitter::Kind::Adsb;
    adsb.frequencyHz = 1090.0e6;
    adsb.amplitude = 0.55f;
    digital_.push_back(std::move(adsb));
}

void SimulatedSource::generateDigital(Complex* out, size_t n) {
    if (digital_.empty() || std::fabs(digitalRate_ - sampleRate_) > 1.0) rebuildDigital();
    const double fs = sampleRate_;
    const auto frame = buildAdsbIdent(0x4CA7B3, "NESDR1");
    const auto burst = modulateAdsb(frame, fs, 0.70f);
    for (auto& em : digital_) {
        const double offset = em.frequencyHz - centerHz_;
        if (std::fabs(offset) > fs * 0.48) continue;
        if (em.kind == DigitalEmitter::Kind::Adsb) {
            // Repeat the Mode-S burst about every 2 ms, with a weak carrier so the scanner sees a peak.
            const size_t period = std::max<size_t>(burst.size() + 8, static_cast<size_t>(fs * 0.002));
            for (size_t i = 0; i < n; ++i) {
                const size_t idx = static_cast<size_t>(sampleClock_ + i) % period;
                const double ph = em.carrierPhase + 2.0 * std::numbers::pi * offset * static_cast<double>(i) / fs;
                float mag = 0.18f;
                if (idx < burst.size()) mag = std::max(mag, burst[idx].real());
                out[i] += Complex(em.amplitude * mag * static_cast<float>(std::cos(ph)),
                                  em.amplitude * mag * static_cast<float>(std::sin(ph)));
            }
            em.carrierPhase += 2.0 * std::numbers::pi * offset * static_cast<double>(n) / fs;
            continue;
        }
        if (em.audio.empty()) continue;
        for (size_t i = 0; i < n; ++i) {
            const size_t ai = static_cast<size_t>(em.audioPos) % em.audio.size();
            const float a = em.audio[ai];
            em.audioPos += 48000.0 / fs;
            if (em.kind == DigitalEmitter::Kind::Cw) {
                // Keyed carrier. CW demod uses a 700 Hz BFO, and the Morse audio already carries that tone,
                // so place the RF carrier on the dial frequency and gate it with the tone envelope.
                const float env = a;
                em.carrierPhase += 2.0 * std::numbers::pi * offset / fs;
                out[i] += Complex(em.amplitude * env * static_cast<float>(std::cos(em.carrierPhase)),
                                  em.amplitude * env * static_cast<float>(std::sin(em.carrierPhase)));
            } else if (em.kind == DigitalEmitter::Kind::Rtty) {
                // USB dial frequency plus the mark/space audio as an upper-sideband tone pair.
                em.carrierPhase += 2.0 * std::numbers::pi * offset / fs;
                // Double-sideband audio. USB demod keeps the upper sideband and recovers the RTTY tones.
                const float s = a;
                out[i] += Complex(em.amplitude * s * static_cast<float>(std::cos(em.carrierPhase)),
                                  em.amplitude * s * static_cast<float>(std::sin(em.carrierPhase)));
            } else {
                const double dev = 2500.0;
                em.fmPhase += 2.0 * std::numbers::pi * (offset + dev * static_cast<double>(a)) / fs;
                out[i] += Complex(em.amplitude * static_cast<float>(std::cos(em.fmPhase)),
                                  em.amplitude * static_cast<float>(std::sin(em.fmPhase)));
            }
        }
    }
}

bool SimulatedSource::open() {
    open_ = true;
    produced_ = 0;
    t_ = 0.0;
    start_ = std::chrono::steady_clock::now();
    rebuildDefaultSignals();
    rebuildDigital();
    return true;
}

void SimulatedSource::close() {
    open_ = false;
}

bool SimulatedSource::setCenterFrequency(double hz) {
    centerHz_ = hz;
    rebuildDefaultSignals();
    return true;
}

bool SimulatedSource::setSampleRate(double sps) {
    sampleRate_ = std::max(250000.0, sps);
    rebuildDigital();
    return true;
}

bool SimulatedSource::setDirectSampling(DirectSampling mode) {
    direct_ = mode;
    rebuildDefaultSignals();
    return true;
}

void SimulatedSource::generate(Complex* out, size_t n) {
    std::fill(out, out + n, Complex(0.0f, 0.0f));
    const double fs = sampleRate_;
    for (size_t s = 0; s < signals_.size(); ++s) {
        const auto& sig = signals_[s];
        const double offset = sig.frequencyHz - centerHz_;
        if (std::abs(offset) > fs * 0.48) {
            continue;
        }
        switch (sig.mode) {
            case DemodMode::WFM:
                if (s < rds_.size()) {
                    generateWfmRds(out, n, fs, offset, sig.toneHz, 75000.0, sig.amplitude, phases_[s],
                                   tonePhases_[s], rds_[s]);
                } else {
                    generateFm(out, n, fs, offset, sig.toneHz, 75000.0, sig.amplitude, phases_[s],
                               tonePhases_[s]);
                }
                break;
            case DemodMode::NFM:
                generateFm(out, n, fs, offset, sig.toneHz, 2500.0, sig.amplitude, phases_[s],
                           tonePhases_[s]);
                break;
            case DemodMode::AM:
                generateAm(out, n, fs, offset, sig.toneHz, 0.7f, sig.amplitude, phases_[s],
                           tonePhases_[s]);
                break;
            case DemodMode::USB:
                generateSsb(out, n, fs, offset, sig.toneHz, true, sig.amplitude, phases_[s]);
                break;
            case DemodMode::LSB:
                generateSsb(out, n, fs, offset, sig.toneHz, false, sig.amplitude, phases_[s]);
                break;
            case DemodMode::CW:
                generateCw(out, n, fs, offset, sig.amplitude, phases_[s], t_, 4.0);
                break;
        }
    }
    generateDigital(out, n);
    sampleClock_ += n;
    // Mild DC offset, typical of RTL-SDR dongles.
    for (size_t i = 0; i < n; ++i) {
        out[i] += Complex(0.01f, -0.008f);
    }
    addAwgn(out, n, noiseSigma_, rng_);
    t_ += static_cast<double>(n) / fs;
}

size_t SimulatedSource::read(Complex* out, size_t n) {
    if (!open_ || n == 0) {
        return 0;
    }
    if (realtime_) {
        produced_ += n;
        const double target = static_cast<double>(produced_) / sampleRate_;
        const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
        if (target > elapsed) {
            const auto sleepFor = std::chrono::duration<double>(target - elapsed);
            std::this_thread::sleep_for(sleepFor);
        }
    }
    generate(out, n);
    return n;
}

}  // namespace nesdr
