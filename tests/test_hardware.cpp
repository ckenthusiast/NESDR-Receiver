#include "test_api.hpp"

#include "app/radio_engine.hpp"
#include "dab/dab_engine.hpp"
#include "radio/band_plan.hpp"

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

void test_hardware() {
    using namespace nesdr;

    RadioEngine radio;
    radio.setSourceKind(SourceKind::Simulated);
    check(radio.start(), "simulated radio starts");
    check(!radio.hardwareConnected(), "simulated start leaves hardware disconnected");
    radio.stop();
    check(!radio.hardwareConnected(), "stopping a simulated radio leaves hardware disconnected");

    check(radio.start(), "simulated radio restarts");
    radio.setSourceKind(SourceKind::RtlSdr, 0);
    if (radio.devices().rtlDeviceCount() <= 0) {
        check(!radio.hardwareConnected(), "failed RTL open leaves hardware disconnected");
        radio.setSourceKind(SourceKind::Simulated);
        if (!radio.running()) check(radio.start(), "simulated radio recovers after a missing dongle");
    } else {
        check(radio.running() && radio.sourceKind() == SourceKind::RtlSdr,
              "manual RTL selection opens the dongle");
        check(radio.hardwareConnected(), "manual RTL selection marks hardware connected");
        DabEngine live;
        live.attach(&radio);
        check(live.enter(), "DAB starts on a manually selected dongle");
        check(!live.simulated(), "manual RTL selection leaves Simulated DAB");
        live.leave();
        radio.noteManualSource(SourceKind::Simulated);
        check(radio.preferSimulated(), "choosing Simulated while the dongle is live sticks");
        radio.setSourceKind(SourceKind::Simulated);
        check(!radio.hardwareConnected(), "leaving RTL clears hardware connected");
        check(radio.pollHotplug() == RadioEngine::HotplugAction::None,
              "manual Simulated choice is not overridden by hot-plug");
        radio.setPreferSimulated(false);
    }

    check(radio.sourceKind() == SourceKind::Simulated, "hot-plug tests begin on Simulated SDR");
    radio.setPreferSimulated(true);
    check(radio.pollHotplug() == RadioEngine::HotplugAction::None,
          "hot-plug stays idle while Simulated was chosen explicitly");
    check(radio.sourceKind() == SourceKind::Simulated, "explicit Simulated choice keeps the simulated source");
    radio.setPreferSimulated(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));

    const auto before = radio.pollHotplug();
    if (radio.devices().rtlDeviceCount() <= 0) {
        check(before == RadioEngine::HotplugAction::None, "hot-plug finds no dongle when none is plugged in");
        check(radio.sourceKind() == SourceKind::Simulated, "missing dongle leaves Simulated SDR selected");
        check(!radio.hardwareConnected(), "missing dongle leaves hardware disconnected");
    } else if (before == RadioEngine::HotplugAction::Connected) {
        check(radio.hardwareConnected(), "hot-plug marks the newly opened dongle connected");
        check(radio.sourceKind() == SourceKind::RtlSdr, "hot-plug switches the source to RTL-SDR");
        radio.notifyRtlLost();
        check(radio.pollHotplug() == RadioEngine::HotplugAction::Disconnected,
              "unplug recovery falls back from RTL-SDR");
        check(radio.sourceKind() == SourceKind::Simulated, "unplug recovery selects Simulated SDR");
        check(!radio.hardwareConnected(), "unplug recovery clears hardware connected");
        check(radio.lastError() == "NESDR disconnected — fell back to Simulated SDR",
              "unplug recovery publishes the disconnect status");
        check(!radio.preferSimulated(), "unplug recovery still allows a later automatic reconnect");
    }

    const auto dropped = radio.fallbackFromRtl("NESDR disconnected — fell back to Simulated SDR");
    check(dropped == RadioEngine::HotplugAction::Disconnected, "disconnect fallback reports Disconnected");
    check(radio.sourceKind() == SourceKind::Simulated, "disconnect fallback runs Simulated SDR");
    check(radio.running(), "disconnect fallback keeps the receiver running");
    check(!radio.hardwareConnected(), "disconnect fallback clears hardware connected");
    check(radio.lastError() == "NESDR disconnected — fell back to Simulated SDR",
          "disconnect fallback keeps the status message");

    if (const BandPlan* fm = findBandPlan("eu-fm")) {
        radio.applyBand(*fm);
        check(!radio.demod().squelchEnabled, "FM broadcast turns squelch off");
    }
    if (const BandPlan* air = findBandPlan("eu-air")) {
        radio.applyBand(*air);
        check(radio.demod().squelchEnabled, "airband keeps squelch on");
    }
    if (const BandPlan* marine = findBandPlan("eu-marine")) {
        radio.applyBand(*marine);
        check(radio.demod().squelchEnabled, "marine VHF keeps squelch on");
    }
    if (const BandPlan* pmr = findBandPlan("eu-pmr")) {
        radio.applyBand(*pmr);
        check(radio.demod().squelchEnabled, "PMR446 keeps squelch on");
    }
    if (const BandPlan* frs = findBandPlan("us-frs")) {
        radio.applyBand(*frs);
        check(radio.demod().squelchEnabled, "FRS keeps squelch on");
    }
    radio.stop();

    RadioEngine dabRadio;
    dabRadio.setSourceKind(SourceKind::Simulated);
    check(dabRadio.start(), "radio starts for DAB audio checks");
    auto cfg = dabRadio.demod();
    cfg.volume = 1.0f;
    cfg.mute = false;
    dabRadio.setDemod(cfg);

    DabEngine dab;
    dab.attach(&dabRadio);
    std::vector<int16_t> stereo(480 * 2);
    for (int i = 0; i < 480; ++i) {
        stereo[static_cast<size_t>(i * 2)] = 16000;
        stereo[static_cast<size_t>(i * 2 + 1)] = 8000;
    }
    dab.ingestPcm(stereo.data(), stereo.size(), 48000, true);
    std::vector<float> pulled(480);
    const size_t got = dab.pullAudio(pulled.data(), pulled.size());
    check(got == pulled.size(), "DAB pull returns the ingested 48 kHz block");
    const float mixed = ((16000 + 8000) / 2) / 32768.0f;
    checkNear(pulled[10], mixed, 0.002, "stereo DAB PCM downmixes to mono 48 kHz float");

    cfg.volume = 0.5f;
    dabRadio.setDemod(cfg);
    dab.ingestPcm(stereo.data(), stereo.size(), 48000, true);
    dab.pullAudio(pulled.data(), pulled.size());
    checkNear(pulled[10], mixed * 0.5f, 0.002, "DAB volume slider scales pulled audio");

    cfg.mute = true;
    dabRadio.setDemod(cfg);
    dab.ingestPcm(stereo.data(), stereo.size(), 48000, true);
    dab.pullAudio(pulled.data(), pulled.size());
    bool silent = true;
    for (float s : pulled) {
        if (std::fabs(s) > 1.0e-6f) silent = false;
    }
    check(silent, "DAB mute silences pulled audio");

    cfg.mute = false;
    cfg.volume = 1.0f;
    dabRadio.setDemod(cfg);
    check(dab.enter(), "simulated DAB starts for the playback path");
    dab.playService("BBC Radio 4");
    dab.tick();
    dab.tick();
    std::vector<float> tone(960);
    dab.pullAudio(tone.data(), tone.size());
    float peak = 0.0f;
    for (float s : tone) peak = std::max(peak, std::fabs(s));
    check(peak > 0.001f, "simulated DAB playback produces audible 48 kHz samples");
    dab.leave();
    dabRadio.stop();
}
