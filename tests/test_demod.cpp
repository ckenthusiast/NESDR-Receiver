#include "test_api.hpp"

#include "dsp/demodulator.hpp"
#include "dsp/signal_gen.hpp"

#include <cmath>
#include <numbers>
#include <vector>

static float tonePower(const std::vector<float>& x, double fs, double freq) {
    double re = 0, im = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double ph = 2.0 * std::numbers::pi * freq * static_cast<double>(i) / fs;
        re += x[i] * std::cos(ph);
        im += x[i] * std::sin(ph);
    }
    return static_cast<float>(std::sqrt(re * re + im * im) / x.size());
}

static std::vector<float> runDemod(nesdr::DemodMode mode, float bw, const std::vector<nesdr::Complex>& iq,
                                   double fs, double vfo) {
    using namespace nesdr;
    Demodulator d;
    DemodConfig cfg;
    cfg.mode = mode;
    cfg.bandwidthHz = bw;
    cfg.agc = false;
    cfg.squelchEnabled = false;
    cfg.volume = 1.0f;
    cfg.mute = false;
    d.configure(fs, cfg);
    d.setVfoOffset(vfo);
    std::vector<float> audio(iq.size());
    // Process in chunks to exercise state.
    std::vector<float> all;
    size_t off = 0;
    while (off < iq.size()) {
        const size_t n = std::min<size_t>(4096, iq.size() - off);
        const size_t na = d.process(iq.data() + off, n, audio.data(), audio.size());
        all.insert(all.end(), audio.begin(), audio.begin() + static_cast<std::ptrdiff_t>(na));
        off += n;
    }
    return all;
}

void test_demod() {
    using namespace nesdr;
    const double fs = 240000.0;
    const size_t n = 240000;  // 1 second
    const double vfo = 20000.0;
    const double tone = 1000.0;

    {
        std::vector<Complex> iq(n, Complex(0, 0));
        double cp = 0, tp = 0;
        generateFm(iq.data(), n, fs, vfo, tone, 75000.0, 0.6f, cp, tp);
        auto audio = runDemod(DemodMode::WFM, 150000.0f, iq, fs, vfo);
        check(audio.size() > 20000, "WFM produces audio");
        if (audio.size() > 10000) {
            std::vector<float> tail(audio.end() - 8000, audio.end());
            const float p = tonePower(tail, 48000.0, tone);
            const float p2 = tonePower(tail, 48000.0, 2500.0);
            check(p > p2 * 2.0f, "WFM recovers 1 kHz tone");
        }
    }
    {
        std::vector<Complex> iq(n, Complex(0, 0));
        double cp = 0, tp = 0;
        generateFm(iq.data(), n, fs, vfo, tone, 2500.0, 0.6f, cp, tp);
        auto audio = runDemod(DemodMode::NFM, 12500.0f, iq, fs, vfo);
        check(audio.size() > 20000, "NFM produces audio");
        if (audio.size() > 10000) {
            std::vector<float> tail(audio.end() - 8000, audio.end());
            check(tonePower(tail, 48000.0, tone) > tonePower(tail, 48000.0, 3000.0) * 1.5f,
                  "NFM recovers 1 kHz tone");
        }
    }
    {
        std::vector<Complex> iq(n, Complex(0, 0));
        double cp = 0, tp = 0;
        generateAm(iq.data(), n, fs, vfo, tone, 0.8f, 0.5f, cp, tp);
        auto audio = runDemod(DemodMode::AM, 10000.0f, iq, fs, vfo);
        check(audio.size() > 20000, "AM produces audio");
        if (audio.size() > 10000) {
            std::vector<float> tail(audio.end() - 8000, audio.end());
            check(tonePower(tail, 48000.0, tone) > tonePower(tail, 48000.0, 3000.0) * 1.5f,
                  "AM recovers 1 kHz tone");
        }
    }
    {
        std::vector<Complex> iq(n, Complex(0, 0));
        double ph = 0;
        generateSsb(iq.data(), n, fs, vfo, tone, true, 0.5f, ph);
        auto audio = runDemod(DemodMode::USB, 2700.0f, iq, fs, vfo);
        check(audio.size() > 20000, "USB produces audio");
        if (audio.size() > 10000) {
            std::vector<float> tail(audio.end() - 8000, audio.end());
            check(tonePower(tail, 48000.0, tone) > tonePower(tail, 48000.0, 400.0) * 1.3f,
                  "USB recovers 1 kHz tone");
        }
    }
    {
        std::vector<Complex> iq(n, Complex(0, 0));
        double ph = 0;
        generateSsb(iq.data(), n, fs, vfo, tone, false, 0.5f, ph);
        auto audio = runDemod(DemodMode::LSB, 2700.0f, iq, fs, vfo);
        check(audio.size() > 20000, "LSB produces audio");
        if (audio.size() > 10000) {
            std::vector<float> tail(audio.end() - 8000, audio.end());
            check(tonePower(tail, 48000.0, tone) > tonePower(tail, 48000.0, 400.0) * 1.3f,
                  "LSB recovers 1 kHz tone");
        }
    }
    {
        std::vector<Complex> iq(n, Complex(0, 0));
        double ph = 0;
        generateCarrier(iq.data(), n, fs, vfo, 0.5f, ph);
        auto audio = runDemod(DemodMode::CW, 500.0f, iq, fs, vfo);
        check(audio.size() > 20000, "CW produces audio");
        if (audio.size() > 10000) {
            std::vector<float> tail(audio.end() - 8000, audio.end());
            check(tonePower(tail, 48000.0, 700.0) > tonePower(tail, 48000.0, 2000.0) * 1.3f,
                  "CW produces BFO beat note");
        }
    }
}
