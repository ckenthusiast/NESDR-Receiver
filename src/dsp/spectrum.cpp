#include "dsp/spectrum.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {

void SpectrumAnalyzer::configure(const SpectrumConfig& cfg, double sampleRate, double centerHz) {
    std::lock_guard<std::mutex> lock(mu_);
    cfg_ = cfg;
    if (!Fft::isPowerOfTwo(cfg_.fftSize)) {
        cfg_.fftSize = Fft::nextPowerOfTwo(cfg_.fftSize);
    }
    cfg_.fftSize = std::clamp(cfg_.fftSize, 1024, 16384);
    sampleRate_ = sampleRate;
    centerHz_ = centerHz;
    rebuild();
}

void SpectrumAnalyzer::setSampleRate(double sampleRate) {
    std::lock_guard<std::mutex> lock(mu_);
    sampleRate_ = sampleRate;
}

void SpectrumAnalyzer::rebuild() {
    fft_ = Fft(cfg_.fftSize);
    window_.assign(static_cast<size_t>(cfg_.fftSize), 1.0f);
    hannWindow(window_);
    fifo_.assign(static_cast<size_t>(cfg_.fftSize), Complex(0.0f, 0.0f));
    work_.assign(static_cast<size_t>(cfg_.fftSize), Complex(0.0f, 0.0f));
    avg_.assign(static_cast<size_t>(cfg_.fftSize), -140.0f);
    peak_.assign(static_cast<size_t>(cfg_.fftSize), -140.0f);
    fifoFill_ = 0;
}

void SpectrumAnalyzer::push(const Complex* iq, size_t n) {
    std::lock_guard<std::mutex> lock(mu_);
    size_t i = 0;
    while (i < n) {
        const size_t space = static_cast<size_t>(cfg_.fftSize) - fifoFill_;
        const size_t take = std::min(space, n - i);
        std::copy(iq + i, iq + i + take, fifo_.begin() + static_cast<std::ptrdiff_t>(fifoFill_));
        fifoFill_ += take;
        i += take;
        if (fifoFill_ == static_cast<size_t>(cfg_.fftSize)) {
            compute();
            fifoFill_ = 0;
        }
    }
}

void SpectrumAnalyzer::compute() {
    work_ = fifo_;
    applyWindow(work_.data(), window_.data(), cfg_.fftSize);
    fft_.transform(work_, false);

    const float norm = 1.0f / static_cast<float>(cfg_.fftSize);
    const float alpha = std::clamp(cfg_.averaging, 0.0f, 0.99f);
    std::vector<float> db(static_cast<size_t>(cfg_.fftSize));
    for (int i = 0; i < cfg_.fftSize; ++i) {
        const float mag = std::abs(work_[static_cast<size_t>(i)]) * norm;
        db[static_cast<size_t>(i)] = 20.0f * std::log10(mag + 1.0e-12f);
    }
    Fft::fftShift(db);

    for (int i = 0; i < cfg_.fftSize; ++i) {
        const size_t k = static_cast<size_t>(i);
        avg_[k] = alpha * avg_[k] + (1.0f - alpha) * db[k];
        if (cfg_.peakHold) {
            peak_[k] = std::max(avg_[k], peak_[k] - cfg_.peakDecayDb);
        } else {
            peak_[k] = avg_[k];
        }
    }
    ++generation_;
}

void SpectrumAnalyzer::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    std::fill(fifo_.begin(), fifo_.end(), Complex(0.0f, 0.0f));
    std::fill(avg_.begin(), avg_.end(), -140.0f);
    std::fill(peak_.begin(), peak_.end(), -140.0f);
    fifoFill_ = 0;
    ++generation_;
}

SpectrumFrame SpectrumAnalyzer::snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    SpectrumFrame f;
    f.fftSize = cfg_.fftSize;
    f.sampleRate = sampleRate_;
    f.centerHz = centerHz_;
    f.generation = generation_;
    f.db = avg_;
    f.peak = peak_;
    return f;
}

}  // namespace nesdr
