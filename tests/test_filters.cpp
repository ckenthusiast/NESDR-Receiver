#include "test_api.hpp"

#include "dsp/filters.hpp"

#include <cmath>
#include <numbers>
#include <vector>

void test_filters() {
    using namespace nesdr;
    auto taps = designLowpass(63, 0.1f);
    check(taps.size() == 63, "lowpass tap count");
    float sum = 0;
    for (float t : taps) sum += t;
    checkNear(sum, 1.0, 1e-4, "lowpass DC gain");

    FirFilter fir;
    fir.setTaps(taps);
    // DC should pass
    float y = 0;
    for (int i = 0; i < 200; ++i) {
        y = fir.process(1.0f);
    }
    checkNear(y, 1.0, 0.02, "FIR passes DC");

    fir.reset();
    // Nyquist-ish alternating sequence should be attenuated
    float acc = 0;
    for (int i = 0; i < 400; ++i) {
        const float x = (i & 1) ? 1.0f : -1.0f;
        const float o = fir.process(x);
        if (i > 80) acc += o * o;
    }
    check(std::sqrt(acc / 320.0f) < 0.2f, "FIR attenuates Nyquist");

    ComplexDecimator dec;
    dec.configure(4, 0.1f, 63);
    std::vector<Complex> in(400, Complex(1, 0));
    std::vector<Complex> out(400);
    const size_t n = dec.process(in.data(), in.size(), out.data());
    check(n == 100, "decimator output count");
    check(std::abs(out[90]) > 0.8f, "decimator passes DC");

    Nco nco;
    nco.setFrequency(1000.0, 48000.0);
    Complex x(1, 0);
    Complex mixed = nco.mix(x);
    check(std::abs(std::abs(mixed) - 1.0f) < 1e-5f, "NCO preserves magnitude");

    DcBlocker dc;
    float last = 0;
    for (int i = 0; i < 2000; ++i) {
        last = dc.process(0.5f);
    }
    check(std::abs(last) < 0.05f, "DC blocker removes constant");

    FractionalResampler rs;
    rs.configure(48000, 48000);
    std::vector<float> rin(100, 0.25f), rout(200);
    const size_t nr = rs.process(rin.data(), rin.size(), rout.data(), rout.size());
    check(nr > 90, "unity resampler produces samples");

    Deemphasis de;
    de.configure(48000, 75e-6);
    float d = 0;
    for (int i = 0; i < 100; ++i) d = de.process(1.0f);
    check(d > 0.9f, "deemphasis settles toward DC");
}
