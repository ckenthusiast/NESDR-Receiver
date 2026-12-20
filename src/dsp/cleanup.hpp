#pragma once

#include "dsp/filters.hpp"
#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

enum class NrMode { Off, Auto, Light, Medium, Strong };

struct CleanConfig {
    bool autoClean = false;
    bool noiseBlanker = true;
    bool adaptiveIf = true;
    bool mpxLowpass = true;
    bool adaptiveHiCut = true;
    bool softSquelch = true;
    bool autoAfc = true;
    bool clipGuard = true;
    NrMode nr = NrMode::Auto;
    float manualHiCutHz = 15000.0f;
    float manualIfHz = 0.0f;
};

struct CleanStatus {
    float ifHz = 150000.0f;
    float hiCutHz = 15000.0f;
    NrMode nr = NrMode::Auto;
    bool blanker = true;
    bool softSquelch = true;
    std::string badge;
};

float adaptiveIfBandwidth(DemodMode mode, float snrDb, bool adjacentSplash, float nominalHz);
float adaptiveHiCutHz(float snrDb, DemodMode mode);
float clipGuardGainDb(float gainDb, float clipFraction, float signalDb, float minDb, float maxDb);

class IqNoiseBlanker {
public:
    void reset();
    void process(Complex* iq, size_t n);

private:
    float avg_ = 0.05f;
    Complex last_{0.0f, 0.0f};
};

class AdaptiveHiCut {
public:
    void configure(double sampleRate);
    void setCutoff(float hz);
    void reset();
    float process(float x);
    float cutoff() const { return cutoffHz_; }

private:
    double sampleRate_ = 48000.0;
    float cutoffHz_ = 15000.0f;
    float alpha_ = 0.0f;
    float y_ = 0.0f;
};

class AudioNoiseReducer {
public:
    void configure(double sampleRate);
    void setMode(NrMode mode) { mode_ = mode; }
    NrMode mode() const { return mode_; }
    void reset();
    void process(float* audio, size_t n, float snrDb);

private:
    void processHop();

    NrMode mode_ = NrMode::Auto;
    float snrDb_ = 20.0f;
    std::vector<float> pending_;
    std::vector<float> ola_;
    std::vector<float> noise_;
    std::vector<float> window_;
    std::vector<float> ready_;
    int hopFill_ = 0;
};

class SoftSquelch {
public:
    void configure(double sampleRate);
    void setEnabled(bool on) { enabled_ = on; }
    void setThresholdDb(float db) { thresholdDb_ = db; }
    void reset();
    void update(float signalDb);
    void apply(float* audio, size_t n);
    bool open() const { return open_; }
    float gain() const { return gain_; }

private:
    bool enabled_ = true;
    bool open_ = true;
    float thresholdDb_ = -55.0f;
    float gain_ = 1.0f;
    float target_ = 1.0f;
    float step_ = 0.001f;
    int hang_ = 0;
    int hangLeft_ = 0;
};

std::string cleanBadge(const CleanStatus& st);
const char* nrModeName(NrMode mode);

}  // namespace nesdr
