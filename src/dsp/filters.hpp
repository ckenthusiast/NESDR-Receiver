#pragma once

#include "util/types.hpp"

#include <vector>

namespace nesdr {

std::vector<float> designLowpass(int taps, float cutoffNorm);
std::vector<Complex> designComplexBandpass(int taps, float centerNorm, float cutoffNorm);

class FirFilter {
public:
    void setTaps(const std::vector<float>& taps);
    void reset();
    float process(float x);
    void process(const float* in, float* out, size_t n);

private:
    std::vector<float> taps_;
    std::vector<float> hist_;
    size_t pos_ = 0;
};

class ComplexFirFilter {
public:
    void setTapsReal(const std::vector<float>& taps);
    void setTapsComplex(const std::vector<Complex>& taps);
    void reset();
    void push(Complex x);
    Complex compute() const;
    Complex process(Complex x);
    void process(const Complex* in, Complex* out, size_t n);

private:
    std::vector<Complex> taps_;
    std::vector<Complex> hist_;
    size_t pos_ = 0;
};

class ComplexDecimator {
public:
    void configure(int factor, float cutoffNorm, int taps = 63);
    void reset();
    // Returns number of output samples written.
    size_t process(const Complex* in, size_t n, Complex* out);
    int factor() const { return factor_; }

private:
    int factor_ = 1;
    int phase_ = 0;
    ComplexFirFilter fir_;
};

class RealDecimator {
public:
    void configure(int factor, float cutoffNorm, int taps = 63);
    void reset();
    size_t process(const float* in, size_t n, float* out);
    int factor() const { return factor_; }

private:
    int factor_ = 1;
    int phase_ = 0;
    FirFilter fir_;
};

class DcBlocker {
public:
    void reset();
    float process(float x, float r = 0.995f);

private:
    float x1_ = 0.0f;
    float y1_ = 0.0f;
};

class Nco {
public:
    void setFrequency(double freqHz, double sampleRate);
    void reset();
    Complex mix(Complex x);
    void mix(Complex* data, size_t n);

private:
    double phase_ = 0.0;
    double dphase_ = 0.0;
};

class FractionalResampler {
public:
    void configure(double inRate, double outRate);
    void reset();
    size_t process(const float* in, size_t n, float* out, size_t outCap);

private:
    double step_ = 1.0;
    double pos_ = 0.0;
    float prev_ = 0.0f;
    bool havePrev_ = false;
};

class Deemphasis {
public:
    void configure(double sampleRate, double tauSeconds);
    void reset();
    float process(float x);

private:
    float alpha_ = 1.0f;
    float y_ = 0.0f;
};

class AudioAgc {
public:
    void configure(double sampleRate);
    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }
    void setSpeed(float speed);
    void reset();
    float process(float x);

private:
    bool enabled_ = true;
    float env_ = 0.1f;
    float gain_ = 1.0f;
    float attack_ = 0.01f;
    float release_ = 0.001f;
    float target_ = 0.25f;
    float speed_ = 0.5f;
    double sampleRate_ = 48000.0;
};

class Squelch {
public:
    void configure(double sampleRate);
    void setThresholdDb(float db) { thresholdDb_ = db; }
    float thresholdDb() const { return thresholdDb_; }
    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }
    void reset();
    // Returns true if audio should pass. Updates hang.
    bool update(float signalDb);
    bool open() const { return open_; }
    void apply(float* audio, size_t n);

private:
    bool enabled_ = true;
    bool open_ = true;
    float thresholdDb_ = -60.0f;
    int hangSamples_ = 0;
    int hangLeft_ = 0;
    double sampleRate_ = 48000.0;
};

float powerDb(const Complex* x, size_t n);
float magDb(float mag);

}  // namespace nesdr
