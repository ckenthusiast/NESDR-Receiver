#pragma once

#include "util/types.hpp"

#include <vector>

namespace nesdr {

class Fft {
public:
    explicit Fft(int n);

    int size() const { return n_; }

    // In-place radix-2 complex FFT. inverse=false is forward.
    void transform(std::vector<Complex>& data, bool inverse = false) const;
    void forward(const Complex* in, Complex* out) const;
    void inverse(const Complex* in, Complex* out) const;

    static bool isPowerOfTwo(int n);
    static int nextPowerOfTwo(int n);
    static void fftShift(std::vector<float>& v);
    static void fftShift(float* data, int n);

private:
    int n_ = 0;
    std::vector<int> rev_;
    std::vector<Complex> twiddle_;
};

void hannWindow(std::vector<float>& w);
void applyWindow(Complex* data, const float* window, int n);

}  // namespace nesdr
