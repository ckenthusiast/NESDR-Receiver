#include "dsp/signal_gen.hpp"

#include <cmath>
#include <numbers>

namespace nesdr {

namespace {
struct Phasor {
    float c = 1.0f;
    float s = 0.0f;
    float dc = 1.0f;
    float ds = 0.0f;
    int n = 0;

    void set(double phase, double dphi) {
        c = static_cast<float>(std::cos(phase));
        s = static_cast<float>(std::sin(phase));
        dc = static_cast<float>(std::cos(dphi));
        ds = static_cast<float>(std::sin(dphi));
        n = 0;
    }

    void step() {
        const float nc = c * dc - s * ds;
        s = s * dc + c * ds;
        c = nc;
        if ((++n & 1023) == 0) {
            const float mag = std::sqrt(c * c + s * s);
            if (mag > 1.0e-6f) {
                c /= mag;
                s /= mag;
            }
        }
    }
};
}  // namespace

Rng::Rng(uint32_t seed) : state_(seed ? seed : 0xA341316Cu) {}

float Rng::uniform() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return static_cast<float>(state_) / 4294967296.0f;
}

float Rng::signedUniform() {
    return uniform() * 2.0f - 1.0f;
}

Complex Rng::gaussian(float sigma) {
    // Irwin-Hall approximation is cheaper than Box-Muller and adequate for a noise floor.
    const float n = (signedUniform() + signedUniform() + signedUniform()) * 0.57735027f;
    return Complex(n * sigma, (signedUniform() + signedUniform() + signedUniform()) * 0.57735027f * sigma);
}

void addAwgn(Complex* x, size_t n, float sigma, Rng& rng) {
    for (size_t i = 0; i < n; ++i) {
        x[i] += rng.gaussian(sigma);
    }
}

void generateCarrier(Complex* x, size_t n, double fs, double offsetHz, float amp, double& phase) {
    Phasor p;
    p.set(phase, 2.0 * std::numbers::pi * offsetHz / fs);
    for (size_t i = 0; i < n; ++i) {
        x[i] += Complex(amp * p.c, amp * p.s);
        p.step();
    }
    phase += 2.0 * std::numbers::pi * offsetHz / fs * static_cast<double>(n);
}

void generateFm(Complex* x, size_t n, double fs, double offsetHz, double toneHz, double deviationHz,
                float amp, double& carrierPhase, double& tonePhase) {
    const double dTone = 2.0 * std::numbers::pi * toneHz / fs;
    const double dCar = 2.0 * std::numbers::pi * offsetHz / fs;
    const double mod = 2.0 * std::numbers::pi * deviationHz / fs;
    for (size_t i = 0; i < n; ++i) {
        carrierPhase += dCar + mod * std::sin(tonePhase);
        tonePhase += dTone;
        x[i] += Complex(amp * static_cast<float>(std::cos(carrierPhase)),
                        amp * static_cast<float>(std::sin(carrierPhase)));
    }
}

void generateAm(Complex* x, size_t n, double fs, double offsetHz, double toneHz, float depth, float amp,
                double& carrierPhase, double& tonePhase) {
    Phasor car;
    car.set(carrierPhase, 2.0 * std::numbers::pi * offsetHz / fs);
    const double dTone = 2.0 * std::numbers::pi * toneHz / fs;
    for (size_t i = 0; i < n; ++i) {
        const float env = amp * (1.0f + depth * static_cast<float>(std::sin(tonePhase)));
        x[i] += Complex(env * car.c, env * car.s);
        car.step();
        carrierPhase += 2.0 * std::numbers::pi * offsetHz / fs;
        tonePhase += dTone;
    }
}

void generateSsb(Complex* x, size_t n, double fs, double offsetHz, double toneHz, bool usb, float amp,
                 double& phase) {
    const double f = usb ? (offsetHz + toneHz) : (offsetHz - toneHz);
    const double dphi = 2.0 * std::numbers::pi * f / fs;
    Phasor p;
    p.set(phase, dphi);
    for (size_t i = 0; i < n; ++i) {
        x[i] += Complex(amp * p.c, amp * p.s);
        p.step();
    }
    phase += dphi * static_cast<double>(n);
}

void generateCw(Complex* x, size_t n, double fs, double offsetHz, float amp, double& phase, double t0,
                double keyHz) {
    const double dphi = 2.0 * std::numbers::pi * offsetHz / fs;
    Phasor p;
    p.set(phase, dphi);
    for (size_t i = 0; i < n; ++i) {
        const double t = t0 + static_cast<double>(i) / fs;
        const float gate = (std::sin(2.0 * std::numbers::pi * keyHz * t) > 0.0) ? 1.0f : 0.0f;
        x[i] += Complex(amp * gate * p.c, amp * gate * p.s);
        p.step();
    }
    phase += dphi * static_cast<double>(n);
}

}  // namespace nesdr
