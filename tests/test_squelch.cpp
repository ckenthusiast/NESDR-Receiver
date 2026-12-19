#include "test_api.hpp"

#include "dsp/demodulator.hpp"
#include "dsp/filters.hpp"
#include "dsp/signal_gen.hpp"

#include <vector>

void test_squelch() {
    using namespace nesdr;
    Squelch sq;
    sq.configure(48000);
    sq.setEnabled(true);
    sq.setThresholdDb(-40.0f);
    check(!sq.update(-80.0f), "squelch closed on weak signal");
    float buf[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    sq.apply(buf, 8);
    check(buf[0] == 0.0f, "squelch mutes audio");
    check(sq.update(-10.0f), "squelch opens on strong signal");
    buf[0] = 0.5f;
    sq.apply(buf, 1);
    check(buf[0] == 0.5f, "open squelch passes audio");

    Demodulator d;
    DemodConfig cfg;
    cfg.mode = DemodMode::AM;
    cfg.bandwidthHz = 10000;
    cfg.squelchEnabled = true;
    cfg.squelchDb = -20.0f;
    cfg.agc = false;
    cfg.volume = 1.0f;
    d.configure(240000.0, cfg);
    d.setVfoOffset(0.0);

    std::vector<Complex> noise(48000);
    Rng rng(1);
    for (auto& x : noise) x = rng.gaussian(0.001f);
    std::vector<float> audio(48000);
    d.process(noise.data(), noise.size(), audio.data(), audio.size());
    check(!d.squelchOpen() || d.signalDb() < -20.0f, "demod squelch closed on noise");

    std::vector<Complex> sig(48000, Complex(0, 0));
    double cp = 0, tp = 0;
    generateAm(sig.data(), sig.size(), 240000.0, 0.0, 1000.0, 0.8f, 0.6f, cp, tp);
    for (int i = 0; i < 6; ++i) {
        d.process(sig.data(), sig.size(), audio.data(), audio.size());
    }
    check(d.signalDb() > -20.0f, "strong AM raises signal meter");
    check(d.squelchOpen(), "demod squelch opens on strong AM");
}
