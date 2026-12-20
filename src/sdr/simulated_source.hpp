#pragma once

#include "dsp/rds.hpp"
#include "dsp/signal_gen.hpp"
#include "sdr/sdr_source.hpp"

#include <chrono>
#include <vector>

namespace nesdr {

struct SimSignal {
    DemodMode mode = DemodMode::WFM;
    double frequencyHz = 100.2e6;
    double toneHz = 1000.0;
    float amplitude = 0.25f;
};

class SimulatedSource : public ISdrSource {
public:
    SimulatedSource();

    SourceKind kind() const override { return SourceKind::Simulated; }
    std::string name() const override { return "Simulated SDR"; }
    bool open() override;
    void close() override;
    bool isOpen() const override { return open_; }

    bool setCenterFrequency(double hz) override;
    double centerFrequency() const override { return centerHz_; }
    bool setSampleRate(double sps) override;
    double sampleRate() const override { return sampleRate_; }
    bool setDirectSampling(DirectSampling mode) override;
    DirectSampling directSampling() const override { return direct_; }

    void setRealtime(bool on) override { realtime_ = on; }
    void setNoiseSigma(float s) { noiseSigma_ = s; }
    const std::vector<SimSignal>& signals() const { return signals_; }
    void setSignals(std::vector<SimSignal> s) { signals_ = std::move(s); }

    size_t read(Complex* out, size_t n) override;

    // Generate a block immediately, ignoring realtime pacing.
    void generate(Complex* out, size_t n);

private:
    void rebuildDefaultSignals();

    bool open_ = false;
    bool realtime_ = true;
    double centerHz_ = 100.0e6;
    double sampleRate_ = 2.4e6;
    DirectSampling direct_ = DirectSampling::Disabled;
    float noiseSigma_ = 0.02f;
    double t_ = 0.0;
    Rng rng_{0x51A7u};
    std::vector<SimSignal> signals_;
    std::vector<double> phases_;
    std::vector<double> tonePhases_;
    std::vector<RdsEncoder> rds_;
    std::chrono::steady_clock::time_point start_{};
    uint64_t produced_ = 0;
};

}  // namespace nesdr
