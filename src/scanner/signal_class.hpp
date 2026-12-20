#pragma once

#include "radio/band_plan.hpp"
#include "util/types.hpp"

#include <string>

namespace nesdr {

std::string wavelengthLabel(double hz);
std::string contentCategory(double hz, DemodMode mode, const std::string& bandName, const std::string& decoded);
std::string sUnitLabel(float dbfs);
std::string matchChannelName(double hz, Region region);
bool isHfFrequency(double hz);
DirectSampling samplingForFrequency(double hz);

}  // namespace nesdr
