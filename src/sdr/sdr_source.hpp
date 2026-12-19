#pragma once

#include "util/types.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace nesdr {

class ISdrSource {
public:
    virtual ~ISdrSource() = default;

    virtual SourceKind kind() const = 0;
    virtual std::string name() const = 0;
    virtual bool open() = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    virtual bool setCenterFrequency(double hz) = 0;
    virtual double centerFrequency() const = 0;
    virtual bool setSampleRate(double sps) = 0;
    virtual double sampleRate() const = 0;

    virtual bool setGainAuto(bool automatic) { (void)automatic; return true; }
    virtual bool setRtlAgc(bool on) { (void)on; return true; }
    virtual bool setGainDb(float db) { (void)db; return true; }
    virtual float gainDb() const { return 0.0f; }
    virtual std::vector<float> gainSteps() const { return {}; }
    virtual bool setPpm(int ppm) { (void)ppm; return true; }
    virtual int ppm() const { return 0; }
    virtual bool setDirectSampling(DirectSampling mode) { (void)mode; return true; }
    virtual DirectSampling directSampling() const { return DirectSampling::Disabled; }
    virtual bool setOffsetTuning(bool on) { (void)on; return true; }
    virtual bool offsetTuning() const { return false; }

    virtual void setRealtime(bool on) { (void)on; }

    // Read up to n complex samples. Returns samples actually read.
    virtual size_t read(Complex* out, size_t n) = 0;
};

}  // namespace nesdr
