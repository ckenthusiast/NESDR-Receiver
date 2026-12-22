#include "test_api.hpp"

#include "explorer/rf_explorer_db.hpp"
#include "explorer/rf_explorer_engine.hpp"
#include "freqdb/freq_db.hpp"
#include "sdr/device_manager.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

nesdr::RfHopSpectrum flatHop(double centerHz, int bins, float noiseDb) {
    nesdr::RfHopSpectrum hop;
    hop.centerHz = centerHz;
    hop.sampleRate = 2.048e6;
    hop.db.assign(static_cast<size_t>(bins), noiseDb);
    return hop;
}

void paintPeak(nesdr::RfHopSpectrum& hop, double hz, float db, int halfBins) {
    const int n = static_cast<int>(hop.db.size());
    const double binHz = hop.sampleRate / static_cast<double>(n);
    const int center = static_cast<int>(std::lround((hz - hop.centerHz) / binHz + 0.5 * n));
    for (int i = center - halfBins; i <= center + halfBins; ++i) {
        if (i >= 0 && i < n) hop.db[static_cast<size_t>(i)] = db;
    }
}

nesdr::RfDetection detectionAt(double hz, float snr, double bandwidthHz, const char* shape) {
    nesdr::RfDetection det;
    det.peakHz = hz;
    det.centroidHz = hz;
    det.bandwidthHz = bandwidthHz;
    det.peakSnrDb = snr;
    det.avgSnrDb = snr - 1.5f;
    det.noiseFloorDb = -92.0f;
    det.shape = shape;
    return det;
}

}  // namespace

void test_rf_explorer() {
    using namespace nesdr;

    auto hop = flatHop(433.920e6, 4096, -80.0f);
    const int dc = 4096 / 2;
    hop.db[static_cast<size_t>(dc)] = -20.0f;
    hop.db[static_cast<size_t>(dc - 1)] = -28.0f;
    hop.db[static_cast<size_t>(dc + 1)] = -28.0f;
    paintPeak(hop, 433.920e6 + 180000.0, -52.0f, 4);
    paintPeak(hop, 433.920e6 + 180000.0, -46.0f, 0);
    blankDcSpike(hop.db, 3);
    check(hop.db[static_cast<size_t>(dc)] < -60.0f, "DC spike blanking removes the centre spur");
    const auto clusters = clusterHop(hop, 10.0f, 0.75);
    check(clusters.size() == 1, "clustering keeps the real carrier and rejects the DC spike");
    if (!clusters.empty()) {
        checkNear(clusters.front().peakHz, 433.920e6 + 180000.0, 1500.0, "cluster peak frequency matches the painted carrier");
        check(clusters.front().peakSnrDb > 20.0f, "cluster peak SNR is measured above the median noise floor");
        check(clusters.front().bandwidthHz > 1000.0, "cluster bandwidth covers the occupied bins");
        check(!clusters.front().shape.empty(), "cluster receives a signal-shape tag");
    }

    auto two = flatHop(145.500e6, 2048, -85.0f);
    paintPeak(two, 145.500e6 - 200000.0, -50.0f, 2);
    paintPeak(two, 145.500e6 + 220000.0, -52.0f, 3);
    const auto split = clusterHop(two, 10.0f, 0.75);
    check(split.size() == 2, "separated carriers form two clusters");

    const auto hops = rfHopCenters(24.0e6, 1766.0e6, 2.048e6, 0.75);
    check(hops.size() > 100, "full native sweep is split into overlapping hops");
    check(hops.front() > 24.0e6 && hops.back() < 1766.0e6, "hop centres stay inside the scan range");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr-rf-explorer-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    RfExplorerDatabase db;
    db.setPath(dir / "rf_explorer_db.json");
    FrequencyDatabase freq;
    freq.setUserDir(dir / "freqdb");
    freq.load();
    db.setCatalog(&freq, Region::UkEu, {}, {});

    db.observe(detectionAt(446.00625e6, 18.0f, 12500.0, "FM Voice / NFM"), 1, 1000);
    db.observe(detectionAt(431.237e6, 24.0f, 8000.0, "Narrowband Carrier"), 1, 1001);
    db.finishSweep(1, 24.0e6, 1766.0e6, 1002);
    check(db.count(RfListKind::Known) >= 1, "PMR446 channel match is classified Known");
    check(db.count(RfListKind::Unknown) >= 1, "an unmatched carrier stays Unknown");
    check(db.count(RfListKind::Interesting) >= 1, "a strong unknown is flagged Interesting");

    RfExplorerSignal known;
    RfExplorerSignal unknown;
    bool sawKnown = false;
    bool sawUnknown = false;
    for (const auto& signal : db.signals()) {
        if (std::fabs(signal.peakHz - 446.00625e6) < 2000.0) {
            known = signal;
            sawKnown = true;
        }
        if (std::fabs(signal.peakHz - 431.237e6) < 2000.0) {
            unknown = signal;
            sawUnknown = true;
        }
    }
    check(sawKnown && known.known && known.name.find("PMR446") != std::string::npos,
          "known list stores the matched PMR446 service name");
    check(sawUnknown && !unknown.known, "unknown list keeps the unmatched 431.237 MHz carrier");
    check(unknown.interestingReason == "Strong unknown", "strong unknown reason is recorded");

    db.observe(detectionAt(431.243e6, 16.0f, 9000.0, "Narrowband Carrier"), 2, 2000);
    db.finishSweep(2, 24.0e6, 1766.0e6, 2001);
    db.finishSweep(3, 24.0e6, 1766.0e6, 3000);
    RfExplorerSignal merged;
    check(db.signalById(unknown.id, merged), "repeat detection stays on the same database entry");
    check(merged.hitCount == 2, "multi-pass merge increments hit count");
    check(merged.sweepsSeen == 2 && merged.totalSweepsAtFreq == 3, "duty cycle counts sweeps that covered the frequency");
    checkNear(merged.dutyCyclePct, 200.0 / 3.0, 0.2, "duty cycle is the percentage of sweeps that saw the signal");
    check(merged.recentSnrHistory.size() == 2, "SNR history keeps each observation");
    check(merged.maxBandwidthKhz >= 9.0, "merge keeps the widest observed bandwidth");

    db.observe(detectionAt(451.200e6, 14.0f, 6000.0, "FM Voice / NFM"), 4, 4000);
    db.finishSweep(4, 24.0e6, 1766.0e6, 4001);
    bool newHit = false;
    for (const auto& signal : db.query(RfListKind::Interesting, {})) {
        if (std::fabs(signal.peakHz - 451.200e6) < 2000.0 && signal.interestingReason == "New overnight hit") newHit = true;
    }
    check(newHit, "a signal first seen on a later pass is marked as a new overnight hit");

    db.star(unknown.id, true);
    RfExplorerSignal starred;
    check(db.signalById(unknown.id, starred) && starred.interestingReason == "Starred", "starring marks a signal Interesting");
    db.dismissInteresting(unknown.id, true);
    check(db.signalById(unknown.id, starred) && starred.interestingReason.empty(), "dismiss removes a signal from Interesting");

    db.markKnown(unknown.id, "Garden sensor", "Heard overnight");
    check(db.signalById(unknown.id, starred) && starred.known && starred.name == "Garden sensor",
          "Identify moves an unknown signal to Known");

    Bookmark bookmark;
    bookmark.name = "Club repeater";
    bookmark.frequencyHz = 145.500e6;
    bookmark.mode = DemodMode::NFM;
    bookmark.bandwidthHz = 12500.0f;
    db.setCatalog(&freq, Region::UkEu, {bookmark}, {});
    db.observe(detectionAt(145.500e6, 17.0f, 12000.0, "FM Voice / NFM"), 4, 4100);
    bool bookmarkKnown = false;
    for (const auto& signal : db.signals()) {
        if (std::fabs(signal.peakHz - 145.500e6) < 2000.0 && signal.known && signal.name == "Club repeater") {
            bookmarkKnown = true;
        }
    }
    check(bookmarkKnown, "a user bookmark classifies the matching signal as Known");

    db.setSessionNotes("Overnight loft antenna");
    db.configureOverview(24.0e6, 1766.0e6, 2048);
    db.accumulateOverview(100.0e6, -42.0f);
    db.accumulateOverview(100.0e6, -55.0f);
    db.finishOverviewSweep();
    const auto overview = db.overview();
    check(overview.maxHoldDb.size() == 2048, "panoramic overview uses the requested bin count");
    bool held = false;
    for (float v : overview.maxHoldDb) held = held || v > -43.0f;
    check(held, "panoramic max-hold keeps the strongest bin");
    check(db.saveAtomic(), "RF Explorer database saves atomically");
    check(std::filesystem::exists(dir / "rf_explorer_db.json"), "atomic save writes rf_explorer_db.json");
    check(!std::filesystem::exists(dir / "rf_explorer_db.json.tmp"), "atomic save removes the temporary file");

    RfExplorerDatabase loaded;
    loaded.setPath(dir / "rf_explorer_db.json");
    loaded.setCatalog(&freq, Region::UkEu, {bookmark}, {});
    check(loaded.load(), "RF Explorer database loads");
    check(loaded.sweepCount() == 4, "sweep count survives a reload");
    check(loaded.sessionNotes() == "Overnight loft antenna", "session notes survive a reload");
    check(loaded.signals().size() == db.signals().size(), "signal list survives a JSON round-trip");
    check(loaded.overview().maxHoldDb.size() == 2048, "panoramic overview survives a reload");

    const auto csv = dir / "export.csv";
    check(loaded.exportCsv(csv), "CSV export writes a file");
    std::ifstream csvIn(csv);
    std::string csvText((std::istreambuf_iterator<char>(csvIn)), std::istreambuf_iterator<char>());
    csvIn.close();
    check(csvText.find("frequency_hz") != std::string::npos && csvText.find("Garden sensor") != std::string::npos,
          "CSV export includes headers and identified signals");
    check(loaded.exportJson(dir / "export.json"), "JSON export writes a file");

    RfListFilter filter;
    filter.minSnrDb = 20.0f;
    filter.query = "Garden";
    const auto filtered = loaded.query(RfListKind::All, filter);
    check(filtered.size() == 1 && filtered.front().name == "Garden sensor", "search and minimum SNR filter the list");

    RfExplorerEngine engine;
    engine.database().setPath(dir / "engine.json");
    DeviceManager devices;
    if (devices.rtlDeviceCount() <= 0) {
        check(!engine.start(), "RF Explorer refuses to scan when no NESDR is connected");
        check(engine.database().signals().empty(), "a disconnected RF Explorer does not invent signals");
        check(!engine.holdsHardware(), "a failed start does not claim the SDR");
    } else {
        check(true, "NESDR present; disconnected-start guard skipped");
    }

    std::filesystem::remove_all(dir);
}
