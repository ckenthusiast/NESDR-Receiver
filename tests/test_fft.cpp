#include "test_api.hpp"

#include "dsp/fft.hpp"

#include <cmath>
#include <numbers>
#include <vector>

void test_fft() {
    using namespace nesdr;
    check(Fft::isPowerOfTwo(1024), "1024 is power of two");
    check(!Fft::isPowerOfTwo(1000), "1000 is not power of two");
    check(Fft::nextPowerOfTwo(1000) == 1024, "next power of two");

    const int n = 1024;
    Fft fft(n);
    std::vector<Complex> in(static_cast<size_t>(n), Complex(0, 0));
    const int bin = 64;
    for (int i = 0; i < n; ++i) {
        const float ph = 2.0f * std::numbers::pi_v<float> * bin * i / n;
        in[static_cast<size_t>(i)] = Complex(std::cos(ph), std::sin(ph));
    }
    std::vector<Complex> out(static_cast<size_t>(n));
    fft.forward(in.data(), out.data());

    int peak = 0;
    float peakMag = 0;
    for (int i = 0; i < n; ++i) {
        const float m = std::abs(out[static_cast<size_t>(i)]);
        if (m > peakMag) {
            peakMag = m;
            peak = i;
        }
    }
    check(peak == bin, "FFT peak bin for complex tone");
    check(peakMag > 0.9f * n, "FFT peak magnitude");

    std::vector<Complex> back(static_cast<size_t>(n));
    fft.inverse(out.data(), back.data());
    float err = 0;
    for (int i = 0; i < n; ++i) {
        err += std::abs(back[static_cast<size_t>(i)] - in[static_cast<size_t>(i)]);
    }
    check(err / n < 1e-4f, "FFT inverse reconstructs input");

    std::vector<float> w(256);
    hannWindow(w);
    checkNear(w.front(), 0.0, 1e-6, "Hann window starts at 0");
    check(w[128] > 0.99f, "Hann window peak near 1");
}
