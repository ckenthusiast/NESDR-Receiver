#include "test_api.hpp"

#include "scanner/band_sweep.hpp"
#include "scanner/scan_history.hpp"
#include "scanner/signal_class.hpp"

#include <filesystem>
#include <fstream>
#include <string>

void test_scan() {
    using namespace nesdr;

    check(wavelengthLabel(7.1e6).find("40m") != std::string::npos, "40 m HF wavelength label");
    check(wavelengthLabel(100.2e6).find("FM") != std::string::npos, "FM wavelength label");
    check(wavelengthLabel(145.5e6) == "2m", "2 m wavelength label");
    check(wavelengthLabel(435.0e6) == "70cm", "70 cm wavelength label");
    check(wavelengthLabel(1090.0e6).find("ADS-B") != std::string::npos, "ADS-B wavelength label");
    check(samplingForFrequency(7.1e6) == DirectSampling::QBranch, "HF uses Q-branch");
    check(samplingForFrequency(100.2e6) == DirectSampling::Disabled, "VHF leaves direct sampling off");
    check(contentCategory(100.2e6, DemodMode::WFM, "FM Broadcast", "") == "Broadcast FM", "FM content category");
    check(contentCategory(1090.0e6, DemodMode::AM, "ADS-B", "") == "ADS-B Aircraft", "ADS-B content category");
    check(contentCategory(144.800e6, DemodMode::NFM, "2m", "") == "APRS / Packet", "APRS content category");
    check(sUnitLabel(-73.0f).find("S9") != std::string::npos, "S9 near the reference level");

    const auto eu = sweepBandsFor(Region::UkEu);
    check(eu.size() >= 10, "UK/EU all-band list covers HF through L-band");
    bool sawHf = false;
    bool sawAdsb = false;
    bool sawFm = false;
    for (const auto& b : eu) {
        if (b.direct == DirectSampling::QBranch) sawHf = true;
        if (b.name.find("ADS-B") != std::string::npos) sawAdsb = true;
        if (b.mode == DemodMode::WFM) sawFm = true;
    }
    check(sawHf && sawAdsb && sawFm, "all-band plan includes HF, FM and ADS-B");
    const auto full = fullSpectrumBand(Region::All);
    check(full.startHz <= 100.0e3 + 1.0 && full.endHz >= 1766.0e6 - 1.0, "full spectrum spans 100 kHz to 1766 MHz");
    const auto hunt = digitalHuntTargets(Region::UkEu);
    check(hunt.size() >= 6, "digital hunt visits the regional decoder frequencies");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr-scan-test";
    std::filesystem::remove_all(dir);
    ScanHistoryStore store(dir);
    auto session = store.beginSession("All bands", "UK / EU");
    ScanSignal weak;
    weak.frequencyHz = 100.2e6;
    weak.peakDbfs = -40.0f;
    weak.snrDb = 12.0f;
    weak.bandName = "FM Broadcast";
    weak.mode = DemodMode::WFM;
    weak.category = "Broadcast FM";
    weak.decoded = "SIM FM 1";
    ScanSignal strong = weak;
    strong.frequencyHz = 144.800e6;
    strong.peakDbfs = -18.0f;
    strong.snrDb = 28.0f;
    strong.bandName = "2m Amateur";
    strong.mode = DemodMode::NFM;
    strong.category = "APRS / Packet";
    strong.decoded = "NESDR-1>APRS: Sim APRS";
    store.record(session, weak);
    store.record(session, strong);
    store.finishSession(session);

    ScanHistoryStore again(dir);
    check(again.master().size() == 2, "master scan log reloads both signals");
    check(!again.sessions().empty(), "past scan session is stored");
    auto byStrength = ScanHistoryStore::sorted(again.master(), ScanSort::Strength);
    check(byStrength.front().frequencyHz == 144.800e6, "scan history sorts by signal strength");
    auto byContent = ScanHistoryStore::filtered(again.master(), "APRS / Packet", "");
    check(byContent.size() == 1 && byContent.front().decoded.find("Sim APRS") != std::string::npos,
          "scan history filters by content category");
    auto byText = ScanHistoryStore::filtered(again.master(), "All", "sim fm");
    check(byText.size() == 1, "scan history text search matches decoded content");
    const auto csv = dir / "out.csv";
    const auto json = dir / "out.json";
    check(ScanHistoryStore::exportCsv(csv, again.master()), "scan log exports CSV");
    check(ScanHistoryStore::exportJson(json, again.master()), "scan log exports JSON");
    check(std::filesystem::exists(csv) && std::filesystem::exists(json), "scan export files exist");

    ScanSignal noisy = weak;
    noisy.frequencyHz = 153.350e6;
    noisy.decoded = std::string("PAGER ") + char(0xB7) + " NESDR";
    store.record(session, noisy);
    ScanHistoryStore recovered(dir);
    check(!recovered.master().empty(), "scan history survives a decoder string with a bad byte");

    const auto emptyMaster = dir / "master.json";
    {
        std::ofstream wipe(emptyMaster, std::ios::trunc);
    }
    ScanHistoryStore empty(dir);
    check(empty.sessions().size() >= 1, "empty master log does not prevent session reload");
}
