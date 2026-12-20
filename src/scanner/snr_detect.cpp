#include "scanner/snr_detect.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {

float estimateNoiseFloorDb(const std::vector<float>& powerDb, int dcRejectBins) {
    if (powerDb.empty()) return -120.0f;
    std::vector<float> vals;
    vals.reserve(powerDb.size());
    const int mid = static_cast<int>(powerDb.size() / 2);
    for (int i = 0; i < static_cast<int>(powerDb.size()); ++i) {
        if (std::abs(i - mid) <= dcRejectBins) continue;
        vals.push_back(powerDb[static_cast<size_t>(i)]);
    }
    if (vals.empty()) return -120.0f;
    const size_t idx = vals.size() / 4;  // lower quartile, robust to occupied bins
    std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(idx), vals.end());
    return vals[idx];
}

bool isLockedOut(double hz, const std::vector<double>& lockouts, double windowHz) {
    for (double f : lockouts) {
        if (std::fabs(f - hz) <= windowHz) return true;
    }
    return false;
}

std::vector<SpectrumPeak> detectPeaks(const std::vector<float>& powerDb, double centerHz, double sampleRate,
                                      const DetectConfig& cfg, const std::vector<double>& lockouts) {
    std::vector<SpectrumPeak> peaks;
    const int n = static_cast<int>(powerDb.size());
    if (n < 8 || sampleRate <= 0.0) return peaks;
    const float noise = estimateNoiseFloorDb(powerDb, cfg.dcRejectBins);
    const int mid = n / 2;
    const double binHz = sampleRate / static_cast<double>(n);

    int i = 1;
    while (i < n - 1) {
        if (std::abs(i - mid) <= cfg.dcRejectBins) {
            ++i;
            continue;
        }
        const float snr = powerDb[static_cast<size_t>(i)] - noise;
        if (snr < cfg.snrThresholdDb) {
            ++i;
            continue;
        }
        int start = i;
        int end = i;
        float best = powerDb[static_cast<size_t>(i)];
        int bestBin = i;
        while (end + 1 < n - 1 && std::abs((end + 1) - mid) > cfg.dcRejectBins &&
               (powerDb[static_cast<size_t>(end + 1)] - noise) >= cfg.snrThresholdDb * 0.6f) {
            ++end;
            if (powerDb[static_cast<size_t>(end)] > best) {
                best = powerDb[static_cast<size_t>(end)];
                bestBin = end;
            }
        }
        // Power-weighted centroid so a wide FM carrier lands near its middle.
        double wsum = 0.0;
        double fsum = 0.0;
        for (int k = start; k <= end; ++k) {
            const double w = std::pow(10.0, static_cast<double>(powerDb[static_cast<size_t>(k)]) / 10.0);
            wsum += w;
            fsum += w * static_cast<double>(k);
        }
        const double centroid = wsum > 0.0 ? fsum / wsum : static_cast<double>(bestBin);
        const double freq = centerHz + (centroid - static_cast<double>(mid)) * binHz;
        if (!isLockedOut(freq, lockouts, cfg.lockoutHz)) {
            SpectrumPeak p;
            p.frequencyHz = freq;
            p.powerDb = best;
            p.snrDb = best - noise;
            p.bin = bestBin;
            peaks.push_back(p);
        }
        i = end + 1;
    }
    return peaks;
}

}  // namespace nesdr
