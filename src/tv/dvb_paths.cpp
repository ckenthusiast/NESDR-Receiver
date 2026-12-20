#include "tv/dvb_paths.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

namespace nesdr {

std::filesystem::path findDvbtAdapterDir() {
#ifdef __linux__
    std::error_code ec;
    const std::filesystem::path root("/dev/dvb");
    if (!std::filesystem::exists(root, ec)) return {};
    std::vector<std::filesystem::path> adapters;
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec) break;
        const auto name = entry.path().filename().string();
        if (name.rfind("adapter", 0) != 0) continue;
        std::error_code frontendEc;
        if (std::filesystem::exists(entry.path() / "frontend0", frontendEc)) adapters.push_back(entry.path());
    }
    if (adapters.empty()) return {};
    std::sort(adapters.begin(), adapters.end());
    return adapters.front();
#else
    return {};
#endif
}

bool dvbtFrontendPresent() { return !findDvbtAdapterDir().empty(); }

std::string dvbtFrontendPath() {
    const auto dir = findDvbtAdapterDir();
    return dir.empty() ? std::string() : (dir / "frontend0").string();
}

std::string dvbtDemuxPath() {
    const auto dir = findDvbtAdapterDir();
    return dir.empty() ? std::string() : (dir / "demux0").string();
}

std::string dvbtDvrPath() {
    const auto dir = findDvbtAdapterDir();
    return dir.empty() ? std::string() : (dir / "dvr0").string();
}

}  // namespace nesdr
