#pragma once

#include "util/types.hpp"

#include <cstdint>
#include <vector>

namespace nesdr {

class Rng {
public:
    explicit Rng(uint32_t seed = 0xC0FFEEu);
    float uniform();          // [0, 1)
    float signedUniform();    // [-1, 1)
    Complex gaussian(float sigma);

private:
    uint32_t state_;
};

void addAwgn(Complex* x, size_t n, float sigma, Rng& rng);
void generateCarrier(Complex* x, size_t n, double fs, double offsetHz, float amp, double& phase);
void generateFm(Complex* x, size_t n, double fs, double offsetHz, double toneHz, double deviationHz,
                float amp, double& carrierPhase, double& tonePhase);
void generateAm(Complex* x, size_t n, double fs, double offsetHz, double toneHz, float depth, float amp,
                double& carrierPhase, double& tonePhase);
void generateSsb(Complex* x, size_t n, double fs, double offsetHz, double toneHz, bool usb, float amp,
                 double& phase);
void generateCw(Complex* x, size_t n, double fs, double offsetHz, float amp, double& phase, double t0,
                double keyHz);

}  // namespace nesdr
