#pragma once

#include "dsp/spectrum.hpp"

#include <optional>

namespace nesdr {

struct PeakResult {
    double frequencyHz = 0.0;
    float powerDb = -140.0f;
    int bin = 0;
    bool found = false;
};

class Autotune {
public:
    // Find the strongest peak in the current spectrum view, optionally limited
    // to a window around the VFO. Ignores a small DC neighbourhood.
    static PeakResult findPeak(const SpectrumFrame& frame, double vfoHz, double searchHz,
                               bool wholeView, double dcIgnoreHz = 8000.0);

    // Estimate a frequency correction that moves the VFO toward a nearby carrier.
    static double afcAdjust(const SpectrumFrame& frame, double vfoHz, double maxErrorHz,
                            double loopGain = 0.35);
};

}  // namespace nesdr
