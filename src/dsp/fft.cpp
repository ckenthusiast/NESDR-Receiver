#include "dsp/fft.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace nesdr {

bool Fft::isPowerOfTwo(int n) {
    return n > 0 && (n & (n - 1)) == 0;
}

int Fft::nextPowerOfTwo(int n) {
    int p = 1;
    while (p < n) {
        p <<= 1;
    }
    return p;
}

Fft::Fft(int n) : n_(n) {
    if (!isPowerOfTwo(n) || n < 2) {
        throw std::invalid_argument("FFT size must be a power of two >= 2");
    }
    rev_.resize(static_cast<size_t>(n));
    int bits = 0;
    while ((1 << bits) < n) {
        ++bits;
    }
    for (int i = 0; i < n; ++i) {
        int x = i;
        int y = 0;
        for (int b = 0; b < bits; ++b) {
            y = (y << 1) | (x & 1);
            x >>= 1;
        }
        rev_[static_cast<size_t>(i)] = y;
    }
    twiddle_.resize(static_cast<size_t>(n / 2));
    for (int i = 0; i < n / 2; ++i) {
        const float ang = -2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(n);
        twiddle_[static_cast<size_t>(i)] = Complex(std::cos(ang), std::sin(ang));
    }
}

void Fft::transform(std::vector<Complex>& data, bool inverse) const {
    if (static_cast<int>(data.size()) != n_) {
        throw std::invalid_argument("FFT buffer size mismatch");
    }
    for (int i = 0; i < n_; ++i) {
        const int j = rev_[static_cast<size_t>(i)];
        if (i < j) {
            std::swap(data[static_cast<size_t>(i)], data[static_cast<size_t>(j)]);
        }
    }
    for (int len = 2; len <= n_; len <<= 1) {
        const int half = len / 2;
        const int step = n_ / len;
        for (int i = 0; i < n_; i += len) {
            for (int j = 0; j < half; ++j) {
                Complex w = twiddle_[static_cast<size_t>(j * step)];
                if (inverse) {
                    w = std::conj(w);
                }
                const Complex u = data[static_cast<size_t>(i + j)];
                const Complex v = data[static_cast<size_t>(i + j + half)] * w;
                data[static_cast<size_t>(i + j)] = u + v;
                data[static_cast<size_t>(i + j + half)] = u - v;
            }
        }
    }
    if (inverse) {
        const float scale = 1.0f / static_cast<float>(n_);
        for (auto& x : data) {
            x *= scale;
        }
    }
}

void Fft::forward(const Complex* in, Complex* out) const {
    std::vector<Complex> buf(in, in + n_);
    transform(buf, false);
    std::copy(buf.begin(), buf.end(), out);
}

void Fft::inverse(const Complex* in, Complex* out) const {
    std::vector<Complex> buf(in, in + n_);
    transform(buf, true);
    std::copy(buf.begin(), buf.end(), out);
}

void Fft::fftShift(std::vector<float>& v) {
    if (!v.empty()) {
        fftShift(v.data(), static_cast<int>(v.size()));
    }
}

void Fft::fftShift(float* data, int n) {
    const int half = n / 2;
    for (int i = 0; i < half; ++i) {
        std::swap(data[i], data[i + half]);
    }
}

void hannWindow(std::vector<float>& w) {
    const int n = static_cast<int>(w.size());
    if (n <= 1) {
        std::fill(w.begin(), w.end(), 1.0f);
        return;
    }
    for (int i = 0; i < n; ++i) {
        w[static_cast<size_t>(i)] =
            0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) /
                                    static_cast<float>(n - 1)));
    }
}

void applyWindow(Complex* data, const float* window, int n) {
    for (int i = 0; i < n; ++i) {
        data[i] *= window[i];
    }
}

}  // namespace nesdr
