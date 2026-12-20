#pragma once

#include <cstdint>
#include <vector>

namespace nesdr {

struct SpectrumPeak {
    double frequencyHz = 0.0;
    float snrDb = 0.0f;
    float powerDb = 0.0f;
    int bin = 0;
};

struct DetectConfig {
    float snrThresholdDb = 8.0f;
    int dcRejectBins = 3;
    double lockoutHz = 8000.0;
};

float estimateNoiseFloorDb(const std::vector<float>& powerDb, int dcRejectBins = 3);

std::vector<SpectrumPeak> detectPeaks(const std::vector<float>& powerDb, double centerHz, double sampleRate,
                                      const DetectConfig& cfg, const std::vector<double>& lockouts);

bool isLockedOut(double hz, const std::vector<double>& lockouts, double windowHz);

}  // namespace nesdr
