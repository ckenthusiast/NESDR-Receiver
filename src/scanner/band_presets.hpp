#pragma once

#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

struct BandPreset {
    std::string name;
    double startHz = 0.0;
    double endHz = 0.0;
    double stepHz = 0.0;
    DemodMode mode = DemodMode::NFM;
    DirectSampling direct = DirectSampling::Disabled;
};

const std::vector<BandPreset>& bandPresets();

}  // namespace nesdr
