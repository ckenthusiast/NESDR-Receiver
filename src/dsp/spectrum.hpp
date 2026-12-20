#pragma once

#include "dsp/fft.hpp"
#include "util/types.hpp"

#include <cstdint>
#include <mutex>
#include <vector>

namespace nesdr {

struct SpectrumConfig {
    int fftSize = 4096;
    float averaging = 0.4f;
    bool peakHold = true;
    float peakDecayDb = 0.4f;
    float dbMin = -120.0f;
    float dbMax = 0.0f;
};

struct SpectrumFrame {
    int fftSize = 0;
    double sampleRate = 0.0;
    double centerHz = 0.0;
    uint64_t generation = 0;
    std::vector<float> db;
    std::vector<float> peak;
};

class SpectrumAnalyzer {
public:
    void configure(const SpectrumConfig& cfg, double sampleRate, double centerHz);
    void setCenter(double centerHz) { centerHz_ = centerHz; }
    void setSampleRate(double sampleRate);
    const SpectrumConfig& config() const { return cfg_; }

    void push(const Complex* iq, size_t n);
    void clear();
    SpectrumFrame snapshot() const;

private:
    void rebuild();
    void compute();

    SpectrumConfig cfg_{};
    double sampleRate_ = 2.4e6;
    double centerHz_ = 100.0e6;
    Fft fft_{4096};
    std::vector<float> window_;
    std::vector<Complex> fifo_;
    std::vector<Complex> work_;
    std::vector<float> avg_;
    std::vector<float> peak_;
    size_t fifoFill_ = 0;
    uint64_t generation_ = 0;
    mutable std::mutex mu_;
};

}  // namespace nesdr
