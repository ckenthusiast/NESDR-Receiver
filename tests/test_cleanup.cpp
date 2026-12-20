#include "test_api.hpp"

#include "dsp/cleanup.hpp"
#include "dsp/filters.hpp"

#include <cmath>
#include <vector>

static float tonePower(const std::vector<float>& x, double fs, double hz) {
    double re = 0.0;
    double im = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double ph = 2.0 * 3.141592653589793 * hz * static_cast<double>(i) / fs;
        re += x[i] * std::cos(ph);
        im += x[i] * std::sin(ph);
    }
    return static_cast<float>((re * re + im * im) / static_cast<double>(x.size() * x.size()));
}

void test_cleanup() {
    using namespace nesdr;

    check(adaptiveIfBandwidth(DemodMode::WFM, 30.0f, false, 150000.0f) == 200000.0f, "strong WFM keeps a wide IF");
    check(adaptiveIfBandwidth(DemodMode::WFM, 8.0f, false, 150000.0f) == 110000.0f, "weak WFM narrows the IF");
    check(adaptiveIfBandwidth(DemodMode::NFM, 6.0f, false, 12500.0f) == 8000.0f, "weak NFM narrows the IF");
    check(adaptiveIfBandwidth(DemodMode::AM, 6.0f, true, 10000.0f) == 6000.0f, "weak AM narrows the IF");
    check(adaptiveIfBandwidth(DemodMode::WFM, 20.0f, true, 150000.0f) <= 150000.0f, "adjacent splash narrows WFM");

    const double fs = 48000.0;
    std::vector<float> low(4096), high(4096), mixed(4096);
    for (size_t i = 0; i < low.size(); ++i) {
        const double t = static_cast<double>(i) / fs;
        low[i] = static_cast<float>(std::sin(2.0 * 3.141592653589793 * 1000.0 * t));
        high[i] = static_cast<float>(std::sin(2.0 * 3.141592653589793 * 19000.0 * t));
        mixed[i] = 0.6f * low[i] + 0.6f * high[i];
    }
    FirFilter lpf;
    lpf.setTaps(designLowpass(127, 15000.0f / 480000.0f));
    std::vector<float> filtered(mixed.size());
    // The live WFM path runs this low-pass at the IF rate. Scale the test to 48 kHz
    // by checking the same design idea: a 15 kHz cutoff must pass 1 kHz and reject 19 kHz.
    FirFilter audioLpf;
    audioLpf.setTaps(designLowpass(127, 15000.0f / static_cast<float>(fs)));
    audioLpf.process(mixed.data(), filtered.data(), filtered.size());
    const float p1 = tonePower(filtered, fs, 1000.0);
    const float p19 = tonePower(filtered, fs, 19000.0);
    check(p1 > p19 * 8.0f, "15 kHz WFM low-pass rejects the 19 kHz pilot");

    auto deemphRatio = [&](double tau, double hz) {
        Deemphasis de;
        de.configure(fs, tau);
        std::vector<float> x(4096);
        for (size_t i = 0; i < x.size(); ++i) {
            x[i] = static_cast<float>(std::sin(2.0 * 3.141592653589793 * hz * static_cast<double>(i) / fs));
        }
        const float before = tonePower(x, fs, hz);
        for (float& s : x) s = de.process(s);
        // Skip the filter transient.
        std::vector<float> tail(x.begin() + 512, x.end());
        return tonePower(tail, fs, hz) / std::max(before, 1.0e-12f);
    };
    check(deemphRatio(50.0e-6, 6000.0) < deemphRatio(50.0e-6, 400.0) * 0.7, "50 us de-emphasis rolls off treble");
    check(deemphRatio(75.0e-6, 6000.0) < deemphRatio(50.0e-6, 6000.0), "75 us de-emphasis is stronger than 50 us");

    AdaptiveHiCut cut;
    cut.configure(fs);
    cut.setCutoff(adaptiveHiCutHz(8.0f, DemodMode::WFM));
    check(cut.cutoff() < 9000.0f, "weak FM lowers the adaptive hi-cut");
    std::vector<float> hiss = high;
    for (float& s : hiss) s = cut.process(s);
    check(tonePower(hiss, fs, 19000.0) < tonePower(high, fs, 19000.0) * 0.5f, "adaptive hi-cut reduces HF hiss");

    IqNoiseBlanker nb;
    nb.reset();
    std::vector<Complex> iq(512, Complex(0.08f, 0.02f));
    iq[200] = Complex(1.2f, 0.0f);
    iq[201] = Complex(-1.1f, 0.1f);
    nb.process(iq.data(), iq.size());
    check(std::abs(iq[200]) < 0.4f && std::abs(iq[201]) < 0.4f, "impulse noise blanker suppresses IQ spikes");

    std::vector<float> noisy(16384);
    uint32_t rng = 0xC0FFEEu;
    for (size_t i = 0; i < noisy.size(); ++i) {
        rng = rng * 1664525u + 1013904223u;
        const float noise = (static_cast<float>(rng >> 8) / 16777215.0f - 0.5f) * 0.20f;
        const float tone = 0.22f * static_cast<float>(std::sin(2.0 * 3.141592653589793 * 1000.0 * i / fs));
        noisy[i] = tone + noise;
    }
    auto snrOf = [&](const std::vector<float>& x) {
        double re = 0.0, im = 0.0, total = 0.0;
        for (size_t i = 0; i < x.size(); ++i) {
            const double ph = 2.0 * 3.141592653589793 * 1000.0 * static_cast<double>(i) / fs;
            re += x[i] * std::cos(ph);
            im += x[i] * std::sin(ph);
            total += static_cast<double>(x[i]) * x[i];
        }
        const double toneRms = std::sqrt(re * re + im * im) / static_cast<double>(x.size()) * std::sqrt(2.0);
        const double totalRms = std::sqrt(total / static_cast<double>(x.size()));
        const double noise = std::max(1.0e-9, totalRms * totalRms - toneRms * toneRms);
        return static_cast<float>(10.0 * std::log10((toneRms * toneRms) / noise));
    };
    const float before = snrOf(noisy);
    AudioNoiseReducer nr;
    nr.configure(fs);
    nr.setMode(NrMode::Strong);
    nr.process(noisy.data(), noisy.size(), 8.0f);
    std::vector<float> settled(noisy.begin() + 4096, noisy.end());
    check(snrOf(settled) > before + 1.0f, "audio noise reduction improves tone SNR");

    SoftSquelch sql;
    sql.configure(fs);
    sql.setThresholdDb(-40.0f);
    sql.reset();
    sql.update(-10.0f);
    std::vector<float> openBuf(static_cast<size_t>(fs * 0.05), 1.0f);
    sql.apply(openBuf.data(), openBuf.size());
    const size_t at5 = static_cast<size_t>(fs * 0.005);
    const size_t at40 = static_cast<size_t>(fs * 0.040);
    check(openBuf[at5] > 0.05f && openBuf[at5] < 0.95f, "soft squelch is mid-fade at 5 ms");
    check(openBuf[at40] > 0.95f, "soft squelch fade completes within 40 ms");

    check(clipGuardGainDb(40.0f, 0.05f, -10.0f, 0.0f, 49.6f) < 40.0f, "clip-guard steps gain down on ADC clipping");
    check(clipGuardGainDb(20.0f, 0.0f, -40.0f, 0.0f, 49.6f) > 20.0f, "clip-guard steps gain up when weak with headroom");
}
