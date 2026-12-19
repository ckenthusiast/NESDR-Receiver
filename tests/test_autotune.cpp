#include "test_api.hpp"

#include "dsp/signal_gen.hpp"
#include "dsp/spectrum.hpp"
#include "scanner/autotune.hpp"

#include <cmath>
#include <vector>

void test_autotune() {
    using namespace nesdr;
    const double fs = 240000.0;
    const double center = 100.0e6;
    SpectrumAnalyzer spec;
    SpectrumConfig cfg;
    cfg.fftSize = 2048;
    cfg.averaging = 0.0f;
    cfg.peakHold = false;
    spec.configure(cfg, fs, center);

    std::vector<Complex> iq(2048 * 8, Complex(0, 0));
    double ph = 0;
    const double toneHz = center + 30000.0;
    generateCarrier(iq.data(), iq.size(), fs, 30000.0, 0.7f, ph);
    Rng rng(7);
    addAwgn(iq.data(), iq.size(), 0.01f, rng);
    spec.push(iq.data(), iq.size());
    auto frame = spec.snapshot();
    check(!frame.db.empty(), "spectrum frame available");

    auto peak = Autotune::findPeak(frame, center, 80000.0, true);
    check(peak.found, "autotune finds a peak");
    checkNear(peak.frequencyHz, toneHz, 400.0, "autotune peak frequency");

    auto near = Autotune::findPeak(frame, toneHz - 2000.0, 10000.0, false);
    check(near.found, "near-VFO peak found");
    checkNear(near.frequencyHz, toneHz, 500.0, "near-VFO peak frequency");

    const double adj = Autotune::afcAdjust(frame, toneHz - 1500.0, 8000.0, 1.0);
    check(adj > 500.0, "AFC correction points toward carrier");
}
