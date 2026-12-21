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
    check(radio.sourceKind() == SourceKind::None, "receiver starts with no source selected");
    check(!radio.start(), "start without a dongle does not invent a source");
    check(!radio.hardwareConnected(), "missing dongle leaves hardware disconnected");
    check(radio.lastError() == "No NESDR dongle connected", "missing dongle reports an honest status");
    check(!radio.running(), "missing dongle leaves capture stopped");

    radio.setSourceKind(SourceKind::RtlSdr, 0);
    radio.start();
    if (radio.devices().rtlDeviceCount() <= 0) {
        check(!radio.hardwareConnected(), "failed RTL open leaves hardware disconnected");
        check(radio.sourceKind() == SourceKind::None, "failed RTL open returns to the disconnected state");
        check(!radio.running(), "failed RTL open does not start a fake receiver");
    } else {
        check(radio.running() && radio.sourceKind() == SourceKind::RtlSdr,
              "manual RTL selection opens the dongle");
        check(radio.hardwareConnected(), "manual RTL selection marks hardware connected");
        DabEngine live;
        live.attach(&radio);
        check(live.enter(), "DAB starts on a manually selected dongle");
        check(radio.dabCaptureActive(), "hardware DAB takes the IQ path");
        live.leave();
    }

    radio.stop();
    check(!radio.running(), "receiver can be stopped before autoConnect");
    const bool connectedFromStop = radio.autoConnect();
    if (radio.devices().rtlDeviceCount() <= 0) {
        check(!connectedFromStop, "autoConnect while stopped stays disconnected without a dongle");
        check(!radio.running(), "autoConnect while stopped does not start capture without a dongle");
        check(!radio.hardwareConnected(), "autoConnect while stopped leaves hardware disconnected without a dongle");
    } else {
        check(connectedFromStop, "autoConnect starts a stopped receiver when the dongle is present");
        check(radio.running(), "autoConnect while stopped starts capture");
        check(radio.hardwareConnected(), "autoConnect while stopped marks hardware connected");
        check(radio.sourceKind() == SourceKind::RtlSdr, "autoConnect while stopped selects RTL-SDR");
    }
    radio.stop();
    radio.setSourceKind(SourceKind::None);
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));
    const auto before = radio.pollHotplug();
    if (radio.devices().rtlDeviceCount() <= 0) {
        check(before == RadioEngine::HotplugAction::None, "hot-plug finds no dongle when none is plugged in");
        check(radio.sourceKind() == SourceKind::None, "missing dongle stays disconnected");
        check(!radio.hardwareConnected(), "missing dongle leaves hardware disconnected");
        check(!radio.running(), "missing dongle does not start capture");
    } else if (before == RadioEngine::HotplugAction::Connected) {
        check(radio.hardwareConnected(), "hot-plug marks the newly opened dongle connected");
        check(radio.sourceKind() == SourceKind::RtlSdr, "hot-plug switches the source to RTL-SDR");
        radio.notifyRtlLost();
        check(radio.pollHotplug() == RadioEngine::HotplugAction::Disconnected,
              "unplug recovery disconnects RTL-SDR");
        check(radio.sourceKind() == SourceKind::None, "unplug recovery stays disconnected");
        check(!radio.hardwareConnected(), "unplug recovery clears hardware connected");
        check(!radio.running(), "unplug recovery stops capture");
        check(radio.lastError() == "No NESDR dongle connected", "unplug recovery publishes the disconnect status");
    }

    const auto dropped = radio.fallbackFromRtl("No NESDR dongle connected");
    check(dropped == RadioEngine::HotplugAction::Disconnected, "disconnect fallback reports Disconnected");
    check(radio.sourceKind() == SourceKind::None, "disconnect fallback selects no source");
    check(!radio.running(), "disconnect fallback stops capture");
    check(!radio.hardwareConnected(), "disconnect fallback clears hardware connected");
    check(radio.lastError() == "No NESDR dongle connected", "disconnect fallback keeps the status message");

    float silence[64];
    radio.pullAudio(silence, 64);
    bool quiet = true;
    for (float sample : silence) quiet = quiet && sample == 0.0f;
    check(quiet, "disconnected receiver outputs silence");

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
    DabEngine dab;
    dab.attach(&dabRadio);
    std::vector<int16_t> stereo(480 * 2);
    for (int i = 0; i < 480; ++i) {
        stereo[static_cast<size_t>(i * 2)] = 16000;
        stereo[static_cast<size_t>(i * 2 + 1)] = 8000;
    }
    auto unity = dabRadio.demod();
    unity.volume = 1.0f;
    unity.mute = false;
    dabRadio.setDemod(unity);
    dab.ingestPcm(stereo.data(), stereo.size(), 48000, true);
    std::vector<float> pulled(480);
    const size_t got = dab.pullAudio(pulled.data(), pulled.size());
    check(got == pulled.size(), "DAB pull returns the ingested 48 kHz block");
    const float mixed = ((16000 + 8000) / 2) / 32768.0f;
    checkNear(pulled[10], mixed, 0.002, "stereo DAB PCM downmixes to mono 48 kHz float");

    auto cfg = dabRadio.demod();
    cfg.volume = 0.5f;
    cfg.mute = false;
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
}
