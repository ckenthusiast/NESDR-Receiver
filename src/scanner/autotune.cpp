#include "scanner/autotune.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nesdr {

static double binToHz(const SpectrumFrame& frame, int bin) {
    const double fs = frame.sampleRate;
    const double start = frame.centerHz - fs * 0.5;
    return start + (static_cast<double>(bin) + 0.5) * fs / static_cast<double>(frame.fftSize);
}

PeakResult Autotune::findPeak(const SpectrumFrame& frame, double vfoHz, double searchHz, bool wholeView,
                              double dcIgnoreHz) {
    PeakResult r;
    if (frame.db.empty() || frame.fftSize <= 0 || frame.sampleRate <= 0.0) {
        return r;
    }
    const int n = frame.fftSize;

    std::vector<float> sorted = frame.db;
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    const float noise = sorted[sorted.size() / 2];
    const float thresh = noise + 8.0f;

    struct Cluster {
        int left = 0;
        int right = 0;
        double mass = 0.0;
        double weighted = 0.0;
        float peakDb = -140.0f;
    };
    std::vector<Cluster> clusters;
    Cluster cur;
    bool in = false;
    int gap = 0;
    const int maxGap = std::max(2, n / 256);

    auto flush = [&]() {
        if (in && cur.right >= cur.left) {
            clusters.push_back(cur);
        }
        in = false;
        gap = 0;
        cur = Cluster{};
    };

    for (int i = 1; i < n - 1; ++i) {
        const double hz = binToHz(frame, i);
        const bool inWindow = wholeView || std::abs(hz - vfoHz) <= searchHz;
        const bool dc = std::abs(hz - frame.centerHz) < dcIgnoreHz;
        const float db = frame.db[static_cast<size_t>(i)];
        const bool hot = inWindow && !dc && db >= thresh;
        if (hot) {
            if (!in) {
                in = true;
                cur.left = i;
                cur.mass = 0.0;
                cur.weighted = 0.0;
                cur.peakDb = db;
            }
            cur.right = i;
            const double lin = std::pow(10.0, db / 10.0);
            cur.mass += lin;
            cur.weighted += lin * static_cast<double>(i);
            cur.peakDb = std::max(cur.peakDb, db);
            gap = 0;
        } else if (in) {
            ++gap;
            if (gap > maxGap) {
                flush();
            }
        }
    }
    flush();

    if (clusters.empty()) {
        return r;
    }

    const Cluster* best = &clusters.front();
    for (const auto& c : clusters) {
        if (c.mass > best->mass) {
            best = &c;
        } else if (std::abs(c.mass - best->mass) <= best->mass * 0.05) {
            const double cHz = frame.centerHz - frame.sampleRate * 0.5 +
                               ((c.mass > 0.0 ? c.weighted / c.mass : 0.5 * (c.left + c.right)) + 0.5) *
                                   frame.sampleRate / n;
            const double bHz = frame.centerHz - frame.sampleRate * 0.5 +
                               ((best->mass > 0.0 ? best->weighted / best->mass : 0.5 * (best->left + best->right)) +
                                0.5) *
                                   frame.sampleRate / n;
            if (std::abs(cHz - vfoHz) < std::abs(bHz - vfoHz)) {
                best = &c;
            }
        }
    }
    (void)wholeView;

    const double centreBin = best->mass > 0.0 ? best->weighted / best->mass : 0.5 * (best->left + best->right);
    r.bin = static_cast<int>(std::lround(centreBin));
    r.powerDb = best->peakDb;
    r.frequencyHz = frame.centerHz - frame.sampleRate * 0.5 + (centreBin + 0.5) * frame.sampleRate / n;
    r.found = true;
    return r;
}

double Autotune::afcAdjust(const SpectrumFrame& frame, double vfoHz, double maxErrorHz, double loopGain) {
    const auto peak = findPeak(frame, vfoHz, maxErrorHz, false, 2000.0);
    if (!peak.found) {
        return 0.0;
    }
    const double err = peak.frequencyHz - vfoHz;
    if (std::abs(err) > maxErrorHz) {
        return 0.0;
    }
    return err * loopGain;
}

}  // namespace nesdr
