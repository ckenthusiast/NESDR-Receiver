#include "sdr/simulated_source.hpp"

#include <algorithm>
#include <cmath>
#include <thread>

namespace nesdr {

SimulatedSource::SimulatedSource() {
    rebuildDefaultSignals();
}

void SimulatedSource::rebuildDefaultSignals() {
    signals_.clear();
    if (centerHz_ < 24.0e6 || direct_ != DirectSampling::Disabled) {
        signals_.push_back({DemodMode::AM, centerHz_ + 8.0e3, 800.0, 0.30f});
        signals_.push_back({DemodMode::USB, centerHz_ - 12.0e3, 1200.0, 0.22f});
        signals_.push_back({DemodMode::LSB, centerHz_ + 15.0e3, 900.0, 0.22f});
        signals_.push_back({DemodMode::CW, centerHz_ - 4.0e3, 0.0, 0.28f});
        signals_.push_back({DemodMode::NFM, centerHz_ + 40.0e3, 700.0, 0.20f});
    } else {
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
    }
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

bool SimulatedSource::open() {
    open_ = true;
    produced_ = 0;
    t_ = 0.0;
    start_ = std::chrono::steady_clock::now();
    rebuildDefaultSignals();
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
