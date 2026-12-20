#include "sdr/device_manager.hpp"
#include "sdr/rtl_loader.hpp"

namespace nesdr {

std::vector<DeviceInfo> DeviceManager::listRtlDevices() const {
    return RtlLoader::instance().enumerate();
}

int DeviceManager::rtlDeviceCount() const {
    const auto& loader = RtlLoader::instance();
    if (!loader.available() || !loader.api().get_device_count) {
        return 0;
    }
    return static_cast<int>(loader.api().get_device_count());
}

bool DeviceManager::rtlAvailable() const {
    return RtlLoader::instance().available();
}

std::string DeviceManager::rtlStatus() const {
    const auto& loader = RtlLoader::instance();
    if (!loader.available()) {
        return loader.error().empty() ? "librtlsdr not available" : loader.error();
    }
    const int n = static_cast<int>(loader.enumerate().size());
    return std::to_string(n) + " RTL-SDR device(s) found";
}

const std::vector<double>& supportedSampleRates() {
    static const std::vector<double> kRates = {
        250000, 1024000, 1536000, 1792000, 1920000, 2048000, 2160000, 2400000, 2560000, 2880000, 3200000};
    return kRates;
}

}  // namespace nesdr
