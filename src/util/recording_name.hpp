#pragma once

#include "util/types.hpp"

#include <string>

namespace nesdr {

std::string sanitizeStationName(const std::string& name);
std::string recordingBaseName(double freqHz, DemodMode mode, const std::string& stationName);
std::string defaultRecordingsDir();

}  // namespace nesdr
