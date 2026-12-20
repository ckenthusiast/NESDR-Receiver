#pragma once

#include "radio/band_plan.hpp"
#include "scanner/snr_detect.hpp"

#include <string>
#include <vector>

namespace nesdr {

struct ScanHit {
    double frequencyHz = 0.0;
    float snrDb = 0.0f;
    float powerDb = 0.0f;
    std::string rdsPs;
    DemodMode mode = DemodMode::WFM;
};

struct SeekResult {
    bool found = false;
    double frequencyHz = 0.0;
    float snrDb = 0.0f;
};

// Step across a band grid and return the next channel whose spectrum peak
// exceeds the SNR threshold. `peaks` are absolute-frequency detections.
SeekResult seekNext(const BandPlan& band, double currentHz, int direction, const std::vector<SpectrumPeak>& peaks,
                    float snrThresholdDb, const std::vector<double>& lockouts);

std::vector<ScanHit> collectBandHits(const BandPlan& band, const std::vector<SpectrumPeak>& peaks,
                                     float snrThresholdDb, const std::vector<double>& lockouts);

double nextBandChannel(const BandPlan& band, double currentHz, int direction);

}  // namespace nesdr
