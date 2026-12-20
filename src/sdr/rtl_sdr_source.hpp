#pragma once

#include "sdr/rtl_loader.hpp"
#include "sdr/sdr_source.hpp"

#include <atomic>
#include <vector>

namespace nesdr {

class RtlSdrSource : public ISdrSource {
public:
    explicit RtlSdrSource(int deviceIndex = 0);
    ~RtlSdrSource() override;

    SourceKind kind() const override { return SourceKind::RtlSdr; }
    std::string name() const override;
    bool open() override;
    void close() override;
    bool isOpen() const override { return dev_ != nullptr; }

    bool setCenterFrequency(double hz) override;
    double centerFrequency() const override { return centerHz_; }
    bool setSampleRate(double sps) override;
    double sampleRate() const override { return sampleRate_; }

    bool setGainAuto(bool automatic) override;
    bool setRtlAgc(bool on) override;
    bool setGainDb(float db) override;
    float gainDb() const override { return gainDb_; }
    std::vector<float> gainSteps() const override;
    bool setPpm(int ppm) override;
    int ppm() const override { return ppm_; }
    bool setDirectSampling(DirectSampling mode) override;
    DirectSampling directSampling() const override { return direct_; }
    bool setOffsetTuning(bool on) override;
    bool offsetTuning() const override { return offsetTuning_; }

    size_t read(Complex* out, size_t n) override;

    const std::string& lastError() const { return lastError_; }
    bool disconnected() const { return disconnected_.load(); }

private:
    int index_ = 0;
    RtlSdrApi::rtlsdr_dev_t* dev_ = nullptr;
    double centerHz_ = 100.0e6;
    double sampleRate_ = 2.4e6;
    float gainDb_ = 29.7f;
    bool gainAuto_ = true;
    bool rtlAgc_ = false;
    int ppm_ = 0;
    DirectSampling direct_ = DirectSampling::Disabled;
    bool offsetTuning_ = false;
    std::string lastError_;
    std::vector<uint8_t> raw_;
    int readErrors_ = 0;
    std::atomic<bool> disconnected_{false};
};

}  // namespace nesdr
