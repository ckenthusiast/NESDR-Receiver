#include "test_api.hpp"

#include "app/radio_engine.hpp"
#include "dab/dab_bands.hpp"
#include "dab/dab_engine.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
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
    DabEngine dab;
    dab.attach(&radio);
    check(dab.enter(), "DAB tab opens without a dongle");
    check(!radio.hardwareConnected(), "DAB without a dongle stays disconnected");
    check(!radio.dabCaptureActive(), "DAB without a dongle does not start capture");
    dab.tuneBlock("12B");
    dab.startScan();
    dab.tick();
    const auto st = dab.status();
    check(st.ensemble.empty() && st.services.empty(), "disconnected DAB does not invent an ensemble");
    check(!st.scanning && dab.scanHits().empty(), "disconnected DAB scan stays idle");
    check(st.message == "Connect NESDR SMArt v5 to receive DAB / DAB+",
          "disconnected DAB asks for the NESDR");
    dab.leave();

    DabEngine pending;
    pending.attach(&radio);
    check(pending.enter(), "DAB pending-service engine opens without a dongle");
    pending.tuneBlock("12A");
    DabServiceInfo cymru;
    cymru.serviceId = 0xc185;
    cymru.label = "BBC Radio Cymru  ";
    cymru.codec = "DAB";
    pending.setServicesForTest({cymru});
    pending.requestService("12A", 0xc185, "BBC Radio Cymru");
    check(!pending.servicePending(), "already-tuned DAB service plays without retuning");
    check(pending.lastPlayRequestId() == 0xc185, "already-tuned DAB service matches by service ID");
    check(pending.status().services.size() == 1, "immediate DAB play leaves the current ensemble in place");

    pending.requestService("12A", 0, "  BBC Radio Cymru ");
    check(!pending.servicePending(), "trimmed DAB label matches the padded ensemble label");

    pending.requestService("11D", 0xc221, "BBC Radio 2");
    check(pending.servicePending(), "a service on another block stays pending until the ensemble arrives");
    check(pending.status().block == "11D", "pending DAB request retunes to the requested block");
    check(pending.status().services.empty(), "retuning clears the previous ensemble services");
    check(pending.lastPlayRequestId() == 0xc185, "pending DAB request does not play before services arrive");
    pending.tick();
    check(pending.servicePending(), "DAB tick keeps waiting while the new ensemble is empty");
    DabServiceInfo radio2;
    radio2.serviceId = 0xc221;
    radio2.label = "BBC Radio 2";
    pending.setServicesForTest({radio2});
    pending.tick();
    check(!pending.servicePending(), "DAB tick plays the pending service once the ensemble arrives");
    check(pending.lastPlayRequestId() == 0xc221, "pending DAB auto-play uses the arrived service ID");
    check(pending.status().serviceLabel == "BBC Radio 2", "pending DAB auto-play publishes the station label");
    check(pending.status().message == "Playing BBC Radio 2", "pending DAB auto-play clears the tuning message");
    pending.leave();

    DabEngine labels;
    labels.attach(&radio);
    check(labels.enter(), "DAB label-fallback engine opens without a dongle");
    labels.tuneBlock("12B");
    labels.requestService("12B", 0xc224, "BBC Radio 4");
    check(labels.servicePending(), "DAB request waits when the ensemble has not arrived");
    DabServiceInfo unlabeled;
    unlabeled.serviceId = 0xc224;
    unlabeled.label = "";
    labels.setServicesForTest({unlabeled});
    labels.tick();
    check(!labels.servicePending(), "DAB plays as soon as the service ID arrives");
    check(labels.lastPlayRequestId() == 0xc224, "early DAB play uses the arrived service ID");
    check(labels.status().serviceLabel == "BBC Radio 4", "empty live DAB label falls back to the requested station name");
    check(labels.status().message == "Playing BBC Radio 4", "DAB playback replaces the tuning message");
    check(labels.status().message.find("Tuning") == std::string::npos, "DAB playback message is not left on Tuning");
    DabServiceInfo named = unlabeled;
    named.label = "BBC Radio 4";
    labels.setServicesForTest({named});
    labels.tick();
    check(labels.status().serviceLabel == "BBC Radio 4", "FIG label updates the playing DAB station name");
    check(labels.status().message == "Playing BBC Radio 4", "FIG label keeps the playing status message");

    labels.requestService("11D", 0xc221, "BBC Radio 2");
    check(labels.servicePending(), "a later DAB request stays pending across a restart");
    labels.leave(false);
    check(labels.servicePending(), "leave(false) preserves the pending DAB station");
    check(labels.pendingBlock() == "11D" && labels.pendingLabel() == "BBC Radio 2",
          "leave(false) keeps the pending block and label");
    check(labels.enter(), "DAB re-enters after a pending-preserving leave");
    check(labels.servicePending(), "re-enter keeps the pending DAB station");
    check(labels.status().block == "11D", "re-enter retunes to the pending DAB block");
    labels.leave();
    check(!labels.servicePending(), "leave() clears the pending DAB station");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr-dab-scan-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto scanPath = dir / "dab_scan.json";
    {
        std::ofstream out(scanPath);
        out << "[\n"
               "  {\"block\":\"12A\",\"ensemble\":\"Old\",\"services\":[{\"label\":\"One\",\"sid\":1}]},\n"
               "  {\"block\":\"12B\",\"ensemble\":\"BBC\",\"services\":[{\"label\":\"BBC Radio 2\",\"sid\":2},"
               "{\"label\":\"BBC Radio 4\",\"sid\":4}]},\n"
               "  {\"block\":\"12A\",\"ensemble\":\"Newer\",\"services\":[{\"label\":\"One\",\"sid\":1},"
               "{\"label\":\"Two\",\"sid\":2}]},\n"
               "  {\"block\":\"12B\",\"ensemble\":\"BBC again\",\"services\":[{\"label\":\"BBC Radio 2\",\"sid\":2}]},\n"
               "  {\"block\":\"12A\",\"ensemble\":\"Latest tie\",\"services\":[{\"label\":\"One\",\"sid\":1},"
               "{\"label\":\"Two\",\"sid\":2}]}\n"
               "]\n";
    }
    DabEngine scan;
    scan.setScanPath(scanPath);
    check(scan.loadSavedScan(), "saved DAB scan loads");
    const auto hits = scan.scanHits();
    check(hits.size() == 2, "loadSavedScan keeps one row per DAB block");
    bool saw12A = false;
    bool saw12B = false;
    for (const auto& hit : hits) {
        if (hit.block == "12A") {
            saw12A = true;
            check(hit.services.size() == 2, "duplicate 12A keeps the entry with the most services");
            check(hit.ensemble == "Latest tie", "tied 12A duplicates keep the latest entry");
        }
        if (hit.block == "12B") {
            saw12B = true;
            check(hit.services.size() == 2 && hit.ensemble == "BBC",
                  "duplicate 12B keeps the entry with the most services");
        }
    }
    check(saw12A && saw12B, "deduplicated DAB scan still lists each block");
    std::filesystem::remove_all(dir);
}
