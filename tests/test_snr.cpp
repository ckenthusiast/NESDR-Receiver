#include "test_api.hpp"

#include "radio/band_plan.hpp"
#include "scanner/seek_scan.hpp"
#include "scanner/snr_detect.hpp"

#include <cmath>
#include <vector>

void test_snr() {
    using namespace nesdr;
    const int n = 1024;
    const double fs = 2.4e6;
    const double center = 100.0e6;
    std::vector<float> db(static_cast<size_t>(n), -90.0f);
    db[static_cast<size_t>(n / 2)] = -10.0f;       // DC spike
    db[static_cast<size_t>(n / 2 + 1)] = -20.0f;
    const int peakBin = n / 2 + 80;
    db[static_cast<size_t>(peakBin)] = -40.0f;
    db[static_cast<size_t>(peakBin - 1)] = -48.0f;
    db[static_cast<size_t>(peakBin + 1)] = -48.0f;

    const float noise = estimateNoiseFloorDb(db, 3);
    check(noise < -80.0f, "noise floor ignores the DC spike and the carrier");

    DetectConfig cfg;
    cfg.snrThresholdDb = 12.0f;
    cfg.dcRejectBins = 3;
    auto peaks = detectPeaks(db, center, fs, cfg, {});
    check(peaks.size() == 1, "SNR detector finds the carrier and rejects DC");
    const double expect = center + (static_cast<double>(peakBin) - n / 2) * (fs / n);
    if (!peaks.empty()) {
        checkNear(peaks.front().frequencyHz, expect, fs / n * 2.0, "detected peak frequency");
        check(peaks.front().snrDb > 20.0f, "detected peak SNR");
    }

    auto locked = detectPeaks(db, center, fs, cfg, {expect});
    check(locked.empty(), "lockout suppresses the detected spur");

    const BandPlan* fm = findBandPlan("eu-fm");
    check(fm != nullptr, "UK FM band plan exists");
    if (fm && !peaks.empty()) {
        auto seek = seekNext(*fm, 100.0e6, 1, peaks, 12.0f, {});
        check(seek.found, "seek + finds the next carrier");
        auto blocked = seekNext(*fm, 100.0e6, 1, peaks, 12.0f, {seek.frequencyHz});
        check(!blocked.found, "seek skips a locked-out carrier");
        auto hits = collectBandHits(*fm, peaks, 12.0f, {});
        check(hits.size() == 1, "band scan collects the carrier");
        auto none = collectBandHits(*fm, peaks, 12.0f, {hits.empty() ? expect : hits.front().frequencyHz});
        check(none.empty(), "band scan honours the lockout list");
    }
}
