#pragma once

#include <filesystem>
#include <string>

namespace nesdr {

// First /dev/dvb/adapterN that currently exposes frontend0, or empty.
std::filesystem::path findDvbtAdapterDir();
bool dvbtFrontendPresent();
std::string dvbtFrontendPath();
std::string dvbtDemuxPath();
std::string dvbtDvrPath();

}  // namespace nesdr
