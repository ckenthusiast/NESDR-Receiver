#include "scanner/seek_scan.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {

double nextBandChannel(const BandPlan& band, double currentHz, int direction) {
    const double step = band.stepHz > 0.0 ? band.stepHz : 1000.0;
    double hz = snapToBandGrid(band, currentHz) + (direction >= 0 ? step : -step);
    if (hz > band.endHz + step * 0.25) hz = band.startHz;
    if (hz < band.startHz - step * 0.25) hz = band.endHz;
    return snapToBandGrid(band, hz);
}

static const SpectrumPeak* nearestPeak(const std::vector<SpectrumPeak>& peaks, double hz, double windowHz) {
    const SpectrumPeak* best = nullptr;
    double bestDist = windowHz;
    for (const auto& p : peaks) {
        const double d = std::fabs(p.frequencyHz - hz);
        if (d <= bestDist) {
            bestDist = d;
            best = &p;
        }
    }
    return best;
}

SeekResult seekNext(const BandPlan& band, double currentHz, int direction, const std::vector<SpectrumPeak>& peaks,
                    float snrThresholdDb, const std::vector<double>& lockouts) {
    SeekResult r;
    double hz = currentHz;
    const int maxSteps = 4000;
    for (int i = 0; i < maxSteps; ++i) {
        hz = nextBandChannel(band, hz, direction);
        if (isLockedOut(hz, lockouts, std::max(4000.0, band.stepHz * 0.45))) continue;
        const double window = std::max(band.stepHz * 0.55, band.mode == DemodMode::WFM ? 80000.0 : band.stepHz);
        const SpectrumPeak* p = nearestPeak(peaks, hz, window);
        if (p && p->snrDb >= snrThresholdDb && !isLockedOut(p->frequencyHz, lockouts, 8000.0)) {
            r.found = true;
            r.frequencyHz = snapToBandGrid(band, p->frequencyHz);
            r.snrDb = p->snrDb;
            return r;
        }
        if (std::fabs(hz - snapToBandGrid(band, currentHz)) < 1.0 && i > 0) break;
    }
    return r;
}

std::vector<ScanHit> collectBandHits(const BandPlan& band, const std::vector<SpectrumPeak>& peaks,
                                     float snrThresholdDb, const std::vector<double>& lockouts) {
    std::vector<ScanHit> hits;
    for (const auto& p : peaks) {
        if (p.frequencyHz < band.startHz - band.stepHz || p.frequencyHz > band.endHz + band.stepHz) continue;
        if (p.snrDb < snrThresholdDb) continue;
        const double snapped = snapToBandGrid(band, p.frequencyHz);
        const double window = std::max(8000.0, band.stepHz * 0.5);
        if (isLockedOut(p.frequencyHz, lockouts, window) || isLockedOut(snapped, lockouts, window)) continue;
        ScanHit h;
        h.frequencyHz = snapped;
        h.snrDb = p.snrDb;
        h.powerDb = p.powerDb;
        h.mode = band.mode;
        bool dup = false;
        for (auto& e : hits) {
            if (std::fabs(e.frequencyHz - h.frequencyHz) < std::max(1000.0, band.stepHz * 0.4)) {
                if (h.snrDb > e.snrDb) e = h;
                dup = true;
                break;
            }
        }
        if (!dup) hits.push_back(h);
    }
    std::sort(hits.begin(), hits.end(), [](const ScanHit& a, const ScanHit& b) { return a.frequencyHz < b.frequencyHz; });
    return hits;
}

}  // namespace nesdr
