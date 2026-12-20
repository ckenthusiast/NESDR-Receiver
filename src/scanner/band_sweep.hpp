#pragma once

#include "radio/band_plan.hpp"
#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

struct SweepBand {
    std::string id;
    std::string name;
    double startHz = 0.0;
    double endHz = 0.0;
    double stepHz = 12500.0;
    DemodMode mode = DemodMode::NFM;
    float bandwidthHz = 12500.0f;
    float deemphasisUs = 50.0f;
    DirectSampling direct = DirectSampling::Disabled;
    double sampleRate = 2.4e6;
};

struct HuntTarget {
    std::string name;
    double frequencyHz = 0.0;
    DemodMode mode = DemodMode::NFM;
    float bandwidthHz = 12500.0f;
    DirectSampling direct = DirectSampling::Disabled;
    double sampleRate = 2.4e6;
    double dwellSec = 1.2;
};

std::vector<SweepBand> sweepBandsFor(Region region);
SweepBand fullSpectrumBand(Region region);
std::vector<HuntTarget> digitalHuntTargets(Region region);
double sweepHopHz(double sampleRate);

}  // namespace nesdr
