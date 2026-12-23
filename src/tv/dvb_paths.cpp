#include "tv/dvb_paths.hpp"

#if defined(_WIN32) || defined(__linux__)
#include "tv/rtl2832u_usb_dvbt.hpp"
#endif
#ifdef _WIN32
#include "tv/win_bda_tuner.hpp"
#endif

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <vector>

namespace nesdr {

std::filesystem::path findDvbtAdapterDir() {
#ifdef __linux__
    const std::filesystem::path root("/dev/dvb");
    std::error_code ec;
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

bool dvbtFrontendPresent() {
#ifdef _WIN32
    return rtl2832uUsbDevicePresent() || winBdaTunerPresent();
#elif defined(__linux__)
    return rtl2832uUsbDevicePresent() || !findDvbtAdapterDir().empty();
#else
    return !findDvbtAdapterDir().empty();
#endif
}

std::string dvbtFrontendPath() {
#ifdef _WIN32
    if (rtl2832uUsbDevicePresent()) return rtl2832uUsbDeviceName();
    return winBdaPreferredTunerName();
#elif defined(__linux__)
    if (rtl2832uUsbDevicePresent()) return rtl2832uUsbDeviceName();
    const auto dir = findDvbtAdapterDir();
    return dir.empty() ? std::string() : (dir / "frontend0").string();
#else
    const auto dir = findDvbtAdapterDir();
    return dir.empty() ? std::string() : (dir / "frontend0").string();
#endif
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
