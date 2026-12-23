#pragma once

#include "radio/band_plan.hpp"
#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

struct HamBand {
    std::string id;
    std::string name;
    Region region = Region::All;
    double startHz = 0.0;
    double endHz = 0.0;
    double defaultHz = 0.0;
    double stepHz = 100.0;
    DemodMode mode = DemodMode::USB;
    float bandwidthHz = 2700.0f;
    DirectSampling direct = DirectSampling::Disabled;
};

const std::vector<HamBand>& allHamBands();
std::vector<HamBand> hamBandsFor(Region region);
const HamBand* findHamBand(const std::string& id);
const HamBand* hamBandForFrequency(double hz, Region region);
bool isHamFrequency(double hz, Region region);
DemodMode defaultHamMode(double hz, Region region);

}  // namespace nesdr
