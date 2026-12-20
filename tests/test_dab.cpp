#include "test_api.hpp"

#include "app/radio_engine.hpp"
#include "dab/dab_bands.hpp"
#include "dab/dab_engine.hpp"

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

void test_dab() {
    using namespace nesdr;

    const auto& blocks = dabBandIII();
    check(blocks.size() == 38, "Band III lists 5A through 13F");
    check(std::string(blocks.front().name) == "5A", "first Band III block is 5A");
    check(blocks.front().frequencyHz == 174928000, "5A is 174.928 MHz");
    check(std::string(blocks.back().name) == "13F", "last Band III block is 13F");
    check(blocks.back().frequencyHz == 239200000, "13F is 239.200 MHz");
    check(dabBlockIsUkPreferred("7D"), "7D is a UK block");
    check(dabBlockIsUkPreferred("8A"), "8A is a UK block");
    check(dabBlockIsUkPreferred("12D"), "12D is a UK block");
    check(!dabBlockIsUkPreferred("5A"), "5A is outside the UK highlight set");
    check(!dabBlockIsUkPreferred("13F"), "13F is outside the UK highlight set");
    const DabBlock* bbc = findDabBlock("12B");
    check(bbc && bbc->frequencyHz == 225648000, "12B is 225.648 MHz");

    std::vector<int16_t> tone(240);
    for (int i = 0; i < 240; ++i) tone[static_cast<size_t>(i)] = static_cast<int16_t>(1000 * std::sin(i * 0.1));
    auto up24 = DabEngine::resampleTo48k(tone, 24000);
    auto up32 = DabEngine::resampleTo48k(tone, 32000);
    auto same = DabEngine::resampleTo48k(tone, 48000);
    check(up24.size() == 480, "24 kHz programme audio resamples to 48 kHz");
    check(up32.size() == 360, "32 kHz programme audio resamples to 48 kHz");
    check(same.size() == tone.size(), "48 kHz programme audio is unchanged");

    RadioEngine radio;
    radio.setSourceKind(SourceKind::Simulated);
    check(radio.start(), "simulated radio starts for DAB capture");
    const double prevRate = radio.sampleRate();
    DabEngine dab;
    dab.attach(&radio);
    check(dab.enter(), "simulated DAB mode starts");
    check(dab.simulated(), "simulated source uses Simulated DAB");
    check(radio.dabCaptureActive(), "entering DAB pauses the regular IQ path");
    checkNear(radio.sampleRate(), 2048000.0, 1.0, "DAB tab switches the receiver to 2.048 MS/s");

    dab.tuneBlock("12B");
    dab.tick();
    auto st = dab.status();
    check(st.ensemble == "BBC National DAB", "12B simulated ensemble is BBC National DAB");
    check(st.eid == "CE15", "BBC National DAB EID is CE15");
    check(st.services.size() >= 10, "BBC National DAB lists its services");
    bool hasR4 = false;
    for (const auto& s : st.services) {
        if (s.label == "BBC Radio 4") {
            hasR4 = true;
            check(s.codec == "DAB", "BBC Radio 4 is carried as DAB");
        }
    }
    check(hasR4, "BBC Radio 4 is on the simulated 12B multiplex");
    dab.playService("BBC Radio 4");
    dab.tick();
    st = dab.status();
    check(st.serviceLabel == "BBC Radio 4", "selecting a service starts Now Playing");
    check(!st.dls.empty(), "simulated service publishes DLS text");
    check(st.synced, "simulated multiplex reports sync");
    check(st.snrDb > 8.0f, "simulated multiplex reports a live SNR");

    dab.tuneBlock("11D");
    dab.tick();
    check(dab.status().ensemble == "D1 National", "11D simulated ensemble is D1 National");
    dab.tuneBlock("11A");
    dab.tick();
    check(dab.status().ensemble == "SDL National", "11A simulated ensemble is SDL National");

    dab.startScan();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (dab.status().scanning && std::chrono::steady_clock::now() < deadline) {
        dab.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    check(!dab.status().scanning, "Band III scan finishes");
    const auto hits = dab.scanHits();
    bool sawBbc = false, sawD1 = false, sawSdl = false;
    for (const auto& hit : hits) {
        if (hit.ensemble == "BBC National DAB") sawBbc = true;
        if (hit.ensemble == "D1 National") sawD1 = true;
        if (hit.ensemble == "SDL National") sawSdl = true;
    }
    check(sawBbc && sawD1 && sawSdl, "Band III scan saves the three UK national multiplexes");

    dab.leave();
    check(!radio.dabCaptureActive(), "leaving DAB restores the regular path");
    checkNear(radio.sampleRate(), prevRate, 1.0, "leaving DAB restores the previous sample rate");
    radio.stop();
}
