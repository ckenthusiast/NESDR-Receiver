#include "test_api.hpp"

#include "dsp/demodulator.hpp"
#include "dsp/spectrum.hpp"
#include "scanner/autotune.hpp"
#include "sdr/simulated_source.hpp"

#include <cmath>
#include <vector>

void test_simulated() {
    using namespace nesdr;
    SimulatedSource sim;
    sim.setRealtime(false);
    sim.setNoiseSigma(0.01f);
    check(sim.open(), "simulated source opens");
    sim.setCenterFrequency(100.0e6);
    sim.setSampleRate(2.4e6);

    std::vector<Complex> iq(16384 * 4);
    check(sim.read(iq.data(), iq.size()) == iq.size(), "simulated source read");

    float energy = 0;
    for (const auto& x : iq) energy += std::norm(x);
    check(energy > 1.0f, "simulated source produces energy");

    SpectrumAnalyzer spec;
    SpectrumConfig cfg;
    cfg.fftSize = 4096;
    cfg.averaging = 0.2f;
    spec.configure(cfg, sim.sampleRate(), sim.centerFrequency());
    spec.push(iq.data(), iq.size());
    auto frame = spec.snapshot();
    auto peak = Autotune::findPeak(frame, 100.2e6, 80000.0, false, 15000.0);
    check(peak.found, "simulated WFM peak visible near 100.2 MHz");
    checkNear(peak.frequencyHz, 100.2e6, 8000.0, "simulated WFM peak frequency");

    Demodulator demod;
    DemodConfig dc;
    dc.mode = DemodMode::WFM;
    dc.bandwidthHz = 150000;
    dc.agc = true;
    dc.squelchEnabled = false;
    dc.volume = 1.0f;
    demod.configure(sim.sampleRate(), dc);
    demod.setVfoOffset(100.2e6 - sim.centerFrequency());
    std::vector<float> audio(iq.size());
    size_t na = 0;
    for (int i = 0; i < 4; ++i) {
        na = demod.process(iq.data(), iq.size(), audio.data(), audio.size());
    }
    check(na > 100, "simulated WFM demodulates to audio");
    check(demod.signalDb() > -50.0f, "simulated WFM raises S-meter");

    sim.setCenterFrequency(10.0e6);
    sim.setDirectSampling(DirectSampling::QBranch);
    std::vector<Complex> hf(8192);
    sim.read(hf.data(), hf.size());
    float hfEnergy = 0;
    for (const auto& x : hf) hfEnergy += std::norm(x);
    check(hfEnergy > 0.1f, "HF simulated source produces energy");
    sim.close();
}
