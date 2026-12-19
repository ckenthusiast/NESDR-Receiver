#pragma once

#include <cstdint>
#include <string>

namespace nesdr {

std::string formatFrequency(double hz, int precision = 6);
bool parseFrequency(const std::string& text, double unitHz, double& outHz);
double clampFrequency(double hz, double minHz, double maxHz);
std::string formatBytes(std::uintmax_t bytes);
std::string formatDuration(double seconds);

}  // namespace nesdr
